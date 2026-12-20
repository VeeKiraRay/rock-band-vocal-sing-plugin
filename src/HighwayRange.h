#pragma once
#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <vector>

// Highway pitch axis — turn a chart's raw note min/max into the range actually drawn.
//
// Pure and JUCE-free (header-only, no .cpp) so the unit tests can exercise the axis
// rules without constructing an editor or a Graphics context. drawHighway calls this
// once per section per frame; the rules live here rather than inline because the
// section-transition branch needs the same computation for two sections at once.
//
// Each rule below was settled in the 2026-08 review of imported charts.

namespace rbhighway
{

// The Rock Band vocal range. Notes outside it are not singable in-game, so a chart that
// contains one is malformed rather than unusual — clamping to this band deliberately
// draws such a note off-screen instead of letting it stretch the axis for the whole
// song. No warning is surfaced: this plugin reviews charts, it does not validate them,
// and dedicated RB authoring tools already check game conventions.
constexpr int kVocalLow  = 36;
constexpr int kVocalHigh = 84;

// Breathing room above and below the content.
constexpr int kPitchPad = 5;

// Smallest axis the highway will draw. A flat placeholder chart (every note the same
// pitch while charting from scratch against a stem) would otherwise collapse to
// 2*kPitchPad + 1 semitones, where the pitch trail folds uselessly. One octave keeps a
// sung contour legible.
constexpr int kMinSpan = 12;

struct Range { float lo, hi; };

// rawLo/rawHi are a section's unpadded note min/max. Order: pad, clamp into the vocal
// band, then widen to kMinSpan — widening last so it can never be undone by the clamp,
// and always shifted back inside the band rather than allowed to escape it.
inline Range visibleRange (int rawLo, int rawHi)
{
    int lo = rawLo - kPitchPad;
    int hi = rawHi + kPitchPad;

    lo = std::max (lo, kVocalLow);
    hi = std::min (hi, kVocalHigh);

    // Content entirely outside the band leaves lo > hi; fall back to the whole band
    // rather than an inverted axis (noteH would go negative and every note would draw
    // mirrored off-screen).
    if (lo > hi)
        return { (float) kVocalLow, (float) kVocalHigh };

    if (const int span = hi - lo + 1; span < kMinSpan)
    {
        const int grow = kMinSpan - span;
        lo -= grow / 2;
        hi += grow - grow / 2;

        // Re-seat inside the band, preserving the span. The band is wider than
        // kMinSpan, so exactly one of these can fire and it always succeeds.
        if (lo < kVocalLow)  { hi += kVocalLow  - lo; lo = kVocalLow; }
        if (hi > kVocalHigh) { lo -= hi - kVocalHigh; hi = kVocalHigh; }
    }

    return { (float) lo, (float) hi };
}

// A range widened by `extra` semitones split evenly around it - for a view that wants room
// beside the chart, such as the spectrogram's "Chart + 1 octave". Where one side meets the
// band the range is shifted rather than cut, so the extra room is kept on the other side, and
// it is never wider than the band itself.
inline Range widenedRange (Range r, int extra)
{
    if (extra <= 0)
        return r;

    float lo = r.lo - (float) (extra / 2);
    float hi = r.hi + (float) (extra - extra / 2);

    if (lo < (float) kVocalLow)  { hi += (float) kVocalLow - lo;  lo = (float) kVocalLow; }
    if (hi > (float) kVocalHigh) { lo -= hi - (float) kVocalHigh; hi = (float) kVocalHigh; }
    lo = std::max (lo, (float) kVocalLow);   // wider than the band: the band
    return { lo, hi };
}

// ─── Lane shading ────────────────────────────────────────────────────────────
// Settings -> Lane shading. Piano keys shades C#, D#, F#, G#, A#, the black keys of a piano
// roll: the two-then-three grouping says where C and F are. Every other lane alternates
// strictly, counted from C (C plain, C# shaded, D plain...), so any two neighbouring lanes
// differ - for telling whether a heat line sits on C or on C#. 12 is even, so the pattern is
// the same in every octave.
enum class LaneShading { Off = 0, PianoKeys = 1, EveryOther = 2 };

inline bool isSharpLane (int pitch)
{
    const int c = (pitch % 12 + 12) % 12;
    return c == 1 || c == 3 || c == 6 || c == 8 || c == 10;
}

inline bool isShadedLane (int pitch, LaneShading mode)
{
    switch (mode)
    {
        case LaneShading::PianoKeys:  return isSharpLane (pitch);
        case LaneShading::EveryOther: return (pitch % 2 + 2) % 2 == 1;
        case LaneShading::Off:        break;
    }
    return false;
}

// ─── Lane labels ─────────────────────────────────────────────────────────────
// The note names down the highway's left edge under the "Every lane" setting. Every lane
// when the labels fit; otherwise every 2nd, 3rd, 4th, 6th or 12th - each a divisor of the
// octave, counted from C, so the C's are always labelled and the pattern stays put as the
// axis moves. A label wants minSpacingPx of height.

constexpr int kLabelSteps[] = { 1, 2, 3, 4, 6, 12 };

// The smallest step whose labels are at least minSpacingPx apart (the coarsest if none is).
inline int labelStep (float laneH, float minSpacingPx)
{
    for (const int s : kLabelSteps)
        if ((float) s * laneH >= minSpacingPx)
            return s;
    return kLabelSteps[std::size (kLabelSteps) - 1];
}

// The labelled lanes between lo and hi, ascending, into `out` (cleared first, so paint can
// reuse one vector and allocate nothing). The axis ends are added as the "Ends only" setting
// shows them, wherever they clear the labels next to them.
inline void laneLabels (int lo, int hi, float laneH, float minSpacingPx, std::vector<int>& out)
{
    out.clear();
    if (hi < lo || laneH <= 0.0f)
        return;

    const int step = labelStep (laneH, minSpacingPx);
    for (int p = lo; p <= hi; ++p)
        if ((p % 12 + 12) % 12 % step == 0)
            out.push_back (p);

    // Already labelled counts as not clearing (distance 0), so no end is added twice.
    const auto clears = [&] (int e)
    {
        for (const int p : out)
            if ((float) std::abs (p - e) * laneH < minSpacingPx)
                return false;
        return true;
    };
    const bool addLo = clears (lo);
    const bool addHi = clears (hi);
    if (addLo) out.insert (out.begin(), lo);
    if (addHi) out.push_back (hi);
}

} // namespace rbhighway
