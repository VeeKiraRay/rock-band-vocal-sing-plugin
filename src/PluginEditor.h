#pragma once
#include "PluginProcessor.h"
#include "StemAudioReader.h"
#include "AudibleLead.h"
#include "SmoothPlayhead.h"
#include "TakeExport.h"    // rbtake::TrailPoint (= TrailSample) + segmentPitchTrail
#include "FrameHealth.h"   // rbperf::classifyFrames — the frame-health rule
#include "NoteMarkings.h"  // rbmark::placeMarkings — the note-marking yield rule
#include "SlideHits.h"     // rbslide::hitInterval — slide-connector scoring
#include "SpectrogramChartCheck.h"   // rbspeccheck — the chart check against the spectrogram
#include <array>
#include <limits>

class ConfirmOverlay;   // ConfirmOverlay.h

class RBVocalSingAudioProcessorEditor
    : public juce::AudioProcessorEditor
{
public:
    explicit RBVocalSingAudioProcessorEditor (RBVocalSingAudioProcessor&);
    ~RBVocalSingAudioProcessorEditor() override;

    void paint   (juce::Graphics&) override;
    void resized ()                override;

private:
    // One sampled detection: {double time; float pitch}. Backs both the pitch trail and
    // the marker history below; declared here because heardDetection() returns one.
    using TrailSample = rbtake::TrailPoint;

    void onFrame         ();   // VBlank-driven: throttled REAPER polling + repaint
    void drawHighway     (juce::Graphics&, juce::Rectangle<int>, double playTime);
    // harmonyStrip=false → bottom strip (Main/HARM1 lyrics); true → top strip (HARM2+HARM3).
    void drawLyricStrip  (juce::Graphics&, juce::Rectangle<int>, double playTime, bool harmonyStrip);
    void drawStats       (juce::Graphics&, juce::Rectangle<int>, double playTime);
    // The detection whose audio the listener is hearing right now: the newest one with a
    // live mic (their voice has already made the round trip), latencyOffsetMs back for
    // playback, whose audio is only now reaching them. Raw {time, pitch}; pitch < 0 =
    // none/unvoiced. Body next to updateNoteHits, which fills the history it reads.
    TrailSample heardDetection() const;
    // Accumulates per-note sung-within-tolerance spans and the pitch trail each
    // frame. Body in PluginEditorHighway.cpp next to the scoring helpers it shares
    // with the traffic light.
    void updateNoteHits  ();

    // A pass's scoring state: its last hop's detection-timeline time, pitch and gate state.
    // Scoring runs hop to hop - each hop's state holds from its own time until the next
    // hop's - so this carries the open interval across frames. lastT < 0 = no hop yet (the
    // first hop of a pass opens an interval rather than closing one). A played pass keeps
    // one (liveScoring); each Analyse stem sweep scores with its own.
    struct HopScoring
    {
        double lastT      { -1.0 };
        float  lastMidiF  { -1.0f };
        bool   lastVoiced { false };
    };
    // The one scoring rule, shared by a played pass (updateNoteHits) and Analyse stem
    // (scoreSweep), so a sweep's gold is a played pass's: scores one hop - closes the
    // interval the pass's previous hop opened onto the note and slide spans, and counts a
    // percussion tap at this hop. hopT on the detection timeline. Bodies in
    // PluginEditorHighway.cpp, next to updateNoteHits.
    void scoreHop (HopScoring& st, double hopT, float midiF, bool voiced);
    void scoreInterval (double segStart, double segEnd, bool segVoiced, float segMidiF);
    // Percussion windows that closed without a tap, up to resolveTo (detection timeline)
    // and past percResolvedUpTo, become misses.
    void resolvePercussion (double resolveTo);
    // Brings the hit spans, slides and percussion results in line with a reloaded chart
    // (by identity, so only edited notes lose their gold). A no-op when it already is.
    void syncHitsToChart();
    // Re-aligns noteHitSpans to a freshly reloaded chart by note identity (see
    // noteHitKeys) instead of clearing — only actually-changed notes lose their gold.
    void remapNoteHitSpans ();
    // Rebuilds `slides` (the gaps the slide connectors span) from the current chart.
    void rebuildSlides ();
    // Same job for percHits: carries tap results across a reload by start time.
    void remapPercHits ();
    void drawStatusBar   (juce::Graphics&, juce::Rectangle<int>);   // fps / priority / renderer info
    void drawMessageBar  (juce::Graphics&, juce::Rectangle<int>);   // chart status + frame-skip warning
    // "Save take" button handler: segments pitchTrail and writes the notes as a MIDI
    // item on a new timestamped track below the plugin's track (2026-07 take-export work).
    void saveCurrentTake ();
    void openMidiFile    ();
    // Settings-popup callback for the Lyrics size row: stores + persists the scale,
    // then re-applies window geometry (delta-based resize; see 2026-07 lyrics-size work).
    void applyLyricScale (float newScale);

    void mouseDown  (const juce::MouseEvent&) override;
    void mouseDrag  (const juce::MouseEvent&) override;
    void mouseUp    (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&)   override;
    juce::Rectangle<int> getHighwayArea() const;

    // Returns the chartNotes index of the editable note under a component-space point,
    // or -1 if none. Uses the geometry cached by the last drawHighway() so the hit zone
    // matches what's on screen.
    int hitTestNote (juce::Point<int>) const;

    bool harmoniesMode() const;   // true when the Harmonies mode is selected

    enum class LyricMode { Scrolling, Static };
    LyricMode lyricMode { LyricMode::Scrolling };

    // Squash guard — scrolling-strip overlap handling (2026-07 squash-guard work).
    // Persisted as int (savedSquashGuard); order is part of the saved state.
    enum class SquashMode { Off, Spacing, Shrink, Hybrid };
    SquashMode squashGuard { SquashMode::Off };

    // Note markings — what the highway writes above each note bar. Lyric-only is what the
    // highway has always drawn; the pitch is the addition. Persisted as int
    // (savedNoteMarkings); order is part of the saved state.
    enum class NoteMarkings { Off, Lyric, Pitch, Both };
    NoteMarkings noteMarkings { NoteMarkings::Both };

    // Note names down the highway's left edge: the axis ends (the original), or every lane
    // that fits (rbhighway::laneLabels thins them on a tall range). laneLabelScratch is
    // reused every paint so drawing the labels allocates nothing.
    enum class PitchLabels { Ends, EveryLane };
    PitchLabels      pitchLabels { PitchLabels::Ends };
    std::vector<int> laneLabelScratch;

    // Settings -> Lane shading: Off, Piano keys or Every other lane (rbhighway::isShadedLane),
    // on a dark green background. A band behind the notes on the plain highway; on the heat,
    // the silence colour of those lanes' rows, so it never tints a heat line.
    rbhighway::LaneShading laneShading { rbhighway::LaneShading::Off };

    RBVocalSingAudioProcessor& audioProcessor;

    // ── Always-visible controls ───────────────────────────────────────────────
    // Vocal Mode segmented pair (radio group 1)
    juce::TextButton vocalSoloBtn   { "Solo" };
    juce::TextButton vocalHarmBtn   { "Harmonies" };
    // Lyric Mode segmented pair (radio group 2)
    juce::TextButton lyricScrollBtn { "Scrolling" };
    juce::TextButton lyricStaticBtn { "Static" };

    juce::TextButton settingsButton { "Settings" };
    juce::TextButton advancedButton { "Advanced" };
    juce::TextButton actionsButton  { "Actions" };
    juce::TextButton rewindBtn      { "<<" };
    juce::TextButton forwardBtn     { ">>" };
    juce::TextButton spectrogramButton { "Spectrogram" };
    // Row 2 is the three popups: Spectrogram in the left third, Actions in the middle,
    // Advanced in the right one (under Settings). The left third stood empty until the
    // spectrogram arrived, because every earlier candidate was either a mode that belongs
    // in a panel or a lone button that read as a broken pair; a popup button is neither.

    // The "!" on the Spectrogram button while its heatmap is out of date. Its own child laid
    // over the button's corner rather than button text: "Spectrogram !" does not fit the
    // button, and a component repaints itself when shown or hidden, whereas the controls
    // band is outside the region the frame loop repaints.
    struct AttentionBadge : juce::Component
    {
        AttentionBadge() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics&) override;
    };
    AttentionBadge specBadge;

    // Opt-in note editing, lives in the Actions popup under NOTE EDITING. It has no
    // button on the controls row: it is a set-once mode rather than something reached
    // constantly, and a lone toggle-styled button there read as half of a broken
    // segmented pair next to the real Solo/Harmonies and Scrolling/Static pairs.
    // When on, a mouse-press on a note bar drags its pitch; otherwise the press
    // seeks the playhead (unchanged). Forced off unless REAPER is connected and the
    // write-side API resolved. Session-only — never persisted.
    bool editMode { false };

    // ── Actions popup state ───────────────────────────────────────────────────
    // Stem / Analyse stem / Save take live in the ActionsPanel CallOutBox, not on the
    // controls row. The panel owns its own widgets and polls these three predicates on a
    // timer while it is open, so nothing here holds a pointer into a popup that the user
    // can dismiss at any moment.
    bool canEditNow()     const;   // the write-side API resolved
    bool canAlignNow()    const;   // ...plus Allow edits on
    bool canStemModeNow() const;   // the accessor API resolved
    bool canSweepNow()    const;   // ...plus Stem mode on and the transport stopped
    bool canSaveTakeNow() const;   // export API resolved, trail non-empty, transport stopped

    // ── Offline stem tools ────────────────────────────────────────────────────
    // Stem mode reads the plugin's own track directly, so the pitch readout describes the
    // *stem under the cursor* rather than the mic. It governs the offline tools only —
    // what the detection settings do is a separate question, answered by "Live-mic used".
    //
    // Persisted through savedStemMode (the audio thread never reads it, so it follows the
    // mirror pattern rather than living on the processor as an atomic). This bool is the
    // source of truth; the Actions popup's toggle only reflects and sets it, so dismissing
    // the popup mid-session cannot lose the mode.
    bool stemMode { false };

    // Applies a Stem-mode change from the Actions popup (or from the poll gate forcing it
    // off when the API is unavailable). Keeps the persisted mirror, the cached read time
    // and the accessor lifetime in one place.
    void setStemMode (bool on);

    // True when the readout should come from the stem rather than the mic: the mode is on,
    // REAPER is connected with the accessor API, and the transport is stopped. While
    // playing, the stem reaches processBlock like any other audio and the live path is
    // already correct, so this deliberately yields to it.
    bool stemReadoutActive() const;

    // Reads a window ending at the edit cursor, runs it through stemDetector, and files
    // the last hop into detHistory. Called from the poll gate, not every frame.
    void updateStemReadout();

    // Batch sweep: reads the whole stem offline and fills the pitch trail, so Save take
    // can write a reference MIDI with no playback and no singing at all. Chunked across
    // frames rather than run in one go — a 4-minute stem is ~22k detections, and a
    // blocking loop would freeze REAPER for the duration. Driven from onFrame(), which
    // keeps running while the Actions popup is open (a CallOutBox does not block VBlank),
    // so a sweep started there continues whether or not the popup is dismissed.
    void startStemSweep();
    void advanceStemSweep();
    void cancelStemSweep();
    void finishStemSweep();
    // Replaces the gold with the finished sweep's, scored by the played pass's rule.
    void scoreSweep();

    bool   sweepActive { false };
    int    sweepPct    { 0 };     // 0..99 progress, shown in the message bar and the popup
    double sweepStart  { 0.0 };   // project seconds: where the sweep began
    double sweepPos    { 0.0 };   // project seconds: next sample to read
    double sweepEnd    { 0.0 };   // project seconds: clamped against songEndTime
    rbpitch::Detector        sweepDetector;   // a third instance, independent of both others
    std::vector<TrailSample> sweepTrail;      // swapped into pitchTrail on completion
    // Every hop of the sweep as a played pass would score it: raw time, the published pitch
    // (held through the detector's hold decay, as live gold counts it) and the gate. Scored
    // into the gold on completion; a cancelled sweep leaves the gold alone, like the trail.
    struct SweptHop
    {
        double time;
        float  midiF;
        bool   voiced;
    };
    std::vector<SweptHop> sweepHops;
    std::vector<float>       sweepScratch;

    static constexpr int    kSweepChunk     = 8192;   // samples read per accessor call
    static constexpr double kSweepBudgetSec = 0.020;  // work per frame; the rest is REAPER's

    // Message-bar flash, shared by the take export and the sweep (4 s, outranks
    // chartStatus and the frame-drop warning).
    void flashMsg (const juce::String& msg);

    rbstem::AudioReader stemReader;    // one accessor, held open across frames
    rbpitch::Detector   stemDetector;  // separate instance: never shares the live state
    std::vector<float>  stemScratch;   // read buffer, reused between reads
    double lastStemReadTime { -1.0 };  // cursor position of the last read (skips re-reads)

    // How much audio to analyse per cursor position. The octave guard needs
    // kOctaveRunHops consecutive voiced hops before it believes a rival, so a single
    // window would leave it permanently unable to fire — silently dead in the one mode
    // built to inspect stems for octave errors. 150 ms is ~3600 internal samples: the
    // window fill plus ~11 hops, comfortably past the 6 required.
    static constexpr double kStemReadSec = 0.15;

    // ── Spectrogram overlay (message thread only) ─────────────────────────────
    // The switch and the cache live on the processor (audioProcessor.spectrogramOn /
    // .spectrogram) so closing the FX window keeps them; the editor only drives the build.
    // Poll rate: follow the plugin's own track and notice media edits.
    void updateSpectrogramSource();
    // Frame rate: install the blocks the cache's worker finished and read the audio for the
    // next ones, on-screen first. Only the reads run here (the REAPER API is message-thread
    // only); the transforms run on the worker, so these budgets bound accessor reads alone.
    // They were once 15 ms stopped / 4 ms playing for reads *and* transforms, and REAPER's own
    // UI stalled for the length of a build. REAPER priority caps it at one read per frame,
    // since that switch means "yield the shared UI thread".
    void advanceSpectrogram();

    static constexpr double kSpecReadBudgetPlayingSec = 0.002;
    static constexpr double kSpecReadBudgetStoppedSec = 0.004;

    // One answer to "what is the heatmap doing", shared by the popup, the highway note, the
    // progress bar, the message bar and the badge, so they cannot disagree.
    enum class SpecState { Off, NoTrack, NoAudio, Building, Ready, Stale };
    SpecState spectrogramState() const;

    // The popup's switch and Regenerate button. The switch shows and hides; the cache is kept
    // while hidden (see updateSpectrogramSource). Switching on attaches - or re-checks the kept
    // cache - at once rather than on the next poll, so the popup's status is right the moment
    // it is clicked.
    void setSpectrogramOn (bool on);
    void regenerateSpectrogram();
    // The popup's Hide chart notes. Only while the heatmap is shown: hidden notes on a plain
    // highway would look broken, with nothing on screen saying why. While hidden, the bars,
    // their labels and percussion are not drawn, the arrowhead does not snap onto lanes it
    // cannot show, and hitTestNote finds nothing, so no note can be dragged blind. Scoring
    // carries on. Flagged like out of date: the badge, and a highway note that outranks it.
    // Also on the H key (keyPressed).
    void setChartNotesHidden (bool hidden);
    bool chartNotesHidden() const noexcept
    {
        return audioProcessor.spectrogramOn && audioProcessor.spectrogramHideNotes;
    }
    // The popup's Check chart: a strip along each bar's bottom edge saying what the heatmap
    // holds at the note's pitch (SpectrogramChartCheck.h) - every column (Precision), or one
    // colour for the whole note from its conclusion (Median). Only while the heatmap is shown:
    // hidden, the cache stops building, so the check would show half a song. Hidden notes hide
    // their strips with them.
    void setChartCheckView (ChartCheckView v);
    ChartCheckView chartCheckView() const noexcept
    {
        return audioProcessor.spectrogramOn ? audioProcessor.spectrogramCheckChart : ChartCheckView::Off;
    }
    bool chartCheckOn() const noexcept { return chartCheckView() != ChartCheckView::Off; }

    // ── Chart check (message thread only) ─────────────────────────────────────
    // Every non-talkie note's result, indexed like the chart's notes. Editor-owned, like the
    // hit spans: recomputing is cheap (~1.5 us a column in Release, ~0.1 s for a whole
    // three-part song), so the results are rebuilt when the window reopens while the heatmap
    // they are read from lives on in the processor.
    struct NoteCheck
    {
        // The note it belongs to, so a chart reload can keep it (remapChartChecks).
        double    startSec { 0.0 };
        double    endSec   { 0.0 };
        VocalPart part     { VocalPart::Main };

        int           pitch    { -1 };      // the pitch it was checked at; -1 before the first
        bool          dirty    { true };    // check it again on the next pass
        bool          complete { false };   // every block under it was analysed
        std::uint32_t cacheVer { 0 };       // the cache version it was checked against
        std::int64_t  firstColumn { 0 };    // its runs index columns from here
        int           onsetColumns { 0 };   // the onset allowance: Soft start colours it from what follows

        std::vector<rbspeccheck::Run> runs;      // what Precision draws
        rbspeccheck::NoteVerdict      verdict;   // what Median draws
        rbspeccheck::BendHint         bend;      // what the cursor readout offers instead of a move
        rbspeccheck::SuggestedMove    move;      // what Align to audio does (alignedMove)
    };

    // Once per frame, after advanceSpectrogram: checks the notes that need it within a small
    // budget, on-screen notes first, then the rest of the song, so results fill ahead of the
    // playhead and while stopped. A note needs it when it has never been checked, when the
    // chart reloaded or the blocks were cleared (dirty), when its pitch moved (the drag
    // preview changes it without a chart reload), or when it was incomplete and blocks have
    // arrived since.
    void advanceChartCheck();
    void checkOneNote (std::size_t i);
    // A chart reload keeps each note's result where the note is still the same one - same
    // part, start and end - and marks every note to be checked again, so the strips do not
    // blink out on every project change while they are recomputed.
    void remapChartChecks();
    // The other parts' notes overlapping note i, for masking (talkies are left out: they
    // have no pitch line to mask).
    void collectCheckOthers (std::size_t i);

    std::vector<NoteCheck>               chartChecks;
    std::vector<rbspeccheck::Verdict>    checkVerdicts;   // one note's columns, reused
    std::vector<rbspeccheck::Verdict>    alignVerdicts;   // the same note checked at a moved pitch
    std::vector<rbspeccheck::OtherNote>  checkOthers;     // ...and its overlapping notes
    std::vector<float>                   checkScratch;    // summarise's median scratch
    int           checkChartVersion  { -1 };
    std::uint32_t checkLayoutVersion { 0 };
    std::uint32_t checkLastCacheVer  { 0 };
    bool          checkPending       { true };   // the off-screen pass may have work
    std::size_t   checkCursor        { 0 };      // where the off-screen pass resumes
    // Bumped when an on-screen note's result changes: the idle gate's input, so results
    // arriving while stopped repaint the editor, and off-screen ones cost no repaint.
    std::uint32_t checkShownVersion  { 0 };

    // The cursor readout: while stopped, what the check concluded about each part's note under
    // the edit cursor, worded as the drag that would align it with the audio ("Main D4: move up 1"), for trying
    // a note out with Allow edits. Rebuilt here when its inputs move, since paint builds no
    // strings; the idle gate already repaints on both of them (the drawn time and
    // checkShownVersion, which a dragged note's re-check bumps). A note not yet analysed is
    // left out rather than reported. A note on pitch at one end and off at the other offers a
    // bend instead of a move ("aligned, then up 1 - bend?"): moving it would put the good part off.
    void updateCheckReadout();
    juce::String  checkReadout;
    double        readoutTime  { -1.0 };
    std::uint32_t readoutShown { 0 };
    std::uint32_t readoutAny   { 0 };
    bool          readoutOn    { false };
    // Bumped when the readout's text changes: an idle-gate input, since the "[N to check]" count
    // moves as notes off screen are checked, which checkShownVersion does not follow.
    std::uint32_t readoutTextVersion { 0 };
    // Bumped by every note checked, on screen or off: what the "to check" count follows.
    std::uint32_t checkAnyVersion { 0 };

    // Stepping through notes to check, Solo mode only (harmony detection is not verified, and a
    // lead-only stem would make every harmony note a stop). A note is one to check when its
    // readout is anything but a plain "aligned" - slightly off, a move, a bend, an octave, no voice or
    // no sound; talkies and notes not analysed never are. It is the audio's evidence, not a
    // verdict: the user may trust their ear and leave it. Shift+Left / Shift+Right step the edit cursor to the previous / next
    // one, wrapping while any are left.
    bool noteToCheck (std::size_t i) const;
    void stepToNoteToCheck (bool forward);

    // Align to audio (Actions popup, NOTE EDITING): every Main note with a move (NoteCheck::move,
    // rbspeccheck::alignedMove) gets it, after a confirmation that counts the clear and the
    // slightly-off ones and offers either. "Align", not "fix": it follows the audio's evidence,
    // which the user verifies. Solo only, like stepping, and only on a finished, current check.
    // The write is one undo block, pitch only (so the source note indices stay valid), then a
    // clean reload. The choice is refused if a note it would move is no longer the same note at
    // the same pitch; any other reload (REAPER counts a click in the arrange view) is harmless.
    struct AlignMove
    {
        std::size_t note;
        int         from, to;
        bool        clear;
        void*       take;          // the note's identity, checked when the choice is made
        int         sourceIndex;
        double      start;
    };
    void alignToAudio();
    void applyAlignment (const std::vector<AlignMove>& moves, bool clearOnly);
    // The confirmation: a child overlay, not a modal window, so the editor still resizes
    // while it is open. placeConfirm() follows the window on every resize.
    std::unique_ptr<ConfirmOverlay> confirm;
    void placeConfirm();
    // Where the last step sent the cursor, and from where: a second press before the poll has
    // read the new cursor position steps on from the target, not from the old position.
    double stepFrom   { -1.0 };
    double stepTarget { -1.0 };
    // A step lands this far inside the note, so the readout - which takes the note whose start
    // is at or before the cursor - shows it, and the next step back skips it.
    static constexpr double kStepInsideSec = 0.001;

    // A small slice of each frame, like the heatmap's reads: the check runs on REAPER's UI
    // thread (Performance lesson 11). Tighter while playing, when every frame also paints;
    // REAPER priority takes it down to one note a frame.
    static constexpr double kCheckBudgetStoppedSec = 0.002;
    static constexpr double kCheckBudgetPlayingSec = 0.001;
    // How far back from a note to look for other parts' notes overlapping it. Notes are
    // sorted by start, and no sung note is anywhere near this long.
    static constexpr double kCheckOverlapLookbackSec = 30.0;

    // The popup's tuning rows. Saved to the processor at once; a new Resolution reaches the
    // cache through updateSpectrogramSource (a rebuild), the rest only the colour table.
    void setSpectrogramTuning (const rbspec::Tuning& t);
    // The [end] marker the cache clamps to, or -1 without one (see Cache::validate).
    double spectrogramEndSec() const;

    // The blocks on screen, in project time through the drawing timeline, padded a little so
    // a column straddling the edge is built with the rest. Empty before the first paint.
    rbspec::BlockRange visibleSpecBlocks() const;

    // ── Spectrogram overlay: drawing (message thread / paint only) ────────────
    // The highway background while the heatmap is on: an image the size of the highway used
    // as a ring keyed on absolute pixel column (floor (T x pixPerSec)), so scrolling writes
    // only the columns newly on screen and paint is two integer-offset blits. Updated in
    // paint rather than onFrame: paint's t is the only one guaranteed to match the blit,
    // and a settings change repaints without a frame tick.
    // lo/hi is the axis drawHighway settled on for this frame: fixed for Full range, moving
    // with the chart's sections for the Chart presets.
    void drawSpectrogram (juce::Graphics&, juce::Rectangle<int> area, double t, float lo, float hi);
    // Every block the column at kpx needs has arrived, or never will (outside the song).
    bool specColumnSettled (std::int64_t kpx) const;
    void writeSpecColumn (juce::Image::BitmapData&, int x, std::int64_t kpx);
    void releaseSpectrogramImage();

    // The popup's tuning rows, loaded from the processor's saved values. Brightness,
    // Contrast and Palette apply through a colour table, so a change never recomputes an
    // FFT; Resolution is applied to the cache by updateSpectrogramSource.
    rbspec::Tuning  specTuning;
    bool            specLutDirty { true };
    std::array<juce::PixelRGB, 256> specLut {};
    std::array<juce::PixelRGB, 256> specLutShade {};   // specLut fading from kLaneShadeColour

    static constexpr std::int64_t kNoColumn = std::numeric_limits<std::int64_t>::min();
    juce::Image                     specImage;
    std::vector<std::int64_t>       specSlotKpx;      // column held by each ring slot
    std::vector<std::uint8_t>       specSlotDone;     // ...drawn with every block it needs
    std::vector<rbspec::SampleRule> specRowMap;       // pitch row -> pixel row
    std::vector<int>                specRowLane;      // the lane each pixel row lies in
    std::vector<std::uint8_t>       specRowShade;     // ...and whether laneShading shades it
    rbhighway::LaneShading          specShadeDrawn { rbhighway::LaneShading::Off };   // the ring's
    bool                            specShadeDirty { true };    // specRowLane changed under the flags
    std::vector<std::uint8_t>       specColScratch;   // one column's levels, max over its span
    // What the ring was drawn for. Any change redraws every column.
    float         specMapLo { 0.0f }, specMapHi { -1.0f };
    float         specRingPps    { -1.0f };
    std::uint32_t specRingLayout { 0 };
    std::uint32_t specRingVersion { 0 };   // cache version at the last update

    // Thin bar across the top of the highway while building; the message bar carries the
    // percentage. The idle gate repaints on every kSpecProgressStepPct, not every block, so
    // a stopped build does not cost a full repaint per frame on top of its own budget.
    static constexpr int kSpecProgressStepPct = 5;

    // ── Note drag-edit state (message thread only) ────────────────────────────
    bool  dragActive      { false };
    int   dragNoteIndex   { -1 };   // index into chartNotes of the note being dragged
    int   dragAnchorPitch { 0 };    // pitch at mouse-down
    int   dragNewPitch    { 0 };    // current previewed pitch
    int   dragAnchorY     { 0 };    // mouse y at mouse-down

    // Geometry of the last highway paint, cached so mouse hit-testing matches the
    // on-screen bars (fMinP/fMaxP/noteH are animated per-frame). Written in drawHighway().
    juce::Rectangle<int> lastHighwayArea;
    float lastFMinP { 0.0f };
    float lastFMaxP { 0.0f };
    float lastNoteH { 0.0f };

    // Drives tooltip display for all controls (main panel + settings popup).
    // Uses a custom LookAndFeel (tooltipLaf) for 15pt font — must outlive tooltipWindow.
    std::unique_ptr<juce::LookAndFeel> tooltipLaf;
    juce::TooltipWindow tooltipWindow { this };

    std::unique_ptr<juce::FileChooser> fileChooser;

    // ── Frame driving ────────────────────────────────────────────────────────
    // Repaints are driven by the display's VBlank, not a Timer. This decouples
    // render rate (≈ display refresh) from REAPER API polling, which is gated to
    // ~20 Hz below. See chartchotic's PluginEditor for the reference pattern.
    juce::VBlankAttachment vblankAttachment;

    // Opt-in GPU rendering. Off by default (software). When enabled via the Settings
    // popup, this context is attached to the editor so JUCE rasterizes paint() on the
    // GPU from its own render thread. Detached again when toggled off. Session-only.
    juce::OpenGLContext glContext;

    // Frame cap. 0 = uncapped (free VBlank). Otherwise the minimum seconds between
    // rendered frames. Default 60 fps so high-refresh monitors don't flood REAPER's
    // shared UI thread with 120–144 repaints/sec.
    double      targetFrameInterval { 1.0 / 60.0 };
    juce::int64 lastFrameTicks      { 0 };

    // REAPER API poll gate (~20 Hz). REAPER calls only fire when this elapses.
    juce::int64 lastPollTicks       { 0 };

    // Cached per-frame state (updated in onFrame on the message thread)
    double cachedPlayTime   { 0.0 };
    int    lastStateCount   { -1 };
    bool   lastIsPlaying    { false };  // last play-state decision (refreshed in poll gate)

    // Idle-repaint gating: skip repaint() when nothing visible would change. Sentinels
    // force a paint on the first frame. See onFrame(). The pitch is tracked at
    // fractional precision — the arrowhead moves on sub-semitone changes.
    double lastPaintTime       { -1.0e18 };
    float  lastPaintPitch      { -2.0f };
    float  lastPaintHeardPitch { -2.0f };   // see the gate: in stem mode the heard
                                            //   sample moves while the atomic does not
    int    lastPaintStateCount { -2 };
    // Frame-warning paint inputs: whether the held warning is up, and which one it is —
    // the verdicts print different advice, so a switch between two bad states changes the
    // picture while a plain "something is wrong" flag would not move. The idle marker is
    // here too, so the status bar swaps to "--" the moment the transport parks.
    bool                 lastPaintWarnActive  { false };
    rbperf::FrameVerdict lastPaintWarnVerdict { rbperf::FrameVerdict::Healthy };
    bool                 lastPaintFpsIdle     { false };
    int    lastPaintLyricMode  { -1 };
    double lastPaintRate       { -1.0 };
    bool   lastPaintFlash      { false };
    // Play state is a paint input, not just a poll result: drawingOffsetSec() applies the
    // output calibration only while playing, so the whole chart shifts on the transition.
    // A stop-in-place (cursor doesn't move) changes nothing else the gate watches.
    bool   lastPaintPlaying    { false };
    // Spectrogram overlay: its state (on/off, stale, done), the blocks ready on screen, the
    // progress step and the layout. Off holds them all constant, so it costs no repaints.
    // Not the cache's version: that moves for every block finished off screen, which
    // changes nothing visible but the progress bar.
    SpecState     lastPaintSpecState    { SpecState::Off };
    int           lastPaintSpecVisReady { 0 };
    int           lastPaintSpecStep     { 0 };
    std::uint32_t lastPaintSpecLayout   { 0 };
    // Chart check: on-screen results changed (checkShownVersion), and the switch itself.
    std::uint32_t lastPaintCheckShown   { 0 };
    ChartCheckView lastPaintCheckView   { ChartCheckView::Off };
    std::uint32_t lastPaintReadoutText  { 0 };
    // Octave-guard chip state. Its own gate inputs because they move independently of
    // pitch — a steady note can cross the doubt threshold without currentMidiFloat
    // changing at all, and the visibility deadline expires with nothing else changing, so
    // without these the chip would not appear (or not clear) while the transport is idle.
    // All constant when the guard is off, so this costs no extra repaints there.
    float  lastPaintOctRatio   { -1.0f };
    bool   lastPaintOctDoubt   { false };
    bool   lastPaintOctVisible { false };
    bool   lastPaintOctDash    { false };

    // Minimum time the octave chip stays on screen after a reading. Rival evidence is
    // per-hop (~94/s) and intermittent, so without a hold the chip changed state faster
    // than a two-digit number can be read. Long enough to bridge a consonant or a few
    // rival-less hops, short enough not to linger after singing stops.
    static constexpr double kOctChipHoldSec = 0.4;
    float  heldOctRatio    { 0.0f };
    bool   heldOctDoubt    { false };
    double heldOctUntil       { 0.0 };   // a reading is still worth showing
    double heldOctVoicedUntil { 0.0 };   // ...and, failing that, "no rival here"
    // Both decided in onFrame(), consumed by drawStats — see the latch there.
    bool   octChipVisible     { false };
    bool   octChipDashVisible { false };

    // Measured duration of the last paint() (seconds), used by onFrame() to cap paint's
    // duty cycle so a heavy (large-window) paint can't starve REAPER's UI thread.
    double lastPaintSeconds { 0.0 };
    // Per-section paint EMAs (ms), written and shown only in RB_PAINT_PROFILE builds
    // (status-bar hw/ly/st/bar diagnostics). Members exist unconditionally so the
    // class layout is identical under both flag values.
    double profHighwayMs { 0.0 };
    double profLyricsMs  { 0.0 };
    double profStatsMs   { 0.0 };
    double profBarsMs    { 0.0 };
    // drawHighway sub-section EMAs (ms): bg = background fill + section math + lane
    // grid + range labels + playhead; bars = note bars + bend connectors; text =
    // inline lyric labels (timed separately inside the note loop — the fills-vs-text
    // split is what decides §d1); ov = range-shift markers + separators + arrowhead.
    double profHwBgMs   { 0.0 };
    double profHwBarsMs { 0.0 };
    double profHwTextMs { 0.0 };
    double profHwOvMs   { 0.0 };
    // Which fixed window-size preset the profile-build 'S' key applied last (cycles
    // default → 2×-width → big, keyPressed()) so grid measurements are reproducible.
    int    profSizePreset { 0 };
    static constexpr double kBusyFactor = 3.0;  // paint ≤ ~1/3 of wall time under load
    // Tolerance on the Frame cap, as a fraction of the target interval. A cap equal to the
    // display refresh rate lands each VBlank a hair either side of the interval, and a
    // strict comparison then rejects roughly one in six — see the frameGate comment in
    // onFrame(). Applies to the cap only, never to the paint-budget floor.
    static constexpr double kFrameSlack = 0.1;

    // When true, the paint-budget cap is applied (REAPER stays responsive, plugin may skip
    // frames). When false (default), the plugin renders as fast as it can.
    bool reaperPriority { false };

    // Output calibration (ms) — how late the song reaches the listener's ears, subtracted
    // from render time in paint() so the note at the playhead line is the one they hear.
    // Applies only while the transport is playing; see drawingOffsetSec().
    int    latencyOffsetMs { 0 };
    // Input calibration (ms) — how late a detection is filed relative to when the sound
    // was actually made: the mic/interface input latency plus the analysis chain (window
    // fill + median, measured in tests/DetectionLatencyTests.cpp at ~5 ms for a phrase-start
    // onset and ~29 ms for a mid-phrase legato step). Independent of latencyOffsetMs
    // because it compensates a different physical delay — sharing one number forced a
    // choice between the chart sitting on the audio and the trail sitting on the chart.
    int    inputOffsetMs  { 0 };
    // Does the *output* offset apply to detected pitch as well? A live singer's voice is
    // timestamped only after the song has travelled out to their ears and back, so that
    // round trip must be shifted back onto the chart on top of the input offset. Playback
    // (a stem, a recorded take) never made that trip and is already at its true project
    // time. See detectionOffsetSec().
    // Lives on the processor now (the audio thread reads it to pick the tuning), so
    // there is no editor-side copy to keep in sync — read it where it is needed.
    bool liveMicUsed() const
    {
        return audioProcessor.savedLiveMicInput.load();
    }
    // Session-only scroll rate (px/s) — drives both highway and lyric strips together.
    float  pixPerSec       { 200.0f };
    // Lyric-strip scale (1.0 = 100%) — scales strip text and the strip heights
    // themselves (2026-07 lyrics-size work). Highway inline labels are not covered.
    float  lyricScale      { 1.0f };
    // Session-only playback rate (1.0 = normal). Owned locally since GetPlayRate doesn't
    // load in this REAPER version; stepped by Up/Down keys and passed to CSurf_OnPlayRateChange.
    double cachedPlayRate  { 1.0 };
    // Whether out-of-range singing pitch is wrapped by octave onto the chart range.
    bool  octaveWrap      { true };
    // Traffic-light GREAT window in cents (100 = one semitone); CLOSE is 2× this.
    // Settings stepper ±25/±50/±75/±100.
    int   pitchTolCents   { 50 };
    // Whether the sung-pitch contour draws on the highway. Off skips capture and
    // draw; the pass-lifecycle clears stay unconditional so stale trail can't linger.
    bool  pitchTrailOn    { true };
    // Smooth playhead: estimate the drawn position between audio blocks (rbsmooth). Off by
    // default out of caution - it is new per-frame behaviour - not because it is less
    // accurate: unsmoothed, a large buffer draws a position up to one block late.
    bool  smoothPlayheadOn { false };
    rbsmooth::Estimator smoothEstimator;
    // What drawTime() is based on: the estimate while smoothing, else cachedPlayTime.
    // Set once per accepted frame in onFrame, so the picture and every mouse hit-test between
    // frames agree on one position. cachedPlayTime stays the reported (raw) position.
    double displayPlayTime { 0.0 };
    // Audible lead (rblead): how far displayPlayTime runs ahead of what is heard while
    // playing, measured against REAPER's GetPlayPosition() once per poll. Applied through
    // appliedLeadSec() when autoLeadOn.
    rblead::LeadFilter leadFilter;
    bool autoLeadOn { true };           // Settings: Compensate REAPER latency
    bool leadSamplePending { false };   // a poll ran this frame; sample after displayPlayTime

    // Note-hit tracking: per-note spans of playback time sung within the scoring
    // tolerance, index-aligned with chartNotes. drawHighway fills the covered
    // portions of each bar gold; the per-note coverage ratio is the building block
    // for phrase-level scoring later. Accumulation only happens while the transport
    // is actually playing (REAPER path) — while stopped the tracked time follows the
    // edit cursor, so cursor moves must not count as singing or fire the reset.
    // Highlights persist while stopped so the take can be reviewed; hitResetPending
    // arms on any time discontinuity (seek, loop wrap) *and* on every stopped→playing
    // transition (onFrame poll gate — uniform across REAPER cursor-on-stop prefs),
    // then the next sung pass starts from a clean slate. Chart reloads remap the
    // spans by note identity (remapNoteHitSpans) instead of clearing. (Could become
    // a setting if a keep-across-passes workflow surfaces.)
    std::vector<std::vector<std::pair<double, double>>> noteHitSpans;
    int    noteHitVersion   { -1 };
    double lastHitTrackTime { -1.0 };   // previous frame's play time; <0 = no history
    bool   hitResetPending  { true };   // clear spans when accumulation next resumes

    // Identity snapshot of the chart the spans are aligned to. On reload, a note
    // matching on (startTime, endTime, part) keeps its gold if its pitch is also
    // unchanged — so editing one note drops only that note's spans, and unrelated
    // project changes (which still trigger a chart re-read) drop nothing.
    // slidePrevEnd/slidePrevPitch describe the note before a "+" slide note (-1 when the
    // note is not a slide): editing that note moves the slide's target line, so the
    // slide's gold must drop even though the "+" note itself is unchanged.
    struct NoteKey { double start, end; VocalPart part; int pitch;
                     double slidePrevEnd; int slidePrevPitch; };
    std::vector<NoteKey> noteHitKeys;
    // Spans parked during a transient empty reload (still aligned with the preserved
    // noteHitKeys); the next non-empty remap consumes them, so a mid-flush failed
    // chart read doesn't permanently lose the gold. See remapNoteHitSpans().
    std::vector<std::vector<std::pair<double, double>>> parkedHitSpans;

    // Slide connectors. A slide's diagonal fills the gap between a note and its following
    // "+" note, which no MIDI note covers, so it is scored separately: against a straight
    // line between the two pitches (rbslide::hitInterval). One entry per connector that
    // has width, in chart order (sorted by gap end = the "+" note's start); slideMaxGap
    // bounds the scan, since gap starts are not sorted across parts. The predecessor rule
    // must match the draw loop's: the previous same-part note in sorted order.
    struct SlideRef { rbslide::Gap gap; std::size_t noteIdx; std::size_t prevIdx; };
    std::vector<SlideRef> slides;
    double slideMaxGap { 0.0 };
    // Hit spans per slide, index-aligned with chart notes and keyed on the "+" note.
    // Same lifecycle as noteHitSpans in every respect (reset, park, remap).
    std::vector<std::vector<std::pair<double, double>>> slideHitSpans;
    std::vector<std::vector<std::pair<double, double>>> parkedSlideSpans;

    // Percussion results, index-aligned with getChartPercussion(). Same lifecycle as the
    // note-hit spans above in every respect: scored only while playing, kept while stopped
    // for review, cleared by hitResetPending, remapped on reload (by start time — see
    // remapPercHits) and parked across a transient empty read.
    std::vector<rbperc::Hit> percHits;
    std::vector<double>      percHitKeys;     // start times percHits is aligned to
    std::vector<rbperc::Hit> parkedPercHits;

    // Detection time up to which percussion windows have been resolved (hit or miss).
    // Moved by discontinuities and pass resets so a seek never calls skipped notes missed.
    double percResolvedUpTo { -1.0 };

    // Pitch trail: the sung fractional pitch of the current pass, one sample per hop,
    // time-ascending. Raw in both axes — unsnapped/unwrapped pitch (octave wrapping is
    // applied per-sample at draw so the toggle and section transitions apply live) and
    // raw project time (drawHighway applies the Calibration offset, so the take export
    // gets true project time); pitch < 0 is a gap marker that breaks the drawn contour.
    // Cleared on a new pass with the hit spans; survives chart reloads (references no notes).
    std::vector<TrailSample> pitchTrail;

    // Recent detections backing heardDetection(), so the playhead-line marker can show
    // the audio being heard rather than the newest analysed. Deliberately independent of
    // the Pitch Trail setting and of the pass lifecycle — a plain rolling window, never
    // cleared. 256 samples is ~2.7 s at the ~94 Hz hop rate, ample for the +500 ms maximum
    // Calibration even with dropped frames.
    static constexpr int kDetHistorySize = 256;
    std::array<TrailSample, kDetHistorySize> detHistory {};
    int detHistoryHead  { 0 };   // next write slot
    int detHistoryCount { 0 };   // entries written, saturating at kDetHistorySize

    // Reusable scratch buffer for draining audioProcessor's per-hop pitch queue
    // in updateNoteHits() — reused every frame to avoid per-frame allocation.
    std::vector<RBVocalSingAudioProcessor::HopSample> hopScratch;
    // The played pass's scoring state (HopScoring).
    HopScoring liveScoring;
    // Longest interval one hop's estimate may cover. Hops are ~10.7 ms apart; this only
    // matters if the stream has a hole (a stalled UI overflowing the hop queue).
    static constexpr double kMaxHopGapSec = 0.05;

    // Transient message-bar flash (take-export feedback). Drawn by drawMessageBar with
    // priority over chartStatus until flashUntil (seconds, Time::getMillisecondCounterHiRes
    // clock) — chartStatus alone would be overwritten ~50 ms later by the post-export
    // chart reload.
    juce::String flashMessage;
    double       flashUntil { 0.0 };

    // Scrolling-strip lyric pixel widths (getStringWidthFloat is a per-glyph walk),
    // index-aligned with chartNotes and shared by both strips; -1 = not yet measured
    // (lazily filled in drawLyricStrip). Invalidated via getChartVersion() plus the
    // strip font height, since the Lyrics size setting rescales the font.
    std::vector<float> lyricWidthCache;
    int                lyricWidthCacheVersion { -1 };
    float              lyricWidthCacheFontH   { -1.0f };

    // Scrolling-pill scratch for the squash-guard passes (2026-07 squash-guard work): refilled
    // per strip per frame (collect → adjust → draw). A member so its capacity persists
    // across frames — after warm-up paint does no allocation.
    struct ScrollPill { int noteIdx; float anchorX, x, tw, drawW; };
    std::vector<ScrollPill> pillScratch;

    // Inline-label lyric widths, the highway's own copy of the cache above — same shape,
    // different font (the strip's rescales with the Lyrics size setting; the highway's is a
    // fixed 10 pt), so the two cannot share one table.
    std::vector<float> hwLabelWidthCache;
    int                hwLabelWidthCacheVersion { -1 };
    float              hwLabelWidthCacheFontH   { -1.0f };

    // Pitch-mark widths, indexed by MIDI pitch. Only 128 strings exist at one fixed font,
    // so this needs no chart-version key — just the font height it was measured at.
    // -1 = not yet measured.
    std::array<float, 128> hwPitchMarkWidths {};
    float                  hwPitchMarkWidthsFontH { -1.0f };
    // The pitch labels' twin: bare note names, for the backing behind each axis label.
    std::array<float, 128> hwNoteNameWidths {};
    float                  hwNoteNameWidthsFontH { -1.0f };

    // Note-marking scratch for the collect → place → draw passes over the visible notes,
    // members for the same reason pillScratch is: capacity persists, so paint allocates
    // nothing after warm-up. Written from paint() — safe on the message thread, and JUCE's
    // attachTo GL path holds the MessageManagerLock around paint (Performance lessons §5),
    // but this joins the chart snapshot on the list of state a full decoupled
    // renderOpenGL() pivot would have to deal with.
    std::vector<rbmark::Candidate> markScratch;
    std::vector<char>              markAccepted;

    // Static-lyric-mode phrase layout cache (2026-07 paint phase, c5): the
    // collected syllable list + measured widths for one (strip, role) slot, rebuilt
    // only when the chart, phrase index, or font changes — while inside a phrase,
    // drawing does no collecting or measuring. Colour stays per-frame (depends on t).
    struct PhrasePartLayout
    {
        juce::String text, glue;
        double       start, end;
        VocalPart    part;
        float        textW, glueW;
    };
    struct PhraseLayoutCache
    {
        int   chartVersion { -1 };
        int   phraseIdx    { -1 };
        float fontHeight   { -1.0f };
        std::vector<PhrasePartLayout> parts;
        float totalW { 0.0f };
    };
    PhraseLayoutCache phraseLayouts[4];   // {bottom, top} strip × {current, preview}
    const PhraseLayoutCache& getPhraseLayout (bool harmonyStrip, bool preview,
                                              int phraseIdx, const PhraseInfo& phrase,
                                              const juce::Font& font);

    // Lyric-strip fonts, constructed once per lyricScale value — juce::Font
    // construction does typeface-cache lookups, so building them per frame in paint
    // was wasted work (2026-07 paint phase, c6). Rebuilt lazily at the top of
    // drawLyricStrip when the Lyrics size setting changes; base sizes 15 / 11 pt.
    juce::Font lyricFontCurrent { 15.0f, juce::Font::bold };  // pills + static current row
    juce::Font lyricFontPreview { 11.0f, juce::Font::bold };  // static preview row
    float      lyricFontsScale  { 1.0f };  // the lyricScale the fonts were built at

    // ── Frame accounting ─────────────────────────────────────────────────────
    // Three counters differentiated over a ~1 s window in onFrame(), feeding
    // rbperf::classifyFrames. They are counted rather than modelled because the figure
    // they replaced was modelled — derived from how long paint() took — and so read a
    // contented 60 fps through a scrub that was delivering about 3 (2026-08-29).
    //
    // Each answers a different question, and the three together say which stage is at
    // fault: ticks = is REAPER still handing us the VBlank callback, requested = did the
    // idle gate want a frame, delivered = did one reach the screen.
    uint32_t frameTicks      { 0 };   // onFrame() entries, counted before the throttle
    uint32_t paintsRequested { 0 };   // repaint() calls the idle gate approved
    // Written from paint(), which runs on the OpenGL thread when a context is attached.
    // JUCE holds the MessageManagerLock around it (attachTo with component painting does), so
    // the neighbouring lastPaintSeconds gets away with being plain — but a counter is one
    // relaxed increment and should not lean on that.
    std::atomic<uint32_t> paintsDelivered { 0 };
    uint32_t    snapTicks     { 0 };  // counter values at the last window close
    uint32_t    snapRequested { 0 };
    uint32_t    snapDelivered { 0 };
    juce::int64 lastRateTicks { 0 };

    // Perf signals computed in onFrame(), shown by drawStatusBar() and drawMessageBar().
    rbperf::FrameVerdict frameVerdict { rbperf::FrameVerdict::Healthy };
    double displayFps    { 0.0 };   // measured frames delivered per second
    double requestedFps  { 0.0 };   // measured frames asked for per second
    double tickFps       { 0.0 };   // measured onFrame() calls per second
    double achievableFps { 0.0 };   // modelled: the best rate paint + the budget allow
    // Nothing is asking for frames, so the measured rate describes nothing. Distinguished
    // from a real reading in the status bar rather than left showing whatever the last busy
    // second happened to produce — a stale "12 fps" on a parked transport reads as a fault
    // that is not there (found 2026-08-29). Same floor the health rule uses.
    bool fpsIdle { true };

    // The frame warning is held on screen after the fault clears, the way the take-export
    // flash is: the faults it reports are bursty by nature (a playhead drag ends the moment
    // the user pauses to read) and an amber bar that vanishes as you look at it cannot be
    // read at all. Re-armed on every bad window, so a persistent fault simply stays up.
    static constexpr double kFrameWarnHoldSec = 5.0;
    double               frameWarnUntil  { 0.0 };
    bool                 frameWarnActive { false };   // decided in onFrame, read by paint
    // The verdict and figures as they were when the warning armed. Without latching, the
    // held message would redraw itself with the healthy numbers that replaced them.
    rbperf::FrameVerdict warnVerdict   { rbperf::FrameVerdict::Healthy };
    double warnDelivered  { 0.0 };
    double warnRequested  { 0.0 };
    double warnAchievable { 0.0 };

    // Large-buffer hint (rbperf::positionLimited). While playing, the picture can only move
    // when the reported position does, so a large audio buffer caps the frame rate below
    // anything the frame warning looks at. Counted per tick, before the throttle, so the
    // measured rate is what the editor could have drawn from - not what it chose to draw.
    uint32_t positionChanges      { 0 };
    uint32_t snapPositionChanges  { 0 };
    double   lastSeenPlayPos      { -1.0 };
    bool     positionWindowPlaying { false };  // playing on every tick of this window
    double   positionFps          { 0.0 };     // measured; also in the profile readout
    rbperf::BufferLimitStreak bufferStreak;
    // Held and latched exactly like the frame warning, for the same reason.
    double   bufferHintUntil      { 0.0 };
    bool     bufferHintActive     { false };   // decided in onFrame, read by paint
    double   hintPositionFps      { 0.0 };
    int      hintBlockSize        { 0 };
    bool     lastPaintBufferHint  { false };

    // The rate the user asked for: the Frame cap, or 60 when uncapped. Both the health
    // verdict and the status bar need it, and two copies of the uncapped fallback would
    // drift the moment one was retuned.
    double capFps() const
    {
        return (targetFrameInterval > 0.0) ? (1.0 / targetFrameInterval) : 60.0;
    }
    // Achieved detector hop rate (detections/s), differentiated from the processor's
    // monotonic profDetectCount over a ~1 s window in onFrame(). Shown only in
    // RB_PITCH_PROFILE builds; members exist unconditionally (see the paint EMAs).
    double        displayHopsPerSec { 0.0 };
    uint32_t      lastHopCountSnap  { 0 };
    juce::int64   lastHopRateTicks  { 0 };

    static constexpr int   kWindowW   = 600;
    static constexpr int   kControlsRowH = 40;                  // one row of buttons
    static constexpr int   kControlsH    = 2 * kControlsRowH;   // row 1 + row 2
    static constexpr int   kStatsH    = 70;   // time/pitch/light row (painted only — no widgets)
    static constexpr int   kStatusH   = 22;   // fps / priority / renderer info bar
    static constexpr int   kMessageH  = 22;   // chart status + frame-skip warning bar
    static constexpr int   kLyricBaseH = 46;  // 28 current row + 18 preview row at 100% scale
    // How far back from the left edge to start scanning notes each frame.
    static constexpr double kNoteLookback = 5.0;  // seconds
    // Note markings: the inline label row's height, and the gap between the lyric and the
    // pitch mark when a note carries both. kMarkH is the same 12 px the inline lyric has
    // always been drawn with — it is the label's collision height as well as its box, so
    // the two must not drift apart.
    static constexpr float kMarkH   = 12.0f;
    static constexpr float kMarkGap = 4.0f;
    // Solo base height; Harmonies adds a second (top) lyric strip. The + kControlsRowH keeps
    // the highway the same height now that the controls band is two rows: getHighwayArea()
    // subtracts the whole band, so growing one without the other silently shrinks the
    // highway. The same rule ran in reverse when the stats band's widget row moved into
    // controls row 2 — kStatsH and this both shrank by it, so the highway did not move.
    static constexpr int   kWindowBaseH   = 375 + kMessageH + kControlsRowH;  // kControlsH + kStatusH + kMessageH + kStatsH + kLyricBaseH + highway, at 100% lyric scale
    // Strip and window heights are computed from lyricScale (2026-07 lyrics-size work): the
    // strips scale and the default window height follows, keeping the highway height
    // constant. At 100% these equal the old kLyricH / kWindowH / kWindowHHarm values.
    int lyricStripH() const { return juce::roundToInt (kLyricBaseH * lyricScale); }
    int windowH()     const { return kWindowBaseH - kLyricBaseH + lyricStripH(); }
    int windowHHarm() const { return windowH() + lyricStripH(); }

    // Seconds to subtract from a detection's raw project time to place it on the chart —
    // the single point of truth for the detection timeline. The input offset always
    // applies (the analysis chain files every estimate late regardless of source); the
    // output offset is added only for a live mic, whose voice also made the round trip
    // out to the singer's ears and back (see liveMicInput). Both zero reproduces the
    // pre-split behaviour exactly, which is what an old saved session loads as.
    //
    // A live mic also takes the measured REAPER lead (appliedLeadSec): the singer hears a
    // note that much after it was rendered and sings to what they hear. Applied whether or
    // not the transport is playing, unlike the drawing side, so a captured trail stays on
    // its notes when reviewed stopped - the same reason the output offset is not gated here.
    double detectionOffsetSec() const
    {
        return (inputOffsetMs + (liveMicUsed() ? latencyOffsetMs : 0)) / 1000.0
             + (liveMicUsed() ? appliedLeadSec() : 0.0);
    }

    // The measured render-ahead lead (rblead), when "Compensate REAPER latency" is on and a
    // value exists; 0 otherwise. REAPER-only: GetPlayPosition is what it is measured
    // against. Clamped, so a filter that somehow held a negative or huge value cannot fling
    // the chart.
    double appliedLeadSec() const
    {
        if (! autoLeadOn || ! audioProcessor.reaperApi.isLoaded() || ! leadFilter.hasValue())
            return 0.0;
        return juce::jlimit (0.0, rblead::kMaxPlausibleSec, leadFilter.value());
    }

    // Seconds to subtract from the drawn position (displayPlayTime) to get the drawing
    // timeline: Output calib plus, when compensating, the measured REAPER lead - REAPER
    // renders ahead of what is heard (~270 ms at 128-sample blocks with anticipative FX,
    // measured 2026-11-12), and the drawn position is the rendered one. Gated on the
    // transport actually playing: while stopped, cachedPlayTime is the edit cursor, a true
    // project position with no audio in flight, so there is no monitoring latency to
    // cancel — applying it anyway drew the chart latencyOffsetMs away from the cursor and
    // made "park the cursor on a note start" report a sync error that wasn't there
    // (found 2026-08-08). Only the REAPER path knows the play state; the file fallback's
    // host playhead only advances during playback, so treat it as always playing.
    // This shifts chart and trail together — both are mapped through the same t — so
    // their alignment to each other is identical in both transport states.
    double drawingOffsetSec() const
    {
        const bool stopped = audioProcessor.reaperApi.isLoaded() && ! lastIsPlaying;
        return stopped ? 0.0 : latencyOffsetMs / 1000.0 + appliedLeadSec();
    }

    // The drawing timeline's current time: what chart geometry, the arrowhead, hit-testing
    // and click-to-seek are all positioned against. Every consumer goes through here so the
    // picture and the mouse can never disagree about where "now" is. Scoring does not: it
    // stays on the detection timeline (updateNoteHits), and raw positions stay raw.
    double drawTime() const
    {
        return displayPlayTime - drawingOffsetSec();
    }

    // True while the drawn position is an estimate: setting on, REAPER path (the play
    // state that resets the estimate is a REAPER poll), transport playing.
    bool smoothingNow() const
    {
        return smoothPlayheadOn && audioProcessor.reaperApi.isLoaded() && lastIsPlaying;
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RBVocalSingAudioProcessorEditor)
};
