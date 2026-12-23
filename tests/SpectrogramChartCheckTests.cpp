#include "SpectrogramChartCheck.h"
#include "SpectrogramAnalyzer.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

// rbspeccheck - the chart check against the spectrogram: does the stem have each charted
// note's pitch?
//
// Built two ways. Synthesized columns put a voice straight onto the pitch rows as clean lines,
// which pins the rule's logic without any FFT in the way. The same cases then run through the
// real rbspec::Analyzer on synthesized audio, so the rule is tested against what the cache
// actually stores: smeared low fundamentals, window sidelobes, Combined's minimum of two
// windows.

using namespace rbspeccheck;
using Catch::Approx;
using rbspec::Analyzer;
using rbspec::Resolution;
using rbspec::kNumRows;
using rbspec::kReadRate;

namespace
{
    // ─── Synthesized columns ─────────────────────────────────────────────────

    // A voice as lines on the pitch rows: harmonic h at pitch + 12 log2 h, each stepDb under
    // the one before, the fundamental moved by h1ExtraDb on top (negative = a weak one).
    struct Voice
    {
        double pitch;
        float  h1Db      = -20.0f;
        float  stepDb    = -3.0f;
        int    count     = 8;
        float  h1ExtraDb = 0.0f;
    };

    // Each line 0.25 semitone wide at -6 dB, about what the long window draws for a held note;
    // everything else is noiseDb (the analyzer's floor by default).
    std::vector<std::uint8_t> column (std::initializer_list<Voice> voices,
                                      float noiseDb = rbspec::kDbFloor)
    {
        std::vector<float> db ((std::size_t) kNumRows, noiseDb);
        for (const auto& v : voices)
            for (int h = 1; h <= v.count; ++h)
            {
                const double centre = v.pitch + 12.0 * std::log2 ((double) h);
                const float  peak   = v.h1Db + (float) (h - 1) * v.stepDb + (h == 1 ? v.h1ExtraDb : 0.0f);
                for (int r = 0; r < kNumRows; ++r)
                {
                    const double d = (rbspec::rowPitch (r) - centre) / 0.25;
                    db[(std::size_t) r] = std::max (db[(std::size_t) r], peak - 6.0f * (float) (d * d));
                }
            }

        std::vector<std::uint8_t> rows ((std::size_t) kNumRows);
        for (int r = 0; r < kNumRows; ++r)
            rows[(std::size_t) r] = rbspec::quantiseDb (db[(std::size_t) r]);
        return rows;
    }

    Verdict check (const std::vector<std::uint8_t>& rows, double chart,
                   std::initializer_list<double> others = {})
    {
        const std::vector<double> o (others);
        return checkColumn (rows.data(), chart, o.data(), (int) o.size());
    }

    // ─── Synthesized audio, through the analyzer ─────────────────────────────

    constexpr double kTwoPi = 6.283185307179586;

    // Audio at the read rate over a stretch of samples; silence outside it.
    struct Clip
    {
        std::int64_t       first = 0;
        std::vector<float> samples;

        float at (std::int64_t n) const
        {
            n -= first;
            return (n >= 0 && n < (std::int64_t) samples.size()) ? samples[(std::size_t) n] : 0.0f;
        }
    };

    Clip silence (double fromSec, double toSec)
    {
        Clip c;
        c.first = (std::int64_t) std::llround (fromSec * kReadRate);
        c.samples.assign ((std::size_t) (std::llround (toSec * kReadRate) - c.first), 0.0f);
        return c;
    }

    // Adds a sung voice over [fromSec, toSec). pitchAt gives the fundamental's MIDI pitch at
    // a time; the phase is accumulated, so glides and vibrato are continuous. Harmonic h has
    // amplitude amps[h - 1]; those at or above 3.9 kHz are left out, as the resampler to the
    // 8 kHz read rate would have filtered them.
    void addVoice (Clip& c, const std::function<double (double)>& pitchAt,
                   const std::vector<float>& amps, double fromSec, double toSec)
    {
        double phase = 0.0;
        for (std::size_t i = 0; i < c.samples.size(); ++i)
        {
            const double t  = (double) (c.first + (std::int64_t) i) / kReadRate;
            const double f0 = rbspec::pitchToHz (pitchAt (t));
            if (t >= fromSec && t < toSec)
            {
                float s = 0.0f;
                for (std::size_t h = 1; h <= amps.size(); ++h)
                    if ((double) h * f0 < 3900.0)
                        s += amps[h - 1] * (float) std::sin ((double) h * phase);
                c.samples[i] += s;
            }
            phase += kTwoPi * f0 / kReadRate;
        }
    }

    std::function<double (double)> steady (double midi) { return [midi] (double) { return midi; }; }

    // A sung voice: fundamental at -20 dB, each harmonic about 3 dB under the one before.
    const std::vector<float> kVoice { 0.100f, 0.070f, 0.050f, 0.035f, 0.025f, 0.018f, 0.012f, 0.009f };
    // A low male voice: the fundamental 10 dB under the 2nd harmonic, the energy around a
    // first formant a few harmonics up.
    const std::vector<float> kLowVoice { 0.030f, 0.095f, 0.100f, 0.080f, 0.060f, 0.040f, 0.030f, 0.020f };

    // The column the analyzer stores for time tSec.
    std::vector<std::uint8_t> analyseAt (Analyzer& a, const Clip& c, double tSec)
    {
        const int          win    = a.windowSize();
        const std::int64_t centre = (std::int64_t) std::llround (tSec * kReadRate);
        std::vector<float> buf ((std::size_t) win);
        for (int i = 0; i < win; ++i)
            buf[(std::size_t) i] = c.at (centre - win / 2 + i);

        std::vector<std::uint8_t> rows ((std::size_t) kNumRows);
        a.analyseColumn (buf.data(), rows.data());
        return rows;
    }

    // One voice held over 0..2 s, analysed at 1 s.
    using SungVoice = std::pair<double, const std::vector<float>*>;   // pitch, amplitudes

    std::vector<std::uint8_t> sungColumn (Resolution r, std::initializer_list<SungVoice> voices)
    {
        Clip c = silence (0.0, 2.0);
        for (const auto& v : voices)
            addVoice (c, steady (v.first), *v.second, 0.0, 2.0);
        Analyzer a;
        a.prepare (r);
        return analyseAt (a, c, 1.0);
    }

    // Blocks 0..numBlocks-1 of a clip, as the cache stores them.
    std::vector<std::vector<std::uint8_t>> analyseBlocks (Resolution r, const Clip& c, int numBlocks)
    {
        Analyzer a;
        a.prepare (r);
        std::vector<std::vector<std::uint8_t>> blocks;
        std::vector<float> input ((std::size_t) a.blockInputLength());
        for (int k = 0; k < numBlocks; ++k)
        {
            const std::int64_t start = (std::int64_t) std::llround (a.blockInputStart (k) * kReadRate);
            for (std::size_t i = 0; i < input.size(); ++i)
                input[i] = c.at (start + (std::int64_t) i);
            blocks.emplace_back (rbspec::Cache::kBlockBytes);
            a.analyseBlock (input.data(), blocks.back().data());
        }
        return blocks;
    }

    auto lookupIn (const std::vector<std::vector<std::uint8_t>>& blocks)
    {
        return [&blocks] (int k) -> const std::uint8_t*
        {
            return (k >= 0 && k < (int) blocks.size()) ? blocks[(std::size_t) k].data() : nullptr;
        };
    }

    const Resolution kAllPresets[] { Resolution::NoteTiming, Resolution::Balanced,
                                     Resolution::PitchHarmonies, Resolution::Combined };
}

// ─── The rule, on synthesized columns ────────────────────────────────────────

TEST_CASE ("chart check: a voice on the chart pitch is Found", "[spectrogram][chartcheck]")
{
    const auto rows = column ({ { 57.0 } });
    const Verdict v = check (rows, 57.0);
    REQUIRE (v.state == State::Found);
    REQUIRE (v.offset == Approx (0.0).margin (0.1));

    // A quarter tone sharp is still inside the charted semitone.
    const Verdict sharp = check (column ({ { 57.3 } }), 57.0);
    REQUIRE (sharp.state == State::Found);
    REQUIRE (sharp.offset == Approx (0.3).margin (0.1));
}

TEST_CASE ("chart check: a chart a few semitones off reads Off, signed toward the voice",
           "[spectrogram][chartcheck]")
{
    const auto rows = column ({ { 57.0 } });

    const Verdict up = check (rows, 58.0);        // charted a semitone too high
    REQUIRE (up.state == State::Off);
    REQUIRE (up.offset == Approx (-1.0).margin (0.1));

    const Verdict down = check (rows, 55.0);      // two too low
    REQUIRE (down.state == State::Off);
    REQUIRE (down.offset == Approx (2.0).margin (0.1));

    const Verdict edge = check (rows, 60.0);      // three: the edge of the search
    REQUIRE (edge.state == State::Off);
    REQUIRE (edge.offset == Approx (-3.0).margin (0.1));

    // Four away, with nothing an octave from the chart either: nothing to move it to.
    REQUIRE (check (rows, 61.0).state == State::NotFound);
}

TEST_CASE ("chart check: a chart an octave off reads Octave, never Found", "[spectrogram][chartcheck]")
{
    const auto rows = column ({ { 57.0 } });

    // An octave above the voice the chart sits on a real line, the voice's 2nd harmonic.
    const Verdict above = check (rows, 69.0);
    REQUIRE (above.state == State::Octave);
    REQUIRE (above.offset == Approx (-12.0).margin (0.1));

    // An octave below, the voice's lines fall on the chart's even harmonics.
    const Verdict below = check (rows, 45.0);
    REQUIRE (below.state == State::Octave);
    REQUIRE (below.offset == Approx (12.0).margin (0.1));

    // An octave and a semitone: still an octave mistake, carrying its offset.
    const Verdict wide = check (rows, 70.0);
    REQUIRE (wide.state == State::Octave);
    REQUIRE (wide.offset == Approx (-13.0).margin (0.1));

    // A weak fundamental does not hide the voice an octave up.
    const Verdict weak = check (column ({ { 45.0, -20.0f, -3.0f, 8, -10.0f } }), 57.0);
    REQUIRE (weak.state == State::Octave);
    REQUIRE (weak.offset == Approx (-12.0).margin (0.1));
}

TEST_CASE ("chart check: an overtone of a voice elsewhere is not a voice", "[spectrogram][chartcheck]")
{
    const auto rows = column ({ { 45.0 } });

    // On the voice's 3rd harmonic, an octave and a fifth above it: the line is real, its
    // fundamental is 19 semitones down.
    REQUIRE (check (rows, 64.0).state == State::NotFound);

    // A fifth above the voice: an octave over the chart is the voice's 3rd harmonic, which
    // must not read as the chart's voice an octave up.
    REQUIRE (check (rows, 52.0).state == State::NotFound);

    // A fourth below the voice: the chart's 4th harmonic lands on the voice's 3rd, but the
    // chart has no fundamental line of its own.
    REQUIRE (check (column ({ { 64.0 } }), 59.0).state == State::NotFound);
}

TEST_CASE ("chart check: a louder voice's overtone does not hide the one that answers",
           "[spectrogram][chartcheck]")
{
    // Two voices, as in an unseparated or doubled vocal. The chart sits an octave over the
    // quieter one, at 69, but the most salient line beside it is the louder one's 3rd harmonic,
    // at 72: a voice 16 semitones down, nothing to do with this note.
    const auto rows = column ({ { 57.0, -26.0f }, { 53.0, -20.0f, 0.0f, 4 } });

    const Verdict octave = check (rows, 69.0);
    REQUIRE (octave.state == State::Octave);
    REQUIRE (octave.offset == Approx (-12.0).margin (0.1));

    // A voice near the chart wins over an octave explanation, even a more salient one: here
    // the louder voice's 2nd harmonic, at 65, sits a semitone from the quieter voice at 64.
    const auto near = column ({ { 64.0, -30.0f }, { 53.0, -20.0f } });
    const Verdict v = check (near, 64.0);
    REQUIRE (v.state == State::Found);
}

TEST_CASE ("chart check: a harmony with no voice of its own is Not found, not Off",
           "[spectrogram][chartcheck]")
{
    // Only the lead sings, at 64. HARM2 is charted a minor third under it.
    const auto rows = column ({ { 64.0 } });

    // Checked alone, the lead is three semitones up: Off.
    const Verdict alone = check (rows, 61.0);
    REQUIRE (alone.state == State::Off);
    REQUIRE (alone.offset == Approx (3.0).margin (0.1));

    // With the lead charted, its line is masked: the harmony has nothing.
    REQUIRE (check (rows, 61.0, { 64.0 }).state == State::NotFound);
    REQUIRE (check (rows, 60.0, { 64.0 }).state == State::NotFound);

    // The lead itself, checked with the unsung harmony charted under it, is unaffected.
    REQUIRE (check (rows, 64.0, { 60.0 }).state == State::Found);
}

TEST_CASE ("chart check: two sung parts are each Found", "[spectrogram][chartcheck]")
{
    const auto thirds = column ({ { 64.0 }, { 60.0, -24.0f } });
    REQUIRE (check (thirds, 64.0, { 60.0 }).state == State::Found);
    REQUIRE (check (thirds, 60.0, { 64.0 }).state == State::Found);

    // A second apart: the neighbour's line is a semitone from each one's margin test.
    const auto seconds = column ({ { 64.0 }, { 62.0, -24.0f } });
    REQUIRE (check (seconds, 64.0, { 62.0 }).state == State::Found);
    REQUIRE (check (seconds, 62.0, { 64.0 }).state == State::Found);

    // And three parts.
    const auto triad = column ({ { 64.0 }, { 60.0, -24.0f }, { 55.0, -26.0f } });
    REQUIRE (check (triad, 64.0, { 60.0, 55.0 }).state == State::Found);
    REQUIRE (check (triad, 60.0, { 64.0, 55.0 }).state == State::Found);
    REQUIRE (check (triad, 55.0, { 64.0, 60.0 }).state == State::Found);
}

TEST_CASE ("chart check: parts charted an octave apart get no octave mark", "[spectrogram][chartcheck]")
{
    // Both sung.
    const auto both = column ({ { 60.0 }, { 48.0, -24.0f } });
    REQUIRE (check (both, 60.0, { 48.0 }).state == State::Found);
    REQUIRE (check (both, 48.0, { 60.0 }).state == State::Found);

    // Only the upper part sung: the lower one has nothing of its own.
    const auto upper = column ({ { 60.0 } });
    REQUIRE (check (upper, 48.0, { 60.0 }).state == State::NotFound);
    REQUIRE (check (upper, 60.0, { 48.0 }).state == State::Found);

    // Only the lower part sung: the upper one cannot be told from the lower voice's 2nd
    // harmonic, so it is judged on its own pitch and passes. A known limit.
    const auto lower = column ({ { 48.0 } });
    REQUIRE (check (lower, 60.0, { 48.0 }).state == State::Found);
    REQUIRE (check (lower, 48.0, { 60.0 }).state == State::Found);

    // Unison: both parts read the one voice.
    const auto one = column ({ { 60.0 } });
    REQUIRE (check (one, 60.0, { 60.0 }).state == State::Found);
}

TEST_CASE ("chart check: silence, quiet noise and pitches off the rows", "[spectrogram][chartcheck]")
{
    REQUIRE (check (column ({}), 57.0).state == State::Silent);
    REQUIRE (check (column ({}, -80.0f), 57.0).state == State::Silent);

    // Audio, but nothing near the chart or an octave from it.
    REQUIRE (check (column ({ { 40.0 } }), 70.0).state == State::NotFound);

    // Noise loud enough to count as sound, with no line in it, is not a voice.
    REQUIRE (check (column ({}, -50.0f), 57.0).state == State::NotFound);

    // No block yet, and pitches the rows do not cover, are not checked at all.
    REQUIRE (checkColumn (nullptr, 57.0, nullptr, 0).state == State::Unknown);
    const auto rows = column ({ { 57.0 } });
    REQUIRE (check (rows, 30.0).state == State::Unknown);
    REQUIRE (check (rows, 90.0).state == State::Unknown);
}

TEST_CASE ("chart check: the voice must stand above the column's noise", "[spectrogram][chartcheck]")
{
    // A voice 20 dB over a -50 dB noise floor is found; one whose fundamental clears the noise
    // by 3 dB, with every harmonic under it, does not stand out enough to be a voice.
    REQUIRE (check (column ({ { 57.0, -30.0f } }, -50.0f), 57.0).state == State::Found);
    REQUIRE (check (column ({ { 57.0, -47.0f } }, -50.0f), 57.0).state == State::NotFound);
}

// ─── The same, through the analyzer ──────────────────────────────────────────

TEST_CASE ("chart check: analyzed audio, on pitch, off and an octave off",
           "[spectrogram][chartcheck][analyzer]")
{
    const auto rows = sungColumn (Resolution::Combined, { { 57.0, &kVoice } });

    const Verdict on = check (rows, 57.0);
    REQUIRE (on.state == State::Found);
    REQUIRE (on.offset == Approx (0.0).margin (0.15));

    const Verdict up = check (rows, 58.0);
    REQUIRE (up.state == State::Off);
    REQUIRE (up.offset == Approx (-1.0).margin (0.15));

    const Verdict down = check (rows, 55.0);
    REQUIRE (down.state == State::Off);
    REQUIRE (down.offset == Approx (2.0).margin (0.15));

    const Verdict octUp = check (rows, 69.0);
    REQUIRE (octUp.state == State::Octave);
    REQUIRE (octUp.offset == Approx (-12.0).margin (0.15));

    const Verdict octDown = check (rows, 45.0);
    REQUIRE (octDown.state == State::Octave);
    REQUIRE (octDown.offset == Approx (12.0).margin (0.15));

    REQUIRE (check (rows, 64.0).state == State::NotFound);   // on the 3rd harmonic's octave
    REQUIRE (check (rows, 52.0).state == State::NotFound);   // a fifth over the voice
}

TEST_CASE ("chart check: analyzed audio, a harmony with and without its voice",
           "[spectrogram][chartcheck][analyzer]")
{
    const auto leadOnly = sungColumn (Resolution::Combined, { { 64.0, &kVoice } });
    REQUIRE (check (leadOnly, 61.0, { 64.0 }).state == State::NotFound);
    REQUIRE (check (leadOnly, 60.0, { 64.0 }).state == State::NotFound);

    const std::vector<float> quieter { 0.050f, 0.035f, 0.025f, 0.018f, 0.012f, 0.009f, 0.006f, 0.004f };
    const auto both = sungColumn (Resolution::Combined, { { 64.0, &kVoice }, { 60.0, &quieter } });
    REQUIRE (check (both, 64.0, { 60.0 }).state == State::Found);
    REQUIRE (check (both, 60.0, { 64.0 }).state == State::Found);
}

TEST_CASE ("chart check: analyzed audio, a high note with only its fundamental in the rows",
           "[spectrogram][chartcheck][analyzer]")
{
    const auto rows = sungColumn (Resolution::Combined, { { 80.0, &kVoice } });
    REQUIRE (check (rows, 80.0).state == State::Found);

    const Verdict up = check (rows, 81.0);
    REQUIRE (up.state == State::Off);
    REQUIRE (up.offset == Approx (-1.0).margin (0.15));

    const Verdict octDown = check (rows, 68.0);
    REQUIRE (octDown.state == State::Octave);
    REQUIRE (octDown.offset == Approx (12.0).margin (0.15));
}

TEST_CASE ("chart check: analyzed audio, a low note is found through its harmonics",
           "[spectrogram][chartcheck][analyzer]")
{
    // At 82 Hz even the long window smears the fundamental over more than a semitone either
    // side, and this voice's fundamental is 10 dB under its 2nd harmonic besides. The sharper
    // harmonics above it are what place it.
    for (const auto preset : kAllPresets)
    {
        const auto rows = sungColumn (preset, { { 40.0, &kLowVoice } });
        INFO ("window " << rbspec::windowLength (preset));

        const Verdict on = check (rows, 40.0);
        REQUIRE (on.state == State::Found);
        REQUIRE (on.offset == Approx (0.0).margin (0.25));

        const Verdict up = check (rows, 41.0);
        REQUIRE (up.state == State::Off);
        REQUIRE (up.offset == Approx (-1.0).margin (0.25));

        const Verdict octUp = check (rows, 52.0);
        REQUIRE (octUp.state == State::Octave);
        REQUIRE (octUp.offset == Approx (-12.0).margin (0.25));
    }
}

TEST_CASE ("chart check: analyzed audio, every pitch in the vocal band",
           "[spectrogram][chartcheck][analyzer]")
{
    // Each voice held at every pitch 36..84, checked against charts on it, one and two
    // semitones off, an octave off, and at the intervals where its own overtones sit: a fifth
    // above (its 3rd harmonic is then an octave over the chart), a fourth below (the chart's
    // 4th harmonic lands on the voice's 3rd) and an octave and a fifth above (on the 3rd
    // harmonic itself). Four timbres: a plain decaying stack, a low voice whose fundamental is
    // 10 dB under its 2nd harmonic, a bright one loudest at its 4th, and a near-pure tone like
    // a falsetto.
    struct Expect { int chartMinusVoice; State state; float offset; };
    const Expect expect[] {
        {   0, State::Found,     0.0f }, {   1, State::Off,  -1.0f }, {  -1, State::Off, 1.0f },
        {   2, State::Off,      -2.0f }, {  -2, State::Off,   2.0f },
        {  12, State::Octave,  -12.0f }, { -12, State::Octave, 12.0f },
        {   7, State::NotFound,  0.0f }, {  -5, State::NotFound, 0.0f }, { 19, State::NotFound, 0.0f },
    };

    const std::vector<float> bright { 0.020f, 0.050f, 0.080f, 0.100f, 0.080f, 0.050f, 0.030f, 0.020f };
    const std::vector<float> pure   { 0.100f, 0.010f, 0.003f };
    struct Timbre { const char* name; const std::vector<float>* amps; int highestVoice; };
    const Timbre timbres[] {
        { "plain",  &kVoice,    84 },
        { "low",    &kLowVoice, 84 },
        // Its fundamental is 14 dB under its loudest line, the 4th harmonic. Above MIDI 65 its
        // 3rd harmonic passes the top row, and with only the two weakest lines left in the
        // rows a chart a fifth above it is taken for the octave.
        { "bright", &bright,    65 },
        { "pure",   &pure,      84 },
    };

    for (const auto preset : kAllPresets)
    {
        // Note timing's 64 ms window cannot separate the semitones of the lowest octave.
        const int lowest = preset == Resolution::NoteTiming ? 49 : 36;
        Analyzer a;
        a.prepare (preset);

        for (const auto& timbre : timbres)
            for (int voice = lowest; voice <= timbre.highestVoice; ++voice)
            {
                Clip c = silence (0.0, 0.6);
                addVoice (c, steady ((double) voice), *timbre.amps, 0.0, 0.6);
                const auto rows = analyseAt (a, c, 0.3);

                for (const auto& e : expect)
                {
                    const int chart = voice + e.chartMinusVoice;
                    if (chart < rbhighway::kVocalLow || chart > rbhighway::kVocalHigh)
                        continue;

                    const Verdict v = check (rows, (double) chart);
                    INFO ("window " << rbspec::windowLength (preset) << ", " << timbre.name
                          << " voice " << voice << ", chart " << chart
                          << ": state " << (int) v.state << " offset " << v.offset);
                    REQUIRE (v.state == e.state);
                    REQUIRE (v.offset == Approx (e.offset).margin (0.25));
                }
            }
    }
}

// ─── Whole notes ─────────────────────────────────────────────────────────────

TEST_CASE ("chart check: the columns a note covers", "[spectrogram][chartcheck]")
{
    const ColumnRange whole = columnsForNote (0.0, 1.0);
    REQUIRE (whole.first == 0);
    REQUIRE (whole.last == 199);
    REQUIRE (whole.size() == 200);

    // Columns are centred every 5 ms: 0.0025..0.0125 holds the ones at 5 and 10 ms.
    const ColumnRange two = columnsForNote (0.0025, 0.0125);
    REQUIRE (two.first == 1);
    REQUIRE (two.last == 2);

    // An edge exactly on a centre: the start's column is in, the end's is out.
    const ColumnRange exact = columnsForNote (0.010, 0.020);
    REQUIRE (exact.first == 2);
    REQUIRE (exact.last == 3);

    // Nothing before time 0, and an empty note covers nothing.
    REQUIRE (columnsForNote (-0.1, 0.01).first == 0);
    REQUIRE (columnsForNote (-0.1, 0.01).last == 1);
    REQUIRE (columnsForNote (0.5, 0.5).empty());
    REQUIRE (columnsForNote (0.5, 0.4).empty());
}

TEST_CASE ("chart check: a note masks other parts only while they sound", "[spectrogram][chartcheck]")
{
    // Block 0 holds the lead at 64 throughout; block 1 is not analysed yet.
    std::vector<std::vector<std::uint8_t>> blocks (1);
    const auto lead = column ({ { 64.0 } });
    for (int c = 0; c < rbspec::kColumnsPerBlock; ++c)
        blocks[0].insert (blocks[0].end(), lead.begin(), lead.end());

    // HARM2 charted at 61 for the whole second; Main charted on the lead's pitch for its
    // first half only. Unmasked, the lead is HARM2's voice three semitones up.
    const OtherNote main { 0.0, 0.5, 64.0 };
    std::vector<Verdict> out;
    REQUIRE (checkNote (0.0, 1.0, 61.0, &main, 1, lookupIn (blocks), Params {}, out));
    REQUIRE (out.size() == 200);
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        INFO ("column " << i);
        if (i < 100)
            REQUIRE (out[i].state == State::NotFound);
        else
        {
            REQUIRE (out[i].state == State::Off);
            REQUIRE (out[i].offset == Approx (3.0).margin (0.1));
        }
    }

    // Across the end of what is built: incomplete, and the rest is Unknown.
    REQUIRE_FALSE (checkNote (0.9, 1.1, 64.0, nullptr, 0, lookupIn (blocks), Params {}, out));
    REQUIRE (out.size() == 40);
    for (std::size_t i = 0; i < out.size(); ++i)
        REQUIRE (out[i].state == (i < 20 ? State::Found : State::Unknown));
}

TEST_CASE ("chart check: summary and runs", "[spectrogram][chartcheck]")
{
    const std::vector<Verdict> v {
        { State::Unknown,  0.0f },
        { State::Silent,   0.0f },
        { State::Off,     -1.6f },
        { State::Off,     -1.2f },
        { State::Off,      0.8f },
        { State::Found,   -0.1f },
        { State::Found,    0.1f },
        { State::Found,    0.0f },
        { State::Octave, -12.0f },
        { State::NotFound, 0.0f },
    };

    std::vector<float> scratch;
    const Summary s = summarise (v.data(), (int) v.size(), scratch);
    REQUIRE (s.analysed == 9);                       // the Unknown column is not counted
    REQUIRE (s.of (State::Off) == 3);
    REQUIRE (s.share (State::Found) == Approx (3.0 / 9.0));
    REQUIRE (s.hasOffset);
    REQUIRE (s.medianOffset == Approx (-0.05));      // even count: the two middle values' mean

    const Summary odd = summarise (v.data() + 2, 5, scratch);   // -1.6 -1.2 0.8 -0.1 0.1
    REQUIRE (odd.medianOffset == Approx (-0.1));

    const Summary none = summarise (v.data(), 2, scratch);
    REQUIRE_FALSE (none.hasOffset);
    REQUIRE (none.share (State::Found) == 0.0f);

    // Runs split on state, and on direction within Off.
    std::vector<Run> runs;
    mergeRuns (v.data(), (int) v.size(), runs);
    REQUIRE (runs.size() == 7);
    REQUIRE (runs[2].state == State::Off);
    REQUIRE (runs[2].first == 2);
    REQUIRE (runs[2].count == 2);
    REQUIRE (runs[2].direction == -1);
    REQUIRE (runs[3].direction == 1);
    REQUIRE (runs[4].state == State::Found);
    REQUIRE (runs[4].count == 3);
    REQUIRE (runs[4].direction == 0);
    REQUIRE (runs[5].direction == -1);               // Octave below
    REQUIRE_FALSE (runs[2].slightly);                // -1.6, -1.2
    REQUIRE_FALSE (runs[3].slightly);                // 0.8: past the slightly line
}

TEST_CASE ("chart check: the suggested move rounds the offset and marks the clear ones",
           "[spectrogram][chartcheck]")
{
    const Params   p;
    const BendHint none;
    auto move = [&] (State st, float o) { return suggestedMove ({ st, o }, none, p); };

    CHECK (move (State::Off, 1.0f).semitones == 1);
    CHECK (move (State::Off, 1.0f).clear);
    CHECK (move (State::Off, -1.2f).semitones == -1);
    CHECK (move (State::Off, 1.5f).semitones == 2);      // halfway rounds away from the chart
    CHECK (move (State::Off, 1.49f).semitones == 1);
    CHECK (move (State::Off, -2.6f).semitones == -3);

    // Slightly off: still a one-semitone move, but not a clear one.
    CHECK (move (State::Off, 0.6f).semitones == 1);
    CHECK_FALSE (move (State::Off, 0.6f).clear);
    CHECK (move (State::Off, 0.75f).clear);              // the line itself is clear

    // Nothing to move: aligned, an octave, no voice, silence, not analysed.
    CHECK (move (State::Found, 0.3f).semitones == 0);
    CHECK (move (State::Octave, 12.0f).semitones == 0);
    CHECK (move (State::NotFound, 0.0f).semitones == 0);
    CHECK (move (State::Silent, 0.0f).semitones == 0);
    CHECK (move (State::Unknown, 0.0f).semitones == 0);

    // A bend is never moved: its good part would go off.
    BendHint bend;
    bend.where = BendHint::Where::End;
    CHECK (suggestedMove ({ State::Off, 1.0f }, bend, p).semitones == 0);
}

namespace
{
    // One steady voice at a fractional pitch, as the note's conclusion would read it charted at q.
    auto voiceAt (double voice)
    {
        return [voice] (int q)
        {
            const float off = (float) (voice - q);
            const float a   = std::abs (off);
            const State st  = a < 0.5f ? State::Found : a <= 3.0f ? State::Off : State::NotFound;
            return Conclusion { { st, off }, {} };
        };
    }
}

TEST_CASE ("chart check: the aligned move is checked where it lands", "[spectrogram][chartcheck]")
{
    const Params p;
    const int    chart = 60;
    auto from = [&] (auto&& checkAt, int q)
    {
        const Conclusion c = checkAt (q);
        return alignedMove (q, c.verdict, c.bend, p, checkAt);
    };

    CHECK (from (voiceAt (61.2), chart).semitones == 1);
    CHECK (from (voiceAt (62.6), chart).semitones == 3);
    CHECK (from (voiceAt (57.7), chart).semitones == -2);
    CHECK (from (voiceAt (60.3), chart).semitones == 0);    // aligned already

    // Between two semitones: either is as far, so the note stays.
    CHECK (from (voiceAt (60.5), chart).semitones == 0);
    CHECK (from (voiceAt (59.5), chart).semitones == 0);

    // One steady voice anywhere within the search window: the move never takes the note further
    // from the voice, and the note it lands on suggests nothing more.
    for (int k = -290; k <= 290; k += 5)
    {
        const auto   check = voiceAt (chart + k / 100.0);
        const int    to    = chart + from (check, chart).semitones;
        INFO ("voice " << chart + k / 100.0 << ", moved to " << to);
        CHECK (std::abs (check (to).verdict.offset) <= std::abs (check (chart).verdict.offset));
        CHECK (from (check, to).semitones == 0);
    }

    // The window moved with the note and found another voice just as far: no move. Asked again,
    // the same answer, rather than a move every time.
    auto shifting = [] (int q)
    {
        return Conclusion { { State::Off, q == 60 ? 1.0f : 1.1f }, {} };
    };
    CHECK (from (shifting, 60).semitones == 0);

    // Where the move lands on no voice, an octave, or a bend, it is not taken.
    auto landsOn = [] (State st, BendHint::Where where)
    {
        return [st, where] (int q)
        {
            if (q == 60)
                return Conclusion { { State::Off, 1.0f }, {} };
            BendHint b;
            b.where = where;
            return Conclusion { { st, 0.1f }, b };
        };
    };
    CHECK (from (landsOn (State::NotFound, BendHint::Where::None), 60).semitones == 0);
    CHECK (from (landsOn (State::Octave,   BendHint::Where::None), 60).semitones == 0);
    CHECK (from (landsOn (State::Found,    BendHint::Where::End),  60).semitones == 0);

    // clear follows the note's own offset, not where it lands.
    CHECK (from (voiceAt (61.2), chart).clear);
    CHECK_FALSE (from (voiceAt (60.6), chart).clear);
    CHECK (from (voiceAt (60.6), chart).semitones == 1);
}

TEST_CASE ("chart check: a voice under 0.75 st off is only slightly off", "[spectrogram][chartcheck]")
{
    const Params p;
    CHECK (slightlyOff (State::Off, 0.6f, p));
    CHECK (slightlyOff (State::Off, -0.74f, p));
    CHECK_FALSE (slightlyOff (State::Off, 0.75f, p));    // the line itself is a move
    CHECK_FALSE (slightlyOff (State::Off, -1.5f, p));
    CHECK_FALSE (slightlyOff (State::Found, 0.3f, p));   // Found is never off
    CHECK_FALSE (slightlyOff (State::Octave, 0.0f, p));

    // Runs split where an Off stretch crosses the line, in either direction.
    const std::vector<Verdict> v { { State::Off, 0.6f }, { State::Off, 0.7f }, { State::Off, 0.9f },
                                   { State::Off, 1.1f }, { State::Off, -0.6f } };
    std::vector<Run> runs;
    mergeRuns (v.data(), (int) v.size(), runs, p);
    REQUIRE (runs.size() == 3);
    CHECK (runs[0].slightly);
    CHECK (runs[0].count == 2);
    CHECK_FALSE (runs[1].slightly);
    CHECK (runs[1].count == 2);
    CHECK (runs[2].slightly);
    CHECK (runs[2].direction == -1);
}

TEST_CASE ("chart check: a note's conclusion", "[spectrogram][chartcheck]")
{
    Params p;                     // the conclusion alone; the onset allowance is tested below
    p.onsetAllowanceSec = 0.0;
    std::vector<float> scratch;
    auto make = [] (std::initializer_list<std::pair<State, float>> runs, int each)
    {
        std::vector<Verdict> v;
        for (const auto& r : runs)
            for (int i = 0; i < each; ++i)
                v.push_back ({ r.first, r.second });
        return v;
    };

    // A vibrato swinging past half a semitone either way: more Off columns than Found, yet on
    // the note by its median.
    const auto vibrato = make ({ { State::Off, 0.6f }, { State::Found, 0.0f }, { State::Off, -0.6f },
                                 { State::Off, 0.7f }, { State::Found, 0.1f }, { State::Off, -0.7f } }, 5);
    const NoteVerdict on = noteVerdict (vibrato.data(), (int) vibrato.size(), p, scratch);
    REQUIRE (on.state == State::Found);
    REQUIRE (std::abs (on.offset) < 0.5f);

    // Sung a semitone low throughout.
    const auto low = make ({ { State::Off, -1.1f }, { State::Off, -0.9f }, { State::Found, -0.4f } }, 5);
    const NoteVerdict off = noteVerdict (low.data(), (int) low.size(), p, scratch);
    REQUIRE (off.state == State::Off);
    REQUIRE (off.offset == Approx (-0.9).margin (0.01));

    // Mostly an octave below: the octave wins, carrying its side.
    const auto octave = make ({ { State::Octave, -12.0f }, { State::Octave, -11.9f }, { State::Found, 0.0f } }, 5);
    const NoteVerdict oct = noteVerdict (octave.data(), (int) octave.size(), p, scratch);
    REQUIRE (oct.state == State::Octave);
    REQUIRE (oct.offset < -11.0f);

    // Mostly silence says nothing; nothing analysed says less.
    const auto quiet = make ({ { State::Silent, 0.0f }, { State::Silent, 0.0f }, { State::Found, 0.0f } }, 5);
    REQUIRE (noteVerdict (quiet.data(), (int) quiet.size(), p, scratch).state == State::Silent);
    const auto pending = make ({ { State::Unknown, 0.0f } }, 10);
    REQUIRE (noteVerdict (pending.data(), (int) pending.size(), p, scratch).state == State::Unknown);

    // A 250 ms note sung a little flat in places, whose first 50 ms scoop up from a semitone
    // below: the scoop tips its median to Off, and the shipped onset allowance leaves it out.
    auto withScoop = [&make] (int scoopCols, const std::vector<Verdict>& held)
    {
        auto v = make ({ { State::Off, -1.0f } }, scoopCols);
        v.insert (v.end(), held.begin(), held.end());
        return v;
    };
    const Params shipped;
    const auto flat = withScoop (10, make ({ { State::Off, -0.6f }, { State::Found, 0.0f } }, 20));
    REQUIRE (noteVerdict (flat.data(), (int) flat.size(), p, scratch).state == State::Off);
    REQUIRE (noteVerdict (flat.data(), (int) flat.size(), shipped, scratch).state == State::Found);

    // A 100 ms note that is 60 ms scoop: the allowance forgives its share of the note, 20 ms, so
    // the scoop still decides. Forgiving the whole 50 ms would have passed it.
    const auto mostlyScoop = withScoop (12, make ({ { State::Found, 0.0f } }, 8));
    REQUIRE (onsetAllowanceColumns ((int) mostlyScoop.size(), shipped) == 4);
    REQUIRE (noteVerdict (mostlyScoop.data(), (int) mostlyScoop.size(), shipped, scratch).state == State::Off);
    Params uncapped = shipped;
    uncapped.onsetAllowanceShare = 0.5;
    REQUIRE (noteVerdict (mostlyScoop.data(), (int) mostlyScoop.size(), uncapped, scratch).state == State::Found);
}

TEST_CASE ("chart check: the onset allowance", "[spectrogram][chartcheck]")
{
    Params p;
    p.onsetAllowanceSec   = 0.050;   // 10 columns
    p.onsetAllowanceShare = 0.20;

    REQUIRE (onsetAllowanceColumns (0, p) == 0);
    REQUIRE (onsetAllowanceColumns (100, p) == 10);   // a 500 ms note: the whole 50 ms
    REQUIRE (onsetAllowanceColumns (50, p) == 10);    // 250 ms: the share reaches exactly 50 ms
    REQUIRE (onsetAllowanceColumns (20, p) == 4);     // 100 ms: a fifth of it
    REQUIRE (onsetAllowanceColumns (10, p) == 2);     // the fast singer's 50 ms note: 10 ms
    REQUIRE (onsetAllowanceColumns (4, p) == 0);      // under a column's worth of share

    p.onsetAllowanceShare = 0.9;                      // never more than half a note
    p.onsetAllowanceSec   = 10.0;
    REQUIRE (onsetAllowanceColumns (20, p) == 10);
    p.onsetAllowanceSec   = 0.0;
    REQUIRE (onsetAllowanceColumns (20, p) == 0);
}

TEST_CASE ("chart check: a note on pitch at one end and off at the other offers a bend",
           "[spectrogram][chartcheck]")
{
    Params p;                     // the shape alone; the allowance's part is the last case
    p.onsetAllowanceSec = 0.0;
    std::vector<float> scratch;
    auto make = [] (std::initializer_list<std::pair<State, float>> runs, int each)
    {
        std::vector<Verdict> v;
        for (const auto& r : runs)
            for (int i = 0; i < each; ++i)
                v.push_back ({ r.first, r.second });
        return v;
    };
    auto join = [] (std::vector<Verdict> a, const std::vector<Verdict>& b)
    {
        a.insert (a.end(), b.begin(), b.end());
        return a;
    };
    auto hint = [&] (const std::vector<Verdict>& v, const Params& params)
    {
        return bendHint (v.data(), (int) v.size(), params, scratch);
    };

    // On pitch for half, then a steady semitone up: a bend at the end, not a note to move.
    const auto rises = join (make ({ { State::Found, 0.1f } }, 20), make ({ { State::Off, 1.1f } }, 20));
    const BendHint end = hint (rises, p);
    REQUIRE (end.where == BendHint::Where::End);
    REQUIRE (end.offset == Approx (1.1).margin (0.01));
    REQUIRE (end.share == Approx (0.5).margin (0.01));

    // Two semitones low for the first 40 %, then on pitch: a bend at the start, signed.
    const auto slidesIn = join (make ({ { State::Off, -2.0f } }, 16), make ({ { State::Found, 0.0f } }, 24));
    const BendHint start = hint (slidesIn, p);
    REQUIRE (start.where == BendHint::Where::Start);
    REQUIRE (start.offset == Approx (-2.0).margin (0.01));
    REQUIRE (start.share == Approx (0.4).margin (0.01));

    // A few stray columns inside either part do not break the shape.
    auto noisy = rises;
    noisy[3]  = { State::Off, -0.8f };
    noisy[30] = { State::Found, 0.2f };
    REQUIRE (hint (noisy, p).where == BendHint::Where::End);

    // Under 30 % off at the end is an edge the chart need not change.
    const auto tailOnly = join (make ({ { State::Found, 0.0f } }, 30), make ({ { State::Off, 1.0f } }, 10));
    REQUIRE (hint (tailOnly, p).where == BendHint::Where::None);

    // Off the whole way is a note to move, and a vibrato swinging both ways agrees with nothing.
    REQUIRE (hint (make ({ { State::Off, 1.0f } }, 40), p).where == BendHint::Where::None);
    const auto vibrato = make ({ { State::Off, 0.6f }, { State::Found, 0.0f }, { State::Off, -0.6f },
                                 { State::Off, 0.7f }, { State::Found, 0.1f }, { State::Off, -0.7f } }, 5);
    REQUIRE (hint (vibrato, p).where == BendHint::Where::None);

    // Off one way, then the other: neither part is on pitch.
    const auto zigzag = join (make ({ { State::Off, -1.0f } }, 20), make ({ { State::Off, 1.0f } }, 20));
    REQUIRE (hint (zigzag, p).where == BendHint::Where::None);

    // A part with no voice near the chart says nothing about a bend: a note that goes quiet,
    // or whose end has only a voice an octave away.
    const auto fades = join (make ({ { State::Found, 0.0f } }, 20), make ({ { State::Silent, 0.0f } }, 20));
    REQUIRE (hint (fades, p).where == BendHint::Where::None);
    const auto octaveTail = join (make ({ { State::Found, 0.0f } }, 20), make ({ { State::Octave, 12.0f } }, 20));
    REQUIRE (hint (octaveTail, p).where == BendHint::Where::None);

    // Nothing to judge: too short to hold two parts of 50 ms each, or nothing analysed.
    REQUIRE (hint (make ({ { State::Found, 0.0f }, { State::Off, 1.0f } }, 1), p).where == BendHint::Where::None);
    REQUIRE (hint (make ({ { State::Found, 0.0f }, { State::Off, 1.0f } }, 9), p).where == BendHint::Where::None);
    REQUIRE (hint (make ({ { State::Found, 0.0f }, { State::Off, 1.0f } }, 10), p).where == BendHint::Where::End);
    REQUIRE (hint (make ({ { State::Unknown, 0.0f } }, 40), p).where == BendHint::Where::None);

    // The shape a 50/50 note takes once the allowance leaves its first columns out: the
    // conclusion tips to Off - a move - while the hint sees on pitch, then up.
    const Params shipped;
    const auto even = join (make ({ { State::Found, 0.2f } }, 40), make ({ { State::Off, 0.9f } }, 40));
    REQUIRE (noteVerdict (even.data(), (int) even.size(), shipped, scratch).state == State::Off);
    REQUIRE (hint (even, shipped).where == BendHint::Where::End);

    // A scoop is the allowance's to forgive, never a bend: 16 low columns of 50 are 32 % of the
    // note, but the allowance leaves 10 of them out and 6 of the 40 left are 15 %.
    const auto scoop = join (make ({ { State::Off, -1.0f } }, 16), make ({ { State::Found, 0.0f } }, 34));
    REQUIRE (hint (scoop, p).where == BendHint::Where::Start);
    REQUIRE (hint (scoop, shipped).where == BendHint::Where::None);
}

TEST_CASE ("chart check: a scoop into the note does not move its median",
           "[spectrogram][chartcheck][analyzer]")
{
    // The singer slides up from 55 into a note charted at 57 over its first 100 ms, then holds.
    Clip c = silence (0.0, 2.0);
    const auto scoop = [] (double t)
    {
        return t < 0.3 ? 55.0 + 2.0 * std::clamp ((t - 0.2) / 0.1, 0.0, 1.0) : 57.0;
    };
    addVoice (c, scoop, kVoice, 0.2, 0.8);
    const auto blocks = analyseBlocks (Resolution::Combined, c, 2);

    std::vector<Verdict> out;
    REQUIRE (checkNote (0.2, 0.8, 57.0, nullptr, 0, lookupIn (blocks), Params {}, out));

    std::vector<float> scratch;
    const Summary s = summarise (out.data(), (int) out.size(), scratch);
    INFO ("found " << s.of (State::Found) << " off " << s.of (State::Off)
          << " median " << s.medianOffset);
    REQUIRE (s.hasOffset);
    REQUIRE (s.medianOffset == Approx (0.0).margin (0.15));
    REQUIRE (s.share (State::Found) > 0.7f);

    // The scoop itself is visible: the first columns read low.
    std::vector<Run> runs;
    mergeRuns (out.data(), (int) out.size(), runs);
    bool lowFirst = false;
    for (const auto& r : runs)
    {
        if (r.state == State::Found)
            break;
        lowFirst = lowFirst || (r.state == State::Off && r.direction == -1);
    }
    REQUIRE (lowFirst);
}

TEST_CASE ("chart check: vibrato reads at its centre, never as another voice",
           "[spectrogram][chartcheck][analyzer]")
{
    // A long window draws a vibrato as two humps at its extremes, where the voice dwells, and
    // smears it wider than a semitone. Neither may move the note's median off its centre, and
    // the smear must never fail to count as a voice - that sent the search an octave up, onto
    // the 2nd harmonic's narrower humps.
    for (const double base : { 40.0, 57.0, 76.0 })
        for (const double depth : { 0.6, 0.8, 1.0 })
        {
            // Four whole vibrato cycles, inside block 0 and clear of the voice's start. Whole
            // cycles, because at +/-1 st the columns follow the swing, and a part cycle would
            // tilt the median toward whichever extreme it kept.
            static constexpr double rateHz = 5.5;
            Clip c = silence (0.0, 1.2);
            const auto vibrato = [base, depth] (double t)
            {
                return base + depth * std::sin (kTwoPi * rateHz * t);
            };
            addVoice (c, vibrato, kVoice, 0.0, 1.2);
            const auto blocks = analyseBlocks (Resolution::Combined, c, 1);

            std::vector<Verdict> out;
            REQUIRE (checkNote (0.2, 0.2 + 4.0 / rateHz, base, nullptr, 0, lookupIn (blocks),
                                Params {}, out));

            std::vector<float> scratch;
            const Summary s = summarise (out.data(), (int) out.size(), scratch);
            INFO ("pitch " << base << " +/-" << depth << " st: found " << s.of (State::Found)
                  << " off " << s.of (State::Off) << " octave " << s.of (State::Octave)
                  << " not found " << s.of (State::NotFound) << " median " << s.medianOffset);
            REQUIRE (s.of (State::Octave) == 0);
            REQUIRE (s.of (State::NotFound) <= s.analysed / 50);
            REQUIRE (s.medianOffset == Approx (0.0).margin (0.1));

            // Up to +/-60 cents the voice never leaves the charted semitone. Wider, the
            // columns at its extremes really are a semitone out, and may say so.
            if (depth <= 0.6)
                REQUIRE (s.share (State::Found) > 0.95f);
        }
}


TEST_CASE ("chart check: cost per column (benchmark)", "[spectrogram][chartcheck][.bench]")
{
    // What one column costs, for sizing the per-frame budget that checks a whole song. Read it
    // on a Release build only: Debug is many times slower.
    Clip c = silence (0.0, 4.2);
    addVoice (c, [] (double t) { return 57.0 + 0.4 * std::sin (kTwoPi * 5.5 * t); }, kVoice, 0.0, 4.2);
    addVoice (c, steady (53.0), kLowVoice, 0.0, 4.2);
    const auto blocks = analyseBlocks (Resolution::Combined, c, 5);

    struct Case { const char* name; double pitch; std::vector<OtherNote> others; };
    const Case cases[] {
        { "on the voice",                 57.0, {} },
        { "a semitone off",               58.0, {} },
        { "an octave over",               69.0, {} },
        { "an octave and a semitone off", 64.0, {} },
        { "harmony, other masked",        53.0, { { 0.0, 4.2, 57.0 } } },
    };

    std::vector<Verdict> out;
    for (const auto& k : cases)
    {
        const auto t0 = std::chrono::steady_clock::now();
        int columns = 0;
        for (int rep = 0; rep < 5; ++rep)
        {
            checkNote (0.0, 4.0, k.pitch, k.others.data(), (int) k.others.size(),
                       lookupIn (blocks), Params {}, out);
            columns += (int) out.size();
        }
        const auto   elapsed = std::chrono::steady_clock::now() - t0;
        const double us      = std::chrono::duration<double, std::micro> (elapsed).count();
        std::vector<float> scratch;
        const Summary s = summarise (out.data(), (int) out.size(), scratch);
        WARN (k.name << ": " << us / columns << " us per column (found " << s.of (State::Found)
              << ", off " << s.of (State::Off) << ", octave " << s.of (State::Octave)
              << ", not found " << s.of (State::NotFound) << ", silent " << s.of (State::Silent)
              << ", median " << s.medianOffset << ")");
    }
}
