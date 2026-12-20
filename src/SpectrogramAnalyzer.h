#pragma once
#include <JuceHeader.h>
#include "Spectrogram.h"
#include "StemAudioReader.h"
#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// Spectrogram overlay — the analysis side. Analyzer turns a stretch of audio into columns of
// pitch-row levels; Cache holds those columns for the whole song and decides what to analyse
// next. The rules both lean on (grid, remaps, quantisation, block order) live in the pure
// Spectrogram.h.
//
// Not JUCE-free (juce::dsp::FFT does the transform) but editor-free, so all of it is tested
// with synthesized audio and the fake REAPER API. The Cache is message thread only, like
// every other REAPER API use in this project; its transforms run on a worker thread of its
// own, which never touches the API (see Cache::build).

namespace rbspec
{

class Analyzer
{
public:
    Analyzer();

    // Sets the window length for a Resolution preset (two windows for Combined). Cheap; the
    // FFT itself is fixed-size.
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
    // time; writes kNumRows quantised levels to rowsOut. Combined transforms those samples
    // and the inner window's centred share of them, and keeps the lower level of each row.
    void analyseColumn (const float* windowStart, std::uint8_t* rowsOut);

    // A whole block: input holds blockInputLength() samples, levelsOut receives
    // kColumnsPerBlock columns of kNumRows, column-major.
    void analyseBlock (const float* input, std::uint8_t* levelsOut);

private:
    // One windowed transform of window.size() samples, remapped onto the pitch rows.
    void transform (const float* samples, const std::vector<float>& window, float scale,
                    std::uint8_t* rowsOut);

    juce::dsp::FFT            fft { kFftOrder };
    std::vector<float>        hann;
    std::vector<float>        fftBuffer;   // 2 * kFftSize, as juce::dsp::FFT requires
    std::vector<SampleRule>   binToRow;
    Resolution                res  { Resolution::Balanced };
    int                       win  { 0 };
    float                     norm { 0.0f };

    // Combined's inner window; empty otherwise.
    std::vector<float>        innerHann;
    float                     innerNorm { 0.0f };
    std::vector<std::uint8_t> innerRows;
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
    // Where the transforms run. Background is the plugin's: a worker thread, so a build does
    // not take REAPER's UI thread from it. Inline analyses each block where it is read, which
    // makes a build synchronous and deterministic — what the unit tests drive — and is also
    // the fallback if the worker thread will not start.
    enum class Threading { Background, Inline };

    explicit Cache (Threading t = Threading::Background);
    ~Cache();
    Cache (const Cache&) = delete;
    Cache& operator= (const Cache&) = delete;

    static constexpr std::size_t kBlockBytes = (std::size_t) kColumnsPerBlock * kNumRows;

    // Most blocks queued for or being analysed by the worker at once: enough to keep it busy
    // between frames, few enough that a seek into unbuilt audio waits behind at most this
    // many off-screen blocks (~7 ms each in Release).
    static constexpr int kMaxInFlight = 3;

    // Longest span analysed, from the first audio on the track. A stray clip far down the
    // timeline would otherwise make the cache chase it: 30 minutes is ~72 MB of blocks,
    // and long enough for the longest songs Rock Band has shipped.
    static constexpr double kMaxSpanSec = 30.0 * 60.0;

    // Points the cache at a track (a MediaTrack*). The same track as before is a no-op.
    // Another track marks a built heatmap stale, like a media edit, since what it shows is
    // now the wrong track's audio; with nothing built yet it simply starts over. False when
    // the track cannot be read.
    bool attach (const ReaperApi& api, void* track);

    // Closes the reader and frees every block: the track cannot be read (no accessor API), or
    // the plugin is going away. Not on the overlay's switch, which only hides the heatmap.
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
    // to regenerate once than to trust that every way back is detected. The one exception is
    // a cache with nothing built and nothing on its way: there is no heatmap to protect, so
    // an audio change simply starts it over - a MIDI-only track gaining its first audio item
    // starts building without a Regenerate. When not stale, the span follows the accessor's
    // bounds, clamped to explicitEndSec when it is positive (an EVENTS [end] marker) and to
    // kMaxSpanSec, and is empty when no item's active take is audio (trackHasAudio); blocks
    // still inside a changed span are kept, since the audio under them did not change. True
    // when the cache went stale, started over, or the span moved.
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

    // Once per frame. First installs every block the worker has finished; then, while the
    // worker has room (kMaxInFlight), reads the audio for the next block nextBlockToBuild picks
    // — on screen first — and queues it, until budgetSec of wall time is spent or maxBlocks
    // are started. Returns how many were started; none while stale, though blocks already in
    // flight are still installed.
    //
    // Only the reads happen here, because the REAPER API is message-thread only; the
    // transforms run on the worker (~1.6 s of a 4-minute song's ~2.3 s build: the transforms
    // benchmarked, the reads inferred from the in-REAPER timings). Doing both here inside a
    // per-frame budget stalled REAPER for the length of a build — 15 ms of every frame is most
    // of the frame, whatever the renderer — so the budget now bounds accessor reads alone.
    // Inline does both here, a whole block at a time.
    int build (BlockRange visible, double playheadSec, double budgetSec, int maxBlocks = INT_MAX);

    BlockRange song()        const noexcept { return span; }
    int        totalBlocks() const noexcept { return span.empty() ? 0 : span.last - span.first + 1; }
    int        readyBlocks() const noexcept { return numReady; }
    int        blocksInFlight() const noexcept { return inFlight; }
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
    // One block's audio on its way to the worker, and its levels on the way back. gen is the
    // jobGen it was queued under: a clear, span move or Resolution change since makes the
    // result describe something no longer wanted, and it is dropped on arrival.
    struct Job    { std::uint32_t gen; int block; Resolution res; std::vector<float> audio; };
    struct Result { std::uint32_t gen; int block; std::vector<std::uint8_t> levels; };
    class Worker;

    // Per-block state in `ready`.
    static constexpr std::uint8_t kPending = 0, kReady = 1, kQueued = 2;

    void clearBlocks();
    bool updateSpan (double explicitEndSec);
    void submitBlock (int k);      // read its audio, then queue it (or analyse it, Inline)
    void collectResults();         // install what the worker has finished
    void abandonQueuedWork();      // a new generation: what is queued or running is unwanted
    bool startWorker();

    // The audio the next blocks will be built from becomes the reference: the accessor is
    // brought up to date and the fingerprint retaken. Every clear goes through here.
    void rebaseline();
    // The track's items folded into one fingerprint, or nothing when any chunk cannot be read.
    std::optional<std::uint64_t> readFingerprint();
    bool audioChanged (bool accessorReported);
    // Whether any item on the track plays audio: its active take is not MIDI. REAPER's
    // accessor reports a MIDI item as a stretch of silence, so a MIDI-only track would
    // otherwise build its whole length and show nothing. True when it cannot tell (the take
    // API missing), which is the behaviour from before this check existed.
    bool trackHasAudio() const;

    // First size of the chunk buffer, and the most it may grow to before an item is judged
    // unreadable. An audio item's chunk is about a kilobyte; a MIDI item carries its events.
    static constexpr std::size_t kChunkStartBytes = (std::size_t) 1 << 16;
    static constexpr std::size_t kChunkMaxBytes   = (std::size_t) 1 << 24;

    rbstem::AudioReader reader;
    Analyzer            analyzer;
    const ReaperApi*    itemApi { nullptr };   // items' chunks and takes; the reader holds its own

    std::optional<std::uint64_t> builtFingerprint;   // what the blocks describe, if readable
    std::vector<char>            chunkBuf;

    BlockRange                             span;
    std::vector<std::vector<std::uint8_t>> blocks;   // indexed from span.first
    std::vector<std::uint8_t>              ready;    // ditto; kPending / kReady / kQueued
    int                                    numReady { 0 };
    std::uint32_t                          ver       { 0 };
    std::uint32_t                          layoutVer { 0 };
    bool                                   stale     { false };

    const Threading         threading;
    std::unique_ptr<Worker> worker;          // started on the first job, stopped by detach
    std::uint32_t           jobGen   { 0 };
    int                     inFlight { 0 };  // queued or running, not yet collected
};

} // namespace rbspec
