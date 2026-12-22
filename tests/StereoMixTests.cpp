#include "StereoMix.h"
#include <catch2/catch_test_macros.hpp>
#include <vector>

// rbmix:: - the one rule by which every path turns two channels into the one the detector and
// the spectrogram hear. The load-bearing cases: mono audio comes back bit-identical (so mono
// results did not change when the mix arrived), and one channel alone keeps its full level.

using rbmix::Pick;

TEST_CASE ("stereo mix: which channel a block is heard from", "[stereo]")
{
    const std::vector<float> voice  { 0.25f, -0.5f, 0.75f, -1.0f };
    const std::vector<float> other  { 0.5f, 0.5f, -0.25f, 0.0f };
    const std::vector<float> silent (4, 0.0f);

    REQUIRE (rbmix::pick (voice.data(), other.data(), 4) == Pick::Average);
    REQUIRE (rbmix::pick (voice.data(), silent.data(), 4) == Pick::Left);    // left alone
    REQUIRE (rbmix::pick (silent.data(), voice.data(), 4) == Pick::Right);   // right alone
    REQUIRE (rbmix::pick (voice.data(), static_cast<const float*> (nullptr), 4) == Pick::Left);
    REQUIRE (rbmix::pick (silent.data(), silent.data(), 4) == Pick::Left);   // all zero either way

    // One non-zero sample anywhere is enough to count as sound.
    std::vector<float> lastOnly (4, 0.0f);
    lastOnly[3] = 1e-30f;
    REQUIRE (rbmix::pick (voice.data(), lastOnly.data(), 4) == Pick::Average);
}

TEST_CASE ("stereo mix: mono audio comes back exactly", "[stereo]")
{
    // The same samples on both channels average back to themselves, bit for bit, so a mono
    // stem or a centred mic reads as it did when only the left channel was read.
    const std::vector<float> x { 0.1f, -0.3333333f, 0.7f, 1e-7f, -0.999f };
    const Pick p = rbmix::pick (x.data(), x.data(), (int) x.size());
    REQUIRE (p == Pick::Average);
    for (float v : x)
        REQUIRE (rbmix::sample (p, v, v) == v);
}

TEST_CASE ("stereo mix: samples", "[stereo]")
{
    REQUIRE (rbmix::sample (Pick::Left,    0.5f, 0.25f) == 0.5f);
    REQUIRE (rbmix::sample (Pick::Right,   0.5f, 0.25f) == 0.25f);
    REQUIRE (rbmix::sample (Pick::Average, 0.5f, 0.25f) == 0.375f);
    // A voice on one side and its opposite on the other cancel: an average, not a guess.
    REQUIRE (rbmix::sample (Pick::Average, 0.5f, -0.5f) == 0.0f);
}

TEST_CASE ("stereo mix: interleaved channels", "[stereo]")
{
    // The offline reader asks REAPER for two channels in one buffer: left, right, left, ...
    const std::vector<double> rightOnly { 0.0, 0.5, 0.0, -0.5, 0.0, 0.25 };
    REQUIRE (rbmix::pick (rightOnly.data(), rightOnly.data() + 1, 3, 2) == Pick::Right);

    const std::vector<double> both { 0.5, 0.25, -0.5, -0.25, 1.0, 0.0 };
    const Pick p = rbmix::pick (both.data(), both.data() + 1, 3, 2);
    REQUIRE (p == Pick::Average);
    REQUIRE (rbmix::sample (p, both[4], both[5]) == 0.5);
}
