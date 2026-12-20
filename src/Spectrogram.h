#pragma once
#include "HighwayRange.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

// Spectrogram overlay — the pure rules behind the highway heatmap.
//
// The overlay reads the plugin's own track offline, turns it into columns of energy per
// pitch row, and draws that as the highway background. Because the highway's vertical axis
// is already log-frequency (one lane per semitone), the rows are laid out in *pitch*, not
// in FFT bins: a sung note's fundamental then lands exactly on its lane, and its harmonics
// on the lanes +12 / +19 / +24 above.
//
// Everything here is JUCE-free and header-only so the unit tests can pin the geometry and
// the ordering without an editor, a FFT or a REAPER instance: the analysis grid, the two
// axis remaps (FFT bins -> pitch rows, pitch rows -> screen rows), the dB quantisation the
// cache stores, the colour mapping, and which block to analyse next.

namespace rbspec
{

// ─── Analysis grid ───────────────────────────────────────────────────────────

// The accessor resamples to whatever rate is asked for, so the analysis runs at a fixed
// rate regardless of the project's. 8 kHz puts Nyquist at 4 kHz, far above the vocal
// band's top note (MIDI 84, ~1047 Hz); an overtone range would need more.
constexpr double kReadRate = 8000.0;

// One column every 5 ms: one column per pixel at the default 200 px/s Note Speed.
constexpr int    kHopSamples = 40;
constexpr double kHopSec     = kHopSamples / kReadRate;

// The cache is kept in 1 s blocks. Blocks are counted from project time 0 — block k covers
// [k, k + 1) seconds — so a block's identity never depends on where the stem's items
// start, and a column's time is plain arithmetic.
constexpr int    kColumnsPerBlock = 200;
constexpr double kBlockSec        = kColumnsPerBlock * kHopSec;

// Zero-padded FFT. The padding does not add resolution (the window length sets that), but
// it samples the spectrum finely enough for the low pitch rows, which are narrower than a
// bin of an unpadded transform.
constexpr int kFftOrder = 12;
constexpr int kFftSize  = 1 << kFftOrder;
constexpr int kNumBins  = kFftSize / 2 + 1;

// The time-vs-pitch trade, named by what it is for. A long window resolves low notes and
// close harmonies but smears note edges; a short one does the opposite. Same trade as the
// FFT size in REAPER's own spectrogram.
//
// Combined sidesteps the trade by running both ends of it. The Pitch & harmonies window
// gives each line its narrow pitch width; the Note timing window, centred inside it, knows
// where the sound really starts and stops. Both are centred on the column's time and land
// on the same rows, and a sine reads the same level through either (the analyzer's
// normalisation), so the two differ only in blur, never in position - which is what lets a
// per-cell minimum keep the sharper of each: a cell is bright only where both agree there
// is sound. Twice the transforms; the stored blocks are the same size.
enum class Resolution { NoteTiming = 0, Balanced = 1, PitchHarmonies = 2, Combined = 3 };

constexpr int windowLength (Resolution r) noexcept
{
    switch (r)
    {
        case Resolution::NoteTiming:     return 512;    //  64 ms
        case Resolution::Balanced:       return 1024;   // 128 ms
        case Resolution::PitchHarmonies: return 2048;   // 256 ms
        case Resolution::Combined:       return 2048;   // the audio a column reads: the longer window
    }
    return 1024;
}

// Combined's second window, centred inside the first. 0 for every other preset.
constexpr int innerWindowLength (Resolution r) noexcept
{
    return r == Resolution::Combined ? windowLength (Resolution::NoteTiming) : 0;
}

// ─── Pitch rows ──────────────────────────────────────────────────────────────

// Four rows per semitone (25 cents), spanning the vocal band plus one semitone each side
// so the band's edge lanes have energy above and below them to interpolate against.
constexpr int kRowsPerSemitone = 4;
constexpr int kRowLowPitch     = rbhighway::kVocalLow  - 1;
constexpr int kRowHighPitch    = rbhighway::kVocalHigh + 1;
constexpr int kNumRows         = (kRowHighPitch - kRowLowPitch) * kRowsPerSemitone + 1;

inline double rowPitch    (double row)   noexcept { return kRowLowPitch + row / kRowsPerSemitone; }
inline double rowForPitch (double pitch) noexcept { return (pitch - kRowLowPitch) * kRowsPerSemitone; }

inline double pitchToHz (double midi) noexcept { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }
inline double hzToPitch (double hz)   noexcept { return 69.0 + 12.0 * std::log2 (hz / 440.0); }

// ─── Resampling one axis onto another ────────────────────────────────────────
// Both remaps — FFT bins onto pitch rows, and pitch rows onto screen rows — have the same
// shape: a destination cell covers some span of a source axis whose cells are centred on
// whole numbers. Two cases, and the choice between them matters:
//
//   - The span covers at least one source centre: take the **max** of those. Averaging
//     would thin a one-bin-wide harmonic into the surrounding noise, and a harmonic line
//     that vanishes at some window sizes is exactly what this overlay must not do.
//   - The span falls between two centres (destination finer than source): **interpolate**
//     at the span's middle, so the picture is smooth rather than stepped.

struct SampleRule
{
    int   first       = -1;      // -1: the cell lies wholly outside the source
    int   last        = -1;
    float frac        = 0.0f;    // weight toward first + 1 when interpolating
    bool  interpolate = false;

    bool valid() const noexcept { return first >= 0; }
};

// lo/hi are the destination cell's edges in source-index units (source cell i occupies
// [i - 0.5, i + 0.5)). numSource is the source length.
inline SampleRule sampleRule (double lo, double hi, int numSource) noexcept
{
    SampleRule r;
    if (numSource <= 0 || hi <= -0.5 || lo >= numSource - 0.5)
        return r;

    // Centres inside [lo, hi) are ceil(lo) .. ceil(hi) - 1. The epsilon absorbs floating
    // noise on edges that are meant to be whole numbers (5.0000000001 is 5, not 6), which
    // would otherwise make a column or row vanish at exact pixel ratios.
    constexpr double eps = 1e-9;
    int first = (int) std::ceil (lo - eps);
    int last  = (int) std::ceil (hi - eps) - 1;
    first = std::max (first, 0);
    last  = std::min (last, numSource - 1);

    if (first <= last || numSource == 1)
    {
        r.first = std::min (first, numSource - 1);
        r.last  = std::max (last, r.first);
        return r;
    }

    const double c  = std::clamp ((lo + hi) * 0.5, 0.0, (double) (numSource - 1));
    const int    i0 = std::min ((int) std::floor (c), numSource - 2);
    r.first       = i0;
    r.last        = i0;
    r.frac        = (float) (c - i0);
    r.interpolate = true;
    return r;
}

// Applies a rule to a source array. fallback is what an out-of-range cell reads as —
// the caller's "nothing here" value (the dB floor, for the cache).
template <typename T>
inline float applyRule (const SampleRule& r, const T* src, float fallback) noexcept
{
    if (! r.valid())
        return fallback;

    if (r.interpolate)
    {
        const float a = (float) src[r.first];
        const float b = (float) src[r.first + 1];
        return a + (b - a) * r.frac;
    }

    float m = (float) src[r.first];
    for (int i = r.first + 1; i <= r.last; ++i)
        m = std::max (m, (float) src[i]);
    return m;
}

// FFT bins -> pitch rows. Bin i is centred at i * sampleRate / fftSize Hz; row r covers
// a quarter semitone centred on rowPitch (r). Rows below ~134 Hz are narrower than a bin
// at the default grid and interpolate; above it they take the max.
inline std::vector<SampleRule> buildBinToRowMap (double sampleRate = kReadRate,
                                                 int    fftSize    = kFftSize)
{
    const double binHz    = sampleRate / fftSize;
    const int    numBins  = fftSize / 2 + 1;
    const double halfRow  = 0.5 / kRowsPerSemitone;

    std::vector<SampleRule> map ((std::size_t) kNumRows);
    for (int row = 0; row < kNumRows; ++row)
    {
        const double p = rowPitch (row);
        map[(std::size_t) row] = sampleRule (pitchToHz (p - halfRow) / binHz,
                                             pitchToHz (p + halfRow) / binHz,
                                             numBins);
    }
    return map;
}

// Pitch rows -> screen rows, for a highway heightPx tall showing minPitch..maxPitch.
// Index 0 is the top pixel row. The geometry is drawHighway's: lane p is centred at
// bottom - (p - minPitch + 0.5) * noteH, with noteH = height / (maxPitch - minPitch + 1),
// so a lane's heat sits behind exactly the bar drawn on it.
// The lane (MIDI pitch) each pixel row lies in, with buildRowToPixelMap's geometry: a row
// belongs to the lane its centre falls in. Lets the heat image shade a whole lane.
inline std::vector<int> buildPixelLaneMap (int heightPx, double minPitch, double maxPitch)
{
    std::vector<int> map;
    if (heightPx <= 0 || maxPitch < minPitch)
        return map;

    const double noteH = (double) heightPx / (maxPitch - minPitch + 1.0);
    map.resize ((std::size_t) heightPx);
    for (int y = 0; y < heightPx; ++y)
        map[(std::size_t) y] = (int) std::floor (minPitch + ((double) (heightPx - y) - 0.5) / noteH);
    return map;
}

inline std::vector<SampleRule> buildRowToPixelMap (int heightPx, double minPitch, double maxPitch)
{
    std::vector<SampleRule> map;
    if (heightPx <= 0 || maxPitch < minPitch)
        return map;

    const double noteH = (double) heightPx / (maxPitch - minPitch + 1.0);
    auto pitchAtFromBottom = [&] (double d) { return minPitch - 0.5 + d / noteH; };

    map.resize ((std::size_t) heightPx);
    for (int y = 0; y < heightPx; ++y)
    {
        const double pLo = pitchAtFromBottom ((double) (heightPx - y - 1));   // pixel's bottom edge
        const double pHi = pitchAtFromBottom ((double) (heightPx - y));       // pixel's top edge
        map[(std::size_t) y] = sampleRule (rowForPitch (pLo), rowForPitch (pHi), kNumRows);
    }
    return map;
}

// ─── Stored levels ───────────────────────────────────────────────────────────
// The cache stores quantised dB rather than colour, so Brightness, Contrast and Palette
// re-render the picture without recomputing a single FFT. Half-dB steps over 127.5 dB fit
// a byte with room to spare: q = 0 is the floor (silence), q = 255 is 0 dB, where a
// full-scale sine reads 0 dB under the analyzer's normalisation.

constexpr float kDbFloor = -127.5f;
constexpr float kDbStep  = 0.5f;

inline std::uint8_t quantiseDb (float db) noexcept
{
    const float q = std::round ((db - kDbFloor) / kDbStep);
    return (std::uint8_t) std::clamp (q, 0.0f, 255.0f);
}

inline float dequantiseDb (std::uint8_t q) noexcept
{
    return kDbFloor + (float) q * kDbStep;
}

inline std::uint8_t quantiseMagnitude (float mag) noexcept
{
    if (! (mag > 0.0f))
        return 0;
    return quantiseDb (20.0f * std::log10 (mag));
}

// ─── Colour ──────────────────────────────────────────────────────────────────

enum class Palette { Muted = 0, Heat = 1 };

// Index 0 of every palette is the highway background, so silence looks like the ordinary
// highway rather than a black slab. Must equal kHighwayBg in EditorVisuals.h — that header
// is JUCE, so the value is restated here and a test pins the two together.
constexpr std::uint32_t kBackgroundArgb = 0xff080818;

// The Lane shading background: a dark green, the one hue no highway overlay uses
// (cyan, amber and brown bars, the white trail, gold hits, red octave doubt, magenta
// percussion). On the heat it replaces the background as a palette's silence colour, so it
// shows only where the audio is quiet and never tints a heat line - the colour of the heat
// is what says how loud. Restated from EditorVisuals.h's kLaneShadeColour and pinned to it
// by a test, like kBackgroundArgb.
constexpr std::uint32_t kLaneShadeArgb = 0xff0b2618;

// Displayed-range settings, in dB. Brightness lifts every level (gain); the range is the
// span of levels spread across the palette, centred on kContrastPivotDb.
constexpr float kMinGainDb      = -24.0f;
constexpr float kMaxGainDb      =  24.0f;
constexpr float kGainStepDb     =   3.0f;
constexpr float kDefaultGainDb  =   9.0f;   // picked on a real stem: the pitch curves read better
constexpr float kMinRangeDb     =  30.0f;
constexpr float kMaxRangeDb     =  90.0f;

// The level (before Brightness) that stays mid-palette at every Contrast. Contrast works from
// the middle, like an image editor's: more of it spreads the levels above the pivot further
// up the palette and those below it further down, so the voice's lines get brighter *and*
// their faint edges drop into the background. An earlier version anchored the top instead,
// which made more contrast only ever darken - lines thinned and dimmed, nothing popped
// (found in REAPER, 2026-12-20). -30 dB is the middle of the 60 dB span at 50 %, so 50 % is
// exactly that earlier picture: 0 dB at the top, -60 dB at the background.
constexpr float kContrastPivotDb = -30.0f;

// The range is offered as Contrast, a percentage, because a dB span runs the wrong way for a
// control with that name: a wider span is *less* contrast. 0 % is the widest span (faint
// detail shows, the lines are dimmer and the background busier), 100 % the narrowest (bright
// lines, faint detail gone), linear in dB between them.
constexpr int kMinContrastPct     = 0;
constexpr int kMaxContrastPct     = 100;
constexpr int kContrastStepPct    = 10;
constexpr int kDefaultContrastPct = 50;

inline float rangeDbForContrast (int contrastPct) noexcept
{
    const float c = (float) std::clamp (contrastPct, kMinContrastPct, kMaxContrastPct)
                  / (float) (kMaxContrastPct - kMinContrastPct);
    return kMaxRangeDb - (kMaxRangeDb - kMinRangeDb) * c;
}

using ColourLut = std::array<std::uint32_t, 256>;

namespace detail
{
    struct Stop { float at; std::uint32_t rgb; };

    inline std::uint32_t lerpRgb (std::uint32_t a, std::uint32_t b, float t) noexcept
    {
        auto ch = [&] (int shift)
        {
            const float ca = (float) ((a >> shift) & 0xffu);
            const float cb = (float) ((b >> shift) & 0xffu);
            return (std::uint32_t) std::lround (ca + (cb - ca) * t) << shift;
        };
        return 0xff000000u | ch (16) | ch (8) | ch (0);
    }

    template <std::size_t N>
    inline ColourLut gradient (const std::array<Stop, N>& stops)
    {
        ColourLut lut {};
        std::size_t s = 0;
        for (int i = 0; i < 256; ++i)
        {
            const float x = (float) i / 255.0f;
            while (s + 2 < N && x > stops[s + 1].at)
                ++s;
            const float span = stops[s + 1].at - stops[s].at;
            const float t    = span > 0.0f ? std::clamp ((x - stops[s].at) / span, 0.0f, 1.0f) : 0.0f;
            lut[(std::size_t) i] = lerpRgb (stops[s].rgb, stops[s + 1].rgb, t);
        }
        return lut;
    }
}

// Muted: navy -> desaturated violet -> pale lavender, deliberately stopping short of white.
// Every overlay on the highway is a saturated colour (cyan, amber, brown, gold, red,
// magenta) or white (trail, arrowhead), and the brightest heat is exactly where the trail
// sits on a correct detection — so the palette must never reach the trail's colour.
// Heat: the familiar black -> red -> yellow ramp, for anyone used to REAPER's view.
// bgArgb is the silence end: the highway background, or kLaneShadeArgb on a shaded lane, from
// which low levels then fade into the palette.
inline ColourLut buildPalette (Palette p, std::uint32_t bgArgb = kBackgroundArgb)
{
    if (p == Palette::Heat)
        return detail::gradient (std::array<detail::Stop, 5> {{
            { 0.00f, bgArgb & 0xffffffu },
            { 0.30f, 0x5a0a2au },
            { 0.60f, 0xc8461au },
            { 0.85f, 0xf0b432u },
            { 1.00f, 0xfff0b4u } }});

    return detail::gradient (std::array<detail::Stop, 4> {{
        { 0.00f, bgArgb & 0xffffffu },
        { 0.35f, 0x262250u },
        { 0.70f, 0x645a96u },
        { 1.00f, 0xbeb4dcu } }});
}

// Stored level -> colour, for one Brightness/Contrast/Palette setting. Rebuilt only when
// one of those changes; the renderer then does one table lookup per pixel.
inline ColourLut buildColourLut (Palette p, float gainDb, float rangeDb,
                                 std::uint32_t bgArgb = kBackgroundArgb)
{
    const ColourLut palette = buildPalette (p, bgArgb);
    const float     range   = std::max (rangeDb, 1.0f);

    ColourLut lut {};
    for (int q = 0; q < 256; ++q)
    {
        const float lvl = dequantiseDb ((std::uint8_t) q) + gainDb;
        const float v   = std::clamp (0.5f + (lvl - kContrastPivotDb) / range, 0.0f, 1.0f);
        lut[(std::size_t) q] = palette[(std::size_t) std::lround (v * 255.0f)];
    }
    lut[0] = palette[0];   // silence is the background, whatever the gain
    return lut;
}

// ─── Settings ────────────────────────────────────────────────────────────────

// How much of the pitch axis the highway shows while the heatmap is on. Full is the whole
// vocal band, fixed: room for every voice and octave error, and the heat image only
// re-renders on a resize. The Chart presets follow the chart's Range Shift sections like the
// plain highway, optionally widened (rbhighway::widenedRange) to leave room for harmonies
// and overtones beside the melody; each animated section change re-renders the whole image.
enum class PitchRange { Full = 0, FollowChart = 1, ChartPlusOctave = 2, ChartPlusTwoOctaves = 3 };

constexpr int extraSemitones (PitchRange r) noexcept
{
    return r == PitchRange::ChartPlusOctave     ? 12
         : r == PitchRange::ChartPlusTwoOctaves ? 24
                                                : 0;
}
// The heatmap's user settings, with the shipped defaults: the processor's saved values, the
// popup's Restore and a fresh editor all start from a default-constructed Tuning, so a
// default is changed here and nowhere else. Resolution changes the analysis (the whole song
// is built again); Pitch range changes the axis; the other three change only the colour
// table.

struct Tuning
{
    Resolution resolution  { Resolution::Combined };  // picked in REAPER: the best of both
    float      gainDb      { kDefaultGainDb };        // Brightness
    int        contrastPct { kDefaultContrastPct };   // Contrast
    Palette    palette     { Palette::Heat };   // stands apart from the background and bars better
    PitchRange range       { PitchRange::Full };    // the axis while the heatmap is on
};

// A stored or typed-in Tuning brought inside the ranges the controls offer. Enum values
// arrive as ints from saved state, so an unknown one falls back to the default rather than
// being trusted.
inline Tuning sanitise (int resolution, float gainDb, int contrastPct, int palette,
                        int range) noexcept
{
    const Tuning d;
    Tuning t;
    t.resolution  = (resolution >= (int) Resolution::NoteTiming
                     && resolution <= (int) Resolution::Combined)
                        ? (Resolution) resolution : d.resolution;
    t.gainDb      = std::isfinite (gainDb) ? std::clamp (gainDb, kMinGainDb, kMaxGainDb)
                                           : d.gainDb;
    t.contrastPct = std::clamp (contrastPct, kMinContrastPct, kMaxContrastPct);
    t.palette     = (palette == (int) Palette::Muted || palette == (int) Palette::Heat)
                        ? (Palette) palette : d.palette;
    t.range       = (range >= (int) PitchRange::Full
                     && range <= (int) PitchRange::ChartPlusTwoOctaves)
                        ? (PitchRange) range : d.range;
    return t;
}

inline ColourLut buildColourLut (const Tuning& t, std::uint32_t bgArgb = kBackgroundArgb)
{
    return buildColourLut (t.palette, t.gainDb, rangeDbForContrast (t.contrastPct), bgArgb);
}

// ─── Blocks ──────────────────────────────────────────────────────────────────

inline int blockForTime (double t) noexcept
{
    return (int) std::floor (t / kBlockSec);
}

// Absolute column index c is centred at c * kHopSec; block k holds columns
// k * kColumnsPerBlock .. (k + 1) * kColumnsPerBlock - 1.
inline double columnTime (std::int64_t col) noexcept
{
    return (double) col * kHopSec;
}

struct BlockRange
{
    int first = 0;
    int last  = -1;    // inclusive; last < first is empty

    bool empty()          const noexcept { return last < first; }
    bool contains (int k) const noexcept { return k >= first && k <= last; }
};

// Which block to analyse next, or -1 when the whole song is ready.
//
// Two passes over the not-ready blocks: those on screen first, then the rest of the song.
// Within each, nearest the playhead's block first, ahead before behind on a tie (playback
// moves forward). On-screen first rather than nearest overall because a block just off the
// left edge can be nearer than one at the right edge and is not being looked at.
//
// ready is indexed from song.first and holds one entry per song block (non-zero = done).
inline int nextBlockToBuild (BlockRange song, BlockRange visible, double playheadSec,
                             const std::vector<std::uint8_t>& ready)
{
    if (song.empty())
        return -1;

    const int centre  = std::clamp (blockForTime (playheadSec), song.first, song.last);
    const int maxDist = std::max (centre - song.first, song.last - centre);

    auto pending = [&] (int k)
    {
        if (! song.contains (k))
            return false;
        const std::size_t i = (std::size_t) (k - song.first);
        return i < ready.size() && ready[i] == 0;
    };

    for (int pass = 0; pass < 2; ++pass)
    {
        const bool onScreenOnly = (pass == 0);
        if (onScreenOnly && visible.empty())
            continue;

        for (int d = 0; d <= maxDist; ++d)
        {
            for (const int k : { centre + d, centre - d })
            {
                if (onScreenOnly && ! visible.contains (k))
                    continue;
                if (pending (k))
                    return k;
                if (d == 0)
                    break;   // centre + 0 and centre - 0 are the same block
            }
        }
    }
    return -1;
}

// ─── Screen columns ──────────────────────────────────────────────────────────

struct ColumnSpan { std::int64_t first, last; };

// Absolute pixel column kpx (= floor (T * pixPerSec)) covers project time
// [kpx / pixPerSec, (kpx + 1) / pixPerSec). Every analysis column centred in that span
// contributes (the renderer takes the max, for the same reason sampleRule does); zoomed in
// past one column per pixel, no centre falls inside and the nearest column is used, so a
// pixel is never blank for lack of a column.
inline ColumnSpan columnsForPixel (std::int64_t kpx, double pixPerSec) noexcept
{
    const double colsPerPx = 1.0 / (pixPerSec * kHopSec);
    const double lo        = (double) kpx * colsPerPx;
    const double hi        = (double) (kpx + 1) * colsPerPx;

    constexpr double eps = 1e-9;
    std::int64_t first = (std::int64_t) std::ceil (lo - eps);
    std::int64_t last  = (std::int64_t) std::ceil (hi - eps) - 1;
    if (first > last)
        first = last = (std::int64_t) std::llround ((lo + hi) * 0.5);
    return { first, last };
}

// ─── Audio fingerprint ───────────────────────────────────────────────────────
// REAPER's AudioAccessorValidateState answers only "did this track's state change", and item
// selection is part of that state: clicking the track or an item marked the heatmap out of
// date. So the cache fingerprints the items' state chunks — REAPER's text form of an item,
// one setting per line — and goes stale only when the fingerprint moves.
//
// A line is skipped only once it is proven harmless in REAPER. One skipped wrongly would
// leave a misaligned heatmap unflagged, which is worse than a false "out of date", so nothing
// is skipped on suspicion. Measured 2026-12-20 by logging every item's chunk against the
// accessor's report: selection flips "SEL 0"/"SEL 1" and nothing else, while every real edit
// tried — move, trim, fade, split, item volume and pan, and the undo of each — changed some
// other line (POSITION, LENGTH, FADEOUT, VOLPAN, or a whole new item).

inline bool chunkLineIsHarmless (std::string_view line) noexcept
{
    return line == "SEL" || line.substr (0, 4) == "SEL ";
}

// The published 64-bit FNV-1a parameters (Fowler-Noll-Vo): the offset basis and the FNV prime,
// in the hex form the reference gives them. Nothing here depends on these exact values — the
// fingerprint is only ever compared with others taken in the same session — but using the
// standard ones keeps the hash checkable against any FNV-1a implementation.
constexpr std::uint64_t kFingerprintSeed  = 0xcbf29ce484222325ull;   // 14695981039346656037
constexpr std::uint64_t kFingerprintPrime = 0x00000100000001b3ull;   // 1099511628211 = 2^40 + 2^8 + 0xb3

// FNV-1a over a chunk's lines, chained from h so a track's items fold into one value. Each
// line is trimmed first (REAPER indents nested blocks, and a chunk can carry CRs), harmless
// and empty lines are skipped, and a separator follows every line so that moving text across
// a line break changes the result.
inline std::uint64_t fingerprintChunk (std::string_view chunk,
                                       std::uint64_t h = kFingerprintSeed) noexcept
{
    auto mix = [&h] (unsigned char c) { h ^= c; h *= kFingerprintPrime; };

    std::size_t pos = 0;
    while (pos < chunk.size())
    {
        const std::size_t nl  = chunk.find ('\n', pos);
        const std::size_t end = (nl == std::string_view::npos) ? chunk.size() : nl;
        std::string_view  line = chunk.substr (pos, end - pos);
        pos = end + 1;

        const std::size_t a = line.find_first_not_of (" \t\r");
        if (a == std::string_view::npos)
            continue;
        line = line.substr (a, line.find_last_not_of (" \t\r") - a + 1);

        if (chunkLineIsHarmless (line))
            continue;

        for (const char c : line)
            mix ((unsigned char) c);
        mix ((unsigned char) '\n');
    }
    return h;
}

} // namespace rbspec
