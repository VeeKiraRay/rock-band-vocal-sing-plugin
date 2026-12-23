#include "PluginEditor.h"
#include "EditorVisuals.h"
#include "ConfirmOverlay.h"

// The spectrogram overlay's editor side: driving the processor-owned cache, the popup's
// switches, the chart check against the heatmap (cursor readout, stepping between flagged
// notes, Align to audio) and the popup button's attention badge. The heatmap itself is
// drawn in PluginEditorHighway.cpp.

// ─── Spectrogram overlay: driving the processor-owned cache ──────────────────

void RBVocalSingAudioProcessorEditor::updateSpectrogramSource()
{
    auto&       spec = audioProcessor.spectrogram;
    const auto& api  = audioProcessor.reaperApi;

    if (! api.canAnalyzeOffline())
    {
        if (spec.isAttached())
            spec.detach();
        return;
    }

    // The switch only hides the heatmap. The blocks (~10 MB per 4 minutes), the accessor and
    // the fingerprint of the audio they were built from are all kept, so showing it again is
    // instant - the user asked for exactly that, to look at other things for a while and come
    // back. Nothing is read or compared while hidden: the first validate() after showing it
    // compares against the audio the blocks came from, not against the last poll, so an edit
    // made in between is caught then (and one undone in between, correctly, is not). The cache
    // goes with the plugin instance, or when REAPER cannot read audio at all (above).
    if (! audioProcessor.spectrogramOn)
        return;

    // The Resolution setting. A no-op unless it changed, and then the cache clears and the
    // whole song is built again — the one rebuild that happens without Regenerate, because
    // the user asked for it. Before attach, so a heatmap switched on starts at the setting.
    spec.setResolution (specTuning.resolution);

    // The plugin's own track, asked for at point of use (see startStemSweep). Moving the FX
    // to another track lands here as a different track, which marks a built heatmap stale
    // (Cache::attach). A media edit does the same inside validate(); nothing here rebuilds
    // except the Resolution change above.
    void* selfTrack = (audioProcessor.reaperHost != nullptr)
                          ? audioProcessor.reaperHost->getReaperParent (1)
                          : nullptr;
    if (! spec.attach (api, selfTrack))
        return;

    spec.validate (spectrogramEndSec());
}

double RBVocalSingAudioProcessorEditor::spectrogramEndSec() const
{
    // Clamp to an explicit [end] marker only — see Cache::validate for why the last-note
    // fallback is not a bound here.
    return audioProcessor.songEndFromMarker ? audioProcessor.songEndTime : -1.0;
}

rbspec::BlockRange RBVocalSingAudioProcessorEditor::visibleSpecBlocks() const
{
    // What is on screen, in project time: columns are drawn through the drawing timeline
    // exactly like chart notes, with the playhead at 30 % of the highway (drawHighway's phX).
    // The pad covers an edge pixel taking its column from just past the edge — otherwise
    // that block would be built last, and its arrival would not repaint a parked editor.
    // Before the first paint the area is empty, and nearest-the-playhead order alone is fine.
    constexpr double kPadSec = 0.05;

    rbspec::BlockRange visible;
    if (const int w = lastHighwayArea.getWidth(); w > 0 && pixPerSec > 0.0f)
    {
        const double t = drawTime();
        visible.first = rbspec::blockForTime (t - 0.3 * w / pixPerSec - kPadSec);
        visible.last  = rbspec::blockForTime (t + 0.7 * w / pixPerSec + kPadSec);
    }
    return visible;
}

void RBVocalSingAudioProcessorEditor::advanceSpectrogram()
{
    auto& spec = audioProcessor.spectrogram;

    // The sweep and the build compete for the same frame time; a sweep is short and the
    // user is waiting on it, so it goes first.
    if (! audioProcessor.spectrogramOn || ! spec.isAttached() || spec.complete() || sweepActive)
        return;

    spec.build (visibleSpecBlocks(), drawTime(),
                lastIsPlaying ? kSpecReadBudgetPlayingSec : kSpecReadBudgetStoppedSec,
                reaperPriority ? 1 : INT_MAX);
}

RBVocalSingAudioProcessorEditor::SpecState RBVocalSingAudioProcessorEditor::spectrogramState() const
{
    if (! audioProcessor.spectrogramOn)
        return SpecState::Off;

    const auto& spec = audioProcessor.spectrogram;
    if (! spec.isAttached())       return SpecState::NoTrack;
    if (spec.isStale())            return SpecState::Stale;     // before NoAudio: frozen span
    if (spec.totalBlocks() == 0)   return SpecState::NoAudio;
    return spec.complete() ? SpecState::Ready : SpecState::Building;
}

void RBVocalSingAudioProcessorEditor::setSpectrogramOn (bool on)
{
    // The popup greys the switch without the accessor API; refused here as well, so the
    // switch can never be on with nothing able to fill it.
    audioProcessor.spectrogramOn = on && audioProcessor.reaperApi.canAnalyzeOffline();
    updateSpectrogramSource();
}

void RBVocalSingAudioProcessorEditor::setChartNotesHidden (bool hidden)
{
    audioProcessor.spectrogramHideNotes = hidden;
    repaint();   // a stopped editor has nothing else to redraw it
}

void RBVocalSingAudioProcessorEditor::regenerateSpectrogram()
{
    auto& spec = audioProcessor.spectrogram;
    if (audioProcessor.spectrogramOn && spec.isAttached())
        spec.regenerate (spectrogramEndSec());
}

void RBVocalSingAudioProcessorEditor::setSpectrogramTuning (const rbspec::Tuning& in)
{
    // Through the same sanitise a loaded session goes through, so the popup cannot store a
    // value the next load would refuse.
    specTuning = rbspec::sanitise ((int) in.resolution, in.gainDb, in.contrastPct,
                                   (int) in.palette, (int) in.range);

    audioProcessor.savedSpecResolution  = (int) specTuning.resolution;
    audioProcessor.savedSpecGainDb      = specTuning.gainDb;
    audioProcessor.savedSpecContrastPct = specTuning.contrastPct;
    audioProcessor.savedSpecPalette     = (int) specTuning.palette;
    audioProcessor.savedSpecRange       = (int) specTuning.range;

    // Any change rebuilds the colour table and redraws the ring once - 256 entries and one
    // pass over the highway, not worth telling the settings apart for. The explicit repaint
    // is for a stopped editor, which nothing else would redraw.
    specLutDirty = true;
    updateSpectrogramSource();   // applies a new Resolution: the cache clears and rebuilds
    repaint();
}

void RBVocalSingAudioProcessorEditor::setChartCheckView (ChartCheckView v)
{
    audioProcessor.spectrogramCheckChart = v;
    repaint();   // a stopped editor has nothing else to redraw it
}

// ─── Chart check: the chart against the heatmap ──────────────────────────────
// The rule is SpectrogramChartCheck.h's; this only decides which notes to check and when.
// Message thread only, like everything that reads the cache. Chart notes and heat columns
// are both raw project time, so nothing here touches either calibration.

void RBVocalSingAudioProcessorEditor::advanceChartCheck()
{
    if (! chartCheckOn())
        return;

    const auto& spec  = audioProcessor.spectrogram;
    const auto& notes = audioProcessor.getChartNotes();
    if (! spec.isAttached())
        return;

    // A reload keeps what still belongs to the same note, and a clear of the blocks
    // (Regenerate, a Resolution change, a span move) keeps the strips up, until each note is
    // checked again.
    if (audioProcessor.getChartVersion() != checkChartVersion || chartChecks.size() != notes.size())
    {
        remapChartChecks();
        checkChartVersion = audioProcessor.getChartVersion();
        checkPending      = true;
        ++checkShownVersion;
    }
    if (spec.layoutVersion() != checkLayoutVersion)
    {
        for (auto& c : chartChecks)
            c.dirty = true;
        checkLayoutVersion = spec.layoutVersion();
        checkPending       = true;
    }
    // Blocks arrived, or the cache went stale: an incomplete note may have more to read.
    if (spec.version() != checkLastCacheVer)
    {
        checkLastCacheVer = spec.version();
        checkPending      = true;
    }

    auto needsCheck = [&] (std::size_t i)
    {
        const auto& n = notes[i];
        const auto& c = chartChecks[i];
        if (n.isTalkie)
            return false;   // spoken: there is no pitch to look for
        return c.dirty || c.pitch != n.pitch || (! c.complete && c.cacheVer != spec.version());
    };

    // At least one note a frame however long it is, and REAPER priority stops there.
    const double budgetSec = lastIsPlaying ? kCheckBudgetPlayingSec : kCheckBudgetStoppedSec;
    const auto   endTicks  = juce::Time::getHighResolutionTicks()
                           + juce::Time::secondsToHighResolutionTicks (budgetSec);
    bool spent = false;
    auto check = [&] (std::size_t i)
    {
        checkOneNote (i);
        spent = reaperPriority || juce::Time::getHighResolutionTicks() >= endTicks;
    };

    // On screen first, through the drawing timeline and geometry visibleSpecBlocks uses. The
    // drag preview lands here: the dragged note's pitch moved, so it is checked again at once.
    if (const int w = lastHighwayArea.getWidth(); w > 0 && pixPerSec > 0.0f)
    {
        const double t     = drawTime();
        const double left  = t - 0.3 * w / pixPerSec;
        const double right = t + 0.7 * w / pixPerSec;
        auto it = std::lower_bound (notes.begin(), notes.end(), left - kCheckOverlapLookbackSec,
                                    [] (const NoteInfo& n, double v) { return n.startTime < v; });
        for (; it != notes.end() && it->startTime < right && ! spent; ++it)
        {
            const auto i = (std::size_t) (it - notes.begin());
            if (it->endTime > left && needsCheck (i))
            {
                check (i);
                ++checkShownVersion;
            }
        }
    }

    // Then the rest of the song, resuming where the last frame stopped. A whole lap with
    // budget to spare means nothing is left until something changes again.
    if (checkPending && ! spent && ! notes.empty())
    {
        std::size_t scanned = 0;
        for (; scanned < notes.size() && ! spent; ++scanned)
        {
            const auto i = (checkCursor + scanned) % notes.size();
            if (needsCheck (i))
                check (i);
        }
        checkCursor = (checkCursor + scanned) % notes.size();
        if (! spent)
            checkPending = false;
    }
}

void RBVocalSingAudioProcessorEditor::checkOneNote (std::size_t i)
{
    const auto& spec = audioProcessor.spectrogram;
    const auto& n    = audioProcessor.getChartNotes()[i];
    auto&       c    = chartChecks[i];

    collectCheckOthers (i);
    c.complete = rbspeccheck::checkNote (n.startTime, n.endTime, (double) n.pitch,
                                         checkOthers.data(), (int) checkOthers.size(),
                                         [&spec] (int k) { return spec.block (k); },
                                         rbspeccheck::Params {}, checkVerdicts);
    c.pitch       = n.pitch;
    c.dirty       = false;
    c.cacheVer    = spec.version();
    c.firstColumn = rbspeccheck::columnsForNote (n.startTime, n.endTime).first;
    c.onsetColumns = rbspeccheck::onsetAllowanceColumns ((int) checkVerdicts.size(),
                                                         rbspeccheck::Params {});
    rbspeccheck::mergeRuns (checkVerdicts.data(), (int) checkVerdicts.size(), c.runs, rbspeccheck::Params {});
    c.verdict = rbspeccheck::noteVerdict (checkVerdicts.data(), (int) checkVerdicts.size(),
                                          rbspeccheck::Params {}, checkScratch);
    c.bend    = rbspeccheck::bendHint (checkVerdicts.data(), (int) checkVerdicts.size(),
                                       rbspeccheck::Params {}, checkScratch);
    // The move, checked at the pitch it lands on: a second check of the same columns for each
    // step, which only Off notes take.
    c.move = rbspeccheck::alignedMove (n.pitch, c.verdict, c.bend, rbspeccheck::Params {},
        [&] (int pitch)
        {
            rbspeccheck::checkNote (n.startTime, n.endTime, (double) pitch,
                                    checkOthers.data(), (int) checkOthers.size(),
                                    [&spec] (int k) { return spec.block (k); },
                                    rbspeccheck::Params {}, alignVerdicts);
            const int cols = (int) alignVerdicts.size();
            return rbspeccheck::Conclusion {
                rbspeccheck::noteVerdict (alignVerdicts.data(), cols, rbspeccheck::Params {}, checkScratch),
                rbspeccheck::bendHint    (alignVerdicts.data(), cols, rbspeccheck::Params {}, checkScratch) };
        });
    ++checkAnyVersion;
}

void RBVocalSingAudioProcessorEditor::collectCheckOthers (std::size_t i)
{
    const auto& notes = audioProcessor.getChartNotes();
    const auto& n     = notes[i];
    checkOthers.clear();

    auto consider = [&] (const NoteInfo& o)
    {
        if (o.part != n.part && ! o.isTalkie && o.startTime < n.endTime && o.endTime > n.startTime)
            checkOthers.push_back ({ o.startTime, o.endTime, (double) o.pitch });
    };

    // Sorted by start: everything after the note's end starts too late, and anything long
    // enough to reach it from further back than the lookback is not a sung note.
    for (std::size_t j = i; j-- > 0 && notes[j].startTime > n.startTime - kCheckOverlapLookbackSec; )
        consider (notes[j]);
    for (std::size_t j = i + 1; j < notes.size() && notes[j].startTime < n.endTime; ++j)
        consider (notes[j]);
}

void RBVocalSingAudioProcessorEditor::updateCheckReadout()
{
    // Stopped only: playing, notes pass too quickly to read, and the strip already says it.
    // Hidden notes hide their readout with their strips.
    const bool on = chartCheckOn() && ! chartNotesHidden() && ! lastIsPlaying
                 && audioProcessor.spectrogram.isAttached();
    if (! on)
    {
        readoutOn = false;
        checkReadout.clear();
        return;
    }

    // While stopped the drawn time is the edit cursor: no calibration applies.
    const double t = drawTime();
    if (readoutOn && t == readoutTime && checkShownVersion == readoutShown && checkAnyVersion == readoutAny)
        return;
    readoutOn    = true;
    readoutTime  = t;
    readoutShown = checkShownVersion;
    readoutAny   = checkAnyVersion;
    const juce::String before = checkReadout;
    checkReadout.clear();
    struct BumpIfChanged
    {
        ~BumpIfChanged() { if (self.checkReadout != was) ++self.readoutTextVersion; }
        RBVocalSingAudioProcessorEditor& self;
        const juce::String& was;
    } bump { *this, before };

    const auto& notes = audioProcessor.getChartNotes();
    if (chartChecks.size() != notes.size())
        return;   // the check has not caught up with a reload yet

    // The notes under the cursor, one per part, in part order (Main first). Sorted by start,
    // so everything at or after the cursor's upper bound starts too late.
    const NoteInfo* under[3] = { nullptr, nullptr, nullptr };
    const NoteCheck* checks[3] = { nullptr, nullptr, nullptr };
    const auto end = std::upper_bound (notes.begin(), notes.end(), t,
                                       [] (double v, const NoteInfo& n) { return v < n.startTime; });
    for (auto it = end; it != notes.begin(); )
    {
        --it;
        if (it->startTime <= t - kCheckOverlapLookbackSec)
            break;
        const auto i    = (std::size_t) (it - notes.begin());
        const int  part = juce::jlimit (0, 2, (int) it->part);
        if (it->isTalkie || it->endTime <= t || under[part] != nullptr)
            continue;
        under[part]  = &*it;
        checks[part] = &chartChecks[i];
    }

    static const char* const kPartNames[3] = { "Main", "Harm2", "Harm3" };
    for (int part = 0; part < 3; ++part)
    {
        if (under[part] == nullptr)
            continue;

        // A drag moves a note by whole semitones; an Off median is at least half of one.
        auto steps = [] (float offset)
        {
            return juce::String (offset > 0.0f ? "up " : "down ")
                 + juce::String (juce::jmax (1, (int) std::lround (std::abs (offset))));
        };

        const auto& v    = checks[part]->verdict;
        const auto& bend = checks[part]->bend;
        const bool  near = v.state == rbspeccheck::State::Found || v.state == rbspeccheck::State::Off;
        juce::String what;
        if (near && bend.where == rbspeccheck::BendHint::Where::End)
            what = "aligned, then " + steps (bend.offset) + " - bend?";
        else if (near && bend.where == rbspeccheck::BendHint::Where::Start)
            what = steps (bend.offset) + ", then aligned - bend?";
        else switch (v.state)
        {
            case rbspeccheck::State::Found:    what = "aligned"; break;
            case rbspeccheck::State::Off:
            {
                // Only slightly off: the singer may sit sharp or flat on a right note, so no move
                // is named; still on the Shift+arrow list, to be judged by ear. Otherwise the move
                // Align to audio would make. No clear move: no semitone checks nearer the voice
                // (it sits between two, or a moved note would hear another voice).
                const auto& m     = checks[part]->move;
                const char* above = v.offset > 0.0f ? "above" : "below";
                if (m.semitones == 0)
                    what = juce::String ("audio ") + (m.clear ? "" : "slightly ") + above
                         + ", no clear move";
                else if (! m.clear)
                    what = juce::String ("audio slightly ") + above;
                else
                    what = juce::String ("move ") + (m.semitones > 0 ? "up " : "down ")
                         + juce::String (std::abs (m.semitones));
                break;
            }
            case rbspeccheck::State::Octave:
                what = v.offset > 0.0f ? "audio an octave above" : "audio an octave below";
                break;
            case rbspeccheck::State::NotFound: what = "no voice near the note"; break;
            case rbspeccheck::State::Silent:   what = "no sound here"; break;
            default:                           continue;   // not analysed yet
        }

        if (checkReadout.isNotEmpty())
            checkReadout << "  |  ";
        checkReadout << kPartNames[part] << " " << noteNameFor (under[part]->pitch) << ": " << what;
    }

    // The stepping count: "[3/17 to check]" on a flagged note (its place among them in
    // song order, so a wrap shows where it landed), "[17 to check]" anywhere else. "To check",
    // not "left" or "errors": the user may trust their ear over the audio and never change one,
    // and the readout also shows for a note reached by clicking or the 5 s jumps.
    if (checkReadout.isNotEmpty() && ! harmoniesMode())
    {
        const auto here = under[0] != nullptr ? (std::size_t) (under[0] - notes.data())
                                              : notes.size();
        int total = 0, position = 0;
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            if (! noteToCheck (i))
                continue;
            ++total;
            if (i == here)
                position = total;
        }
        if (position > 0)
            checkReadout << "  [" << position << "/" << total << " to check]";
        else if (total > 0)
            checkReadout << "  [" << total << " to check]";
    }
}

bool RBVocalSingAudioProcessorEditor::noteToCheck (std::size_t i) const
{
    const auto& notes = audioProcessor.getChartNotes();
    if (i >= notes.size() || chartChecks.size() != notes.size())
        return false;
    const auto& n = notes[i];
    if (n.isTalkie || n.part != VocalPart::Main)
        return false;

    const auto& c = chartChecks[i];
    switch (c.verdict.state)
    {
        case rbspeccheck::State::Found:    return c.bend.where != rbspeccheck::BendHint::Where::None;
        case rbspeccheck::State::Off:
        case rbspeccheck::State::Octave:
        case rbspeccheck::State::NotFound:
        case rbspeccheck::State::Silent:   return true;
        default:                           return false;   // not analysed yet
    }
}

void RBVocalSingAudioProcessorEditor::stepToNoteToCheck (bool forward)
{
    auto& api = audioProcessor.reaperApi;
    if (! api.SetEditCurPos)
        return;

    if (harmoniesMode())
    {
        flashMsg ("Stepping through notes to check works in Solo mode only");
        return;
    }
    if (! chartCheckOn())
    {
        flashMsg ("No chart check to find notes to check - show the spectrogram and turn on Check chart");
        return;
    }
    if (chartNotesHidden())
    {
        flashMsg ("Chart notes are hidden - press H to show them");
        return;
    }

    const auto& notes = audioProcessor.getChartNotes();
    bool anyChecked = false, anyPending = false;
    if (chartChecks.size() == notes.size())
        for (std::size_t i = 0; i < notes.size(); ++i)
            if (! notes[i].isTalkie && notes[i].part == VocalPart::Main)
                (chartChecks[i].verdict.state == rbspeccheck::State::Unknown ? anyPending : anyChecked) = true;
    if (! anyChecked)
    {
        flashMsg ("Spectrogram not built yet - no notes checked");
        return;
    }

    // A second press before the poll has read the new cursor steps on from where the first
    // one went.
    const double from = (stepTarget >= 0.0 && cachedPlayTime == stepFrom) ? stepTarget : cachedPlayTime;

    // Sorted by start. Forward: the first note starting after the cursor; a step lands just
    // inside its note, so that note is behind the cursor. Back: the last starting before the
    // landing point of the note the cursor is in, so that note is skipped. Wrap when none.
    std::size_t found = notes.size(), first = notes.size(), last = notes.size();
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        if (! noteToCheck (i))
            continue;
        if (first == notes.size())
            first = i;
        last = i;
        const double start = notes[i].startTime;
        if (forward && start > from && found == notes.size())
            found = i;
        if (! forward && start < from - 2.0 * kStepInsideSec)
            found = i;
    }
    if (first == notes.size())
    {
        const bool building = anyPending || spectrogramState() == SpecState::Building;
        flashMsg (building ? "Nothing to check so far - spectrogram still building"
                           : "All notes aligned, nothing to check");
        return;
    }
    if (found == notes.size())
        found = forward ? first : last;

    stepFrom   = cachedPlayTime;
    stepTarget = notes[found].startTime + kStepInsideSec;
    api.SetEditCurPos (stepTarget, true, true);
}

void RBVocalSingAudioProcessorEditor::alignToAudio()
{
    if (! canAlignNow() || dragActive)
        return;
    if (harmoniesMode())
    {
        flashMsg ("Align to audio works in Solo mode only");
        return;
    }
    if (! chartCheckOn())
    {
        flashMsg ("Align to audio needs the chart check - show the spectrogram and turn on Check chart");
        return;
    }
    if (chartNotesHidden())
    {
        flashMsg ("Chart notes are hidden - press H to show them");
        return;
    }
    if (lastIsPlaying)
    {
        flashMsg ("Stop playback to align notes to the audio");
        return;
    }
    const auto state = spectrogramState();
    if (state == SpecState::Stale)
    {
        flashMsg ("The spectrogram is out of date - press Regenerate before aligning");
        return;
    }
    // Aligning half a song would leave the rest to a second press nobody expects.
    if (state == SpecState::Building)
    {
        flashMsg ("The spectrogram is still building - align once it is done");
        return;
    }

    const auto& notes = audioProcessor.getChartNotes();
    const auto& spec  = audioProcessor.spectrogram;
    if (chartChecks.size() != notes.size())
        return;   // the check has not caught up with a reload yet

    // Every Main note with audio under it is counted, so the confirmation's share is of the
    // whole part. A note past the heatmap's span (beyond the audio, or the [end] marker) has
    // no result and is left out. The check runs a few notes per frame after the heatmap
    // finishes, so it can still be catching up: advanceChartCheck's own test.
    std::vector<AlignMove> moves;
    int checked = 0, aligned = 0, clear = 0;
    // Left for the user, counted for the dialog.
    int bends = 0, octaves = 0, noVoice = 0, silent = 0, noNearer = 0;
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        if (n.isTalkie || n.part != VocalPart::Main)
            continue;
        const auto& c = chartChecks[i];
        if (c.dirty || c.pitch != n.pitch || (! c.complete && c.cacheVer != spec.version()))
        {
            flashMsg ("The chart check is still catching up - try again in a moment");
            return;
        }
        if (c.verdict.state == rbspeccheck::State::Unknown)
            continue;
        ++checked;
        if (c.verdict.state == rbspeccheck::State::Found && c.bend.where == rbspeccheck::BendHint::Where::None)
            ++aligned;
        if (c.bend.where != rbspeccheck::BendHint::Where::None)            ++bends;
        else if (c.verdict.state == rbspeccheck::State::Octave)            ++octaves;
        else if (c.verdict.state == rbspeccheck::State::NotFound)          ++noVoice;
        else if (c.verdict.state == rbspeccheck::State::Silent)            ++silent;
        else if (c.verdict.state == rbspeccheck::State::Off && c.move.semitones == 0) ++noNearer;

        const auto& m  = c.move;
        const int   to = n.pitch + m.semitones;
        // The drag's range: never onto a marker pitch, never into the reserved band.
        if (m.semitones == 0 || n.sourceTake == nullptr
            || to < kLyricShiftPitch + 1 || to > kFirstReservedPitch - 1)
            continue;
        moves.push_back ({ i, n.pitch, to, m.clear, n.sourceTake, n.sourceNoteIndex, n.startTime });
        clear += m.clear ? 1 : 0;
    }

    // With nothing to move the dialog still opens, as a report of what is left to check by hand.
    const int all    = (int) moves.size();
    const int slight = all - clear;
    auto notesAre = [] (int k) { return juce::String (k) + (k == 1 ? " note is" : " notes are"); };

    const juce::Colour text (0xffdddddd);
    std::vector<ConfirmOverlay::Line> lines;
    lines.push_back ({ "Align notes on PART VOCALS to the pitch the audio shows?", text });
    if (clear > 0)
        lines.push_back ({ notesAre (clear) + " clearly off (0.75 semitones or more).", text });
    if (slight > 0)
        lines.push_back ({ notesAre (slight) + " slightly off (0.50 to under 0.75 semitones).", text });
    if (all == 0)
        lines.push_back ({ "No note has an automatic alignment available.", text });
    lines.push_back ({ "Not automatically aligned: bends (" + juce::String (bends) + "), octaves (" + juce::String (octaves)
                           + "), no voice near the note (" + juce::String (noVoice)
                           + "), no sound (" + juce::String (silent)
                           + ") and off with no clear move (" + juce::String (noNearer)
                           + "). Check those by hand: Shift+Left/Right steps to each.",
                       text });
    if (all > 0)
        lines.push_back ({ "One undo reverts the change.", text });

    // A low share of notes matching suggests the plugin reads another track's audio. Measured
    // on official charts: 10 % of songs fall under about 50 %, a track with no vocals under 23 %
    // nine times in ten; 30 % sits between.
    const double okShare = checked > 0 ? (double) aligned / (double) checked : 1.0;
    if (okShare < 0.30)
        lines.push_back ({ "Only " + juce::String (juce::roundToInt (100.0 * okShare))
                               + "% of notes match the audio - check the plugin is on the right audio track.",
                           juce::Colour (0xffffb030) });

    auto safe  = juce::Component::SafePointer<RBVocalSingAudioProcessorEditor> (this);
    auto apply = [safe, moves] (bool clearOnly)
    {
        if (safe != nullptr)
            safe->applyAlignment (moves, clearOnly);
    };
    std::vector<ConfirmOverlay::Choice> choices;
    if (clear > 0 && slight > 0)
    {
        choices.push_back ({ "Align clear (" + juce::String (clear) + ")", [apply] { apply (true); } });
        choices.push_back ({ "Align all (" + juce::String (all) + ")",     [apply] { apply (false); } });
    }
    else
    {
        choices.push_back ({ "Align (" + juce::String (all) + ")", [apply] { apply (false); }, all > 0 });
    }

    confirm->show ("Align to audio", std::move (lines), std::move (choices));
    placeConfirm();
}

void RBVocalSingAudioProcessorEditor::applyAlignment (const std::vector<AlignMove>& moves,
                                                     bool clearOnly)
{
    auto& api = audioProcessor.reaperApi;
    if (! canAlignNow())
    {
        flashMsg ("Allow edits is off - nothing aligned");
        return;
    }

    if (lastIsPlaying)
    {
        flashMsg ("Stop playback to align notes to the audio");
        return;
    }

    // The dialog is not modal: an edit or an undo while it was open may have changed a note it
    // would move. The chart reloads on any project change, a click in the arrange view included,
    // so each note is compared rather than the chart's version. The start is compared within a
    // tolerance: a reload recomputes it from PPQ.
    const auto& notes = audioProcessor.getChartNotes();
    bool changed = false;
    for (const auto& m : moves)
    {
        if (m.note >= notes.size()) { changed = true; break; }
        const auto& n = notes[m.note];
        changed = n.pitch != m.from || n.sourceTake != m.take || n.sourceNoteIndex != m.sourceIndex
               || std::abs (n.startTime - m.start) > 1e-6;
        if (changed)
            break;
    }
    if (changed)
    {
        flashMsg ("The chart changed while the dialog was open - nothing aligned, press Align to audio again");
        return;
    }

    // Pitch only and unsorted while writing, so every captured source index stays valid; each
    // take is sorted once at the end (a pitch change can reorder notes starting together).
    api.Undo_BeginBlock2 (nullptr);
    std::vector<void*>                  takes;
    std::vector<std::pair<void*, void*>> items;
    bool noSort = true;
    int  done = 0, failed = 0;
    for (const auto& m : moves)
    {
        if (clearOnly && ! m.clear)
            continue;
        const auto& n = notes[m.note];
        int pitch = m.to;   // MIDI_SetNote needs a mutable address; NULL = unchanged
        if (api.MIDI_SetNote (n.sourceTake, n.sourceNoteIndex, nullptr, nullptr, nullptr, nullptr,
                              nullptr, &pitch, nullptr, &noSort))
            ++done;
        else
            ++failed;
        if (std::find (takes.begin(), takes.end(), n.sourceTake) == takes.end())
            takes.push_back (n.sourceTake);
        const std::pair<void*, void*> item { n.sourceTrack, n.sourceItem };
        if (std::find (items.begin(), items.end(), item) == items.end())
            items.push_back (item);
    }
    if (api.MIDI_Sort != nullptr)
        for (auto* take : takes)
            api.MIDI_Sort (take);
    for (const auto& [track, item] : items)
        api.MarkTrackItemsDirty (track, item);
    api.Undo_EndBlock2 (nullptr, "Align vocal notes to audio", -1);
    lastStateCount = -1;   // force a clean reload/re-sync on the next poll

    juce::String msg;
    msg << "Aligned " << done << (done == 1 ? " note" : " notes") << " to the audio - one undo reverts it";
    if (failed > 0)
        msg << " (" << failed << " could not be written)";
    flashMsg (msg);
}

void RBVocalSingAudioProcessorEditor::remapChartChecks()
{
    // The hit spans' tolerance (remapNoteHitSpans): REAPER's take rewrites drift the
    // PPQ-to-time recompute by ULPs, so an unedited note is not bit-identical after a reload.
    constexpr double kEps = 1e-4;

    const auto& notes = audioProcessor.getChartNotes();
    std::vector<NoteCheck> next (notes.size());

    std::size_t j = 0;   // the old results are in start order too
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        auto&       c = next[i];
        c.startSec = n.startTime;
        c.endSec   = n.endTime;
        c.part     = n.part;

        while (j < chartChecks.size() && chartChecks[j].startSec < n.startTime - kEps)
            ++j;
        for (std::size_t k = j; k < chartChecks.size() && chartChecks[k].startSec <= n.startTime + kEps; ++k)
        {
            auto& old = chartChecks[k];
            if (old.pitch < 0 || old.part != n.part || std::abs (old.endSec - n.endTime) > kEps)
                continue;

            c.pitch       = old.pitch;
            c.complete    = old.complete;
            c.cacheVer    = old.cacheVer;
            c.firstColumn = old.firstColumn;
            c.onsetColumns = old.onsetColumns;
            c.runs        = std::move (old.runs);
            c.verdict     = old.verdict;
            old.pitch     = -1;   // taken
            break;
        }
        // dirty stays true either way: another part's edit moves this note's masks.
    }
    chartChecks = std::move (next);
}

void RBVocalSingAudioProcessorEditor::AttentionBadge::paint (juce::Graphics& g)
{
    // The message-bar amber, so "!" here and an amber line there read as one family.
    g.setColour (juce::Colour (0xffffb030));
    g.fillEllipse (getLocalBounds().toFloat().reduced (0.5f));
    g.setColour (juce::Colour (0xff1a1a1a));
    g.setFont (juce::Font (11.0f, juce::Font::bold));
    g.drawText ("!", getLocalBounds(), juce::Justification::centred, false);
}
