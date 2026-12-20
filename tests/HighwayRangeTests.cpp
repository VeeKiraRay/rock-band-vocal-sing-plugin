#include "HighwayRange.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <vector>

// rbhighway::visibleRange — the highway's pitch axis rules. Pure, so these run without
// an editor or a Graphics context. Background: the 2026-08 chart review.

using rbhighway::visibleRange;
using rbhighway::kVocalLow;
using rbhighway::kVocalHigh;
using rbhighway::kMinSpan;

TEST_CASE ("highway range: ordinary content is padded and otherwise untouched",
           "[highway]")
{
    // The no-op case, and the one that must stay byte-identical to pre-clamp behaviour:
    // both bounds are comfortably inside the band and the span already exceeds kMinSpan.
    const auto r = visibleRange (45, 64);
    REQUIRE (r.lo == 40.0f);
    REQUIRE (r.hi == 69.0f);
}

TEST_CASE ("highway range: a stray out-of-band note cannot stretch the axis", "[highway]")
{
    // Regression for the C-1 floor. Even after the pitch-1 fix removed the marker that
    // caused it, any junk note below the vocal range would reopen the same hole.
    const auto low = visibleRange (2, 64);
    REQUIRE (low.lo == (float) kVocalLow);
    REQUIRE (low.hi == 69.0f);            // the sound end is still padded normally

    const auto high = visibleRange (45, 95);
    REQUIRE (high.lo == 40.0f);
    REQUIRE (high.hi == (float) kVocalHigh);
}

TEST_CASE ("highway range: padding never escapes the band at the extremes", "[highway]")
{
    // Content legitimately at the edge of the RB range: the pad would push past it.
    const auto r = visibleRange (kVocalLow, kVocalHigh);
    REQUIRE (r.lo == (float) kVocalLow);
    REQUIRE (r.hi == (float) kVocalHigh);
}

TEST_CASE ("highway range: a flat chart is widened to the minimum span", "[highway]")
{
    // Charting from scratch against a stem: every placeholder note the same pitch would
    // otherwise collapse the axis to 2*kPitchPad+1 semitones and fold the pitch trail.
    const auto r = visibleRange (48, 48);
    REQUIRE (r.hi - r.lo + 1.0f == (float) kMinSpan);
    REQUIRE (r.lo <= 48.0f);
    REQUIRE (r.hi >= 48.0f);
}

TEST_CASE ("highway range: widening a flat chart at the band edge stays inside the band",
           "[highway]")
{
    // The interesting interaction: the min-span guard runs after the clamp, so it must
    // re-seat rather than push back out of the band it was just clamped into.
    const auto lowEdge = visibleRange (kVocalLow, kVocalLow);
    REQUIRE (lowEdge.lo >= (float) kVocalLow);
    REQUIRE (lowEdge.hi <= (float) kVocalHigh);
    REQUIRE (lowEdge.hi - lowEdge.lo + 1.0f == (float) kMinSpan);

    const auto highEdge = visibleRange (kVocalHigh, kVocalHigh);
    REQUIRE (highEdge.lo >= (float) kVocalLow);
    REQUIRE (highEdge.hi <= (float) kVocalHigh);
    REQUIRE (highEdge.hi - highEdge.lo + 1.0f == (float) kMinSpan);
}

TEST_CASE ("highway range: content entirely outside the band falls back to the band",
           "[highway]")
{
    // Must not produce an inverted axis: drawHighway divides by (hi - lo + 1), so a
    // negative span would mirror every note off-screen instead of merely hiding it.
    const auto r = visibleRange (10, 20);
    REQUIRE (r.lo == (float) kVocalLow);
    REQUIRE (r.hi == (float) kVocalHigh);
    REQUIRE (r.hi > r.lo);
}

TEST_CASE ("highway range: the axis is never inverted for any input pair", "[highway]")
{
    // Cheap exhaustive sweep — the ordering invariant drawHighway depends on.
    for (int lo = 0; lo <= 127; lo += 7)
        for (int hi = lo; hi <= 127; hi += 7)
        {
            const auto r = visibleRange (lo, hi);
            REQUIRE (r.hi > r.lo);
            REQUIRE (r.lo >= (float) kVocalLow);
            REQUIRE (r.hi <= (float) kVocalHigh);
        }
}

// ─── widenedRange - the spectrogram's "Chart + 1 / 2 octaves" ─────────────────

TEST_CASE ("highway range: widening adds the room evenly around the section", "[highway]")
{
    using rbhighway::widenedRange;
    const rbhighway::Range sec { 50.0f, 65.0f };

    const auto one = widenedRange (sec, 12);
    REQUIRE (one.lo == 44.0f);
    REQUIRE (one.hi == 71.0f);

    const auto none = widenedRange (sec, 0);   // Follow chart: the plain highway's range
    REQUIRE (none.lo == sec.lo);
    REQUIRE (none.hi == sec.hi);
}

TEST_CASE ("highway range: widening at a band edge shifts rather than cuts", "[highway]")
{
    // The extra room is the point of the preset, so a section near the bottom of the band
    // gets all of it above instead of losing half to the clamp.
    using rbhighway::widenedRange;

    const auto low = widenedRange ({ 38.0f, 50.0f }, 12);
    REQUIRE (low.lo == (float) kVocalLow);
    REQUIRE (low.hi - low.lo == 24.0f);        // the section's 12 plus all 12 extra

    const auto high = widenedRange ({ 72.0f, 82.0f }, 12);
    REQUIRE (high.hi == (float) kVocalHigh);
    REQUIRE (high.hi - high.lo == 22.0f);
}

TEST_CASE ("highway range: widening never escapes the band", "[highway]")
{
    using rbhighway::widenedRange;
    for (int lo = kVocalLow; lo <= kVocalHigh; lo += 3)
        for (int hi = lo + 1; hi <= kVocalHigh; hi += 5)
            for (const int extra : { 12, 24 })
            {
                const auto r = widenedRange ({ (float) lo, (float) hi }, extra);
                INFO (lo << ".." << hi << " + " << extra);
                REQUIRE (r.lo >= (float) kVocalLow);
                REQUIRE (r.hi <= (float) kVocalHigh);
                REQUIRE (r.hi > r.lo);
                // Either all the room fits, or the result is the whole band.
                const bool fits = r.hi - r.lo == (float) (hi - lo + extra);
                const bool band = r.lo == (float) kVocalLow && r.hi == (float) kVocalHigh;
                REQUIRE ((fits || band));
            }
}

// ─── Lane labels - Settings > Pitch labels > Every lane ──────────────────────

namespace
{
    std::vector<int> labelsFor (int lo, int hi, float laneH)
    {
        std::vector<int> out;
        rbhighway::laneLabels (lo, hi, laneH, 12.0f, out);
        return out;
    }
}

TEST_CASE ("highway labels: the step is the smallest that fits", "[highway]")
{
    using rbhighway::labelStep;
    REQUIRE (labelStep (20.0f, 12.0f) == 1);
    REQUIRE (labelStep (8.0f,  12.0f) == 2);
    REQUIRE (labelStep (5.0f,  12.0f) == 3);
    REQUIRE (labelStep (3.5f,  12.0f) == 4);
    REQUIRE (labelStep (2.5f,  12.0f) == 6);
    REQUIRE (labelStep (1.1f,  12.0f) == 12);
    REQUIRE (labelStep (0.5f,  12.0f) == 12);   // nothing fits: the coarsest still draws
}

TEST_CASE ("highway labels: every lane when they fit, counted from C when they do not",
           "[highway]")
{
    REQUIRE (labelsFor (48, 60, 20.0f).size() == 13);

    // Every 2nd lane from C (48): C D E F# G# A# C, the ends already among them.
    REQUIRE (labelsFor (48, 60, 8.0f) == std::vector<int> { 48, 50, 52, 54, 56, 58, 60 });

    // Every 3rd from C: an end one or two lanes from a label (8-10 px) is left off.
    REQUIRE (labelsFor (49, 61, 5.0f) == std::vector<int> { 51, 54, 57, 60 });

    // Every 6th: C and F#. The low end is five lanes (12.5 px) from F#, so it fits and is
    // labelled as Ends only would label it.
    REQUIRE (labelsFor (37, 60, 2.5f) == std::vector<int> { 37, 42, 48, 54, 60 });
}

TEST_CASE ("highway labels: never closer than a label, and the C's always shown", "[highway]")
{
    for (const float laneH : { 1.0f, 1.5f, 2.0f, 3.0f, 4.5f, 7.0f, 9.0f, 13.0f, 20.0f })
        for (int lo = kVocalLow; lo <= 72; lo += 5)
            for (int hi = lo + 12; hi <= kVocalHigh; hi += 7)
            {
                INFO ("lanes " << lo << ".." << hi << " at " << laneH << " px");
                const auto labels = labelsFor (lo, hi, laneH);
                REQUIRE_FALSE (labels.empty());

                for (std::size_t i = 0; i < labels.size(); ++i)
                {
                    REQUIRE (labels[i] >= lo);
                    REQUIRE (labels[i] <= hi);
                    if (i > 0)
                        REQUIRE ((float) (labels[i] - labels[i - 1]) * laneH >= 12.0f);
                }

                for (int p = lo; p <= hi; ++p)
                    if (p % 12 == 0)
                        REQUIRE (std::find (labels.begin(), labels.end(), p) != labels.end());
            }
}

TEST_CASE ("highway shading: the sharp lanes are a piano's black keys", "[highway]")
{
    // C C# D D# E F F# G G# A A# B
    const bool sharp[12] { false, true, false, true, false, false, true, false, true, false, true, false };
    for (int p = kVocalLow; p <= kVocalHigh; ++p)
    {
        INFO ("pitch " << p);
        REQUIRE (rbhighway::isSharpLane (p) == sharp[p % 12]);
    }
    REQUIRE (rbhighway::isSharpLane (-11));   // C#-1, if a stray pitch ever goes below 0
}

TEST_CASE ("highway shading: the three Lane shading modes", "[highway]")
{
    using rbhighway::LaneShading;
    using rbhighway::isShadedLane;

    for (int p = kVocalLow; p <= kVocalHigh; ++p)
    {
        INFO ("pitch " << p);
        REQUIRE_FALSE (isShadedLane (p, LaneShading::Off));
        REQUIRE (isShadedLane (p, LaneShading::PianoKeys) == rbhighway::isSharpLane (p));

        // Every other lane: neighbours always differ, C is never shaded, and the pattern
        // repeats each octave (12 is even).
        REQUIRE (isShadedLane (p, LaneShading::EveryOther) != isShadedLane (p + 1, LaneShading::EveryOther));
        REQUIRE (isShadedLane (p, LaneShading::EveryOther) == isShadedLane (p + 12, LaneShading::EveryOther));
        if (p % 12 == 0)
            REQUIRE_FALSE (isShadedLane (p, LaneShading::EveryOther));
    }
    REQUIRE (isShadedLane (61, LaneShading::EveryOther));   // C#3: the C / C# comparison
}
