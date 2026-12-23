#pragma once
#include "Spectrogram.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

// Chart check against the spectrogram — does the stem have each charted note's pitch?
//
// A second opinion beside the pitch detector, read off the spectrogram overlay's stored
// columns (Spectrogram.h: quantised dB per 25-cent pitch row over MIDI 35..85, a column every
// 5 ms). The detector gives one pitch per moment and needs one dominant voice, so it cannot
// judge a harmony part, unseparated audio or what is still ahead of the playhead. This asks,
// one charted note at a time, whether the audio has a voice at that pitch, and if not, where
// the nearest one is. It is evidence, not a score: it cannot tell which singer it heard, and
// it does not look for singing that has no note charted.
//
// Every column inside a note gets one State (see the enum). Nothing here knows about time
// offsets: chart notes and heat columns are both raw project time, so the check compares raw
// with raw and no calibration ever applies to it.
//
// HOW A VOICE IS RECOGNISED. A sung note is a stack of lines: its fundamental F and harmonics
// at F + 12, F + 19, F + 24 ... semitones. A pitch's *salience* is the weighted mean level at
// its own harmonic positions, so a voice scores high at its fundamental and low a semitone
// either side, even where the long window smears a low fundamental over a few rows - the
// higher harmonics are much sharper there. A candidate counts as a voice only when
//   - its salience peaks there (standsOut): on both sides it falls by peakMarginDb before
//     anything rises above it - not "is lower a semitone away", which a vibrato's smear and a
//     neighbouring voice both break - and
//   - its own fundamental line is there (fundamentalPresent).
// The second rule matters more than it looks. A pitch an octave below a voice sees the voice's
// lines on its own 2nd, 4th, 6th harmonics, and one a fourth or a fifth below sees them on its
// 3rd or 4th, so salience alone would find voices that do not exist. What none of those pitches
// has is a line of its own.
//
// THE OCTAVE TRAP. The reverse holds too: a chart an octave above the voice sits on a real
// line, the voice's 2nd harmonic, which has its own "fundamental" and stands out. So every line
// taken for a voice is asked whether it is a harmonic of a lower voice (lowerFundamental),
// followed down until it is not. A chart an octave off reads Octave, any other interval to the
// real fundamental reads Not found - including a chart an octave and a fifth above, on the
// voice's 3rd harmonic.
//
// HARMONIES. Another part's charted pitch, and its octave, are masked while a note is checked,
// so a HARM2 note a third under the lead reads Not found rather than Off by three: the lead is
// someone else's line. The chart's own pitch is never masked, which is what lets unison parts
// share their evidence and an octave-apart pair still be judged on its own pitch. Parts an
// octave apart cannot be told apart at all (the lower voice's stack holds the upper's
// fundamental), so the octave tests are skipped where another part is charted there.
//
// Works on every Resolution, best on Combined or Pitch & harmonies. Note timing's 64 ms window
// cannot separate the semitones of the lowest octave, below about MIDI 49.
//
// Pure and JUCE-free, header-only; tested with synthesized columns and through the real
// analyzer, over every pitch of the vocal band (tests/SpectrogramChartCheckTests.cpp).

namespace rbspeccheck
{

// ─── Verdicts ────────────────────────────────────────────────────────────────

enum class State : std::uint8_t
{
    Unknown  = 0,   // not checked: the block is not analysed yet, or the pitch is off the rows
    Silent   = 1,   // nothing in the column above the floor
    NotFound = 2,   // audio, but no voice near the chart pitch or an octave from it
    Octave   = 3,   // the voice is an octave from the chart; the game scores any octave
    Off      = 4,   // the voice is foundSt..searchSt semitones from the chart: move the note
    Found    = 5,   // the voice is within the charted semitone
};

constexpr int kNumStates = 6;

struct Verdict
{
    State state  { State::Unknown };
    float offset { 0.0f };   // the voice minus the chart, in semitones; Found, Off and Octave only
};

// Every threshold and weight, with the shipped defaults, in one place.
//
// Levels are dB on the analyzer's scale (0 dB = a full-scale sine), so Brightness and
// Contrast, which only colour the picture, never change a verdict.
struct Params
{
    // Within this many semitones of the chart, Found. Fixed rather than the Pitch Tolerance
    // setting: a chart moves in whole semitones, so drift inside one is not a charting error.
    double foundSt = 0.5;

    // An Off voice nearer than this to the chart is only slightly off: the singer sits a little
    // sharp or flat, and the note may well be right. Its own colour and wording, and Fix all's
    // confident moves start here. Measured on official charts: below it, a move would mostly
    // follow singers who sit off a correctly charted note.
    double slightlySt = 0.75;

    // The farthest a voice still reads as Off; beyond it, Not found.
    double searchSt = 3.0;

    // How far from an exact octave Octave reaches.
    double octaveTolSt = 1.0;

    // Half-width ignored around another part's pitch and its octave.
    double maskSt = 0.5;

    // The stack a pitch is scored by: up to `harmonics` lines, the h-th weighted decay^(h-1).
    int   harmonics     = 8;
    float harmonicDecay = 0.8f;

    // Quieter than this is no sound at all.
    float floorDb = -60.0f;

    // A voice's fundamental is within belowLoudestDb of the column's loudest row (anything
    // quieter is leakage or bleed), within fundamentalDb of its own loudest harmonic (low
    // voices often have a weak fundamental, but never none), and a line: the level falls by
    // lineDb on both sides of it. A noise floor is flat; a fundamental, even one a short window
    // smears over semitones, is not.
    float belowLoudestDb = 30.0f;
    float fundamentalDb  = 24.0f;
    float lineDb         = 3.0f;

    // A voice's salience falls by this much on both sides of it.
    float peakMarginDb = 3.0f;

    // A line is taken for a lower voice's harmonic when that voice's salience is at most this
    // far below the line's. A backstop: the lower voice must already have its own fundamental
    // and stand out. Generous, because a low voice's loudest line is often its 3rd harmonic,
    // which alone outscores the mean of the whole stack.
    float harmonicOfDb = 6.0f;

    // A voice near the chart overrules a stronger line an octave off only when it is within
    // this much of that line's salience. A faint line beside the chart - a backing vocal, an
    // echo of a neighbouring note, noise - says less than a strong line explained by a voice an
    // octave away.
    float octaveRivalDb = 6.0f;

    // The onset allowance: a note's first onsetAllowanceSec, at most onsetAllowanceShare of the
    // note (at most 0.5), is left out of its conclusion (noteVerdict), and a display that colours
    // every column but forgives the start can draw it in the colour that follows. A singer reaches a steady pitch
    // a little after the syllable starts; on official charts against their own vocal stems the
    // notes read best with the chart moved 25-50 ms later. The share, not a length cutoff, is
    // what protects short notes: a 50 ms note forgives 10 ms. Measured on those charts: the
    // allowance gains about a point on every figure, flat from 50 ms and from any share between
    // 15 and 33 %; a cutoff below which short notes are not trimmed loses that point on them.
    // Only the start: the same allowance at a note's end cost 2-4 points, because a voice that
    // arrives late on a note is still on it when the chart moves on. The columns themselves are
    // still judged; the allowance only decides which of them the conclusion counts.
    double onsetAllowanceSec   = 0.050;
    double onsetAllowanceShare = 0.20;

    // The bend hint (bendHint): a note on pitch for one part and steadily off one way for the
    // rest, at either end, reads as a slide the chart could write with a "+" note rather than a
    // note to move - moving it would put the part that is on pitch off. Each part must be at
    // least bendMinShare of the note's columns after the onset allowance, counting only the
    // columns that agree with it (shorter is an edge a chart need not change), a voice must be
    // near the chart in at least half of each part's columns, and of those, bendAgree must
    // agree: on pitch in one part, off the one way in the other. A vibrato alternates, so it
    // never agrees. Each part must also last bendMinPartSec, so a note too short to be written
    // as two (a fast singer's 50 ms syllable) never offers one.
    double bendMinShare   = 0.30;
    double bendAgree      = 0.70;
    double bendMinPartSec = 0.050;
};

// ─── The per-column rule ─────────────────────────────────────────────────────

namespace detail
{
    constexpr int    kMaxHarmonics  = 16;
    constexpr int    kMaxOthers     = 8;    // other parts' notes a column masks; more are ignored
    constexpr int    kMaxWindowRows = 64;   // rows one search looks at; a wider window is cut
    constexpr int    kTopRow        = rbspec::kNumRows - 1;
    constexpr double kRowsPerSt     = (double) rbspec::kRowsPerSemitone;
    constexpr double kOctaveRows    = 12.0 * kRowsPerSt;

    // A peak's region: the rows within 6 dB of it (0.5 in linear magnitude), reaching at most
    // two semitones either side - which holds both humps of a vibrato a semitone and more
    // wide. refine() takes a voice's centre over it, and a voice's salience must fall off
    // within that reach. A fundamental's own line may be wider, since the short windows smear
    // a low one over several semitones; all that test has to tell apart is a line from a flat
    // noise floor, which never falls.
    constexpr float  kCentroidEdge    = 0.5f;
    constexpr double kCentroidReachSt = 2.0;
    constexpr double kLineReachSt     = 6.0;

    inline float dbToLinear (float db) noexcept
    {
        return (float) std::pow (10.0, (double) db / 20.0);
    }

    // Stored level -> linear magnitude. Byte 0 maps to 0, not to a very quiet sound: it is the
    // analyzer's floor, where it found nothing at all.
    inline const std::array<float, 256>& linearTable()
    {
        static const std::array<float, 256> table = []
        {
            std::array<float, 256> t {};
            for (int q = 1; q < 256; ++q)
                t[(std::size_t) q] = dbToLinear (rbspec::dequantiseDb ((std::uint8_t) q));
            return t;
        }();
        return table;
    }

    // How far harmonic h sits above its fundamental, in rows: 12 * log2 (h) semitones.
    inline const std::array<double, kMaxHarmonics + 1>& harmonicRows()
    {
        static const std::array<double, kMaxHarmonics + 1> table = []
        {
            std::array<double, kMaxHarmonics + 1> t {};
            for (int h = 1; h <= kMaxHarmonics; ++h)
                t[(std::size_t) h] = 12.0 * std::log2 ((double) h) * kRowsPerSt;
            return t;
        }();
        return table;
    }

    // One column, unpacked to linear levels, with the masks and thresholds of one check.
    // Positions are in rows (rbspec::rowForPitch) and may be fractional.
    class Column
    {
    public:
        Column (const std::uint8_t* rows, double chartRow, const double* others, int numOthers,
                const Params& p) noexcept
            : own              (chartRow),
              maskRows         (p.maskSt * kRowsPerSt),
              numHarm          (std::clamp (p.harmonics, 1, kMaxHarmonics)),
              floorLin         (dbToLinear (p.floorDb)),
              belowLoudestGain (dbToLinear (-p.belowLoudestDb)),
              fundamentalGain  (dbToLinear (-p.fundamentalDb)),
              lineGain         (dbToLinear (p.lineDb)),
              marginGain       (dbToLinear (p.peakMarginDb)),
              harmonicOfGain   (dbToLinear (-p.harmonicOfDb))
        {
            const auto& table = linearTable();
            for (int r = 0; r < rbspec::kNumRows; ++r)
            {
                lin[(std::size_t) r] = table[rows[r]];
                loudest = std::max (loudest, lin[(std::size_t) r]);
            }

            float w = 1.0f;
            for (int h = 1; h <= numHarm; ++h)
            {
                weight[(std::size_t) h] = w;
                w *= p.harmonicDecay;
            }

            for (int i = 0; i < numOthers && i < kMaxOthers; ++i)
            {
                const double r = rbspec::rowForPitch (others[i]);
                maskAt[(std::size_t) numMasks++] = r;
                maskAt[(std::size_t) numMasks++] = r + kOctaveRows;
            }
        }

        bool  silent() const noexcept { return loudest < floorLin; }

        static bool inBand (double row) noexcept { return row >= -1e-9 && row <= kTopRow + 1e-9; }

        // Linear level, interpolated between rows; 0 outside them.
        float level (double row) const noexcept
        {
            if (! inBand (row))
                return 0.0f;
            const double c = std::clamp (row, 0.0, (double) kTopRow);
            const int    i = std::min ((int) c, kTopRow - 1);
            const float  f = (float) (c - i);
            return lin[(std::size_t) i] + (lin[(std::size_t) i + 1] - lin[(std::size_t) i]) * f;
        }

        // Within maskSt of another part's pitch or its octave, and not within maskSt of the
        // chart's own: the own window always stays visible.
        bool masked (double row) const noexcept
        {
            if (std::abs (row - own) <= maskRows)
                return false;
            for (int i = 0; i < numMasks; ++i)
                if (std::abs (row - maskAt[(std::size_t) i]) <= maskRows)
                    return true;
            return false;
        }

        // How many of the stack's harmonics stay inside the rows for every pitch up to topRow.
        // Every salience compared in one search uses the same count: letting each pitch use all
        // of its own would let a weak harmonic drop off the top between two neighbouring rows,
        // and the row just above it would win on a mean over fewer, louder lines. On a
        // vibrato's flat-topped line that pulled the pick up by a third of a semitone.
        int harmonicsUpTo (double topRow) const noexcept
        {
            const auto& off = harmonicRows();
            int n = 1;
            while (n < numHarm && topRow + off[(std::size_t) n + 1] <= kTopRow + 1e-9)
                ++n;
            return n;
        }

        // Weighted mean level at row's first nh harmonic positions. useMask drops positions on
        // other parts' lines.
        float salience (double row, int nh, bool useMask) const noexcept
        {
            const auto& off = harmonicRows();
            float num = 0.0f, den = 0.0f;
            for (int h = 1; h <= nh; ++h)
            {
                const double pos = row + off[(std::size_t) h];
                if (useMask && masked (pos))
                    continue;
                num += weight[(std::size_t) h] * level (pos);
                den += weight[(std::size_t) h];
            }
            return den > 0.0f ? num / den : 0.0f;
        }

        // Whether value (int row) peaks at row: on each side, within reachSt and before anything
        // rises above row's own value, it falls to gain under it. Falling on both sides is what
        // a peak is, whatever lies beyond - a quieter voice a semitone from a louder one is a
        // peak of its own as long as the two are separated by a dip. A flat noise floor never
        // falls, and a vibrato's smear falls as soon as its swing ends, however wide that is
        // within reachSt. Running off the rows counts as falling: nothing louder can be there.
        template <typename Value>
        bool isPeak (int row, const Value& value, float gain, double reachSt) const noexcept
        {
            const float s = value (row);
            if (! (s > 0.0f))
                return false;

            const int reach = (int) (reachSt * kRowsPerSt);
            for (int side = 0; side < 2; ++side)
            {
                const int step = side == 0 ? -1 : 1;
                bool      fell = false;
                for (int r = row + step; std::abs (r - row) <= reach; r += step)
                {
                    if (r < 0 || r > kTopRow)
                    {
                        fell = true;
                        break;
                    }
                    const float v = value (r);
                    if (v > s)
                        return false;            // the shoulder of something louder
                    if (v * gain <= s)
                    {
                        fell = true;
                        break;
                    }
                }
                if (! fell)
                    return false;                // no fall within reach: a smear or noise
            }
            return true;
        }

        // Whether row is on a line of its own. Climbing from row toward the louder neighbour
        // while the level rises, at most a semitone, finds the top of the line row is on; the
        // line's region is then the rows around that top within 6 dB of it, up to
        // kCentroidReachSt, and its highest row must be a peak (lineDb, over kLineReachSt) with
        // row within 6 dB of it - on the line, not on its shoulder. The climb is there because a
        // candidate comes from salience, which the sharper harmonics place, and a smeared
        // fundamental's top can sit a row or two from it; the region, because a vibrato's
        // fundamental has two humps and the climb may stop on the smaller one.
        bool onLine (int row) const noexcept
        {
            auto at = [this] (int r) { return (r >= 0 && r <= kTopRow) ? lin[(std::size_t) r] : 0.0f; };

            int top = row;
            while (std::abs (top - row) < (int) kRowsPerSt)
            {
                const float here = at (top), up = at (top + 1), down = at (top - 1);
                if (up > here && up >= down)
                    ++top;
                else if (down > here)
                    --top;
                else
                    break;
            }

            const float edge  = at (top) * kCentroidEdge;
            const int   reach = (int) (kCentroidReachSt * kRowsPerSt);
            int highest = top;
            for (int step : { -1, 1 })
                for (int r = top + step; std::abs (r - top) <= reach; r += step)
                {
                    if (! (at (r) > 0.0f) || at (r) < edge)
                        break;
                    if (at (r) > at (highest))
                        highest = r;
                }

            if (at (row) < at (highest) * kCentroidEdge)
                return false;
            return isPeak (highest, at, lineGain, kLineReachSt);
        }

        // A line at row that could be a voice's fundamental: above the floor, not lost under
        // the column's loudest sound, not far below its own strongest harmonic, and on a line
        // rather than just a level. The last matters for a pitch an octave below a voice: its
        // even harmonics are the voice's lines, so its salience stands out, and only the
        // absence of a line of its own - nothing there but the noise floor - says it is not a
        // voice.
        bool fundamentalPresent (int row) const noexcept
        {
            const float f = lin[(std::size_t) row];
            if (f < floorLin || f < loudest * belowLoudestGain)
                return false;

            const auto& off = harmonicRows();
            float strongest = 0.0f;
            for (int h = 2; h <= numHarm; ++h)
            {
                const double pos = row + off[(std::size_t) h];
                if (pos > kTopRow + 1e-9)
                    break;
                if (! masked (pos))
                    strongest = std::max (strongest, level (pos));
            }
            if (f < strongest * fundamentalGain)
                return false;

            return onLine (row);
        }

        // Salience peaks at row, by peakMarginDb within kCentroidReachSt. Plain salience, not
        // masked: a candidate on the shoulder of another part's line is not a voice of its own
        // just because that line is ignored.
        bool standsOut (int row, int nh) const noexcept
        {
            return isPeak (row, [this, nh] (int r) { return salience ((double) r, nh, false); },
                           marginGain, kCentroidReachSt);
        }

        // A voice a search found: its row, and the harmonic count its search compared with.
        struct Pick
        {
            int row       = -1;
            int harmonics = 0;

            bool found() const noexcept { return row >= 0; }
        };

        // Calls fn (Pick) for each voice among rows lo..hi, most salient first, until fn returns
        // true: each unmasked row that stands out and has its own fundamental. A line yields one
        // pick, its top row (standsOut is strict). Ties go to the row nearest the chart. Lazy, so
        // a caller that takes the first voice pays for no more.
        template <typename Fn>
        void forEachVoice (int lo, int hi, Fn&& fn) const noexcept
        {
            lo = std::max (lo, 0);
            hi = std::min ({ hi, kTopRow, lo + kMaxWindowRows - 1 });

            // Up to the farthest row standsOut and refine read above the window: a region's
            // reach, then a semitone past its edge.
            const int nh = harmonicsUpTo ((double) hi + (kCentroidReachSt + 1.0) * kRowsPerSt);

            struct Candidate { float s; int row; };
            std::array<Candidate, kMaxWindowRows> c {};
            int n = 0;
            for (int r = lo; r <= hi; ++r)
                if (! masked ((double) r))
                    c[(std::size_t) n++] = { salience ((double) r, nh, true), r };

            std::sort (c.begin(), c.begin() + n, [this] (const Candidate& a, const Candidate& b)
            {
                if (a.s != b.s)
                    return a.s > b.s;
                return std::abs (a.row - own) < std::abs (b.row - own);
            });

            for (int i = 0; i < n; ++i)
            {
                const Candidate& k = c[(std::size_t) i];
                if (! (k.s > 0.0f))
                    return;
                if (fundamentalPresent (k.row) && standsOut (k.row, nh) && fn (Pick { k.row, nh }))
                    return;
            }
        }

        // The most salient voice among rows lo..hi.
        Pick bestVoice (int lo, int hi) const noexcept
        {
            Pick best;
            forEachVoice (lo, hi, [&best] (Pick v) { best = v; return true; });
            return best;
        }

        // The voice x is a harmonic of: the best voice at x minus some harmonic's interval whose
        // salience is not far below x's own. None when x is a fundamental. Each side is scored
        // on its whole stack inside the rows, unlike a search's neighbouring rows: the two sit
        // an octave or more apart, and the lower one's extra harmonics are exactly the evidence
        // that it is the voice - a low voice's fundamental is often weaker than its 2nd and 3rd
        // harmonics, so a comparison over the first two lines alone mistook it for the
        // overtone. skipOctave leaves out the 2nd harmonic: another part is charted an octave
        // down, and the two cannot be told apart.
        Pick lowerFundamental (Pick x, bool skipOctave) const noexcept
        {
            const auto& off = harmonicRows();
            const float s   = salience ((double) x.row, harmonicsUpTo ((double) x.row), true);
            for (int h = 2; h <= numHarm; ++h)
            {
                if (h == 2 && skipOctave)
                    continue;
                const double f = x.row - off[(std::size_t) h];
                if (f < -1.0)
                    break;
                const int  centre = (int) std::lround (f);
                const Pick low    = bestVoice (centre - 2, centre + 2);
                if (low.found()
                    && salience ((double) low.row, harmonicsUpTo ((double) low.row), true)
                           >= s * harmonicOfGain)
                    return low;
            }
            return {};
        }

        // Follows x down through lowerFundamental to the voice it belongs to. A step goes down
        // at least an octave, so the rows hold at most four.
        Pick fundamentalUnder (Pick x, bool skipOctaveFirst) const noexcept
        {
            for (int step = 0; step < 4; ++step)
            {
                const Pick low = lowerFundamental (x, step == 0 && skipOctaveFirst);
                if (! low.found())
                    break;
                x = low;
            }
            return x;
        }

        // The pick's pitch, finer than a row: the salience-weighted centre of the region around
        // it that stays within 6 dB of its peak (kCentroidEdge). Not a parabola through the top
        // three rows: a long window draws a vibrato as two humps at its extremes, where the
        // voice dwells, and the peak row is whichever hump is louder in that column. The centre
        // of the region is the vibrato's centre, and for a single line it is the line itself.
        // The region stops at masked rows and at kCentroidReachSt, so it cannot run on into a
        // neighbouring voice.
        double refine (Pick x) const noexcept
        {
            const int   nh    = x.harmonics;
            const float edge  = salience ((double) x.row, nh, true) * kCentroidEdge;
            const int   reach = (int) (kCentroidReachSt * kRowsPerSt);

            auto inside = [&] (int r)
            {
                return r >= 0 && r <= kTopRow && std::abs (r - x.row) <= reach
                    && ! masked ((double) r) && salience ((double) r, nh, true) >= edge;
            };

            int lo = x.row, hi = x.row;
            while (inside (lo - 1)) --lo;
            while (inside (hi + 1)) ++hi;

            double num = 0.0, den = 0.0;
            for (int r = lo; r <= hi; ++r)
            {
                const double w = (double) (salience ((double) r, nh, true) - edge);
                num += w * r;
                den += w;
            }
            return den > 0.0 ? num / den : (double) x.row;
        }

    private:
        std::array<float, rbspec::kNumRows>          lin {};
        std::array<float, kMaxHarmonics + 1>         weight {};
        std::array<double, 2 * kMaxOthers>           maskAt {};
        int    numMasks { 0 };
        float  loudest  { 0.0f };

        double own;
        double maskRows;
        int    numHarm;
        float  floorLin, belowLoudestGain, fundamentalGain, lineGain, marginGain, harmonicOfGain;
    };
} // namespace detail

// One column's verdict for a note charted at chartPitch (MIDI, may be fractional). rows holds
// the column's rbspec::kNumRows stored levels, or is nullptr when its block is not analysed
// (Unknown). others are the other parts' pitches sounding at the column's time.
inline Verdict checkColumn (const std::uint8_t* rows, double chartPitch,
                            const double* others, int numOthers, const Params& p = {}) noexcept
{
    if (rows == nullptr)
        return {};

    const double own = rbspec::rowForPitch (chartPitch);
    if (! detail::Column::inBand (own))
        return {};

    const detail::Column col (rows, own, others, numOthers, p);
    if (col.silent())
        return { State::Silent, 0.0f };

    auto otherNear = [&] (double pitch)
    {
        for (int i = 0; i < numOthers; ++i)
            if (std::abs (others[i] - pitch) <= p.octaveTolSt)
                return true;
        return false;
    };

    auto offsetOf = [&] (detail::Column::Pick x)
    {
        return (float) ((col.refine (x) - own) / detail::kRowsPerSt);
    };

    auto octaveOrNotFound = [&] (float offset) -> Verdict
    {
        if (std::abs (std::abs (offset) - 12.0f) <= (float) p.octaveTolSt)
            return { State::Octave, offset };
        return { State::NotFound, 0.0f };
    };

    // Each line near the chart, most salient first, is followed down to the voice it belongs
    // to. The first that is a voice of its own gives Found or Off. One that is the harmonic of a
    // voice an octave off is remembered, and a voice near the chart overrules it only within
    // octaveRivalDb of its salience. One that is an overtone of a voice anywhere else says
    // nothing about this note, and the next line is tried - with two voices in the audio, the
    // louder one's 3rd harmonic can be the most salient line beside a chart that sits on the
    // quieter one's 2nd.
    const bool  skipOctaveBelow = otherNear (chartPitch - 12.0);
    const float rivalGain       = detail::dbToLinear (-p.octaveRivalDb);
    Verdict     octave { State::NotFound, 0.0f };
    Verdict     near   { State::Unknown, 0.0f };
    float       octaveSalience = 0.0f;
    const double span = p.searchSt * detail::kRowsPerSt;
    col.forEachVoice ((int) std::ceil (own - span - 1e-9), (int) std::floor (own + span + 1e-9),
                      [&] (detail::Column::Pick v)
    {
        const auto f = col.fundamentalUnder (v, skipOctaveBelow);
        if (f.row == v.row)
        {
            // Lines arrive most salient first, so a voice too faint to overrule the octave
            // means every one after it is too.
            if (octave.state == State::Octave
                && col.salience ((double) v.row, v.harmonics, true) < octaveSalience * rivalGain)
                return true;
            const float offset = offsetOf (v);
            near = { std::abs (offset) < (float) p.foundSt ? State::Found : State::Off, offset };
            return true;
        }
        if (octave.state != State::Octave)
        {
            octave = octaveOrNotFound (offsetOf (f));
            if (octave.state == State::Octave)
                octaveSalience = col.salience ((double) v.row, v.harmonics, true);
        }
        return false;
    });
    if (near.state != State::Unknown)
        return near;
    if (octave.state == State::Octave)
        return octave;

    // No line near it at all that is a voice or an octave of one: perhaps the chart is an
    // octave below the voice. The chart's own pitch must then be empty - a line there that did
    // not count as a voice says nothing about an octave - and the voice must not be another
    // part's, nor an overtone of a voice elsewhere (a chart a fifth above the voice has the
    // voice's 3rd harmonic an octave over it).
    if (! otherNear (chartPitch + 12.0) && ! col.fundamentalPresent ((int) std::lround (own)))
    {
        const double centre = own + detail::kOctaveRows;
        const double tol    = p.octaveTolSt * detail::kRowsPerSt;
        col.forEachVoice ((int) std::ceil (centre - tol - 1e-9), (int) std::floor (centre + tol + 1e-9),
                          [&] (detail::Column::Pick v)
        {
            octave = octaveOrNotFound (offsetOf (col.fundamentalUnder (v, false)));
            return octave.state == State::Octave;
        });
        if (octave.state == State::Octave)
            return octave;
    }

    return { State::NotFound, 0.0f };
}

// ─── Notes ───────────────────────────────────────────────────────────────────

struct ColumnRange
{
    std::int64_t first = 0;
    std::int64_t last  = -1;   // inclusive; last < first is empty

    bool empty() const noexcept { return last < first; }
    int  size()  const noexcept { return empty() ? 0 : (int) (last - first + 1); }
};

// The analysis columns a note covers: those centred in [startSec, endSec), column c being
// centred at rbspec::columnTime (c). None before time 0, where the blocks start.
inline ColumnRange columnsForNote (double startSec, double endSec) noexcept
{
    constexpr double eps = 1e-9;
    ColumnRange r;
    r.first = std::max<std::int64_t> (0, (std::int64_t) std::ceil (startSec / rbspec::kHopSec - eps));
    r.last  = (std::int64_t) std::ceil (endSec / rbspec::kHopSec - eps) - 1;
    return r;
}

// Another part's note, for masking. Times are raw project seconds, like the note checked.
struct OtherNote
{
    double startSec;
    double endSec;
    double pitch;
};

// Checks every column of one note into out, in time order (resized to the note's column
// count). blockAt (int k) returns block k's levels in rbspec::Cache::block's layout
// (kColumnsPerBlock columns of kNumRows, column-major), or nullptr while it is not analysed;
// those columns are Unknown. others are the other parts' notes overlapping this one, and each
// column masks only those sounding at its own time. Returns true when every column had its
// block: the result is complete and stays valid until the chart, the note or the blocks change.
template <typename BlockAt>
inline bool checkNote (double startSec, double endSec, double pitch,
                       const OtherNote* others, int numOthers, BlockAt&& blockAt,
                       const Params& p, std::vector<Verdict>& out)
{
    const ColumnRange cols = columnsForNote (startSec, endSec);
    out.assign ((std::size_t) cols.size(), Verdict {});

    bool                complete  = true;
    int                 haveBlock = -1;
    const std::uint8_t* levels    = nullptr;
    std::array<double, detail::kMaxOthers> sounding {};

    for (std::int64_t c = cols.first; c <= cols.last; ++c)
    {
        const int k = (int) (c / rbspec::kColumnsPerBlock);
        if (k != haveBlock)
        {
            levels    = blockAt (k);
            haveBlock = k;
        }
        if (levels == nullptr)
        {
            complete = false;
            continue;
        }

        const double t = rbspec::columnTime (c);
        int n = 0;
        for (int i = 0; i < numOthers && n < detail::kMaxOthers; ++i)
            if (others[i].startSec <= t && t < others[i].endSec)
                sounding[(std::size_t) n++] = others[i].pitch;

        const std::int64_t inBlock = c - (std::int64_t) k * rbspec::kColumnsPerBlock;
        out[(std::size_t) (c - cols.first)] =
            checkColumn (levels + (std::size_t) inBlock * rbspec::kNumRows, pitch,
                         sounding.data(), n, p);
    }
    return complete;
}

// ─── Summaries ───────────────────────────────────────────────────────────────

struct Summary
{
    std::array<int, kNumStates> count {};
    int   analysed     = 0;       // columns with a verdict: all but Unknown
    bool  hasOffset    = false;   // any Found or Off column
    float medianOffset = 0.0f;    // over the Found and Off columns

    int   of    (State s) const noexcept { return count[(std::size_t) s]; }
    float share (State s) const noexcept { return analysed > 0 ? (float) of (s) / (float) analysed : 0.0f; }
};

// A note's verdicts in one figure per state, and the median offset where a voice was near the
// chart. The median, not the mean, so a scoop into the note or a fall-off at its end moves it
// no more than any other few columns: a note's edges need no trimming. scratch is reused.
inline Summary summarise (const Verdict* v, int n, std::vector<float>& scratch)
{
    Summary s;
    scratch.clear();
    for (int i = 0; i < n; ++i)
    {
        ++s.count[(std::size_t) v[i].state];
        if (v[i].state != State::Unknown)
            ++s.analysed;
        if (v[i].state == State::Found || v[i].state == State::Off)
            scratch.push_back (v[i].offset);
    }

    if (! scratch.empty())
    {
        std::sort (scratch.begin(), scratch.end());
        const std::size_t m = scratch.size() / 2;
        s.medianOffset = (scratch.size() % 2 != 0) ? scratch[m] : 0.5f * (scratch[m - 1] + scratch[m]);
        s.hasOffset    = true;
    }
    return s;
}

// A note's conclusion in one state: for a display that colours whole notes, and a readout.
//
// Its voiced columns fall in three groups - a voice near the chart (Found or Off), one an octave
// off, none near it - and the largest decides. A voice near the chart is then Found or Off by its
// median offset, the figure a readout reports and a drag acts on, so a vibrato swinging past half
// a semitone either way still reads as on the note, where counting Off columns would not. Silent
// when under half its analysed columns had any sound: the audio has nothing to say about it.
struct NoteVerdict
{
    State state  { State::Unknown };   // Unknown: nothing analysed yet; Silent: too little sound
    float offset { 0.0f };             // Found / Off: the median offset; Octave: the octave's
};

// How many of an n-column note's first columns its conclusion leaves out: the onset allowance
// (see Params).
inline int onsetAllowanceColumns (int n, const Params& p) noexcept
{
    if (n <= 0)
        return 0;
    const double share = std::clamp (p.onsetAllowanceShare, 0.0, 0.5);
    const int    cap   = (int) std::floor ((double) n * share + 1e-9);
    return std::clamp ((int) std::lround (p.onsetAllowanceSec / rbspec::kHopSec), 0, cap);
}

inline NoteVerdict noteVerdict (const Verdict* v, int n, const Params& p, std::vector<float>& scratch)
{
    const int skip = onsetAllowanceColumns (n, p);
    v += skip;
    n -= skip;

    NoteVerdict   out;
    const Summary s = summarise (v, n, scratch);
    if (s.analysed == 0)
        return out;

    const int near   = s.of (State::Found) + s.of (State::Off);
    const int octave = s.of (State::Octave);
    const int none   = s.of (State::NotFound);
    if ((near + octave + none) * 2 < s.analysed)
    {
        out.state = State::Silent;
        return out;
    }

    if (near >= octave && near >= none)
    {
        out.offset = s.medianOffset;
        out.state  = std::abs (s.medianOffset) < (float) p.foundSt ? State::Found : State::Off;
        return out;
    }

    if (octave >= none)
    {
        scratch.clear();
        for (int i = 0; i < n; ++i)
            if (v[i].state == State::Octave)
                scratch.push_back (v[i].offset);
        std::sort (scratch.begin(), scratch.end());
        out.state  = State::Octave;
        out.offset = scratch[scratch.size() / 2];
        return out;
    }

    out.state = State::NotFound;
    return out;
}

// A note that is on pitch at one end and steadily off one way at the other (see Params).
struct BendHint
{
    enum class Where : std::uint8_t
    {
        None,    // no such shape
        End,     // on pitch, then off
        Start,   // off, then on pitch
    };

    Where where  { Where::None };
    float offset { 0.0f };   // the off part's median offset: the voice minus the chart, semitones
    float share  { 0.0f };   // the off part's share of the columns the conclusion counts
};

// Looks for the split that best divides a note's columns into a part on pitch and a part off
// one way, over the columns noteVerdict counts (the onset allowance left out, so a scoop is
// never a bend). The split taken is the one the most columns agree with. scratch is reused.
inline BendHint bendHint (const Verdict* v, int n, const Params& p, std::vector<float>& scratch)
{
    BendHint out;
    const int skip = onsetAllowanceColumns (n, p);
    v += skip;
    n -= skip;

    const int minPart = std::max ({ 1, (int) std::ceil ((double) n * p.bendMinShare - 1e-9),
                                    (int) std::lround (p.bendMinPartSec / rbspec::kHopSec) });
    if (n <= 0 || 2 * minPart > n)
        return out;

    struct Counts { int near = 0, on = 0, up = 0, down = 0; };
    auto add = [] (Counts& c, const Verdict& x)
    {
        if (x.state == State::Found)
        {
            ++c.near;
            ++c.on;
        }
        else if (x.state == State::Off)
        {
            ++c.near;
            ++(x.offset > 0.0f ? c.up : c.down);
        }
    };

    Counts total;
    for (int i = 0; i < n; ++i)
        add (total, v[i]);

    int  bestScore = -1, bestSplit = 0, bestDir = 0;
    auto bestWhere = BendHint::Where::None;
    Counts head;   // columns [0, s)
    for (int s = 1; s < n; ++s)
    {
        add (head, v[s - 1]);
        if (s < minPart || n - s < minPart)
            continue;

        const Counts tail { total.near - head.near, total.on - head.on,
                            total.up - head.up, total.down - head.down };
        for (const auto where : { BendHint::Where::End, BendHint::Where::Start })
        {
            const bool    end     = where == BendHint::Where::End;
            const Counts& onPart  = end ? head : tail;
            const Counts& offPart = end ? tail : head;
            const int     onLen   = end ? s : n - s;
            const int     offLen  = n - onLen;
            if (onPart.near * 2 < onLen || offPart.near * 2 < offLen)
                continue;
            // The columns that agree must themselves reach the minimum, or a split could
            // borrow on-pitch columns into the off part and pass a shorter edge as a bend.
            if (onPart.on < minPart || (double) onPart.on < p.bendAgree * onPart.near)
                continue;

            for (const int dir : { 1, -1 })
            {
                const int agree = dir > 0 ? offPart.up : offPart.down;
                if (agree < minPart || (double) agree < p.bendAgree * offPart.near)
                    continue;
                if (onPart.on + agree > bestScore)
                {
                    bestScore = onPart.on + agree;
                    bestSplit = s;
                    bestDir   = dir;
                    bestWhere = where;
                }
            }
        }
    }
    if (bestWhere == BendHint::Where::None)
        return out;

    const bool end   = bestWhere == BendHint::Where::End;
    const int  first = end ? bestSplit : 0;
    const int  last  = end ? n : bestSplit;
    scratch.clear();
    for (int i = first; i < last; ++i)
        if (v[i].state == State::Off && (v[i].offset > 0.0f) == (bestDir > 0))
            scratch.push_back (v[i].offset);
    std::sort (scratch.begin(), scratch.end());

    out.where  = bestWhere;
    out.offset = scratch[scratch.size() / 2];
    out.share  = (float) (last - first) / (float) n;
    return out;
}

// The pitch move a note's conclusion suggests: an Off note with no bend hint (moving a bend would
// put its good part off). The amount rounds the median offset, so the moved note reads mostly
// Found (1.5 moves 2, 1.49 moves 1). clear: at least Params::slightlySt off; a slightly-off move
// would mostly follow a singer sitting sharp or flat on a right note. What the cursor readout
// words as "move up/down N" and Align to audio applies.
struct SuggestedMove
{
    int  semitones { 0 };       // signed; 0: no move
    bool clear     { false };
};

inline SuggestedMove suggestedMove (const NoteVerdict& v, const BendHint& bend, const Params& p) noexcept
{
    if (v.state != State::Off || bend.where != BendHint::Where::None)
        return {};
    const int steps = std::max (1, (int) std::lround (std::abs (v.offset)));
    return { v.offset > 0.0f ? steps : -steps, std::abs (v.offset) >= (float) p.slightlySt };
}

// A note's conclusion, as checkAt gives it for alignedMove.
struct Conclusion
{
    NoteVerdict verdict;
    BendHint    bend;
};

// The move Align to audio makes: suggestedMove, checked again at the pitch it lands on. The
// search window moves with the note, so a moved note can see a different voice, and a voice
// between two semitones is as far from either; an unchecked move could then suggest another
// move, or a move back, every time. So a step is taken only when the note checked at the new
// pitch is nearer the voice than before, still near it (Found or Off) and with no bend, and the
// steps stop at Found or after maxSteps. Checked again from where it lands, the note suggests no
// further move: the first step from there is the one that was refused. semitones 0 on an Off
// note means no clear move: no semitone is nearer. clear is the note's own offset, as in
// suggestedMove.
// checkAt (pitch) gives the note's Conclusion when charted at pitch.
template <typename CheckAt>
SuggestedMove alignedMove (int pitch, const NoteVerdict& v, const BendHint& bend, const Params& p,
                           CheckAt&& checkAt, int maxSteps = 3)
{
    const SuggestedMove first = suggestedMove (v, bend, p);
    if (first.semitones == 0)
        return {};

    int   at  = pitch;
    float off = v.offset;
    for (int step = 0; step < maxSteps; ++step)
    {
        const int        to = at + suggestedMove ({ State::Off, off }, {}, p).semitones;
        const Conclusion c  = checkAt (to);
        const bool near = c.verdict.state == State::Found || c.verdict.state == State::Off;
        if (! near || c.bend.where != BendHint::Where::None
            || std::abs (c.verdict.offset) >= std::abs (off))
            break;
        at  = to;
        off = c.verdict.offset;
        if (c.verdict.state == State::Found)
            break;
    }
    return { at - pitch, first.clear };
}

// A stretch of columns in one state, for drawing.
struct Run
{
    int   first     = 0;   // index into the note's columns
    int   count     = 0;
    State state     = State::Unknown;
    int   direction = 0;   // Off and Octave: +1 the voice is above the chart, -1 below; else 0
    bool  slightly  = false;   // Off, but nearer than Params::slightlySt
};

// Off, but only slightly (Params::slightlySt).
inline bool slightlyOff (State s, float offset, const Params& p) noexcept
{
    return s == State::Off && std::abs (offset) < (float) p.slightlySt;
}

inline int directionOf (const Verdict& v) noexcept
{
    if (v.state != State::Off && v.state != State::Octave)
        return 0;
    return v.offset > 0.0f ? 1 : -1;
}

// Consecutive columns with the same state, direction and slightness, as runs. Every column is
// in exactly one run, Unknown and Silent included, so a drawer can walk them in order. out is
// reused.
inline void mergeRuns (const Verdict* v, int n, std::vector<Run>& out, const Params& p = {})
{
    out.clear();
    for (int i = 0; i < n; ++i)
    {
        const int  d  = directionOf (v[i]);
        const bool sl = slightlyOff (v[i].state, v[i].offset, p);
        if (! out.empty() && out.back().state == v[i].state && out.back().direction == d
            && out.back().slightly == sl)
            ++out.back().count;
        else
            out.push_back ({ i, 1, v[i].state, d, sl });
    }
}

} // namespace rbspeccheck
