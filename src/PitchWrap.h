#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <vector>

// Octave wrapping of a detected pitch into a chart's range, shared by the highway's
// arrowhead, the stats band's traffic light and note-hit scoring.

// Pitch-class-aware wrap: maps an out-of-range MIDI note back into [minP, maxP].
// Cycles through in-range chart notes that share the same pitch class (by octave index),
// so C4 maps to C2 and C5 maps to C3 when both C2 and C3 are in the chart - matching
// the "same note name in the next octave" intuition. Falls back to a raw modular-semitone
// wrap if no same-pitch-class note exists in the visible range. The candidate pool is
// precomputed at chart load (getPitchClassCandidates); the [minP, maxP] clip must stay
// per-call because the two callers pass different ranges (the arrowhead uses the
// animated section range, the traffic light the whole chart range).
inline int wrapPitchIntoRange (int P, int minP, int maxP,
                                const std::array<std::vector<int>, 12>& candsByPc)
{
    const int pc = ((P % 12) + 12) % 12;

    const auto& all = candsByPc[(size_t) pc];
    const auto  lo  = std::lower_bound (all.begin(), all.end(), minP);
    const auto  hi  = std::upper_bound (lo, all.end(), maxP);

    if (lo != hi)
    {
        const int N    = (int) (hi - lo);
        const int base = *lo;
        const int idx  = (((P - base) / 12) % N + N) % N;
        return *(lo + idx);
    }

    // Fallback: modular semitone wrap
    const int range  = maxP - minP + 1;
    const int offset = (((P - minP) % range) + range) % range;
    return minP + offset;
}

// Fractional scoring pitch shared by the traffic light and note-hit tracking: the
// detected pitch octave-wrapped into [minP, maxP] with the sub-semitone offset carried
// across the wrap. Passes through unchanged when wrapping is off, the rounded note is
// already in range, or nothing is detected (negative input).
inline float scoringPitchFor (float midiF, bool octaveWrap, int minP, int maxP,
                              const std::array<std::vector<int>, 12>& candsByPc)
{
    if (midiF < 0.0f || ! octaveWrap)
        return midiF;

    const int rounded = juce::jlimit (0, 127, juce::roundToInt (midiF));
    if (rounded >= minP && rounded <= maxP)
        return midiF;

    return (float) wrapPitchIntoRange (rounded, minP, maxP, candsByPc)
         + (midiF - (float) rounded);
}
