#include "PluginEditor.h"

// What the Actions popup runs: Save take, Analyse stem (the offline sweep), Stem readout,
// and the predicates that enable its buttons. Align to audio, on the same popup, lives with
// the chart check in PluginEditorSpectrogram.cpp.

// ─── Save take (pitch trail → MIDI on a new track) ────────────────────────────
// the 2026-07 take-export work. Message thread (button handler) — REAPER calls are safe here.
// The trail is frozen: enablement requires a stopped transport, and updateNoteHits()
// stops appending the moment playback stops.
// Trail samples are raw project time, so the export deliberately ignores Calibration:
// the notes line up with the audio waveform, and a chart built from them is neutral
// about whatever monitoring latency this rig (or the target console) happens to have.

void RBVocalSingAudioProcessorEditor::saveCurrentTake()
{
    auto& api = audioProcessor.reaperApi;
    if (lastIsPlaying || ! api.isLoaded() || ! api.canExportTake())
        return;   // enablement prevents this; defensive against a stale click

    const auto flash = [this] (const juce::String& msg) { flashMsg (msg); };

    const auto notes = rbtake::segmentPitchTrail (pitchTrail,
                                                  audioProcessor.segmentationParams());
    if (notes.empty())
    {
        flash ("No take to save - sing a pass first.");
        return;
    }

    // Insert below the plugin's own track, asked from REAPER *now* (a handover-time
    // capture can be null — the FX isn't attached to its track yet during
    // instantiation). IP_TRACKNUMBER is 1-based, which is exactly the 0-based index
    // of the slot after the track; 0 / -1 (not found / master) falls back to
    // appending at the end of the project.
    int insertIdx = api.CountTracks (nullptr);
    if (audioProcessor.reaperHost != nullptr)
        if (void* selfTrack = audioProcessor.reaperHost->getReaperParent (1))
        {
            const int trackNum = (int) api.GetMediaTrackInfo_Value (selfTrack, "IP_TRACKNUMBER");
            if (trackNum > 0)
                insertIdx = trackNum;
        }

    const juce::String trackName = "RB Vocal Sing "
        + juce::Time::getCurrentTime().formatted ("%Y%m%d %H%M");

    api.Undo_BeginBlock2 (nullptr);

    api.InsertTrackAtIndex (insertIdx, false);   // false = bare track, no default FX
    if (api.TrackList_AdjustWindows)
        api.TrackList_AdjustWindows (false);

    void* newTrack = api.GetTrack (nullptr, insertIdx);
    if (newTrack == nullptr)
    {
        api.Undo_EndBlock2 (nullptr, "Save RB vocal take as MIDI", -1);
        flash ("Take export failed - could not create track.");
        return;
    }

    // GetSetMediaTrackInfo_String reads the new value through the (mutable) buffer.
    char nameBuf[64] = {};
    trackName.copyToUTF8 (nameBuf, sizeof (nameBuf));
    api.GetSetMediaTrackInfo_String (newTrack, "P_NAME", nameBuf, true);

    void* item = api.CreateNewMIDIItemInProj (newTrack, notes.front().startTime,
                                              notes.back().endTime, nullptr);  // seconds
    void* take = item != nullptr ? api.GetActiveTake (item) : nullptr;
    if (take == nullptr)
    {
        api.Undo_EndBlock2 (nullptr, "Save RB vocal take as MIDI", -1);
        flash ("Take export failed - could not create MIDI item.");
        lastStateCount = -1;   // the bare track was still inserted → clean reload
        return;
    }

    const bool noSort = true;
    for (const auto& n : notes)
        api.MIDI_InsertNote (take, false, false,
                             api.MIDI_GetPPQPosFromProjTime (take, n.startTime),
                             api.MIDI_GetPPQPosFromProjTime (take, n.endTime),
                             0, n.pitch, 96, &noSort);
    api.MIDI_Sort (take);
    api.MarkTrackItemsDirty (newTrack, item);

    api.Undo_EndBlock2 (nullptr, "Save RB vocal take as MIDI", -1);
    if (api.UpdateArrange)
        api.UpdateArrange();

    // No track/item/take pointers survive this handler — an undo of the export must
    // leave nothing stale. The forced reload re-syncs the chart view.
    lastStateCount = -1;
    flash ("Saved take: " + juce::String ((int) notes.size()) + " notes - " + trackName);
}

// ─── Offline stem sweep (whole track → pitch trail) ───────────────────────────
// Reads the entire stem through the accessor and fills the pitch trail from it, so Save
// take can write a reference MIDI with no playback and no singing. Same detector code as
// the live path, deliberately: an offline sweep and a real-time pass over the same audio
// must agree, which is what makes the exported notes trustworthy.
//
// Chunked across frames. A 4-minute stem is ~22k detections; a blocking loop would freeze
// REAPER for the whole of it, and every REAPER call here has to stay on the message
// thread anyway, so a background thread would buy nothing without a handoff.

void RBVocalSingAudioProcessorEditor::startStemSweep()
{
    if (sweepActive)
        return;

    const auto& api = audioProcessor.reaperApi;
    if (! api.canAnalyzeOffline() || lastIsPlaying)
        return;

    void* selfTrack = (audioProcessor.reaperHost != nullptr)
                          ? audioProcessor.reaperHost->getReaperParent (1)
                          : nullptr;
    if (selfTrack == nullptr)
    {
        flashMsg ("Cannot find this plugin's own track.");
        return;
    }

    if (! stemReader.isOpen() || stemReader.getTrack() != selfTrack)
        if (! stemReader.open (api, selfTrack))
        {
            flashMsg ("Could not open this track's audio for reading.");
            return;
        }

    stemReader.refresh();

    const double rate = audioProcessor.getSampleRate();
    if (rate <= 0.0)
        return;

    sweepStart = stemReader.startTime();
    sweepEnd   = stemReader.endTime();

    // Clamp against the song end. The accessor spans every item on the track, so a stray
    // clip parked far down the timeline would otherwise turn a 4-minute stem into a scan
    // of everything up to it. songEndTime is the EVENTS [end] marker, falling back to the
    // last charted note — and it is read before the no-vocal-track bail precisely so this
    // failsafe exists while charting from scratch.
    const double songEnd = audioProcessor.songEndTime;
    if (songEnd > 0.0)
        sweepEnd = std::min (sweepEnd, songEnd);

    if (sweepEnd <= sweepStart)
    {
        flashMsg ("No audio found on this track to analyse.");
        return;
    }

    sweepPos = sweepStart;
    sweepTrail.clear();
    sweepHops.clear();

    sweepDetector.prepare (rate);

    // The hold decay is deliberately left at its default: a hop whose gate is open but
    // whose clarity was rejected publishes a held pitch and the trail records it, so a
    // different holdCycles here would make a swept trail disagree with a sung pass over
    // the same stem.
    sweepDetector.setParams (audioProcessor.detectorParams());

    sweepActive = true;
    sweepPct    = 0;
    flashMsg ("Analysing stem...");
}

void RBVocalSingAudioProcessorEditor::advanceStemSweep()
{
    const double rate = audioProcessor.getSampleRate();
    if (rate <= 0.0 || ! stemReader.isOpen())
    {
        cancelStemSweep();
        return;
    }

    if (sweepScratch.size() < (size_t) kSweepChunk)
        sweepScratch.resize ((size_t) kSweepChunk);

    const double      ticksPerSec = (double) juce::Time::getHighResolutionTicksPerSecond();
    const juce::int64 deadline    = juce::Time::getHighResolutionTicks()
                                        + (juce::int64) (kSweepBudgetSec * ticksPerSec);

    while (sweepPos < sweepEnd)
    {
        const double remaining = (sweepEnd - sweepPos) * rate;
        const int    numRead   = (int) std::min ((double) kSweepChunk, std::ceil (remaining));
        if (numRead <= 0)
            break;

        // A range with no audio (a gap between items) comes back as silence, which the
        // detector reads as unvoiced and the trail records as a gap marker — so the
        // segmenter ends a note there instead of smearing one across the gap.
        const double chunkStart = sweepPos;
        stemReader.readMono (chunkStart, rate, numRead, sweepScratch.data());

        // The ring carries across chunks (no prepare() here), so hops flow continuously
        // over the boundaries exactly as they would in one long read.
        rbpitch::DetectorResult hop;
        for (int i = 0; i < numRead; ++i)
            if (sweepDetector.pushSample (sweepScratch[(size_t) i], hop))
            {
                // Raw project time, anchored at the window centre — the same correction
                // processBlock applies. Raw keeps the export neutral about calibration,
                // which is what lets the written MIDI line up with the waveform.
                const double t = std::max (0.0, chunkStart + (double) i / rate
                                                    - sweepDetector.windowCentreSeconds());

                // Every hop, as processBlock queues it for a played pass to score.
                sweepHops.push_back ({ t, hop.midiFloat, hop.aboveGate });

                if (hop.aboveGate && hop.midiFloat >= 0.0f)
                    sweepTrail.push_back ({ t, hop.midiFloat, hop.octaveRatio, hop.octaveDoubt });
                else if (! sweepTrail.empty() && sweepTrail.back().pitch >= 0.0f)
                    sweepTrail.push_back ({ t, -1.0f });
            }

        sweepPos = chunkStart + (double) numRead / rate;

        if (juce::Time::getHighResolutionTicks() >= deadline)
            break;
    }

    if (sweepPos >= sweepEnd)
    {
        finishStemSweep();
        return;
    }

    // Kept on the editor as well as flashed: the Actions popup's Cancel button shows it,
    // and the popup polls rather than being pushed to.
    const double span = sweepEnd - sweepStart;
    sweepPct = (span > 0.0)
                 ? juce::jlimit (0, 99, (int) ((sweepPos - sweepStart) / span * 100.0))
                 : 0;
    flashMsg ("Analysing stem... " + juce::String (sweepPct) + "%");
}

void RBVocalSingAudioProcessorEditor::finishStemSweep()
{
    sweepActive = false;
    sweepPct    = 0;

    // Replaces whatever take was on screen: the sweep *is* the new take, and Save take
    // operates on exactly what the highway shows.
    pitchTrail = std::move (sweepTrail);
    sweepTrail.clear();

    // And the gold with it, scored as a played pass of the stem would score it, so the whole
    // song reads MPM beside the chart check with nothing played. Like the trail, it stays
    // while stopped and is replaced when play starts a new pass.
    scoreSweep();
    sweepHops.clear();

    size_t voiced = 0;
    for (const auto& s : pitchTrail)
        if (s.pitch >= 0.0f) ++voiced;

    if (voiced == 0)
        flashMsg ("Stem analysed - no pitch found. Check the Mic gate and the track audio.");
    else
        flashMsg ("Stem analysed - " + juce::String ((int) voiced)
                  + " points. Save take (in Actions) writes the MIDI.");
}

void RBVocalSingAudioProcessorEditor::cancelStemSweep()
{
    if (! sweepActive)
        return;

    sweepActive = false;
    sweepPct    = 0;
    sweepTrail.clear();          // a half-swept trail is not a take
    sweepHops.clear();           // nor half-swept gold
    flashMsg ("Stem analysis cancelled.");
}

// ─── Offline stem readout (cursor-follow) ─────────────────────────────────────
// While stopped, REAPER delivers no audio to processBlock, so a stem under the cursor
// reads as nothing. These two read it directly through the accessor instead, so the whole
// stats band — pitch, note name, Hz, traffic light and the octave chip — describes the
// stem at the cursor. Nothing in the drawing code changes: the result is filed into
// detHistory, which heardDetection() already treats as the source of truth.

bool RBVocalSingAudioProcessorEditor::stemReadoutActive() const
{
    return stemMode
        && audioProcessor.reaperApi.isLoaded()
        && audioProcessor.reaperApi.canAnalyzeOffline()
        && ! lastIsPlaying;
}

// ─── Actions popup predicates ─────────────────────────────────────────────────
// The single point of truth for what the Actions panel may offer. They live here rather
// than in the poll gate because the panel polls them on its own timer — it can open at any
// moment and must show the right state immediately, not on the next 20 Hz tick.

bool RBVocalSingAudioProcessorEditor::canEditNow() const
{
    // isLoaded() is implied by canEdit(), but kept explicit: the file-fallback chart has
    // no source notes to write back to at all.
    return audioProcessor.reaperApi.isLoaded()
        && audioProcessor.reaperApi.canEdit();
}

bool RBVocalSingAudioProcessorEditor::canAlignNow() const
{
    // Greyed only on what the popup itself controls; everything else (mode, check, heatmap,
    // transport) is explained by alignToAudio's own message, since a greyed button cannot say
    // why it is greyed.
    return canEditNow() && editMode;
}

bool RBVocalSingAudioProcessorEditor::canStemModeNow() const
{
    return audioProcessor.reaperApi.canAnalyzeOffline();
}

bool RBVocalSingAudioProcessorEditor::canSweepNow() const
{
    return stemMode && canStemModeNow() && ! lastIsPlaying;
}

bool RBVocalSingAudioProcessorEditor::canSaveTakeNow() const
{
    // Needs a frozen non-empty trail: stopping is what freezes it, so the export always
    // operates on a finished pass rather than one still being written.
    return audioProcessor.reaperApi.canExportTake()
        && ! pitchTrail.empty()
        && ! lastIsPlaying;
}

void RBVocalSingAudioProcessorEditor::setStemMode (bool on)
{
    stemMode = on;
    audioProcessor.savedStemMode = on;
    lastStemReadTime = -1.0;   // force a read at the current cursor
    if (! on)
        stemReader.close();    // do not hold an accessor open for a mode that is off
    repaint();
}

void RBVocalSingAudioProcessorEditor::updateStemReadout()
{
    const auto& api = audioProcessor.reaperApi;

    // The plugin's own track, asked for at point of use — a handover-time capture comes
    // back null, since the FX is not attached to its track yet during instantiation.
    void* selfTrack = (audioProcessor.reaperHost != nullptr)
                          ? audioProcessor.reaperHost->getReaperParent (1)
                          : nullptr;
    if (selfTrack == nullptr)
    {
        stemReader.close();
        return;
    }

    if (! stemReader.isOpen() || stemReader.getTrack() != selfTrack)
    {
        if (! stemReader.open (api, selfTrack))
            return;
        lastStemReadTime = -1.0;   // new accessor: whatever we read before is not it
    }

    // Project edits (a trimmed item, a new take) invalidate what the accessor cached.
    if (stemReader.refresh())
        lastStemReadTime = -1.0;

    const double rate = audioProcessor.getSampleRate();
    if (rate <= 0.0)
        return;

    // Parking the cursor costs nothing; only a move triggers a fresh analysis.
    if (cachedPlayTime == lastStemReadTime)
        return;
    lastStemReadTime = cachedPlayTime;

    // A fresh detector per position, deliberately. Each cursor position is an independent
    // question, so no median history, hold counter or octave run may carry over from
    // wherever the cursor was before — the run has to be earned inside this window.
    stemDetector.prepare (rate);

    rbpitch::DetectorParams p = audioProcessor.detectorParams();
    // Hold off: reading a window that *ends* at the cursor, a held value would describe
    // audio that is not under the cursor. Silence must read as silence. This matches the
    // rule the pitch trail already follows (a gap the moment the gate closes).
    p.holdCycles = 0;
    stemDetector.setParams (p);

    // Centre the final hop on the cursor rather than ending the read there: a hop
    // describes audio half a window earlier than the sample that completed it, so a read
    // stopping at the cursor would report audio slightly before it. Hops land every
    // kPitchHop samples, so the centring is exact to within one hop (~11 ms).
    const double endSec   = cachedPlayTime + stemDetector.windowCentreSeconds();
    const double startSec = std::max (0.0, endSec - kStemReadSec);
    const int    numRead  = (int) std::lround ((endSec - startSec) * rate);
    if (numRead <= 0)
        return;

    if (stemScratch.size() < (size_t) numRead)
        stemScratch.resize ((size_t) numRead);

    // A range with no audio reads as silence (readMono zeroes it) and is pushed through
    // anyway, so a gap between items blanks the readout instead of leaving the previous
    // position's pitch on screen.
    stemReader.readMono (startSec, rate, numRead, stemScratch.data());

    rbpitch::DetectorResult hop, last;
    bool got = false;
    for (int i = 0; i < numRead; ++i)
        if (stemDetector.pushSample (stemScratch[(size_t) i], hop))
        {
            last = hop;
            got  = true;
        }

    if (! got)
        return;   // window too short to complete a hop; leave the readout as it was

    // File it where the live path files its hops. Raw project time, like every other
    // detHistory entry; while stopped the lead is <= 0, so heardDetection() returns this
    // newest sample and the whole stats band follows it.
    detHistory[(size_t) detHistoryHead] = { cachedPlayTime, last.midiFloat,
                                            last.octaveRatio, last.octaveDoubt };
    detHistoryHead = (detHistoryHead + 1) % kDetHistorySize;
    if (detHistoryCount < kDetHistorySize) ++detHistoryCount;
}
