#include "Spectrogram.h"
#include "EditorVisuals.h"   // kHighwayBg - the colour every palette must start on
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <limits>
#include <string>

// rbspec - the pure rules behind the spectrogram overlay. The load-bearing cases are the
// geometric ones: a 220 Hz spike must land on lane 57 after both remaps, a heat row must
// sit behind exactly the bar drawn on its lane, and no column or row may fall between two
// pixels and vanish, since a harmonic line that disappears at some zoom levels is the one
// failure that makes the overlay misleading rather than merely ugly.

using namespace rbspec;
using Catch::Approx;

namespace
{
    float luminance (std::uint32_t argb)
    {
        return 0.2126f * (float) ((argb >> 16) & 0xffu)
             + 0.7152f * (float) ((argb >>  8) & 0xffu)
             + 0.0722f * (float) ( argb        & 0xffu);
    }

    // Index of the largest value; first wins on a tie.
    template <typename T>
    int argMax (const std::vector<T>& v)
    {
        return (int) (std::max_element (v.begin(), v.end()) - v.begin());
    }
}

TEST_CASE ("spectrogram: the analysis grid", "[spectrogram]")
{
    REQUIRE (kHopSec   == Approx (0.005));
    REQUIRE (kBlockSec == Approx (1.0));
    REQUIRE (kFftSize  == 4096);

    REQUIRE (windowLength (Resolution::NoteTiming)     == 512);
    REQUIRE (windowLength (Resolution::Balanced)       == 1024);
    REQUIRE (windowLength (Resolution::PitchHarmonies) == 2048);

    // Combined reads what Pitch & harmonies reads, with Note timing's window inside it; the
    // single-window presets have no inner window.
    REQUIRE (windowLength (Resolution::Combined)      == windowLength (Resolution::PitchHarmonies));
    REQUIRE (innerWindowLength (Resolution::Combined) == windowLength (Resolution::NoteTiming));
    REQUIRE (innerWindowLength (Resolution::Balanced) == 0);

    // Every preset's window fits the transform it is zero-padded into.
    REQUIRE (windowLength (Resolution::PitchHarmonies) <= kFftSize);
}

TEST_CASE ("spectrogram: pitch range presets", "[spectrogram]")
{
    // Follow chart is the plain highway's range; the other two add an octave or two around it.
    REQUIRE (extraSemitones (PitchRange::Full)                == 0);
    REQUIRE (extraSemitones (PitchRange::FollowChart)         == 0);
    REQUIRE (extraSemitones (PitchRange::ChartPlusOctave)     == 12);
    REQUIRE (extraSemitones (PitchRange::ChartPlusTwoOctaves) == 24);

    // Follow chart: switching the heatmap on keeps the highway's own axis.
    REQUIRE (Tuning{}.range == PitchRange::FollowChart);
}

TEST_CASE ("spectrogram: pitch rows span the vocal band with a semitone to spare",
           "[spectrogram]")
{
    REQUIRE (rowPitch (0)                  == Approx (rbhighway::kVocalLow  - 1));
    REQUIRE (rowPitch (kNumRows - 1)       == Approx (rbhighway::kVocalHigh + 1));
    REQUIRE (rowForPitch (rowPitch (37.0)) == Approx (37.0));

    REQUIRE (pitchToHz (69.0)  == Approx (440.0));
    REQUIRE (pitchToHz (57.0)  == Approx (220.0));
    REQUIRE (hzToPitch (220.0) == Approx (57.0));
}

TEST_CASE ("spectrogram: sample rule takes the max over covered centres", "[spectrogram]")
{
    const auto r = sampleRule (2.2, 5.7, 10);
    REQUIRE (r.valid());
    REQUIRE_FALSE (r.interpolate);
    REQUIRE (r.first == 3);
    REQUIRE (r.last  == 5);

    const std::vector<float> src { 0, 0, 0, 1, 9, 2, 0, 0, 0, 0 };
    REQUIRE (applyRule (r, src.data(), -1.0f) == 9.0f);
}

TEST_CASE ("spectrogram: sample rule interpolates between centres", "[spectrogram]")
{
    const auto r = sampleRule (3.1, 3.4, 10);
    REQUIRE (r.valid());
    REQUIRE (r.interpolate);
    REQUIRE (r.first == 3);
    REQUIRE (r.frac  == Approx (0.25f));

    const std::vector<float> src { 0, 0, 0, 4, 8, 0, 0, 0, 0, 0 };
    REQUIRE (applyRule (r, src.data(), -1.0f) == Approx (5.0f));
}

TEST_CASE ("spectrogram: sample rule edges", "[spectrogram]")
{
    SECTION ("wholly outside reads as the fallback")
    {
        REQUIRE_FALSE (sampleRule (-3.0, -0.6, 10).valid());
        REQUIRE_FALSE (sampleRule (9.6, 12.0, 10).valid());

        const std::vector<float> src (10, 1.0f);
        REQUIRE (applyRule (sampleRule (20.0, 21.0, 10), src.data(), -7.0f) == -7.0f);
    }

    SECTION ("straddling an end is clamped onto the end cell")
    {
        const auto r = sampleRule (-2.0, 0.3, 10);
        REQUIRE (r.valid());
        REQUIRE (r.first == 0);
        REQUIRE (r.last  == 0);
    }

    SECTION ("floating noise on a whole-number edge does not drop or add a cell")
    {
        const auto r = sampleRule (5.0 + 1e-12, 6.0 + 1e-12, 10);
        REQUIRE (r.first == 5);
        REQUIRE (r.last  == 5);

        const auto s = sampleRule (5.0 - 1e-12, 6.0 - 1e-12, 10);
        REQUIRE (s.first == 5);
        REQUIRE (s.last  == 5);
    }

    SECTION ("past the last centre interpolates onto the last cell, never beyond it")
    {
        const auto r = sampleRule (9.1, 9.4, 10);
        REQUIRE (r.valid());
        REQUIRE (r.first + 1 <= 9);

        const std::vector<float> src { 0, 0, 0, 0, 0, 0, 0, 0, 2, 6 };
        REQUIRE (applyRule (r, src.data(), -1.0f) == Approx (6.0f));
    }
}

TEST_CASE ("spectrogram: a 220 Hz spike lands on the row for MIDI 57", "[spectrogram]")
{
    // The property the whole overlay rests on: a fundamental at f sits on lane hzToPitch(f).
    const auto map = buildBinToRowMap();
    REQUIRE ((int) map.size() == kNumRows);

    const double binHz = kReadRate / kFftSize;

    for (const double hz : { 220.0, 82.41, 523.25 })    // A2, E1, C4 in this plugin's naming
    {
        // A spectral line between two bins, as a real partial is: split it the way a
        // windowed transform would, by distance.
        std::vector<float> mags ((std::size_t) kNumBins, 0.0f);
        const double pos  = hz / binHz;
        const int    b0   = (int) std::floor (pos);
        const float  frac = (float) (pos - b0);
        mags[(std::size_t) b0]     = 1.0f - frac;
        mags[(std::size_t) b0 + 1] = frac;

        std::vector<float> rows ((std::size_t) kNumRows);
        for (int r = 0; r < kNumRows; ++r)
            rows[(std::size_t) r] = applyRule (map[(std::size_t) r], mags.data(), 0.0f);

        const double expectedRow = rowForPitch (hzToPitch (hz));
        INFO ("hz = " << hz);
        REQUIRE (std::abs (argMax (rows) - expectedRow) <= 1.0);
    }
}

TEST_CASE ("spectrogram: bin map interpolates low rows and takes the max on high ones",
           "[spectrogram]")
{
    const auto map = buildBinToRowMap();

    // A quarter semitone is ~0.98 Hz at the bottom row and ~15 Hz at the top, against a
    // ~1.95 Hz bin: the crossover is near 134 Hz (MIDI ~48).
    REQUIRE (map.front().interpolate);
    REQUIRE_FALSE (map.back().interpolate);
    REQUIRE (map.back().last > map.back().first);

    for (const auto& r : map)
        REQUIRE (r.valid());

    // Rows climb the spectrum: no row reads from below the row beneath it.
    for (std::size_t i = 1; i < map.size(); ++i)
        REQUIRE (map[i].first >= map[i - 1].first);
}

TEST_CASE ("spectrogram: a screen row samples the lane drawn on it", "[spectrogram]")
{
    // 36..84 in 490 px: 49 lanes of 10 px. drawHighway centres lane 57 at
    // bottom - (57 - 36 + 0.5) * 10 = 215 px above the bottom, i.e. in pixel row 275
    // counted from the top, whose centre is at pitch 35.5 + 214.5 / 10 = 56.95.
    const int  h   = 490;
    const auto map = buildRowToPixelMap (h, 36.0, 84.0);
    REQUIRE ((int) map.size() == h);

    const auto& r = map[275];
    REQUIRE (r.valid());
    REQUIRE (r.interpolate);   // 2.5 px per row: finer than the source, so it blends
    REQUIRE (rowPitch (r.first + r.frac) == Approx (56.95).margin (1e-6));

    // Every pixel reads only rows inside its own pitch span (or, when interpolating, the
    // point at its middle), top to bottom - so the outermost pixels read the band's
    // outermost lanes and nothing beyond them.
    const double noteH = (double) h / 49.0;
    for (int y = 0; y < h; ++y)
    {
        const double pLo = 35.5 + (double) (h - y - 1) / noteH;
        const double pHi = 35.5 + (double) (h - y)     / noteH;
        const auto&  m   = map[(std::size_t) y];
        INFO ("pixel row " << y);
        if (m.interpolate)
        {
            REQUIRE (rowPitch (m.first + m.frac) == Approx ((pLo + pHi) * 0.5).margin (1e-6));
        }
        else
        {
            REQUIRE (rowPitch (m.first) >= pLo - 1e-9);
            REQUIRE (rowPitch (m.last)  <  pHi + 1e-9);
        }
    }
}

TEST_CASE ("spectrogram: a short highway skips no pitch row", "[spectrogram]")
{
    // 100 px for 49 lanes is ~2 rows per pixel. Every row inside the drawn band must be
    // read by some pixel, or a harmonic sitting on it would simply not be drawn.
    const int  h   = 100;
    const auto map = buildRowToPixelMap (h, 36.0, 84.0);

    std::vector<int> covered ((std::size_t) kNumRows, 0);
    for (const auto& r : map)
    {
        REQUIRE (r.valid());
        REQUIRE_FALSE (r.interpolate);
        for (int i = r.first; i <= r.last; ++i)
            covered[(std::size_t) i] = 1;
    }

    const int lo = (int) std::ceil  (rowForPitch (35.5));
    const int hi = (int) std::floor (rowForPitch (84.5));
    for (int i = lo; i < hi; ++i)
    {
        INFO ("row " << i << " (pitch " << rowPitch (i) << ")");
        REQUIRE (covered[(std::size_t) i] == 1);
    }
}

TEST_CASE ("spectrogram: degenerate screen geometry yields no map", "[spectrogram]")
{
    REQUIRE (buildRowToPixelMap (0, 36.0, 84.0).empty());
    REQUIRE (buildRowToPixelMap (100, 84.0, 36.0).empty());
}

TEST_CASE ("spectrogram: dB quantisation", "[spectrogram]")
{
    REQUIRE (quantiseDb (0.0f)     == 255);
    REQUIRE (quantiseDb (kDbFloor) == 0);
    REQUIRE (quantiseDb (-60.0f)   == 135);
    REQUIRE (quantiseDb (12.0f)    == 255);    // above full scale clamps
    REQUIRE (quantiseDb (-500.0f)  == 0);

    for (int q = 0; q < 256; ++q)
        REQUIRE (quantiseDb (dequantiseDb ((std::uint8_t) q)) == q);

    REQUIRE (quantiseMagnitude (1.0f)   == 255);
    REQUIRE (quantiseMagnitude (0.001f) == 135);
    REQUIRE (quantiseMagnitude (0.0f)   == 0);
    REQUIRE (quantiseMagnitude (-1.0f)  == 0);
}

TEST_CASE ("spectrogram: a shaded lane changes only the quiet end of the palette",
           "[spectrogram]")
{
    // Lane shading swaps the silence colour and nothing else: a heat line keeps its
    // colour, which is what says how loud it is.
    REQUIRE (kLaneShadeArgb == kLaneShadeColour.getARGB());

    for (const auto p : { Palette::Muted, Palette::Heat })
    {
        const auto plain  = buildPalette (p);
        const auto shaded = buildPalette (p, kLaneShadeArgb);
        REQUIRE (shaded[0] == kLaneShadeArgb);

        // The stops above the first are the palette's own: from the first stop up the two
        // tables agree, so a line loud enough to reach it looks the same on either lane.
        const std::size_t firstStop = p == Palette::Heat ? 77 : 90;   // 0.30 / 0.35 of 255
        for (std::size_t i = firstStop; i < 256; ++i)
            REQUIRE (shaded[i] == plain[i]);
    }

    // Through the Brightness/Contrast table too: silence is the shade, whatever the gain.
    const Tuning t;
    REQUIRE (buildColourLut (t, kLaneShadeArgb)[0] == kLaneShadeArgb);
    REQUIRE (buildColourLut (t, kLaneShadeArgb)[255] == buildColourLut (t)[255]);
}

TEST_CASE ("spectrogram: every pixel row knows its lane", "[spectrogram]")
{
    // 49 lanes over 490 px: ten rows each, top lane first, exactly as drawHighway lays them.
    const auto lanes = buildPixelLaneMap (490, 36.0, 84.0);
    REQUIRE (lanes.size() == 490);
    for (int y = 0; y < 490; ++y)
    {
        INFO ("row " << y);
        REQUIRE (lanes[(std::size_t) y] == 84 - y / 10);
    }

    SECTION ("an animated, fractional axis still covers every lane in order")
    {
        const auto mid = buildPixelLaneMap (400, 41.3, 67.8);
        REQUIRE (mid.front() >= 67);
        REQUIRE (mid.back()  <= 42);
        for (std::size_t y = 1; y < mid.size(); ++y)
            REQUIRE ((mid[y] == mid[y - 1] || mid[y] == mid[y - 1] - 1));
    }
}

TEST_CASE ("spectrogram: palettes start on the highway background", "[spectrogram]")
{
    REQUIRE (kBackgroundArgb == kHighwayBg.getARGB());

    for (const auto p : { Palette::Muted, Palette::Heat })
    {
        const auto lut = buildPalette (p);
        REQUIRE (lut[0] == kBackgroundArgb);

        for (std::size_t i = 0; i < lut.size(); ++i)
            REQUIRE ((lut[i] >> 24) == 0xffu);   // opaque: the image replaces the fill

        // Brighter level, brighter colour, all the way up.
        for (std::size_t i = 1; i < lut.size(); ++i)
            REQUIRE (luminance (lut[i]) >= luminance (lut[i - 1]));
    }
}

TEST_CASE ("spectrogram: the muted palette never reaches the trail's white", "[spectrogram]")
{
    // The brightest heat is where the pitch trail sits on a correct detection, and the
    // trail is white: they must stay distinguishable at the very top of the scale.
    const auto lut = buildPalette (Palette::Muted);
    REQUIRE (luminance (lut[255]) < 0.8f * luminance (0xffffffffu));
}

TEST_CASE ("spectrogram: colour lut maps the displayed range onto the palette",
           "[spectrogram]")
{
    const auto palette = buildPalette (Palette::Muted);
    const auto lut     = buildColourLut (Palette::Muted, 0.0f, 60.0f);

    REQUIRE (lut[0]                    == palette[0]);
    REQUIRE (lut[quantiseDb (0.0f)]    == palette[255]);   // top of the range
    REQUIRE (lut[quantiseDb (-60.0f)]  == palette[0]);     // bottom of the range
    REQUIRE (lut[quantiseDb (-90.0f)]  == palette[0]);     // below it
    REQUIRE (lut[quantiseDb (-30.0f)]  == palette[128]);   // halfway

    SECTION ("more brightness never darkens a level")
    {
        const auto brighter = buildColourLut (Palette::Muted, 12.0f, 60.0f);
        for (std::size_t q = 0; q < 256; ++q)
            REQUIRE (luminance (brighter[q]) >= luminance (lut[q]));
    }

    SECTION ("silence stays the background even at full brightness and contrast")
    {
        const auto extreme = buildColourLut (Palette::Heat, kMaxGainDb, kMinRangeDb);
        REQUIRE (extreme[0] == kBackgroundArgb);
    }
}

TEST_CASE ("spectrogram: Contrast runs the way its name says", "[spectrogram]")
{
    // Shown as a percentage because the dB span it sets runs the other way: a wider span is
    // less contrast. The ends and the middle are pinned to the dB range the LUT takes.
    REQUIRE (rangeDbForContrast (kMinContrastPct)     == Approx (kMaxRangeDb));
    REQUIRE (rangeDbForContrast (kMaxContrastPct)     == Approx (kMinRangeDb));
    REQUIRE (rangeDbForContrast (kDefaultContrastPct) == Approx (60.0f));

    for (int c = kMinContrastPct + kContrastStepPct; c <= kMaxContrastPct; c += kContrastStepPct)
        REQUIRE (rangeDbForContrast (c) < rangeDbForContrast (c - kContrastStepPct));

    SECTION ("out-of-range input lands on the nearest end")
    {
        REQUIRE (rangeDbForContrast (-50) == Approx (kMaxRangeDb));
        REQUIRE (rangeDbForContrast (500) == Approx (kMinRangeDb));
    }

    SECTION ("more contrast brightens what is above the pivot and darkens what is below")
    {
        // Working from the middle is the point: the voice's lines get brighter while their
        // faint edges fade. Anchored at the top, more contrast could only darken.
        Tuning lo, hi;
        lo.contrastPct = 20;
        hi.contrastPct = 80;
        const auto a = buildColourLut (lo);
        const auto b = buildColourLut (hi);

        bool someBrighter = false, someDarker = false;
        for (std::size_t q = 1; q < 256; ++q)
        {
            const float lvl = dequantiseDb ((std::uint8_t) q) + lo.gainDb;
            if (lvl > kContrastPivotDb)
                REQUIRE (luminance (b[q]) >= luminance (a[q]));
            else if (lvl < kContrastPivotDb)
                REQUIRE (luminance (b[q]) <= luminance (a[q]));
            someBrighter = someBrighter || luminance (b[q]) > luminance (a[q]);
            someDarker   = someDarker   || luminance (b[q]) < luminance (a[q]);
        }
        REQUIRE (someBrighter);
        REQUIRE (someDarker);
    }

    SECTION ("at 50 % the scale is the original one, so changing the pivot moved nothing")
    {
        // 0 dB at the top of the palette and -60 dB at the background, before Brightness.
        Tuning t;
        t.gainDb      = 0.0f;
        t.contrastPct = 50;
        t.palette     = Palette::Muted;
        const auto lut     = buildColourLut (t);
        const auto palette = buildPalette (Palette::Muted);
        REQUIRE (lut[quantiseDb (0.0f)]   == palette[255]);
        REQUIRE (lut[quantiseDb (-30.0f)] == palette[128]);
        REQUIRE (lut[quantiseDb (-60.0f)] == palette[0]);
    }
}

TEST_CASE ("spectrogram: tuning defaults and the sanitise rule", "[spectrogram]")
{
    const Tuning d;

    SECTION ("the defaults are inside every range the controls offer")
    {
        REQUIRE (d.gainDb      >= kMinGainDb);
        REQUIRE (d.gainDb      <= kMaxGainDb);
        REQUIRE (d.contrastPct >= kMinContrastPct);
        REQUIRE (d.contrastPct <= kMaxContrastPct);
        // ...and on a stepper's grid, or the first click would land somewhere odd.
        REQUIRE (std::fmod (d.gainDb - kMinGainDb, kGainStepDb) == Approx (0.0f));
        REQUIRE ((d.contrastPct - kMinContrastPct) % kContrastStepPct == 0);
    }

    SECTION ("in-range values pass through unchanged")
    {
        // Every value away from its default, so a fallback cannot pass for a pass-through.
        const auto t = sanitise ((int) Resolution::PitchHarmonies, -9.0f, 70, (int) Palette::Muted,
                                 (int) PitchRange::ChartPlusOctave);
        REQUIRE (t.resolution  == Resolution::PitchHarmonies);
        REQUIRE (t.gainDb      == Approx (-9.0f));
        REQUIRE (t.contrastPct == 70);
        REQUIRE (t.palette     == Palette::Muted);
        REQUIRE (t.range       == PitchRange::ChartPlusOctave);

        REQUIRE (sanitise ((int) Resolution::Combined, 0.0f, 50, 0, 0).resolution
                     == Resolution::Combined);
    }

    SECTION ("numbers are clamped, unknown enum values fall back to the default")
    {
        const auto t = sanitise (7, 99.0f, -10, 5, 9);
        REQUIRE (t.resolution  == d.resolution);
        REQUIRE (t.gainDb      == Approx (kMaxGainDb));
        REQUIRE (t.contrastPct == kMinContrastPct);
        REQUIRE (t.palette     == d.palette);
        REQUIRE (t.range       == d.range);

        REQUIRE (sanitise (-1, -99.0f, 999, -1, -1).gainDb      == Approx (kMinGainDb));
        REQUIRE (sanitise (-1, -99.0f, 999, -1, -1).contrastPct == kMaxContrastPct);
        REQUIRE (sanitise (-1, -99.0f, 999, -1, -1).resolution  == d.resolution);
    }

    SECTION ("a non-number brightness falls back rather than poisoning the colour table")
    {
        REQUIRE (sanitise (1, std::numeric_limits<float>::quiet_NaN(), 50, 0, 0).gainDb
                     == Approx (d.gainDb));
        REQUIRE (sanitise (1, std::numeric_limits<float>::infinity(), 50, 0, 0).gainDb
                     == Approx (d.gainDb));
    }

    SECTION ("the Tuning overload builds the same table as the three-value one")
    {
        Tuning t;
        t.gainDb      = 6.0f;
        t.contrastPct = 30;
        t.palette     = Palette::Heat;
        REQUIRE (buildColourLut (t)
                     == buildColourLut (Palette::Heat, 6.0f, rangeDbForContrast (30)));
    }
}

TEST_CASE ("spectrogram: blocks are counted from project time zero", "[spectrogram]")
{
    REQUIRE (blockForTime (0.0)   == 0);
    REQUIRE (blockForTime (0.999) == 0);
    REQUIRE (blockForTime (1.0)   == 1);
    REQUIRE (blockForTime (-0.1)  == -1);

    REQUIRE (columnTime (200) == Approx (1.0));
}

namespace
{
    // Runs nextBlockToBuild to completion, marking each block ready as it is handed out.
    std::vector<int> buildOrder (BlockRange song, BlockRange visible, double playhead)
    {
        std::vector<std::uint8_t> ready ((std::size_t) (song.last - song.first + 1), 0);
        std::vector<int> order;
        for (int k; (k = nextBlockToBuild (song, visible, playhead, ready)) >= 0; )
        {
            order.push_back (k);
            ready[(std::size_t) (k - song.first)] = 1;
            if (order.size() > ready.size())
                break;   // would loop forever; the REQUIREs below then fail loudly
        }
        return order;
    }
}

TEST_CASE ("spectrogram: block order is on-screen first, nearest first, ahead on a tie",
           "[spectrogram]")
{
    SECTION ("playhead mid-screen")
    {
        const auto order = buildOrder ({ 0, 9 }, { 3, 6 }, 4.5);
        REQUIRE (order == std::vector<int> { 4, 5, 3, 6, 2, 7, 1, 8, 0, 9 });
    }

    SECTION ("every on-screen block beats a nearer off-screen one")
    {
        // The playhead sits near the left edge, so blocks 2 and 1 are nearer than 7 and 8,
        // but they are not being looked at.
        const auto order = buildOrder ({ 0, 9 }, { 3, 8 }, 3.5);
        REQUIRE (order == std::vector<int> { 3, 4, 5, 6, 7, 8, 2, 1, 0, 9 });
    }

    SECTION ("the song is built in full, each block exactly once")
    {
        const auto order = buildOrder ({ 2, 40 }, { 10, 14 }, 12.2);
        REQUIRE (order.size() == 39);
        std::vector<int> sorted = order;
        std::sort (sorted.begin(), sorted.end());
        for (int i = 0; i < 39; ++i)
            REQUIRE (sorted[(std::size_t) i] == i + 2);
    }

    SECTION ("a playhead outside the song starts from the nearest end")
    {
        REQUIRE (buildOrder ({ 5, 8 }, {}, 0.0)   == std::vector<int> { 5, 6, 7, 8 });
        REQUIRE (buildOrder ({ 5, 8 }, {}, 100.0) == std::vector<int> { 8, 7, 6, 5 });
    }

    SECTION ("nothing to do")
    {
        REQUIRE (nextBlockToBuild ({}, { 0, 3 }, 1.0, {}) == -1);

        const std::vector<std::uint8_t> allReady (4, 1);
        REQUIRE (nextBlockToBuild ({ 0, 3 }, { 0, 3 }, 1.0, allReady) == -1);
    }
}

TEST_CASE ("spectrogram: screen columns at the shipped Note Speeds", "[spectrogram]")
{
    SECTION ("200 px/s is one column per pixel")
    {
        for (std::int64_t k = -3; k < 50; ++k)
        {
            const auto s = columnsForPixel (k, 200.0);
            REQUIRE (s.first == k);
            REQUIRE (s.last  == k);
        }
    }

    SECTION ("100 px/s is two columns per pixel")
    {
        const auto s = columnsForPixel (7, 100.0);
        REQUIRE (s.first == 14);
        REQUIRE (s.last  == 15);
    }

    SECTION ("400 px/s gives each column two pixels, centred on its time")
    {
        // Column c is centred at pixel boundary 2c, so it owns pixels 2c - 1 and 2c.
        const std::int64_t expected[] { 0, 1, 1, 2, 2, 3, 3 };
        for (std::int64_t k = 0; k < 7; ++k)
            REQUIRE (columnsForPixel (k, 400.0).first == expected[k]);
    }

    SECTION ("no Note Speed skips a column or steps backwards")
    {
        for (double pps = 100.0; pps <= 400.0; pps += 20.0)
        {
            auto prev = columnsForPixel (-1, pps);
            for (std::int64_t k = 0; k < 2000; ++k)
            {
                const auto s = columnsForPixel (k, pps);
                INFO ("pps " << pps << ", pixel " << k);
                REQUIRE (s.first <= s.last);
                REQUIRE (s.first >= prev.first);
                REQUIRE (s.first <= prev.last + 1);
                prev = s;
            }
        }
    }
}

TEST_CASE ("spectrogram: the audio fingerprint ignores selection and nothing else",
           "[spectrogram]")
{
    // Shaped like a real item chunk: nested, indented, CRLF.
    const char* item =
        "<ITEM\r\n  POSITION 2.58469872106798\r\n  LENGTH 191.89657596371882\r\n"
        "  FADEOUT 1 0 0 1 0 0 0\r\n  SEL 0\r\n  VOLPAN 1 0 1 -1\r\n"
        "  <SOURCE WAVE\r\n    FILE \"vocals.wav\"\r\n  >\r\n>\r\n";
    const auto base = fingerprintChunk (item);

    auto with = [&] (const std::string& from, const std::string& to)
    {
        std::string s = item;
        s.replace (s.find (from), from.size(), to);
        return fingerprintChunk (s);
    };

    SECTION ("selection is not an audio change")
    {
        REQUIRE (with ("SEL 0", "SEL 1") == base);
        REQUIRE (chunkLineIsHarmless ("SEL 1"));
        REQUIRE_FALSE (chunkLineIsHarmless ("SELECTED 1"));   // only the exact key
    }

    SECTION ("every edit measured in REAPER changes it")
    {
        REQUIRE (with ("POSITION 2.58469872106798",  "POSITION 2.75837252694551")  != base);
        REQUIRE (with ("LENGTH 191.89657596371882",  "LENGTH 191.55384753554452")  != base);
        REQUIRE (with ("FADEOUT 1 0 0 1 0 0 0",      "FADEOUT 1 0.01 0 1 0 0 0")   != base);
        REQUIRE (with ("VOLPAN 1 0 1 -1",            "VOLPAN 1 0 1.842553 -1")     != base);
        REQUIRE (with ("FILE \"vocals.wav\"",        "FILE \"vocals_v2.wav\"")     != base);
    }

    SECTION ("indentation and line endings are not changes")
    {
        REQUIRE (fingerprintChunk ("<ITEM\n POSITION 1\n>\n") == fingerprintChunk ("<ITEM\r\n    POSITION 1\r\n>"));
    }

    SECTION ("it is standard FNV-1a, so a mistyped constant cannot go unnoticed")
    {
        // A one-line chunk hashes as the line plus its separator: FNV-1a 64 of "a\n",
        // computed independently. (FNV-1a 64 of "a" alone is the published test vector
        // 0xaf63dc4c8601ec8c, which is how that computation was checked.)
        REQUIRE (fingerprintChunk ("a") == 0x089bdc07b544e7b2ull);
    }

    SECTION ("text moving across a line break is a change")
    {
        REQUIRE (fingerprintChunk ("AB\nC") != fingerprintChunk ("A\nBC"));
    }

    SECTION ("items chain: a second item changes it, and so does their order")
    {
        const auto a = fingerprintChunk ("<ITEM\nPOSITION 1\n>");
        const auto b = fingerprintChunk ("<ITEM\nPOSITION 2\n>");
        REQUIRE (fingerprintChunk ("<ITEM\nPOSITION 2\n>", a) != a);
        REQUIRE (fingerprintChunk ("<ITEM\nPOSITION 2\n>", a) != fingerprintChunk ("<ITEM\nPOSITION 1\n>", b));
    }
}
