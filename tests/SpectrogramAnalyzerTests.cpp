#include "SpectrogramAnalyzer.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <chrono>
#include <functional>
#include <utility>

// rbspec::Analyzer and rbspec::Cache — the spectrogram overlay's analysis side.
//
// The analyzer is driven with synthesized audio at the read rate, indexed by integer sample
// so window edges are exact. The cache is driven through a fake REAPER API that synthesizes
// audio for whatever project time it is asked for, which is what pins the read offsets:
// if a block read the wrong stretch, a burst's edges would land in the wrong columns.

using namespace rbspec;
using Catch::Approx;

namespace
{
    constexpr double kTwoPi = 6.283185307179586;

    // A signal as a function of sample index at kReadRate.
    using Signal = std::function<float (std::int64_t)>;

    Signal sine (double hz, float amp, std::int64_t from = INT64_MIN, std::int64_t to = INT64_MAX)
    {
        return [=] (std::int64_t n)
        {
            if (n < from || n >= to)
                return 0.0f;
            return amp * (float) std::sin (kTwoPi * hz * (double) n / kReadRate);
        };
    }

    // The column whose window is centred on sample `centre`.
    std::vector<std::uint8_t> columnAt (Analyzer& a, const Signal& s, std::int64_t centre)
    {
        const int win = a.windowSize();
        std::vector<float> buf ((std::size_t) win);
        for (int i = 0; i < win; ++i)
            buf[(std::size_t) i] = s (centre - win / 2 + i);

        std::vector<std::uint8_t> rows ((std::size_t) kNumRows);
        a.analyseColumn (buf.data(), rows.data());
        return rows;
    }

    int rowOf (double midi) { return (int) std::lround (rowForPitch (midi)); }

    int brightestRow (const std::vector<std::uint8_t>& rows)
    {
        return (int) (std::max_element (rows.begin(), rows.end()) - rows.begin());
    }

    bool allFloor (const std::uint8_t* rows)
    {
        for (int r = 0; r < kNumRows; ++r)
            if (rows[r] != 0)
                return false;
        return true;
    }

    const Resolution kAllPresets[] { Resolution::NoteTiming, Resolution::Balanced,
                                     Resolution::PitchHarmonies };
}

TEST_CASE ("spectrogram analyzer: a sine lands on its lane at the right level",
           "[spectrogram][analyzer]")
{
    Analyzer a;
    for (const auto preset : kAllPresets)
    {
        a.prepare (preset);
        INFO ("window " << a.windowSize());

        const auto rows = columnAt (a, sine (220.0, 0.5f), 40000);
        REQUIRE (std::abs (brightestRow (rows) - rowOf (57.0)) <= 1);

        // Amplitude 0.5 is -6.02 dB, and the normalisation must hold at every window length,
        // or switching preset would change the picture's brightness.
        REQUIRE (dequantiseDb (rows[(std::size_t) brightestRow (rows)]) == Approx (-6.02).margin (1.0));
    }
}

TEST_CASE ("spectrogram analyzer: a sine and its octave are two lines 12 lanes apart",
           "[spectrogram][analyzer]")
{
    Analyzer a;
    const Signal both = [s1 = sine (220.0, 0.3f), s2 = sine (440.0, 0.3f)] (std::int64_t n)
                        { return s1 (n) + s2 (n); };

    for (const auto preset : kAllPresets)
    {
        a.prepare (preset);
        INFO ("window " << a.windowSize());

        const auto rows = columnAt (a, both, 40000);
        const float low  = dequantiseDb (rows[(std::size_t) rowOf (57.0)]);
        const float high = dequantiseDb (rows[(std::size_t) rowOf (69.0)]);
        const float mid  = dequantiseDb (rows[(std::size_t) rowOf (63.0)]);   // between them

        REQUIRE (low  == Approx (high).margin (1.0));
        REQUIRE (low  - mid > 25.0f);
        REQUIRE (high - mid > 25.0f);
    }
}

TEST_CASE ("spectrogram analyzer: silence reads as the floor", "[spectrogram][analyzer]")
{
    Analyzer a;
    const auto rows = columnAt (a, [] (std::int64_t) { return 0.0f; }, 40000);
    REQUIRE (allFloor (rows.data()));
}

TEST_CASE ("spectrogram analyzer: a burst's edges land within half a window",
           "[spectrogram][analyzer]")
{
    // A 220 Hz burst over samples [8000, 12000): project 1.0 s to 1.5 s. A column sees the
    // burst exactly when its window overlaps it, so the picture can only smear an edge by
    // half a window each way — the time resolution the preset trades away.
    const std::int64_t on = 8000, off = 12000;
    const Signal burst = sine (220.0, 0.5f, on, off);

    Analyzer a;
    for (const auto preset : kAllPresets)
    {
        a.prepare (preset);
        const int half = a.windowSize() / 2;
        INFO ("window " << a.windowSize());

        const auto steady = columnAt (a, burst, (on + off) / 2);
        const float level = dequantiseDb (steady[(std::size_t) rowOf (57.0)]);

        for (std::int64_t c = 0; c * kHopSamples < 16000; ++c)
        {
            const std::int64_t centre = c * kHopSamples;
            const std::int64_t first  = centre - half;                        // window's first sample
            const std::int64_t last   = centre - half + a.windowSize() - 1;   // and last
            const auto rows = columnAt (a, burst, centre);
            INFO ("column centred on sample " << centre);

            if (last < on || first >= off)
                REQUIRE (allFloor (rows.data()));
            else if (first >= on && last < off)
                REQUIRE (dequantiseDb (rows[(std::size_t) rowOf (57.0)]) == Approx (level).margin (1.0));
        }
    }
}

// ─── Cache, through a fake REAPER ────────────────────────────────────────────

namespace
{
    namespace fake
    {
        int    accessorObject = 0;
        double itemStart      = 0.0;    // the accessor's bounds
        double itemEnd        = 5.0;
        bool   stateChanged   = false;
        int    readCount      = 0;
        // Audio by project time; a 220 Hz sine across the whole item by default.
        std::function<double (double)> audio;

        void reset (double start, double end)
        {
            itemStart = start; itemEnd = end; stateChanged = false; readCount = 0;
            audio = [] (double t) { return 0.5 * std::sin (kTwoPi * 220.0 * t); };
        }

        void*  create    (void*) { return &accessorObject; }
        void   destroy   (void*) {}
        double startTime (void*) { return itemStart; }
        double endTime   (void*) { return itemEnd; }
        // Like REAPER: a change is reported once, by the validate call that takes it in.
        bool   validate  (void*) { return std::exchange (stateChanged, false); }

        int samples (void*, int rate, int, double startSec, int numSamples, double* buffer)
        {
            ++readCount;
            bool any = false;
            for (int i = 0; i < numSamples; ++i)
            {
                const double t = startSec + (double) i / rate;
                if (t >= itemStart && t < itemEnd)
                {
                    buffer[i] = audio (t);
                    any = true;
                }
            }
            return any ? 1 : 0;   // like REAPER: untouched buffer for a range with no audio
        }
    }

    ReaperApi fakeApi()
    {
        ReaperApi api;
        api.CreateTrackAudioAccessor   = &fake::create;
        api.DestroyAudioAccessor       = &fake::destroy;
        api.GetAudioAccessorSamples    = &fake::samples;
        api.GetAudioAccessorStartTime  = &fake::startTime;
        api.GetAudioAccessorEndTime    = &fake::endTime;
        api.AudioAccessorValidateState = &fake::validate;
        return api;
    }

    int trackA = 0, trackB = 0;

    // One block is kColumnsPerBlock columns, so this many builds exactly n blocks.
    constexpr int blocks (int n) { return n * kColumnsPerBlock; }

    constexpr double kNoBudgetLimit = 60.0;

    const std::uint8_t* column (const Cache& c, int block, int col)
    {
        const auto* b = c.block (block);
        return b != nullptr ? b + (std::size_t) col * kNumRows : nullptr;
    }

    int brightestRow (const std::uint8_t* rows)
    {
        return (int) (std::max_element (rows, rows + kNumRows) - rows);
    }
}

TEST_CASE ("spectrogram cache: the span follows the track's audio", "[spectrogram][cache]")
{
    const ReaperApi api = fakeApi();

    SECTION ("accessor bounds")
    {
        fake::reset (1.5, 9.0);
        Cache c;
        REQUIRE (c.attach (api, &trackA));
        REQUIRE (c.validate (-1.0));
        REQUIRE (c.song().first == 1);
        REQUIRE (c.song().last  == 8);     // 9.0 itself is exclusive
        REQUIRE (c.totalBlocks() == 8);
        REQUIRE (c.readyBlocks() == 0);
        REQUIRE_FALSE (c.complete());
    }

    SECTION ("an explicit [end] marker clamps it")
    {
        fake::reset (0.0, 200.0);
        Cache c;
        c.attach (api, &trackA);
        c.validate (120.0);
        REQUIRE (c.song().last == 119);
    }

    SECTION ("a stray clip far down the timeline is capped")
    {
        fake::reset (2.0, 4000.0);
        Cache c;
        c.attach (api, &trackA);
        c.validate (-1.0);
        REQUIRE (c.song().first == 2);
        REQUIRE (c.song().last  == 2 + (int) Cache::kMaxSpanSec - 1);
    }

    SECTION ("no audio, no span, nothing to do")
    {
        fake::reset (0.0, 0.0);
        Cache c;
        c.attach (api, &trackA);
        c.validate (-1.0);
        REQUIRE (c.totalBlocks() == 0);
        REQUIRE (c.complete());
        REQUIRE (c.build ({}, 0.0, kNoBudgetLimit) == 0);
    }

    SECTION ("not attached: nothing to validate or build")
    {
        Cache c;
        REQUIRE_FALSE (c.validate (-1.0));
        REQUIRE (c.build ({}, 0.0, kNoBudgetLimit) == 0);
        REQUIRE_FALSE (c.attach (ReaperApi{}, &trackA));    // no accessor API
        REQUIRE_FALSE (c.attach (api, nullptr));             // no track
    }
}

TEST_CASE ("spectrogram cache: builds the whole song, one read per block",
           "[spectrogram][cache]")
{
    fake::reset (0.0, 5.0);
    const ReaperApi api = fakeApi();
    Cache c;
    c.attach (api, &trackA);
    c.validate (-1.0);

    REQUIRE (c.build ({ 0, 1 }, 0.5, kNoBudgetLimit) == blocks (5));
    REQUIRE (c.complete());
    REQUIRE (c.percentReady() == 100);
    REQUIRE (fake::readCount == 5);

    // Every column of the item's interior carries the sine on its lane.
    for (int k = 0; k < 5; ++k)
        for (int col = 0; col < kColumnsPerBlock; col += 37)
        {
            if (k == 0 && col < 32)
                continue;   // the first windows straddle the item start
            INFO ("block " << k << ", column " << col);
            REQUIRE (std::abs (brightestRow (column (c, k, col)) - rowOf (57.0)) <= 1);
        }

    // Done means done: no more work, no more reads.
    REQUIRE (c.build ({ 0, 1 }, 0.5, kNoBudgetLimit) == 0);
    REQUIRE (fake::readCount == 5);
}

TEST_CASE ("spectrogram cache: block reads are centred on their columns",
           "[spectrogram][cache]")
{
    // A burst from 2.0 s to 2.5 s. Column c of block k is centred at k + c * 5 ms, so with
    // the reads aligned, the columns whose windows miss the burst are exactly floor and
    // those wholly inside it are not. Misaligned by even a hop, the edges would move.
    fake::reset (0.0, 4.0);
    fake::audio = [] (double t) { return (t >= 2.0 && t < 2.5) ? 0.5 * std::sin (kTwoPi * 220.0 * t) : 0.0; };

    const ReaperApi api = fakeApi();
    Cache c;
    c.setResolution (Resolution::NoteTiming);    // 512 samples: half a window is 32 ms
    c.attach (api, &trackA);
    c.validate (-1.0);
    c.build ({}, 0.0, kNoBudgetLimit);
    REQUIRE (c.complete());

    const double half = 0.5 * windowLength (Resolution::NoteTiming) / kReadRate;
    for (int col = 0; col < kColumnsPerBlock; ++col)
    {
        const double t     = 2.0 + col * kHopSec;
        const auto*  rows  = column (c, 2, col);
        INFO ("column at " << t << " s");
        if (t + half <= 2.5 - 1.0 / kReadRate && t - half >= 2.0)
            REQUIRE (std::abs (brightestRow (rows) - rowOf (57.0)) <= 1);
        else if (t - half >= 2.5)
            REQUIRE (allFloor (rows));
    }

    // And the columns of block 1 whose windows end before 2.0 s are floor.
    for (int col = 0; col < kColumnsPerBlock; ++col)
        if (1.0 + col * kHopSec + half < 2.0)
            REQUIRE (allFloor (column (c, 1, col)));
}

TEST_CASE ("spectrogram cache: on-screen first, column by column", "[spectrogram][cache]")
{
    fake::reset (0.0, 10.0);
    const ReaperApi api = fakeApi();
    Cache c;
    c.attach (api, &trackA);
    c.validate (-1.0);

    SECTION ("the playhead's block comes first")
    {
        REQUIRE (c.build ({ 3, 6 }, 4.5, kNoBudgetLimit, blocks (1)) == blocks (1));
        REQUIRE (c.readyBlocks() == 1);
        REQUIRE (c.block (4) != nullptr);
    }

    SECTION ("a block is carried across calls, and finished before the next is chosen")
    {
        const auto v0 = c.version();
        c.build ({ 1, 3 }, 2.5, kNoBudgetLimit, 50);
        REQUIRE (c.readyBlocks() == 0);           // a part-built block is not shown
        REQUIRE (c.block (2) == nullptr);
        REQUIRE (c.version() == v0);              // nothing for a reader to notice yet

        // The playhead jumps to block 7 meanwhile; block 2 is finished first, in one read.
        c.build ({ 6, 8 }, 7.5, kNoBudgetLimit, kColumnsPerBlock - 50);
        REQUIRE (c.readyBlocks() == 1);
        REQUIRE (c.block (2) != nullptr);
        REQUIRE (c.block (7) == nullptr);
        REQUIRE (fake::readCount == 1);
        REQUIRE (c.version() != v0);

        c.build ({ 6, 8 }, 7.5, kNoBudgetLimit, blocks (1));
        REQUIRE (c.block (7) != nullptr);
    }

    SECTION ("a zero budget still makes progress")
    {
        // One column per call at worst, so a starved frame never stalls the build forever.
        REQUIRE (c.build ({ 0, 2 }, 0.0, 0.0) >= 1);
    }
}

TEST_CASE ("spectrogram cache: invalidation", "[spectrogram][cache]")
{
    fake::reset (0.0, 6.0);
    const ReaperApi api = fakeApi();
    Cache c;
    c.attach (api, &trackA);
    c.validate (-1.0);
    c.build ({}, 0.0, kNoBudgetLimit);
    REQUIRE (c.complete());

    SECTION ("a media edit marks it stale and keeps every block")
    {
        fake::stateChanged = true;
        const auto v = c.version();
        REQUIRE (c.validate (-1.0));
        REQUIRE (c.isStale());
        REQUIRE (c.complete());
        REQUIRE (c.block (0) != nullptr);
        REQUIRE (c.version() != v);
    }

    SECTION ("a stale cache stays stale, builds nothing and keeps its span")
    {
        fake::stateChanged = true;
        fake::itemEnd      = 8.0;          // the edit also extended the item
        REQUIRE (c.validate (-1.0));
        const auto v = c.version();

        fake::stateChanged = true;         // another edit in the same burst
        REQUIRE_FALSE (c.validate (-1.0));
        REQUIRE_FALSE (c.validate (4.0));  // nor does an [end] marker move it
        REQUIRE (c.isStale());
        REQUIRE (c.totalBlocks() == 6);
        REQUIRE (c.build ({}, 0.0, kNoBudgetLimit) == 0);
        REQUIRE (c.version() == v);
    }

    SECTION ("regenerate rebuilds from the audio as it is now")
    {
        fake::stateChanged = true;
        fake::itemEnd      = 8.0;
        fake::audio = [] (double t) { return 0.5 * std::sin (kTwoPi * 440.0 * t); };
        c.validate (-1.0);

        c.regenerate (-1.0);
        REQUIRE_FALSE (c.isStale());
        REQUIRE (c.readyBlocks() == 0);
        REQUIRE (c.totalBlocks() == 8);

        c.build ({}, 0.0, kNoBudgetLimit);
        REQUIRE (c.complete());
        REQUIRE (std::abs (brightestRow (column (c, 2, 100)) - rowOf (69.0)) <= 1);
        REQUIRE_FALSE (c.validate (-1.0));   // the change was answered, not left pending
    }

    SECTION ("the layout version moves only when blocks can go away")
    {
        Cache fresh;
        fresh.attach (api, &trackA);
        fresh.validate (-1.0);
        auto layout = fresh.layoutVersion();

        fresh.build ({}, 0.0, kNoBudgetLimit, blocks (1));   // a block completing
        REQUIRE (fresh.readyBlocks() == 1);
        REQUIRE (fresh.layoutVersion() == layout);

        fake::stateChanged = true;                            // going stale keeps them all
        fresh.validate (-1.0);
        REQUIRE (fresh.isStale());
        REQUIRE (fresh.layoutVersion() == layout);

        fresh.regenerate (-1.0);                              // a clear
        REQUIRE (fresh.layoutVersion() != layout);
        layout = fresh.layoutVersion();

        fresh.validate (4.0);                                 // a span change
        REQUIRE (fresh.layoutVersion() != layout);
        layout = fresh.layoutVersion();

        fresh.detach();
        REQUIRE (fresh.layoutVersion() != layout);
    }

    SECTION ("an unchanged poll changes nothing")
    {
        const auto v = c.version();
        REQUIRE_FALSE (c.validate (-1.0));
        REQUIRE (c.complete());
        REQUIRE (c.version() == v);
    }

    SECTION ("a moved span keeps the blocks still inside it")
    {
        REQUIRE (c.validate (4.0));       // an [end] marker appears at 4 s
        REQUIRE (c.totalBlocks() == 4);
        REQUIRE (c.complete());

        REQUIRE (c.validate (-1.0));      // and is removed again
        REQUIRE (c.totalBlocks() == 6);
        REQUIRE (c.readyBlocks() == 4);
        REQUIRE (c.block (3) != nullptr);
        REQUIRE (c.block (4) == nullptr);
    }

    SECTION ("a different resolution clears; the same one does not")
    {
        const auto v = c.version();
        c.setResolution (Resolution::Balanced);    // already the default
        REQUIRE (c.version() == v);
        REQUIRE (c.complete());

        c.setResolution (Resolution::PitchHarmonies);
        REQUIRE (c.readyBlocks() == 0);
        REQUIRE (c.resolution() == Resolution::PitchHarmonies);
    }

    SECTION ("a resolution change rebuilds a stale cache too")
    {
        fake::stateChanged = true;
        c.validate (-1.0);
        REQUIRE (c.isStale());

        c.setResolution (Resolution::NoteTiming);
        REQUIRE_FALSE (c.isStale());
        REQUIRE (c.readyBlocks() == 0);
        REQUIRE_FALSE (c.validate (-1.0));        // the edit is not reported a second time
        REQUIRE (c.build ({}, 0.0, kNoBudgetLimit) > 0);
    }

    SECTION ("the same track is a no-op, another track marks it stale")
    {
        const auto v = c.version();
        REQUIRE (c.attach (api, &trackA));
        REQUIRE (c.version() == v);
        REQUIRE (c.complete());

        REQUIRE (c.attach (api, &trackB));
        REQUIRE (c.isStale());
        REQUIRE (c.complete());                   // still showing trackA's heatmap
        REQUIRE (c.version() != v);

        c.regenerate (-1.0);
        REQUIRE_FALSE (c.isStale());
        REQUIRE (c.readyBlocks() == 0);
        REQUIRE (c.totalBlocks() == 6);
    }

    SECTION ("another track with nothing built simply starts over")
    {
        Cache fresh;
        fresh.attach (api, &trackA);
        fresh.validate (-1.0);

        REQUIRE (fresh.attach (api, &trackB));
        REQUIRE_FALSE (fresh.isStale());
        REQUIRE (fresh.totalBlocks() == 0);       // until the next validate sizes it
    }

    SECTION ("detach frees everything")
    {
        fake::stateChanged = true;
        c.validate (-1.0);
        c.detach();
        REQUIRE_FALSE (c.isAttached());
        REQUIRE_FALSE (c.isStale());
        REQUIRE (c.totalBlocks() == 0);
        REQUIRE (c.block (0) == nullptr);
        REQUIRE (c.build ({}, 0.0, kNoBudgetLimit) == 0);
    }
}

TEST_CASE ("spectrogram cache: a gap between items reads as the floor",
           "[spectrogram][cache]")
{
    fake::reset (0.0, 6.0);
    fake::audio = [] (double t) { return (t >= 2.0 && t < 4.0) ? 0.0 : 0.5 * std::sin (kTwoPi * 220.0 * t); };

    const ReaperApi api = fakeApi();
    Cache c;
    c.attach (api, &trackA);
    c.validate (-1.0);
    c.build ({}, 0.0, kNoBudgetLimit);

    REQUIRE (allFloor (column (c, 3, 0)));                       // 3.0 s, mid-gap
    REQUIRE_FALSE (allFloor (column (c, 4, 100)));               // 4.5 s, back in audio
}

// Hidden: run with "[.bench]" on a Release build. The FFT dominates the build, so this is
// the number that says whether a whole song fits comfortably in the per-frame budgets, and
// whether a worker thread is worth its complexity. Accessor reads are not included; those
// can only be measured inside REAPER.
TEST_CASE ("spectrogram analyzer: cost per song", "[.bench]")
{
    Analyzer a;
    const Signal s = sine (220.0, 0.5f);
    std::vector<float> buf (4096);
    std::vector<std::uint8_t> rows ((std::size_t) kNumRows);

    for (const auto preset : kAllPresets)
    {
        a.prepare (preset);
        for (int i = 0; i < a.windowSize(); ++i)
            buf[(std::size_t) i] = s (i);

        constexpr int kColumns = 4000;   // 20 s of audio
        const auto t0 = std::chrono::steady_clock::now();
        for (int c = 0; c < kColumns; ++c)
            a.analyseColumn (buf.data(), rows.data());
        const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();

        const double usPerColumn = sec / kColumns * 1.0e6;
        const double secPerSong  = usPerColumn * (240.0 / kHopSec) / 1.0e6;   // 4 minutes
        WARN ("window " << a.windowSize() << ": " << usPerColumn << " us/column, "
              << secPerSong << " s of analysis per 4-minute song");
    }
}
