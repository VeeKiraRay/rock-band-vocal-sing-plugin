#pragma once
#include <cstddef>

// Two channels into the one the pitch detector and the spectrogram hear. One rule for every
// path - a played pass (processBlock) and the offline reads (rbstem::AudioReader: Stem readout,
// Analyse stem, the spectrogram and so the chart check) - so a sweep and a played pass of the
// same stereo stem hear the same audio.
//
// The rule, decided once per block: the average of left and right, unless one channel is
// digital silence for the whole block, in which case the other alone.
//   - A stereo stem: both sides count, so a voice panned to one side is heard. A centred
//     voice keeps its level (the average of two equal channels is that channel, exactly), and
//     what differs between the sides - stereo reverb, a panned backing vocal - comes in quieter.
//   - Audio on one channel only - a mic REAPER may deliver on the left alone, or a take panned
//     hard to one side - is taken at full level rather than halved, which would in effect make
//     the Mic gate 6 dB stricter.
//   - Mono audio on both channels gives back exactly the samples it had, so mono results are
//     bit-identical to reading one channel.
// Header-only and JUCE-free; tests/StereoMixTests.cpp.
namespace rbmix
{

enum class Pick { Left, Right, Average };

// True when every one of n samples, `stride` apart, is exactly zero.
template <typename T>
inline bool isSilent (const T* x, int n, std::ptrdiff_t stride = 1) noexcept
{
    for (int i = 0; i < n; ++i)
        if (x[(std::ptrdiff_t) i * stride] != T (0))
            return false;
    return true;
}

// Which of the two to hear over a block of n samples. right == nullptr: a single channel.
// Both channels may sit in one interleaved buffer: pass stride 2.
template <typename T>
inline Pick pick (const T* left, const T* right, int n, std::ptrdiff_t stride = 1) noexcept
{
    if (right == nullptr || isSilent (right, n, stride))
        return Pick::Left;
    if (isSilent (left, n, stride))
        return Pick::Right;
    return Pick::Average;
}

template <typename T>
inline T sample (Pick p, T left, T right) noexcept
{
    switch (p)
    {
        case Pick::Left:    return left;
        case Pick::Right:   return right;
        case Pick::Average: return (left + right) * T (0.5);
    }
    return left;
}

} // namespace rbmix
