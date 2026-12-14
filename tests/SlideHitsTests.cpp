#include "SlideHits.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

// rbslide::hitInterval: scoring the gap a slide connector spans against the straight line
// it draws. Pure, so no editor is needed.

using rbslide::Gap;
using rbslide::hitInterval;
using Catch::Matchers::WithinAbs;

TEST_CASE ("slide hits: a rising slide is hit only where the line passes the sung pitch",
           "[slide]")
{
    // 60 -> 64 over 1 s = 4 st/s. Sung 62 +/- 0.5 st matches the line between 61.5 and 62.5,
    // i.e. t in [0.375, 0.625].
    const Gap g { 10.0, 11.0, 60.0f, 64.0f };
    const auto r = hitInterval (g, 10.0, 11.0, 62.0f, 0.5f);
    REQUIRE (r.has_value());
    REQUIRE_THAT (r->first,  WithinAbs (10.375, 1e-9));
    REQUIRE_THAT (r->second, WithinAbs (10.625, 1e-9));
}

TEST_CASE ("slide hits: a falling slide gives the same interval, mirrored", "[slide]")
{
    const Gap g { 10.0, 11.0, 64.0f, 60.0f };
    const auto r = hitInterval (g, 10.0, 11.0, 63.0f, 0.5f);   // line at 63.5..62.5
    REQUIRE (r.has_value());
    REQUIRE_THAT (r->first,  WithinAbs (10.125, 1e-9));
    REQUIRE_THAT (r->second, WithinAbs (10.375, 1e-9));
}

TEST_CASE ("slide hits: the result is clipped to the hop interval and to the gap", "[slide]")
{
    const Gap g { 10.0, 11.0, 60.0f, 64.0f };

    // Hop interval covers only part of the matching stretch.
    const auto part = hitInterval (g, 10.5, 10.6, 62.0f, 0.5f);
    REQUIRE (part.has_value());
    REQUIRE_THAT (part->first,  WithinAbs (10.5, 1e-9));
    REQUIRE_THAT (part->second, WithinAbs (10.6, 1e-9));

    // Hop interval straddles the gap's end: nothing scored past it.
    const auto tail = hitInterval (g, 10.95, 11.2, 64.0f, 0.5f);
    REQUIRE (tail.has_value());
    REQUIRE_THAT (tail->second, WithinAbs (11.0, 1e-9));

    // Entirely outside the gap.
    REQUIRE_FALSE (hitInterval (g, 11.0, 11.1, 64.0f, 0.5f).has_value());
    REQUIRE_FALSE (hitInterval (g,  9.8, 10.0, 60.0f, 0.5f).has_value());
}

TEST_CASE ("slide hits: a flat gap is all or nothing", "[slide]")
{
    const Gap g { 0.0, 0.2, 62.0f, 62.0f };
    const auto on = hitInterval (g, 0.05, 0.1, 62.3f, 0.5f);
    REQUIRE (on.has_value());
    REQUIRE_THAT (on->first,  WithinAbs (0.05, 1e-9));
    REQUIRE_THAT (on->second, WithinAbs (0.1,  1e-9));
    REQUIRE_FALSE (hitInterval (g, 0.05, 0.1, 62.6f, 0.5f).has_value());
}

TEST_CASE ("slide hits: off the line, unvoiced and zero-length gaps never hit", "[slide]")
{
    const Gap g { 10.0, 11.0, 60.0f, 64.0f };
    REQUIRE_FALSE (hitInterval (g, 10.0, 11.0, 66.0f, 0.5f).has_value());   // above the slide
    REQUIRE_FALSE (hitInterval (g, 10.0, 11.0, -1.0f, 0.5f).has_value());   // unvoiced

    const Gap none { 10.0, 10.0, 60.0f, 64.0f };   // notes butt: the diagonal has no width
    REQUIRE_FALSE (hitInterval (none, 9.9, 10.1, 62.0f, 0.5f).has_value());
}

TEST_CASE ("slide hits: the lag allowance rescues a steep slide the detector trails",
           "[slide]")
{
    // 60 -> 65 over 100 ms = 50 st/s. A glide detected 20 ms late reads target(t - 0.02):
    // at t = 10.05 that is 61.5 against a line at 62.5, 1.0 st off. The allowance there is
    // capped at 0.8, so the band is +/-1.3.
    const Gap g { 10.0, 10.1, 60.0f, 65.0f };
    const float detected = 60.0f + 50.0f * (0.05f - 0.02f);

    REQUIRE_FALSE (hitInterval (g, 10.05, 10.06, detected, 0.5f).has_value());
    REQUIRE (hitInterval (g, 10.05, 10.06, detected, 0.5f,
                          rbslide::kDetectLagSec, rbslide::kMaxLagAllowanceSt).has_value());
}

TEST_CASE ("slide hits: the allowance stops growing past the cap", "[slide]")
{
    // 60 -> 70 over 100 ms = 100 st/s: uncapped the allowance would be 2.0 st; capped it
    // is 0.8, so a pitch 1.5 st off the line misses. Line at t = 10.05 is 65.
    const Gap g { 10.0, 10.1, 60.0f, 70.0f };
    REQUIRE (hitInterval (g, 10.05, 10.051, 63.5f, 0.5f,
                          rbslide::kDetectLagSec).has_value());
    REQUIRE_FALSE (hitInterval (g, 10.05, 10.051, 63.5f, 0.5f,
                                rbslide::kDetectLagSec,
                                rbslide::kMaxLagAllowanceSt).has_value());
}

TEST_CASE ("slide hits: the lag allowance barely loosens a gentle slide", "[slide]")
{
    // 2 st over 400 ms = 5 st/s: the allowance adds 0.1 st, so a pitch 0.7 st off the
    // line still misses at +/- 0.5.
    const Gap g { 0.0, 0.4, 60.0f, 62.0f };
    REQUIRE_FALSE (hitInterval (g, 0.2, 0.21, 61.7f, 0.5f,
                                rbslide::kDetectLagSec,
                                rbslide::kMaxLagAllowanceSt).has_value());

    // And a flat gap is unaffected.
    const Gap flat { 0.0, 0.2, 62.0f, 62.0f };
    REQUIRE_FALSE (hitInterval (flat, 0.05, 0.1, 62.6f, 0.5f,
                                rbslide::kDetectLagSec,
                                rbslide::kMaxLagAllowanceSt).has_value());
}
