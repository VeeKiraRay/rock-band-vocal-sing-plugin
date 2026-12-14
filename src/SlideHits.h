#pragma once

// Slide-connector scoring rule. Pure and JUCE-free so it is unit-tested directly
// (tests/SlideHitsTests.cpp).
//
// A slide is charted as two ordinary notes: a note, then a "+" note at the target pitch.
// The highway draws a diagonal across the time *between* them, from the end of the first
// to the start of the "+" note. No MIDI note covers that gap, so the per-note scoring never
// looks at it. This rule scores the gap against a straight line from the first pitch to the
// second, which is the line the diagonal draws.

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace rbslide
{

// The gap a slide connector spans: [start, end) in chart time, target pitch moving
// linearly from p0 (the note before) to p1 (the "+" note).
struct Gap
{
    double start { 0.0 };
    double end   { 0.0 };
    float  p0    { 0.0f };
    float  p1    { 0.0f };
};

// How far behind the audio the detected pitch runs while the pitch is moving: the
// measured legato-step latency is ~2.5 hops (27-29 ms) - the analysis window still holds
// the old pitch and the 3-tap median adds a hop. On a slide that lag is a pitch error of
// slope x lag, which on a steep slide exceeds the whole tolerance even for a flawless
// glide (50 st/s x 28 ms = 1.4 st). Applies to a live voice and to recorded audio alike.
//
// Deliberately set below the measured lag and capped: tuned by ear on a real song, where
// 30 ms uncapped made steep slides too generous. Beyond ~40 st/s the cap stops adding
// slack, so a very steep slide is partly on the charter to make singable. Not every slide
// has to go gold. At the default +/-50 cents: 4 st over 200 ms -> +/-90, 5 st over
// 100 ms -> +/-130.
inline constexpr double kDetectLagSec       = 0.02;
inline constexpr double kMaxLagAllowanceSt  = 0.8;

// Target pitch at time t (not clamped — callers stay inside the gap).
inline double targetAt (const Gap& g, double t) noexcept
{
    const double len = g.end - g.start;
    if (len <= 0.0)
        return (double) g.p1;
    return (double) g.p0 + ((double) g.p1 - (double) g.p0) * (t - g.start) / len;
}

// The part of [segStart, segEnd) inside the gap where a constant sung pitch lies within
// +/- tolSemis of the moving target. One hop interval holds one sung pitch and the target
// is linear, so the answer is exactly one interval (or none) — no sampling needed.
// sung < 0 means unvoiced, which never hits.
//
// lagSec widens the band by |slope| x lagSec, at most maxExtraSt semitones, i.e. a pitch
// also counts if it matches the line anywhere within lagSec of that moment (symmetric, so
// a singer slightly early is treated the same as the detector running late). That offsets
// the detector lag where it matters: a gentle slide stays almost as strict as a flat note,
// a steep one gets slack up to the cap. A flat gap is unaffected.
inline std::optional<std::pair<double, double>>
    hitInterval (const Gap& g, double segStart, double segEnd, float sung, float tolSemis,
                 double lagSec = 0.0, double maxExtraSt = 1.0e9) noexcept
{
    if (sung < 0.0f || g.end <= g.start)
        return std::nullopt;

    double lo = std::max (segStart, g.start);
    double hi = std::min (segEnd,   g.end);
    if (hi <= lo)
        return std::nullopt;

    const double len   = g.end - g.start;
    const double slope = ((double) g.p1 - (double) g.p0) / len;   // semitones per second
    const double s     = (double) sung;
    const double tol   = (double) tolSemis
                       + std::min (std::abs (slope) * std::max (0.0, lagSec),
                                   std::max (0.0, maxExtraSt));

    if (slope == 0.0)
    {
        if (std::abs (s - (double) g.p0) > tol)
            return std::nullopt;
        return std::make_pair (lo, hi);
    }

    // target(t) = p0 + slope * (t - start); solve target(t) = s -/+ tol for t.
    const double ta = g.start + (s - tol - (double) g.p0) / slope;
    const double tb = g.start + (s + tol - (double) g.p0) / slope;
    lo = std::max (lo, std::min (ta, tb));
    hi = std::min (hi, std::max (ta, tb));
    if (hi <= lo)
        return std::nullopt;
    return std::make_pair (lo, hi);
}

} // namespace rbslide
