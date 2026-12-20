#define NOMINMAX
#include "SpectrogramAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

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

void Analyzer::prepare (Resolution r)
{
    res = r;
    win = windowLength (r);

    // Periodic Hann: its peak sits exactly at sample win / 2, which is what makes that
    // sample the column's time (blockInputStart relies on it).
    hann.resize ((std::size_t) win);
    for (int i = 0; i < win; ++i)
        hann[(std::size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi
                                                                * i / win);

    // A sine of amplitude A lands in its bin with magnitude A * sum(w) / 2, and a periodic
    // Hann sums to win / 2. Scaling by 4 / win makes a full-scale sine read 0 dB at every
    // window length, so switching preset does not change how bright the picture is.
    norm = 4.0f / (float) win;
}

void Analyzer::analyseColumn (const float* windowStart, std::uint8_t* rowsOut)
{
    // Zero-padded: only the first win samples carry audio, the rest of the transform (and
    // the second half juce::dsp::FFT uses as working space) must be clean.
    std::fill (fftBuffer.begin(), fftBuffer.end(), 0.0f);
    for (int i = 0; i < win; ++i)
        fftBuffer[(std::size_t) i] = windowStart[i] * hann[(std::size_t) i];

    fft.performFrequencyOnlyForwardTransform (fftBuffer.data(), true);

    for (int r = 0; r < kNumRows; ++r)
        rowsOut[r] = quantiseMagnitude (applyRule (binToRow[(std::size_t) r], fftBuffer.data(), 0.0f)
                                        * norm);
}

// ─── Cache ───────────────────────────────────────────────────────────────────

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
    chunkApi = &api;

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
    chunkApi = nullptr;
    builtFingerprint.reset();
    chunkBuf.clear();
    chunkBuf.shrink_to_fit();
    span = {};
    blocks.clear();
    blocks.shrink_to_fit();
    ready.clear();
    numReady     = 0;
    pendingBlock = -1;
    stale        = false;
    ++ver;
    ++layoutVer;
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
    if (chunkApi == nullptr || track == nullptr || chunkApi->GetItemStateChunk == nullptr
        || chunkApi->CountTrackMediaItems == nullptr || chunkApi->GetTrackMediaItem == nullptr)
        return std::nullopt;

    if (chunkBuf.empty())
        chunkBuf.resize (kChunkStartBytes);

    std::uint64_t h = kFingerprintSeed;
    const int     n = chunkApi->CountTrackMediaItems (track);
    for (int i = 0; i < n; ++i)
    {
        void* item = chunkApi->GetTrackMediaItem (track, i);
        if (item == nullptr)
            return std::nullopt;

        // Grown until the chunk fits. REAPER fills the buffer and terminates it, so a chunk
        // reaching the last byte may have been cut short and is read again, larger.
        for (;;)
        {
            if (! chunkApi->GetItemStateChunk (item, chunkBuf.data(), (int) chunkBuf.size(), false))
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

    // Reassigned rather than zeroed: a cleared block must give its memory back, since a
    // rebuild may not need it again (the span can shrink with the same edit). Whatever was
    // stale goes with it.
    blocks.assign ((std::size_t) totalBlocks(), {});
    ready.assign  ((std::size_t) totalBlocks(), 0);
    numReady     = 0;
    pendingBlock = -1;
    stale        = false;
    ++ver;
    ++layoutVer;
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
        stale = true;
        ++ver;
        return true;
    }

    return updateSpan (explicitEndSec);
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
    if (end > start)
    {
        want.first = blockForTime (start);
        want.last  = blockForTime (std::nextafter (end, start));   // end itself is exclusive
    }

    if (want.first == span.first && want.last == span.last)
        return false;

    // Keep every analysed block still inside the new span. Only the block in progress is
    // dropped, to be restarted if it is still wanted: carrying it across would need its
    // index remapped for a case (the span moving mid-block) that is both rare and cheap.
    std::vector<std::vector<std::uint8_t>> newBlocks ((std::size_t) (want.empty() ? 0 : want.last - want.first + 1));
    std::vector<std::uint8_t>              newReady  (newBlocks.size(), 0);
    int                                    kept = 0;

    for (int k = std::max (span.first, want.first); k <= std::min (span.last, want.last); ++k)
    {
        const std::size_t from = (std::size_t) (k - span.first);
        const std::size_t to   = (std::size_t) (k - want.first);
        if (ready[from] != 0)
        {
            newBlocks[to] = std::move (blocks[from]);
            newReady[to]  = 1;
            ++kept;
        }
    }

    span         = want;
    blocks       = std::move (newBlocks);
    ready        = std::move (newReady);
    numReady     = kept;
    pendingBlock = -1;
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

void Cache::startBlock (int k)
{
    const std::size_t i = (std::size_t) (k - span.first);
    blocks[i].resize (kBlockBytes);

    // Read once per block, at the block's start rather than per column: one accessor call
    // per ~1.25 s of audio instead of 200. A range with no audio (before the first item, a
    // gap between items) reads as silence and analyses to the floor, which draws as the
    // plain highway background — exactly what a gap should look like.
    input.resize ((std::size_t) analyzer.blockInputLength());
    reader.readMono (analyzer.blockInputStart (k), kReadRate,
                     analyzer.blockInputLength(), input.data());

    pendingBlock  = k;
    pendingColumn = 0;
}

int Cache::build (BlockRange visible, double playheadSec, double budgetSec, int maxColumns)
{
    if (! reader.isOpen() || span.empty() || stale)
        return 0;

    const double      ticksPerSec = (double) juce::Time::getHighResolutionTicksPerSecond();
    const juce::int64 deadline    = juce::Time::getHighResolutionTicks()
                                        + (juce::int64) (budgetSec * ticksPerSec);
    int done = 0;

    while (done < maxColumns)
    {
        if (pendingBlock < 0)
        {
            const int k = nextBlockToBuild (span, visible, playheadSec, ready);
            if (k < 0)
                break;
            startBlock (k);
        }

        const std::size_t i = (std::size_t) (pendingBlock - span.first);
        analyzer.analyseColumn (input.data() + (std::size_t) (pendingColumn * kHopSamples),
                                blocks[i].data() + (std::size_t) pendingColumn * kNumRows);
        ++pendingColumn;
        ++done;

        if (pendingColumn == kColumnsPerBlock)
        {
            ready[i] = 1;
            ++numReady;
            pendingBlock = -1;
            ++ver;
        }

        if (juce::Time::getHighResolutionTicks() >= deadline)
            break;
    }

    return done;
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
    return ready[i] != 0 ? blocks[i].data() : nullptr;
}

} // namespace rbspec
