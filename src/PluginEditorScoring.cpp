#include "PluginEditor.h"
#include "PitchWrap.h"

// Scoring a pass against the chart: the detection being heard at the playhead, note and
// slide hit spans, percussion hits and the pitch trail, for a played pass and for Analyse
// stem alike, plus keeping them on their notes across chart reloads. drawHighway shows
// the results.

// ─── The detection being heard ────────────────────────────────────────────────
// Everything on the playhead line describes the audio the listener is hearing, which is
// not always the newest thing analysed: with a live mic the singer's voice has already
// made the round trip the calibration measures, so the newest detection *is* what they
// hear; with playback the newest detection is calibration-wide ahead of their ears. The
// lead is measured against the newest sample rather than the transport clock, so live-mic
// mode returns exactly the newest entry (no jitter from where a hop fell inside a block).

RBVocalSingAudioProcessorEditor::TrailSample
RBVocalSingAudioProcessorEditor::heardDetection() const
{
    if (detHistoryCount == 0) return { 0.0, -1.0f };

    const auto at = [this] (int stepsBack) -> const TrailSample&
    {
        return detHistory[(size_t) ((detHistoryHead - stepsBack + kDetHistorySize) % kDetHistorySize)];
    };

    const TrailSample& newest = at (1);

    // How far the newest detection sits ahead of the playhead line, both measured on the
    // drawing axis: the newest sample lands at (now - detection offset), the line at
    // (now - drawing offset). Zero or negative means the newest sample *is* what's being
    // heard, which is the live-mic case and every stopped-transport case (nothing is
    // coming out of the speakers to run ahead of).
    const double lead = drawingOffsetSec() - detectionOffsetSec();
    if (lead <= 0.0) return newest;

    const double target = newest.time - lead;
    for (int i = 2; i <= detHistoryCount; ++i)
        if (at (i).time <= target) return at (i);

    // The window does not reach that far back - only right after playback starts, or with a
    // large calibration and dropped hops. The oldest entry is the closest answer available.
    return at (detHistoryCount);
}

// ─── Sung-pass tracking (note hits + pitch trail) ─────────────────────────────
// Called once per frame from onFrame(). Accumulates, per chart note, the spans of playback
// time the singer was within the scoring tolerance (talkie = presence), merging contiguous
// frames into one span - drawHighway overlays the spans on the bars, and the coverage ratio
// is the future phrase-scoring input. Also appends the sung fractional pitch to the pass's
// pitch trail. Both clear together when the next pass starts (hitResetPending); chart
// reloads remap the spans by note identity (remapNoteHitSpans) and leave the trail
// untouched.
//
// Scores at hop resolution (~11 ms, the audio thread's detection cadence) rather than once
// per UI frame: the audio thread queues one HopSample per hop (voiced, held, or silent),
// drained here every call, so a detection superseded before the next frame still counts and
// a note shorter than one frame can still score.
//
// Every drained hop is used, on its own timestamp: each hop's pitch holds from its time
// until the next hop's (liveScoring carries the open interval across frames). The frame
// clock decides only *whether* to score (playing, no discontinuity), never *which* hops
// count. No hop is seen twice, and hops are routinely dated before the previous frame's
// time: each is filed at its window centre, ~16 ms before the block it was computed in,
// while t comes from that block's start. The gold therefore ends at the newest hop, ~16-30
// ms behind the playhead.

void RBVocalSingAudioProcessorEditor::updateNoteHits()
{
    // Drain the audio thread's hop queue unconditionally, before any early return
    // below, so it never overflows while stopped (hops keep arriving whenever
    // input monitoring feeds the audio thread even when the transport isn't playing).
    hopScratch.clear();
    RBVocalSingAudioProcessor::HopSample hopBuf[RBVocalSingAudioProcessor::kHopQueueCapacity];
    const int hopN = audioProcessor.drainHopSamples (hopBuf, RBVocalSingAudioProcessor::kHopQueueCapacity);
    hopScratch.insert (hopScratch.end(), hopBuf, hopBuf + hopN);

    // Feed the marker history here too - so it keeps rolling while the transport is
    // stopped and while the Pitch Trail setting is off. Raw times, like the trail;
    // heardDetection() applies the lead when it looks a sample up.
    //
    // The one exception is the stem readout: while it is active it writes detHistory from
    // the cursor position instead, and the two sources would otherwise fight at ~94 Hz
    // (input monitoring keeps delivering mic hops even with the transport stopped). The
    // hop queue is still drained above, so nothing overflows - only the history write is
    // skipped, and it resumes the moment playback starts or the mode goes off.
    if (! stemReadoutActive())
    {
        for (int i = 0; i < hopN; ++i)
        {
            detHistory[(size_t) detHistoryHead] = { hopBuf[i].time, hopBuf[i].midiFloat,
                                                    hopBuf[i].octaveRatio, hopBuf[i].octaveDoubt };
            detHistoryHead = (detHistoryHead + 1) % kDetHistorySize;
            if (detHistoryCount < kDetHistorySize) ++detHistoryCount;
        }
    }

    syncHitsToChart();

    // Hop timestamps arrive from the audio thread as raw project time. Everything in this
    // function - t, t0, hopT - is the *detection* timeline (detectionOffsetSec), which
    // equals paint's drawing timeline only with a live mic: a singer's voice arrives late
    // by the round trip the calibration measures and must be shifted back onto the chart,
    // while playback audio is already in position. The trail is stored raw and shifted at
    // draw instead, which keeps the take export on true project time and lets a calibration
    // change re-align an already-captured trail.
    const double calibSec = detectionOffsetSec();

    const double t  = cachedPlayTime - calibSec;
    const double t0 = lastHitTrackTime;
    lastHitTrackTime = t;

    // Only a small forward step counts as sung time. A discontinuity - the first
    // frame, or a jump in either direction (user seek, REAPER's snap-back to the edit
    // cursor on stop, loop wrap) - arms a deferred reset instead of clearing at once,
    // so the gold stays reviewable while stopped and clears when the next pass starts.
    if (t0 < 0.0 || t < t0 || t - t0 > 0.5)
    {
        hitResetPending  = true;
        percResolvedUpTo = t;   // nothing before the jump target was played
        return;
    }

    // t == t0 is a frame that landed inside one audio block. On the REAPER path that is
    // fine while playing - the hops drained above still need scoring, and returning here
    // lost them for good - and the play-state check below handles stopped. The file
    // fallback has no play state, so a repeated time is its only "stopped" signal.
    if (t == t0 && ! audioProcessor.reaperApi.isLoaded())
        return;

    // While stopped, the tracked time follows the edit cursor - a small forward
    // nudge (clicking/dragging in REAPER's arrange view) must neither count as sung
    // time nor fire a pending reset. Only the REAPER path has a play-state signal;
    // the file fallback keeps the pure time heuristic (its host playhead only
    // advances during playback).
    if (audioProcessor.reaperApi.isLoaded() && ! lastIsPlaying)
        return;

    if (hitResetPending)
    {
        hitResetPending = false;
        for (auto& spans : noteHitSpans)
            spans.clear();
        for (auto& spans : slideHitSpans)
            spans.clear();
        for (auto& h : percHits)
            h = {};
        percResolvedUpTo = t0;  // the new pass starts here; earlier windows stay pending
        pitchTrail.clear();
        liveScoring = {};
    }

    // Degenerate-session guard (~19 min of continuous singing at one sample per hop,
    // ~86-94/s) - drop the older half rather than growing without bound.
    if (pitchTrail.size() > 100000)
        pitchTrail.erase (pitchTrail.begin(),
                          pitchTrail.begin() + (std::ptrdiff_t) (pitchTrail.size() / 2));

    for (const auto& hop : hopScratch)
    {
        // Trail capture (skipped when the Pitch Trail setting is off): one sample per
        // hop. A held MIDI estimate after the RMS gate has closed is a live-display
        // convenience, not evidence for a saved take, so it adds a gap marker instead.
        // Stored at the raw hop time - drawHighway applies the calibration, and the take
        // export wants true project time so its MIDI lines up with the audio waveform.
        // Its ordering check only guards the start of a project, where several hops are
        // clamped to time 0 and the take segmenter needs strictly ascending samples.
        if (pitchTrailOn && (pitchTrail.empty() || hop.time > pitchTrail.back().time))
        {
            if (hop.voiced && hop.midiFloat >= 0.0f)
                pitchTrail.push_back ({ hop.time, hop.midiFloat,
                                        hop.octaveRatio, hop.octaveDoubt });
            else if (! pitchTrail.empty() && pitchTrail.back().pitch >= 0.0f)
                pitchTrail.push_back ({ hop.time, -1.0f });
        }

        scoreHop (liveScoring, hop.time - calibSec, hop.midiFloat, hop.voiced);
    }

    // Decided kResolveLagSec late, because a hop can reach the editor well after the frame
    // whose time it falls in, and a tap at the end of a window must still be able to land.
    resolvePercussion (t - rbperc::kResolveLagSec);
}

void RBVocalSingAudioProcessorEditor::syncHitsToChart()
{
    // A chart reload is not a time discontinuity and must not wipe the review state -
    // remap the spans onto the reloaded note list by identity instead (only
    // actually-changed notes lose their gold; the trail references no notes at all).
    if (audioProcessor.getChartVersion() == noteHitVersion)
        return;
    noteHitVersion = audioProcessor.getChartVersion();
    rebuildSlides();        // first: the remap keys each slide on its new predecessor
    remapNoteHitSpans();
    remapPercHits();
}

void RBVocalSingAudioProcessorEditor::scoreHop (HopScoring& st, double hopT, float midiF, bool voiced)
{
    // A hop that does not move forward is not scored, so no interval runs backwards and no
    // tap is dated before the last one: hopT steps backwards when the Input calib - or, with
    // Live-mic used, the Output calib - is raised mid-pass. Its state is taken either way,
    // so the next interval starts from the right pitch.
    const bool scoreable = st.lastT < 0.0 || hopT > st.lastT;

    // Percussion: a tap is the gate opening, i.e. this hop open while the previous one was
    // closed. `voiced` is the raw RMS gate, not "pitch found", so an unpitched mic tap
    // counts. A tap carries its own timestamp; first tap in a window wins.
    if (scoreable && rbperc::isTap (st.lastVoiced, voiced))
    {
        const auto& perc = audioProcessor.getChartPercussion();
        const int   pi   = rbperc::noteAt (perc, hopT);
        if (pi >= 0 && (size_t) pi < percHits.size()
            && percHits[(size_t) pi].result == rbperc::Result::Pending)
            percHits[(size_t) pi] = { rbperc::Result::Hit, hopT };
    }

    // Close the interval the previous hop opened. Capped, so a hole in the hop stream - or
    // the forward jump a lowered calibration makes - cannot stretch one estimate across it.
    if (scoreable)
    {
        if (st.lastT >= 0.0)
            scoreInterval (st.lastT, std::min (hopT, st.lastT + kMaxHopGapSec),
                           st.lastVoiced, st.lastMidiF);
        st.lastT = hopT;
    }

    st.lastMidiF  = midiF;
    st.lastVoiced = voiced;
}

// Scores one [segStart, segEnd) hop-to-hop interval - same windowed scan as the traffic
// light, but per interval instead of per frame.
void RBVocalSingAudioProcessorEditor::scoreInterval (double segStart, double segEnd,
                                                     bool segVoiced, float segMidiF)
{
    if (segEnd <= segStart) return;

    const auto& notes = audioProcessor.getChartNotes();

    // The first note that can reach segStart: notes are sorted by start, and none is longer
    // than kNoteLookback.
    auto itStart = std::lower_bound (notes.begin(), notes.end(), segStart - kNoteLookback,
        [] (const NoteInfo& n, double v) { return n.startTime < v; });
    while (itStart != notes.begin())
    {
        const auto prev = std::prev (itStart);
        if (prev->endTime <= segStart) break;
        itStart = prev;
    }

    const float scoringPitch = scoringPitchFor (segMidiF, octaveWrap,
                                                audioProcessor.chartMinPitch,
                                                audioProcessor.chartMaxPitch,
                                                audioProcessor.getPitchClassCandidates());

    for (auto it = itStart; it != notes.end(); ++it)
    {
        const auto& n = *it;
        if (n.startTime > segEnd) break;
        if (n.endTime <= segStart) continue;

        const bool hit = n.isTalkie
                             ? segVoiced
                             : (scoringPitch >= 0.0f
                                && std::abs (scoringPitch - (float) n.pitch) * 100.0f
                                       <= (float) pitchTolCents);
        if (! hit) continue;

        const double hs = std::max (segStart, n.startTime);
        const double he = std::min (segEnd,   n.endTime);
        if (he <= hs) continue;

        const auto idx = (size_t) (it - notes.begin());
        if (idx >= noteHitSpans.size()) continue;
        auto& spans = noteHitSpans[idx];
        if (! spans.empty() && hs <= spans.back().second + 1e-3)
            spans.back().second = std::max (spans.back().second, he);
        else
            spans.emplace_back (hs, he);
    }

    // Slide connectors: the gaps between a note and its "+" note, which the loop above
    // never sees because no note covers them. Scored against the line the diagonal draws,
    // with the same tolerance plus the detector-lag allowance (SlideHits.h). `slides` is
    // sorted by gap end; no gap is longer than slideMaxGap, so once a gap ends that far past
    // segEnd, none can reach back.
    auto sit = std::partition_point (slides.begin(), slides.end(),
        [segStart] (const SlideRef& sr) { return sr.gap.end <= segStart; });
    for (; sit != slides.end() && sit->gap.end - slideMaxGap <= segEnd; ++sit)
    {
        if (sit->noteIdx >= slideHitSpans.size()) continue;
        const auto r = rbslide::hitInterval (sit->gap, segStart, segEnd, scoringPitch,
                                             (float) pitchTolCents / 100.0f,
                                             rbslide::kDetectLagSec,
                                             rbslide::kMaxLagAllowanceSt);
        if (! r) continue;

        auto& spans = slideHitSpans[sit->noteIdx];
        if (! spans.empty() && r->first <= spans.back().second + 1e-3)
            spans.back().second = std::max (spans.back().second, r->second);
        else
            spans.emplace_back (r->first, r->second);
    }
}

void RBVocalSingAudioProcessorEditor::resolvePercussion (double resolveTo)
{
    // Only windows past percResolvedUpTo: a seek past a note is a discontinuity, which moves
    // that mark, and must leave the note pending rather than call it missed.
    const auto& perc = audioProcessor.getChartPercussion();
    auto pit = std::partition_point (perc.begin(), perc.end(),
        [this] (const PercussionNote& p) { return p.window.hi <= percResolvedUpTo; });
    for (; pit != perc.end() && pit->window.hi <= resolveTo; ++pit)
    {
        const auto pi = (size_t) (pit - perc.begin());
        if (pi < percHits.size() && percHits[pi].result == rbperc::Result::Pending)
            percHits[pi].result = rbperc::Result::Miss;
    }
    percResolvedUpTo = std::max (percResolvedUpTo, resolveTo);
}

void RBVocalSingAudioProcessorEditor::scoreSweep()
{
    // The gold the sweep replaces, as a new played pass does: everything scored before, and
    // anything a seek left pending.
    syncHitsToChart();
    for (auto& spans : noteHitSpans)
        spans.clear();
    for (auto& spans : slideHitSpans)
        spans.clear();
    for (auto& h : percHits)
        h = {};
    percResolvedUpTo = -1.0;

    // On the detection timeline exactly as a played pass of this stem on this instance would
    // be: detectionOffsetSec() is the same shift the drawn trail takes, so gold and trail stay
    // together. With Live-mic used off - the right setting for a stem - that is Input calib
    // alone, which belongs here: it covers the detector's own lateness, which a sweep has
    // identically.
    const double calibSec = detectionOffsetSec();
    HopScoring   st;
    for (const auto& h : sweepHops)
        scoreHop (st, h.time - calibSec, h.midiF, h.voiced);

    // Every window up to the last hop was heard: one without a tap is a miss. Windows before
    // the stem starts too - a played pass from the top would hear silence there.
    if (st.lastT >= 0.0)
        resolvePercussion (st.lastT);
}

// Re-aligns percHits to a freshly reloaded chart, matching on start time - a percussion
// note has no pitch or part to compare, and its length is not meaningful. Parks across a
// transient empty read the same way remapNoteHitSpans does; "empty" means the whole chart,
// since a chart with no percussion at all is the common case and not a failed read.
void RBVocalSingAudioProcessorEditor::remapPercHits()
{
    const auto& perc = audioProcessor.getChartPercussion();

    if (perc.empty() && audioProcessor.getChartNotes().empty())
    {
        if (! percHitKeys.empty() && parkedPercHits.empty())
            parkedPercHits = std::move (percHits);
        percHits.clear();
        return;
    }

    auto& oldHits = parkedPercHits.empty() ? percHits : parkedPercHits;

    std::vector<double> newKeys (perc.size());
    for (size_t i = 0; i < perc.size(); ++i)
        newKeys[i] = perc[i].startTime;

    percHits = rbperc::remapByStart (percHitKeys, oldHits, newKeys);
    parkedPercHits.clear();
    percHitKeys = std::move (newKeys);
}

// Collects the gaps the slide connectors span. The predecessor is the previous same-part
// note in sorted order - the same note drawHighway anchors the diagonal on, so what is
// scored is exactly what is drawn. Skipped: a connector with no width (the notes butt or
// overlap, so nothing is drawn) and any involving a talkie (no pitch to slide from or to).
void RBVocalSingAudioProcessorEditor::rebuildSlides()
{
    const auto& notes = audioProcessor.getChartNotes();
    slides.clear();
    slideMaxGap = 0.0;

    constexpr std::size_t kNone = (std::size_t) -1;
    std::array<std::size_t, 3> lastOfPart { kNone, kNone, kNone };

    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        auto& last = lastOfPart[(std::size_t) n.part];
        if (n.displayLyric == "+" && last != kNone)
        {
            const auto& p = notes[last];
            if (! n.isTalkie && ! p.isTalkie && n.startTime > p.endTime)
            {
                slides.push_back ({ { p.endTime, n.startTime, (float) p.pitch, (float) n.pitch },
                                    i, last });
                slideMaxGap = std::max (slideMaxGap, n.startTime - p.endTime);
            }
        }
        last = i;
    }
}

// Re-aligns noteHitSpans to a freshly reloaded chart. Both the old identity snapshot
// (noteHitKeys) and the reloaded chartNotes are sorted by startTime, so a two-pointer
// walk matches each new note to its old self on (startTime, endTime, part); the gold
// carries over only when the pitch is also unchanged (the spans measured tolerance
// against the old pitch). Unmatched notes - timing edits, insertions, deletions -
// start with no spans, and everything else survives the reload untouched.

void RBVocalSingAudioProcessorEditor::remapNoteHitSpans()
{
    // Matching needs a tolerance, not exact equality: whenever REAPER rewrites the
    // take (a MIDI editor flushing its buffer on stop, MIDI_SetNote +
    // MarkTrackItemsDirty re-serialising after a pitch edit) the PPQ→time recompute
    // can drift by last-bit ULPs, and exact comparison then silently dropped every
    // span. 0.1 ms is far above any serialisation drift, far below any real edit.
    static constexpr double kNoteMatchEps = 1e-4;

    const auto& notes = audioProcessor.getChartNotes();

    // Transient empty read (e.g. a reload racing the take flush): park the spans and
    // keep the identity snapshot, so a recovered chart gets its gold back on the
    // next non-empty reload. Nothing is drawn while the chart is empty anyway.
    if (notes.empty())
    {
        if (! noteHitKeys.empty() && parkedHitSpans.empty())
        {
            parkedHitSpans   = std::move (noteHitSpans);
            parkedSlideSpans = std::move (slideHitSpans);
        }
        noteHitSpans.clear();
        slideHitSpans.clear();
        return;
    }

    // Parked spans and keys stay aligned (both parked together above), so one test picks
    // the source for both vectors.
    const bool fromParked = ! parkedHitSpans.empty();
    auto& oldSpans      = fromParked ? parkedHitSpans   : noteHitSpans;
    auto& oldSlideSpans = fromParked ? parkedSlideSpans : slideHitSpans;

    // The new chart's slide predecessors, per "+" note (rebuildSlides ran first).
    std::vector<int> newSlidePrev (notes.size(), -1);
    for (const auto& sr : slides)
        newSlidePrev[sr.noteIdx] = (int) sr.prevIdx;

    std::vector<std::vector<std::pair<double, double>>> newSpans (notes.size());
    std::vector<std::vector<std::pair<double, double>>> newSlideSpans (notes.size());

    size_t oldIdx = 0;
    for (size_t newIdx = 0; newIdx < notes.size(); ++newIdx)
    {
        const auto& n = notes[newIdx];
        while (oldIdx < noteHitKeys.size()
               && noteHitKeys[oldIdx].start < n.startTime - kNoteMatchEps)
            ++oldIdx;
        // Scan the run of near-equal start times (Harmonies parts can share one) for
        // the matching part + end time.
        for (size_t k = oldIdx; k < noteHitKeys.size()
                                && noteHitKeys[k].start <= n.startTime + kNoteMatchEps; ++k)
        {
            const auto& key = noteHitKeys[k];
            if (std::abs (key.end - n.endTime) < kNoteMatchEps && key.part == n.part)
            {
                if (key.pitch == n.pitch && k < oldSpans.size())
                    newSpans[newIdx] = std::move (oldSpans[k]);

                // A slide's gold measured tolerance against the line from its predecessor,
                // so it carries over only if that predecessor is unchanged too.
                const int np = newSlidePrev[newIdx];
                if (key.pitch == n.pitch && np >= 0 && key.slidePrevPitch >= 0
                    && key.slidePrevPitch == notes[(size_t) np].pitch
                    && std::abs (key.slidePrevEnd - notes[(size_t) np].endTime) < kNoteMatchEps
                    && k < oldSlideSpans.size())
                    newSlideSpans[newIdx] = std::move (oldSlideSpans[k]);
                break;
            }
        }
    }

    noteHitSpans  = std::move (newSpans);
    slideHitSpans = std::move (newSlideSpans);
    parkedHitSpans.clear();
    parkedSlideSpans.clear();

    noteHitKeys.resize (notes.size());
    for (size_t i = 0; i < notes.size(); ++i)
    {
        const int np = newSlidePrev[i];
        noteHitKeys[i] = { notes[i].startTime, notes[i].endTime,
                           notes[i].part, notes[i].pitch,
                           np >= 0 ? notes[(size_t) np].endTime : -1.0,
                           np >= 0 ? notes[(size_t) np].pitch   : -1 };
    }
}
