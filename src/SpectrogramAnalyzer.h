#pragma once
#include <JuceHeader.h>
#include "Spectrogram.h"
#include "StemAudioReader.h"
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Spectrogram overlay — the analysis side. Analyzer turns a stretch of audio into columns of
// pitch-row levels; Cache holds those columns for the whole song and decides what to analyse
// next. The rules both lean on (grid, remaps, quantisation, block order) live in the pure
// Spectrogram.h.
//
// Not JUCE-free (juce::dsp::FFT does the transform) but editor-free, so all of it is tested
// with synthesized audio and the fake REAPER API. Message thread only, like every other
// REAPER API use in this project.

namespace rbspec
{

class Analyzer
{
public:
    Analyzer();

    // Sets the window length for a Resolution preset. Cheap; the FFT itself is fixed-size.
    void prepare (Resolution r);

    Resolution resolution() const noexcept { return res; }
    int        windowSize() const noexcept { return win; }

    // A block's columns all read one contiguous stretch of audio at kReadRate: from half a
    // window before the block's first column centre to half a window after its last. Column
    // c's window then starts c * kHopSamples into it, and is centred on columnTime of that
    // column, i.e. on its own project time — raw, like every chart note it is drawn beside.
    int    blockInputLength() const noexcept { return (kColumnsPerBlock - 1) * kHopSamples + win; }
    double blockInputStart (int block) const noexcept
    {
        return (double) block * kBlockSec - 0.5 * (double) win / kReadRate;
    }

    // One column. windowStart points at windowSize() samples, whose centre is the column's
    // time; writes kNumRows quantised levels to rowsOut.
    void analyseColumn (const float* windowStart, std::uint8_t* rowsOut);

private:
    juce::dsp::FFT          fft { kFftOrder };
    std::vector<float>      hann;
    std::vector<float>      fftBuffer;   // 2 * kFftSize, as juce::dsp::FFT requires
    std::vector<SampleRule> binToRow;
    Resolution              res  { Resolution::Balanced };
    int                     win  { 0 };
    float                   norm { 0.0f };
};

// The whole-song cache, owned by the processor so closing the FX window keeps it.
//
// It owns its own AudioReader rather than sharing the stem tools' one: their lifecycles
// differ (that reader closes with Stem readout), and the reader stays open alongside the
// blocks, together with the fingerprint of the audio they came from, so that validate() can
// tell on any later poll — the FX window closed and reopened in between — whether that audio
// has changed.
class Cache
{
public:
    Cache() = default;
    Cache (const Cache&) = delete;
    Cache& operator= (const Cache&) = delete;

    static constexpr std::size_t kBlockBytes = (std::size_t) kColumnsPerBlock * kNumRows;

    // Longest span analysed, from the first audio on the track. A stray clip far down the
    // timeline would otherwise make the cache chase it: 30 minutes is ~72 MB of blocks,
    // and long enough for the longest songs Rock Band has shipped.
    static constexpr double kMaxSpanSec = 30.0 * 60.0;

    // Points the cache at a track (a MediaTrack*). The same track as before is a no-op.
    // Another track marks a built heatmap stale, like a media edit, since what it shows is
    // now the wrong track's audio; with nothing built yet it simply starts over. False when
    // the track cannot be read.
    bool attach (const ReaperApi& api, void* track);

    // Closes the reader and frees every block: the overlay was switched off.
    void detach();

    bool isAttached() const noexcept { return reader.isOpen(); }

    // Poll-rate upkeep. An audio edit on the track marks the cache **stale** rather than
    // clearing it: the blocks stay readable, nothing more is built, and the span stops
    // following the accessor, all until regenerate(). The user decides when to pay for the
    // rebuild, because edits come in bursts (a drag, a run of trims) and nothing says *where*
    // the audio changed, so rebuilding on each one would restart the whole song every time.
    //
    // What counts as an audio edit is the items' fingerprint (rbspec::fingerprintChunk)
    // moving away from the one taken when the blocks were started. Not the accessor's own
    // report, which was measured in REAPER to fire on item selection too. The fingerprint is
    // compared on every poll rather than only when the accessor reports: a drag reports at
    // its start and again when the handle is released and the edit commits, so the release
    // report would catch each edit tried — but reading one small chunk per item is cheap, and
    // checking every poll does not rely on every way of editing (scripts, actions, typed
    // values) reporting at all. The report is the fallback when the chunks cannot be read
    // (GetItemStateChunk missing or failing).
    //
    // Stale is a latch: an undo that restores the audio leaves it set, by decision — cheaper
    // to regenerate once than to trust that every way back is detected. When not stale, the
    // span follows the accessor's bounds, clamped to explicitEndSec when it is positive (an
    // EVENTS [end] marker) and to kMaxSpanSec; blocks still inside a changed span are kept,
    // since the audio under them did not change. True when the cache went stale or the span
    // moved.
    bool validate (double explicitEndSec);

    bool isStale() const noexcept { return stale; }

    // Answers a stale cache: takes the accessor and the fingerprint up to date, clears every
    // block and the stale flag, and sizes the span again. On a cache that is not stale it is
    // a forced rebuild.
    void regenerate (double explicitEndSec);

    // A different preset changes every column, so it clears the cache, the stale flag with
    // it: the rebuild was asked for, and reads the audio as it is now. The span catches up on
    // the next validate().
    void       setResolution (Resolution r);
    Resolution resolution() const noexcept { return analyzer.resolution(); }

    // Analyses columns until budgetSec of wall time is spent or maxColumns are done, and
    // returns how many it did; none while stale. Column-granular on purpose: one block is
    // ~200 transforms, far more than a frame's budget, so a block is carried across calls.
    // The block in progress is always finished before the next is chosen; nextBlockToBuild
    // picks that one, on-screen first.
    int build (BlockRange visible, double playheadSec, double budgetSec, int maxColumns = INT_MAX);

    BlockRange song()        const noexcept { return span; }
    int        totalBlocks() const noexcept { return span.empty() ? 0 : span.last - span.first + 1; }
    int        readyBlocks() const noexcept { return numReady; }
    bool       complete()    const noexcept { return numReady == totalBlocks(); }
    int        percentReady() const noexcept;

    // Block k's levels, column-major (kColumnsPerBlock columns of kNumRows), or nullptr when
    // k is outside the song or not analysed yet.
    const std::uint8_t* block (int k) const noexcept;

    // Bumped by every change a reader of blocks must notice: a block completing, a clear, a
    // span change, going stale. The renderer re-reads columns when it moves.
    std::uint32_t version() const noexcept { return ver; }

    // Bumped only by changes that can take analysed blocks away — a clear, a span change,
    // detach — and not by a block completing. The renderer redraws every column when this
    // moves, but only the columns still waiting on a block when version() alone does.
    std::uint32_t layoutVersion() const noexcept { return layoutVer; }

private:
    void clearBlocks();
    bool updateSpan (double explicitEndSec);
    void startBlock (int k);

    // The audio the next blocks will be built from becomes the reference: the accessor is
    // brought up to date and the fingerprint retaken. Every clear goes through here.
    void rebaseline();
    // The track's items folded into one fingerprint, or nothing when any chunk cannot be read.
    std::optional<std::uint64_t> readFingerprint();
    bool audioChanged (bool accessorReported);

    // First size of the chunk buffer, and the most it may grow to before an item is judged
    // unreadable. An audio item's chunk is about a kilobyte; a MIDI item carries its events.
    static constexpr std::size_t kChunkStartBytes = (std::size_t) 1 << 16;
    static constexpr std::size_t kChunkMaxBytes   = (std::size_t) 1 << 24;

    rbstem::AudioReader reader;
    Analyzer            analyzer;
    const ReaperApi*    chunkApi { nullptr };   // for the item chunks; the reader holds its own

    std::optional<std::uint64_t> builtFingerprint;   // what the blocks describe, if readable
    std::vector<char>            chunkBuf;

    BlockRange                             span;
    std::vector<std::vector<std::uint8_t>> blocks;   // indexed from span.first
    std::vector<std::uint8_t>              ready;    // ditto; non-zero = analysed
    int                                    numReady { 0 };
    std::uint32_t                          ver       { 0 };
    std::uint32_t                          layoutVer { 0 };
    bool                                   stale     { false };

    int                pendingBlock  { -1 };   // block in progress, or -1
    int                pendingColumn { 0 };    // next column of it
    std::vector<float> input;                  // its audio, read once when it starts
};

} // namespace rbspec
