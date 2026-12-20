#pragma once
#include <algorithm>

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

} // namespace rbhighway
