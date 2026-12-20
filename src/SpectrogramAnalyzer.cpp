#define NOMINMAX
#include "SpectrogramAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <utility>

// Design notes live in SpectrogramAnalyzer.h and Spectrogram.h.

namespace rbspec
{

// ─── Analyzer ────────────────────────────────────────────────────────────────

Analyzer::Analyzer()
    : fftBuffer ((std::size_t) (2 * kFftSize), 0.0f),
      binToRow  (buildBinToRowMap())
{
    prepare (Resolution::Balanced);
}

namespace
{
    // Periodic Hann: its peak sits exactly at sample n / 2, which is what makes that sample
    // the column's time (blockInputStart relies on it, and Combined's inner window is
    // centred on the same sample).
    std::vector<float> periodicHann (int n)
    {
        std::vector<float> w ((std::size_t) n);
        for (int i = 0; i < n; ++i)
            w[(std::size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi
                                                                * i / n);
        return w;
    }

    // A sine of amplitude A lands in its bin with magnitude A * sum(w) / 2, and a periodic
    // Hann sums to n / 2. Scaling by 4 / n makes a full-scale sine read 0 dB at every window
    // length, so switching preset does not change how bright the picture is - and Combined's
    // two windows read a held note at the same level, so their minimum compares like with
    // like.
    float hannScale (int n) { return 4.0f / (float) n; }
}

void Analyzer::prepare (Resolution r)
{
    res  = r;
    win  = windowLength (r);
    hann = periodicHann (win);
    norm = hannScale (win);

    const int inner = innerWindowLength (r);
    innerHann = inner > 0 ? periodicHann (inner) : std::vector<float> {};
    innerNorm = inner > 0 ? hannScale (inner) : 0.0f;
    innerRows.assign (inner > 0 ? (std::size_t) kNumRows : 0, 0);
}

void Analyzer::transform (const float* samples, const std::vector<float>& window, float scale,
                          std::uint8_t* rowsOut)
{
    // Zero-padded: only the first window.size() samples carry audio, the rest of the
    // transform (and the second half juce::dsp::FFT uses as working space) must be clean.
    std::fill (fftBuffer.begin(), fftBuffer.end(), 0.0f);
    for (std::size_t i = 0; i < window.size(); ++i)
        fftBuffer[i] = samples[i] * window[i];

    fft.performFrequencyOnlyForwardTransform (fftBuffer.data(), true);

    for (int r = 0; r < kNumRows; ++r)
        rowsOut[r] = quantiseMagnitude (applyRule (binToRow[(std::size_t) r], fftBuffer.data(), 0.0f)
                                        * scale);
}

void Analyzer::analyseColumn (const float* windowStart, std::uint8_t* rowsOut)
{
    transform (windowStart, hann, norm, rowsOut);

    if (innerHann.empty())
        return;

    // The inner window sits centred in the outer one, so both describe the column's time.
    const int offset = (win - (int) innerHann.size()) / 2;
    transform (windowStart + offset, innerHann, innerNorm, innerRows.data());

    // Levels are quantised dB, so the minimum of the bytes is the minimum in dB.
    for (int r = 0; r < kNumRows; ++r)
        rowsOut[r] = std::min (rowsOut[r], innerRows[(std::size_t) r]);
}

void Analyzer::analyseBlock (const float* input, std::uint8_t* levelsOut)
{
    for (int c = 0; c < kColumnsPerBlock; ++c)
        analyseColumn (input + (std::size_t) (c * kHopSamples), levelsOut + (std::size_t) c * kNumRows);
}

// ─── Cache worker ────────────────────────────────────────────────────────────
// The transforms, off REAPER's UI thread. It never touches the REAPER API — a job arrives
// with its audio already read on the message thread — and shares nothing with the cache but
// its two queues, locked only to move a job in or a result out. It has its own Analyzer, so
// it never races the cache's, which on the message thread only answers window-geometry
// questions (and analyses, Inline).
//
// Low priority: nothing waits on a block except a picture, and a build must not compete
// with REAPER's own threads, which was the whole problem with running it on the UI thread.

class Cache::Worker : public juce::Thread
{
public:
    Worker() : juce::Thread ("RB Vocal spectrogram") {}

    // A block is at most ~115 ms of transforms (Debug), and the loop checks between columns.
    ~Worker() override { stopThread (5000); }

    void submit (Job job)
    {
        {
            const std::scoped_lock lock (mutex);
            jobs.push_back (std::move (job));
        }
        notify();
    }

    // Drops every job not yet started and says how many. The one running finishes, and its
    // result is told apart by its generation when it is collected.
    int dropQueued()
    {
        const std::scoped_lock lock (mutex);
        const int n = (int) jobs.size();
        jobs.clear();
        return n;
    }

    std::vector<Result> takeResults()
    {
        const std::scoped_lock lock (mutex);
        return std::exchange (results, {});
    }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            std::optional<Job> job;
            {
                const std::scoped_lock lock (mutex);
                if (! jobs.empty())
                {
                    job.emplace (std::move (jobs.front()));
                    jobs.pop_front();
                }
            }

            if (! job)
            {
                wait (-1);   // submit() and stopThread() both notify; a notify before the wait is kept
                continue;
            }

            if (job->res != analyzer.resolution())
                analyzer.prepare (job->res);

            Result r { job->gen, job->block, std::vector<std::uint8_t> (kBlockBytes) };
            for (int c = 0; c < kColumnsPerBlock; ++c)
            {
                if (threadShouldExit())
                    return;
                analyzer.analyseColumn (job->audio.data() + (std::size_t) (c * kHopSamples),
                                        r.levels.data() + (std::size_t) c * kNumRows);
            }

            const std::scoped_lock lock (mutex);
            results.push_back (std::move (r));
        }
    }

    std::mutex          mutex;
    std::deque<Job>     jobs;
    std::vector<Result> results;
    Analyzer            analyzer;
};

// ─── Cache ───────────────────────────────────────────────────────────────────

Cache::Cache (Threading t) : threading (t) {}

// Out of line because Worker is incomplete in the header. The worker stops in its own
// destructor, before any member it might touch — it touches none — goes away.
Cache::~Cache() = default;

bool Cache::attach (const ReaperApi& api, void* track)
{
    if (reader.isOpen() && reader.getTrack() == track)
        return true;

    // A built heatmap is kept, marked stale, exactly as for a media edit: the user decides
    // when to rebuild. With nothing built there is nothing to keep, so it starts over.
    const bool keep = reader.isOpen() && numReady > 0;
    if (keep)
        reader.close();
    else
        detach();

    if (! reader.open (api, track))
    {
        detach();
        return false;
    }
    itemApi = &api;

    if (keep)
    {
        stale = true;
        ++ver;
    }
    else
    {
        rebaseline();
    }
    return true;
}

void Cache::detach()
{
    reader.close();
    itemApi = nullptr;
    builtFingerprint.reset();
    chunkBuf.clear();
    chunkBuf.shrink_to_fit();
    span = {};
    blocks.clear();
    blocks.shrink_to_fit();
    ready.clear();
    numReady = 0;
    stale    = false;
    ++ver;
    ++layoutVer;

    // Detached: the thread goes too, and with it anything queued. Joining waits for the
    // block in progress at most, and the next build starts a fresh one.
    worker.reset();
    inFlight = 0;
    ++jobGen;
}

void Cache::rebaseline()
{
    if (! reader.isOpen())
        return;

    reader.refresh();   // a change it reports is the one being answered here
    builtFingerprint = readFingerprint();
}

std::optional<std::uint64_t> Cache::readFingerprint()
{
    void* track = reader.getTrack();
    if (itemApi == nullptr || track == nullptr || itemApi->GetItemStateChunk == nullptr
        || itemApi->CountTrackMediaItems == nullptr || itemApi->GetTrackMediaItem == nullptr)
        return std::nullopt;

    if (chunkBuf.empty())
        chunkBuf.resize (kChunkStartBytes);

    std::uint64_t h = kFingerprintSeed;
    const int     n = itemApi->CountTrackMediaItems (track);
    for (int i = 0; i < n; ++i)
    {
        void* item = itemApi->GetTrackMediaItem (track, i);
        if (item == nullptr)
            return std::nullopt;

        // Grown until the chunk fits. REAPER fills the buffer and terminates it, so a chunk
        // reaching the last byte may have been cut short and is read again, larger.
        for (;;)
        {
            if (! itemApi->GetItemStateChunk (item, chunkBuf.data(), (int) chunkBuf.size(), false))
                return std::nullopt;

            const auto* end = static_cast<const char*> (std::memchr (chunkBuf.data(), 0, chunkBuf.size()));
            const auto  len = (end != nullptr) ? (std::size_t) (end - chunkBuf.data()) : chunkBuf.size();
            if (len + 1 < chunkBuf.size())
            {
                // Each chunk opens with its own "<ITEM" line, so chaining needs no separator.
                h = fingerprintChunk (std::string_view (chunkBuf.data(), len), h);
                break;
            }
            if (chunkBuf.size() >= kChunkMaxBytes)
                return std::nullopt;
            chunkBuf.resize (chunkBuf.size() * 2);
        }
    }
    return h;
}

bool Cache::audioChanged (bool accessorReported)
{
    if (builtFingerprint.has_value())
        if (const auto now = readFingerprint())
            return *now != *builtFingerprint;

    // No fingerprint to compare: the accessor's report is all there is. It over-reports
    // (selection), which costs a needless Regenerate, never a missed edit.
    return accessorReported;
}

void Cache::clearBlocks()
{
    // The blocks about to be built describe the audio as it is now.
    rebaseline();
    abandonQueuedWork();

    // Reassigned rather than zeroed: a cleared block must give its memory back, since a
    // rebuild may not need it again (the span can shrink with the same edit). Whatever was
    // stale goes with it.
    blocks.assign ((std::size_t) totalBlocks(), {});
    ready.assign  ((std::size_t) totalBlocks(), kPending);
    numReady = 0;
    stale    = false;
    ++ver;
    ++layoutVer;
}

void Cache::abandonQueuedWork()
{
    ++jobGen;
    if (worker != nullptr)
        inFlight -= worker->dropQueued();
}

bool Cache::validate (double explicitEndSec)
{
    if (! reader.isOpen())
        return false;

    // Asked on every poll, stale or not, so the accessor is always reading the audio as it
    // is now — selection included, harmlessly, since that changes no sample it returns.
    const bool reported = reader.refresh();

    // Frozen while stale: the span belongs to the audio the blocks came from, and the latch
    // needs no further evidence.
    if (stale)
        return false;

    // A trimmed item, a new take, a moved clip: the blocks now describe audio that is gone.
    // Marked rather than cleared — see the header for why the rebuild waits for the user.
    if (audioChanged (reported))
    {
        // Nothing built and nothing on its way: no heatmap to protect from a rebuild, so
        // start over on the audio as it is now rather than ask for Regenerate.
        if (numReady == 0 && inFlight == 0)
        {
            clearBlocks();   // the new baseline
            updateSpan (explicitEndSec);
            return true;
        }

        stale = true;
        ++ver;
        return true;
    }

    return updateSpan (explicitEndSec);
}

bool Cache::trackHasAudio() const
{
    void* track = reader.getTrack();
    if (itemApi == nullptr || track == nullptr
        || itemApi->CountTrackMediaItems == nullptr || itemApi->GetTrackMediaItem == nullptr
        || itemApi->GetActiveTake == nullptr || itemApi->TakeIsMIDI == nullptr)
        return true;

    const int n = itemApi->CountTrackMediaItems (track);
    for (int i = 0; i < n; ++i)
        if (void* item = itemApi->GetTrackMediaItem (track, i); item != nullptr)
            if (void* take = itemApi->GetActiveTake (item); take != nullptr && ! itemApi->TakeIsMIDI (take))
                return true;   // an empty item (no take) plays nothing, so it does not count
    return false;
}

void Cache::regenerate (double explicitEndSec)
{
    if (! reader.isOpen())
        return;

    clearBlocks();   // takes the new baseline
    updateSpan (explicitEndSec);
}

bool Cache::updateSpan (double explicitEndSec)
{
    // The span: everything the accessor can produce, from its first audio, but no further
    // than an explicit [end] marker or kMaxSpanSec. Deliberately *not* the last charted
    // note, which is what songEndTime falls back to without a marker — while charting, the
    // part of the stem past the last charted note is exactly the part that needs looking at.
    const double start = reader.startTime();
    double       end   = std::min (reader.endTime(), start + kMaxSpanSec);
    if (explicitEndSec > 0.0)
        end = std::min (end, explicitEndSec);

    BlockRange want;
    if (end > start && trackHasAudio())
    {
        want.first = blockForTime (start);
        want.last  = blockForTime (std::nextafter (end, start));   // end itself is exclusive
    }

    if (want.first == span.first && want.last == span.last)
        return false;

    // Keep every analysed block still inside the new span. Blocks queued or being analysed
    // are dropped, to be queued again if still wanted: carrying them across would mean
    // remapping results already on their way, for a case (an [end] marker moved mid-build)
    // that is both rare and cheap.
    abandonQueuedWork();

    std::vector<std::vector<std::uint8_t>> newBlocks ((std::size_t) (want.empty() ? 0 : want.last - want.first + 1));
    std::vector<std::uint8_t>              newReady  (newBlocks.size(), kPending);
    int                                    kept = 0;

    for (int k = std::max (span.first, want.first); k <= std::min (span.last, want.last); ++k)
    {
        const std::size_t from = (std::size_t) (k - span.first);
        const std::size_t to   = (std::size_t) (k - want.first);
        if (ready[from] == kReady)
        {
            newBlocks[to] = std::move (blocks[from]);
            newReady[to]  = kReady;
            ++kept;
        }
    }

    span     = want;
    blocks   = std::move (newBlocks);
    ready    = std::move (newReady);
    numReady = kept;
    ++ver;
    ++layoutVer;
    return true;
}

void Cache::setResolution (Resolution r)
{
    if (r == analyzer.resolution())
        return;

    analyzer.prepare (r);
    clearBlocks();
}

void Cache::submitBlock (int k)
{
    const std::size_t i = (std::size_t) (k - span.first);

    // Read once per block, at the block's start rather than per column: one accessor call
    // per ~1.25 s of audio instead of 200. A range with no audio (before the first item, a
    // gap between items) reads as silence and analyses to the floor, which draws as the
    // plain highway background — exactly what a gap should look like.
    std::vector<float> audio ((std::size_t) analyzer.blockInputLength());
    reader.readMono (analyzer.blockInputStart (k), kReadRate,
                     analyzer.blockInputLength(), audio.data());

    if (threading == Threading::Background && startWorker())
    {
        ready[i] = kQueued;
        ++inFlight;
        worker->submit ({ jobGen, k, analyzer.resolution(), std::move (audio) });
        return;
    }

    blocks[i].resize (kBlockBytes);
    analyzer.analyseBlock (audio.data(), blocks[i].data());
    ready[i] = kReady;
    ++numReady;
    ++ver;
}

bool Cache::startWorker()
{
    if (worker == nullptr)
        worker = std::make_unique<Worker>();

    if (worker->isThreadRunning() || worker->startThread (juce::Thread::Priority::low))
        return true;

    // No thread to be had: analyse here instead, slower for REAPER but never missing.
    worker.reset();
    return false;
}

void Cache::collectResults()
{
    if (worker == nullptr)
        return;

    for (auto& r : worker->takeResults())
    {
        --inFlight;

        // Queued under an older generation (a clear, span move or Resolution change since),
        // or for a block no longer in the song: it describes something nobody wants.
        if (r.gen != jobGen || ! span.contains (r.block))
            continue;

        const std::size_t i = (std::size_t) (r.block - span.first);
        if (ready[i] != kQueued)
            continue;

        blocks[i] = std::move (r.levels);
        ready[i]  = kReady;
        ++numReady;
        ++ver;
    }
}

int Cache::build (BlockRange visible, double playheadSec, double budgetSec, int maxBlocks)
{
    // First, so a block finished in the background shows on the frame after it is done,
    // stale or not: it was read before the edit was noticed, like the rest of the heatmap.
    collectResults();

    if (! reader.isOpen() || span.empty() || stale)
        return 0;

    const double      ticksPerSec = (double) juce::Time::getHighResolutionTicksPerSecond();
    const juce::int64 deadline    = juce::Time::getHighResolutionTicks()
                                        + (juce::int64) (budgetSec * ticksPerSec);
    int started = 0;

    // At least one block per call when there is room, so a starved frame still progresses.
    while (started < maxBlocks && inFlight < kMaxInFlight)
    {
        const int k = nextBlockToBuild (span, visible, playheadSec, ready);   // skips queued
        if (k < 0)
            break;

        submitBlock (k);
        ++started;

        if (juce::Time::getHighResolutionTicks() >= deadline)
            break;
    }

    return started;
}

int Cache::percentReady() const noexcept
{
    const int total = totalBlocks();
    return total > 0 ? (numReady * 100) / total : 100;
}

const std::uint8_t* Cache::block (int k) const noexcept
{
    if (! span.contains (k))
        return nullptr;

    const std::size_t i = (std::size_t) (k - span.first);
    return ready[i] == kReady ? blocks[i].data() : nullptr;
}

} // namespace rbspec
