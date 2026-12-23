#include "PluginEditor.h"
#include "EditorVisuals.h"
#include "EditorPopups.h"     // the Settings, Advanced, Actions and Spectrogram popups
#include "ConfirmOverlay.h"
#include "TooltipBounds.h"   // rbtip::tooltipBounds — pure tooltip placement rule

// The editor's lifecycle, input, the VBlank frame loop, layout and the paint dispatcher.
// The draw routines live in PluginEditorHighway.cpp and PluginEditorLyrics.cpp, the
// popups in EditorPopups.h, the spectrogram overlay and chart check in
// PluginEditorSpectrogram.cpp, and Save take with the stem tools in PluginEditorActions.cpp.

// ─── Tooltip LookAndFeel ─────────────────────────────────────────────────────
// Bumps tooltip font to 15pt, and nothing else. JUCE 7 has no getTooltipFont() virtual, so
// both drawTooltip() and getTooltipBounds() have to be overridden to keep the size used to
// place the box and the size used to draw it in sync.
//
// The placement rule must therefore stay identical to LookAndFeel_V2::getTooltipBounds —
// it lives in rbtip::tooltipBounds (src/TooltipBounds.h), pure and unit-tested, precisely
// because a hand-written variant of it here once dropped the vertical above/below flip and
// put the box under the cursor, which flickers; TooltipBounds.h has the full story.
// Applied to the editor's TooltipWindow so it covers main panel + settings popup.

struct TooltipLAF : public juce::LookAndFeel_V4
{
    static constexpr float kTipFont = 15.0f;

    static juce::AttributedString makeTipString (const juce::String& tip, juce::Colour c)
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::centred);
        s.append (tip, juce::Font (kTipFont), c);
        return s;
    }

    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText,
                                            juce::Point<int>    screenPos,
                                            juce::Rectangle<int> parentArea) override
    {
        juce::TextLayout tl;
        tl.createLayoutWithBalancedLineLengths (makeTipString (tipText, juce::Colours::black), 400.0f);
        const int w = (int) (tl.getWidth()  + 14.0f);
        const int h = (int) (tl.getHeight() +  6.0f);

        const auto r = rbtip::tooltipBounds (w, h, screenPos.x, screenPos.y,
                                             { parentArea.getX(),     parentArea.getY(),
                                               parentArea.getWidth(), parentArea.getHeight() });
        return { r.x, r.y, r.w, r.h };
    }

    void drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h) override
    {
        const auto b = juce::Rectangle<float> ((float) w, (float) h);
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
        g.fillRoundedRectangle (b, 5.0f);
        g.setColour (findColour (juce::TooltipWindow::outlineColourId));
        g.drawRoundedRectangle (b.reduced (0.5f), 5.0f, 1.0f);
        juce::TextLayout tl;
        tl.createLayoutWithBalancedLineLengths (
            makeTipString (text, findColour (juce::TooltipWindow::textColourId)), 400.0f);
        tl.draw (g, b);
    }
};

// ─── Playrate step helpers ────────────────────────────────────────────────────

static double stepRateDown (double rate)
{
    double rounded = std::floor (rate * 10.0 + 1e-9) / 10.0;
    if (rounded >= rate - 1e-6)
        rounded -= 0.1;
    return std::max (0.1, std::round (rounded * 10.0) / 10.0);
}

static double stepRateUp (double rate)
{
    double rounded = std::ceil (rate * 10.0 - 1e-9) / 10.0;
    if (rounded <= rate + 1e-6)
        rounded += 0.1;
    return std::min (4.0, std::round (rounded * 10.0) / 10.0);
}

// ─── Constructor / Destructor ─────────────────────────────────────────────────

RBVocalSingAudioProcessorEditor::RBVocalSingAudioProcessorEditor (RBVocalSingAudioProcessor& p)
    : juce::AudioProcessorEditor (&p), audioProcessor (p)
{
    // ── Segmented button helper ───────────────────────────────────────────────
    // Style a TextButton as one segment of a connected pair.
    auto styleSegment = [] (juce::TextButton& btn, int connEdges, const juce::String& tip)
    {
        btn.setClickingTogglesState (true);
        btn.setConnectedEdges (connEdges);
        btn.setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff1a1a1a));
        btn.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3c3c3c));
        btn.setColour (juce::TextButton::textColourOffId,  juce::Colour (0xff777777));
        btn.setColour (juce::TextButton::textColourOnId,   juce::Colours::white);
        btn.setTooltip (tip);
    };

    // ── Vocal Mode ────────────────────────────────────────────────────────────
    const juce::String vocalTip = "Solo: reads PART VOCALS track. Harmonies: reads HARM1/2/3 tracks.";
    vocalSoloBtn.setRadioGroupId (1);
    styleSegment (vocalSoloBtn, juce::TextButton::ConnectedOnRight, vocalTip);
    vocalSoloBtn.setToggleState (true, juce::dontSendNotification);
    vocalSoloBtn.onClick = [this]()
    {
        if (! vocalSoloBtn.getToggleState()) return;
        audioProcessor.vocalMode.store ((int) VocalMode::Solo, std::memory_order_relaxed);
        audioProcessor.reloadChart();
        lastStateCount = -1;
        setSize (kWindowW, harmoniesMode() ? windowHHarm() : windowH());
        resized();
    };
    addAndMakeVisible (vocalSoloBtn);

    vocalHarmBtn.setRadioGroupId (1);
    styleSegment (vocalHarmBtn, juce::TextButton::ConnectedOnLeft, vocalTip);
    vocalHarmBtn.onClick = [this]()
    {
        if (! vocalHarmBtn.getToggleState()) return;
        audioProcessor.vocalMode.store ((int) VocalMode::Harmonies, std::memory_order_relaxed);
        audioProcessor.reloadChart();
        lastStateCount = -1;
        setSize (kWindowW, harmoniesMode() ? windowHHarm() : windowH());
        resized();
    };
    addAndMakeVisible (vocalHarmBtn);

    // ── Lyric Mode ────────────────────────────────────────────────────────────
    const juce::String lyricTip = "Scrolling: lyrics move with notes. Static: shows current phrase text.";
    lyricScrollBtn.setRadioGroupId (2);
    styleSegment (lyricScrollBtn, juce::TextButton::ConnectedOnRight, lyricTip);
    lyricScrollBtn.setToggleState (true, juce::dontSendNotification);
    lyricScrollBtn.onClick = [this]()
    {
        if (lyricScrollBtn.getToggleState()) { lyricMode = LyricMode::Scrolling; audioProcessor.savedLyricMode = 0; }
    };
    addAndMakeVisible (lyricScrollBtn);

    lyricStaticBtn.setRadioGroupId (2);
    styleSegment (lyricStaticBtn, juce::TextButton::ConnectedOnLeft, lyricTip);
    lyricStaticBtn.onClick = [this]()
    {
        if (lyricStaticBtn.getToggleState()) { lyricMode = LyricMode::Static; audioProcessor.savedLyricMode = 1; }
    };
    addAndMakeVisible (lyricStaticBtn);

    // ── Settings button ───────────────────────────────────────────────────────
    settingsButton.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
    settingsButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    settingsButton.onClick = [this]()
    {
        juce::Component::SafePointer<RBVocalSingAudioProcessorEditor> safe = this;

        SettingsPanel::Callbacks cbs;
        cbs.initFrameInterval  = targetFrameInterval;
        cbs.setFrameInterval   = [safe] (double v) { if (safe) { safe->targetFrameInterval = v; safe->audioProcessor.savedFrameInterval = v; } };
        cbs.initReaperPriority = reaperPriority;
        cbs.setReaperPriority  = [safe] (bool v)   { if (safe) { safe->reaperPriority = v; safe->audioProcessor.savedReaperPriority = v; } };
        cbs.initSmoothPlayhead = smoothPlayheadOn;
        cbs.setSmoothPlayhead  = [safe] (bool v)   { if (safe) { safe->smoothPlayheadOn = v; safe->audioProcessor.savedSmoothPlayhead = v; } };
        // Reflect the actual current renderer state as a combo item ID so the panel
        // shows the right selection even after an auto-close triggered by GL attach.
        cbs.initRenderer = rendererToComboId (rendererFromState (glContext.isAttached(),
                                                                 audioProcessor.savedRenderer));
        cbs.setRenderer = [safe] (int id)
        {
            if (! safe) return;
            switch (rendererFromComboId (id))
            {
                case Renderer::CPU:
                    safe->glContext.detach();
                    safe->audioProcessor.savedRenderer = 0;
                    break;

                case Renderer::GLSession:  // savedRenderer intentionally unchanged (never persisted)
                    // Defer attach so the CalloutBox onChange finishes before the component
                    // hierarchy change caused by attachTo() triggers a modal dismiss.
                    juce::MessageManager::callAsync ([safe] { if (safe) safe->glContext.attachTo (*safe); });
                    break;

                case Renderer::GLPersist:
                    safe->audioProcessor.savedRenderer = 2;  // write now so it's correct if editor closes
                    juce::MessageManager::callAsync ([safe] { if (safe) safe->glContext.attachTo (*safe); });
                    break;
            }
        };
        cbs.initAutoLead       = autoLeadOn;
        cbs.setAutoLead        = [safe] (bool v)   { if (safe) { safe->autoLeadOn = v; safe->audioProcessor.savedAutoLead = v; safe->repaint(); } };
        cbs.initCalib          = latencyOffsetMs;
        cbs.setCalib           = [safe] (int v)    { if (safe) { safe->latencyOffsetMs = v; safe->audioProcessor.savedLatencyOffsetMs = v; safe->repaint(); } };
        cbs.initInputCalib     = inputOffsetMs;
        cbs.setInputCalib      = [safe] (int v)    { if (safe) { safe->inputOffsetMs = v; safe->audioProcessor.savedInputOffsetMs = v; safe->repaint(); } };
        cbs.initLiveMic        = liveMicUsed();
        cbs.setLiveMic         = [safe] (bool v)   { if (safe) { safe->audioProcessor.savedLiveMicInput = v; safe->repaint(); } };
        cbs.initSpeed          = pixPerSec;
        cbs.setSpeed           = [safe] (float v)  { if (safe) { safe->pixPerSec = v; safe->audioProcessor.savedPixPerSec = v; safe->repaint(); } };
        cbs.initNoteMarkings   = (int) noteMarkings;
        cbs.setNoteMarkings    = [safe] (int v)    { if (safe) { safe->noteMarkings = (NoteMarkings) juce::jlimit (0, 3, v); safe->audioProcessor.savedNoteMarkings = v; safe->repaint(); } };
        cbs.initPitchLabels    = (int) pitchLabels;
        cbs.initLaneShading    = (int) laneShading;
        cbs.setLaneShading     = [safe] (int v)    { if (safe) { safe->laneShading = (rbhighway::LaneShading) juce::jlimit (0, 2, v); safe->audioProcessor.savedLaneShading = v; safe->repaint(); } };
        cbs.setPitchLabels     = [safe] (int v)    { if (safe) { safe->pitchLabels = (PitchLabels) juce::jlimit (0, 1, v); safe->audioProcessor.savedPitchLabels = v; safe->repaint(); } };
        cbs.initLyricScale     = lyricScale;
        cbs.setLyricScale      = [safe] (float v)  { if (safe) safe->applyLyricScale (v); };
        cbs.initSquashGuard    = (int) squashGuard;
        cbs.setSquashGuard     = [safe] (int v)    { if (safe) { safe->squashGuard = (SquashMode) juce::jlimit (0, 3, v); safe->audioProcessor.savedSquashGuard = v; safe->repaint(); } };
        cbs.initWrap           = octaveWrap;
        cbs.setWrap            = [safe] (bool v)   { if (safe) { safe->octaveWrap = v; safe->audioProcessor.savedOctaveWrap = v; } };
        cbs.initPitchTol       = pitchTolCents;
        cbs.setPitchTol        = [safe] (int v)    { if (safe) { safe->pitchTolCents = juce::jlimit (25, 100, v); safe->audioProcessor.savedPitchTolCents = safe->pitchTolCents; } };
        cbs.initPitchTrail     = pitchTrailOn;
        cbs.setPitchTrail      = [safe] (bool v)   { if (safe) { safe->pitchTrailOn = v; safe->audioProcessor.savedPitchTrail = v; safe->repaint(); } };
        // Lives on the processor (the audio thread reads it), so there is no editor-side
        // mirror to update — just the live value and a repaint, since the guard's visuals
        // appear and disappear with the mode.
        cbs.initOctaveGuard    = audioProcessor.octaveGuard.load (std::memory_order_relaxed);
        cbs.setOctaveGuard     = [safe] (int v)    { if (safe) { safe->audioProcessor.octaveGuard.store (juce::jlimit (0, 2, v), std::memory_order_relaxed); safe->repaint(); } };
        // Stored as a fraction, shown as a percentage — the same units the stats chip
        // prints, so a number seen there can be dialled in directly.
        cbs.initOctaveThresh   = juce::roundToInt (audioProcessor.octaveThreshold.load (std::memory_order_relaxed) * 100.0f);
        cbs.setOctaveThresh    = [safe] (int v)    { if (safe) { safe->audioProcessor.octaveThreshold.store (juce::jlimit (RBVocalSingAudioProcessor::kOctaveThresholdMin, RBVocalSingAudioProcessor::kOctaveThresholdMax, (float) v / 100.0f), std::memory_order_relaxed); safe->repaint(); } };
        cbs.showLoadMidi       = !audioProcessor.reaperApi.isLoaded();
        cbs.loadMidi           = [safe]()           { if (safe) safe->openMidiFile(); };

        auto panel = std::make_unique<SettingsPanel> (audioProcessor, std::move (cbs));

        // The popup must stay editor-parented (`this`) so it inherits the host's
        // editor scale transform. A nullptr/desktop parent was tried twice
        // (2026-07-18) to stop the panel clipping at small window heights and
        // reverted both times: a desktop window does not inherit that transform, so its
        // text rendered visibly smaller, and compensating with setTransform still
        // rendered wrong on a mixed-DPI two-monitor setup. Instead the
        // panel scrolls inside SettingsScroller when taller than the window (minus
        // headroom for the CallOutBox border + arrow).
        auto content = std::make_unique<SettingsScroller> (std::move (panel),
                                                           juce::jmax (100, getHeight() - 50));
        juce::CallOutBox::launchAsynchronously (
            std::move (content),
            settingsButton.getBoundsInParent(),
            this);
    };
    addAndMakeVisible (settingsButton);

    // ── Advanced button (expert tuning popup) ─────────────────────────────────
    // Its own popup rather than more Settings rows: these can make detection worse, and
    // four more rows would push the Settings panel into permanent scrolling.
    advancedButton.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
    advancedButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    advancedButton.setTooltip ("Expert detection and segmentation tuning. Off by default - "
                               "the plugin uses its standard settings until you switch it on.");
    advancedButton.onClick = [this]()
    {
        auto panel   = std::make_unique<AdvancedPanel> (audioProcessor);
        auto content = std::make_unique<SettingsScroller> (std::move (panel),
                                                           juce::jmax (100, getHeight() - 50));
        // Editor-parented, exactly like the Settings popup — see the CallOutBox gotcha.
        juce::CallOutBox::launchAsynchronously (std::move (content),
                                                advancedButton.getBoundsInParent(),
                                                this);
    };
    addAndMakeVisible (advancedButton);

    // ── Transport buttons (rewind / forward) ─────────────────────────────────
    rewindBtn.setTooltip ("Rewind 5 s (or press Left arrow when plugin is focused)");
    rewindBtn.onClick = [this]()
    {
        if (! audioProcessor.reaperApi.isLoaded() || ! audioProcessor.reaperApi.SetEditCurPos) return;
        audioProcessor.reaperApi.SetEditCurPos (std::max (0.0, cachedPlayTime - 5.0), true, true);
    };
    addAndMakeVisible (rewindBtn);

    forwardBtn.setTooltip ("Forward 5 s (or press Right arrow when plugin is focused)");
    forwardBtn.onClick = [this]()
    {
        if (! audioProcessor.reaperApi.isLoaded() || ! audioProcessor.reaperApi.SetEditCurPos) return;
        audioProcessor.reaperApi.SetEditCurPos (cachedPlayTime + 5.0, true, true);
    };
    addAndMakeVisible (forwardBtn);

    // ── Actions button (take & stem popup) ────────────────────────────────────
    // Stem, Analyse stem and Save take are one workflow, so they share one popup rather
    // than three slots on the row; Allow edits joined them as its own section because a
    // lone toggle button on the row read as half of a broken segmented pair. The panel
    // owns the widgets and polls the predicates below, so nothing here outlives a
    // dismissal.
    actionsButton.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
    actionsButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    actionsButton.setTooltip ("Read the vocal stem on this track, analyse it into a take, "
                              "save the take as MIDI, and switch note editing on. "
                              "REAPER only.");
    actionsButton.onClick = [this]()
    {
        ActionsPanel::Callbacks cbs;
        auto safe = juce::Component::SafePointer<RBVocalSingAudioProcessorEditor> (this);

        cbs.getState = [safe]() -> ActionState
        {
            ActionState s;
            if (safe)
            {
                s.stemOn     = safe->stemMode;
                s.canStem    = safe->canStemModeNow();
                s.canAnalyse = safe->canSweepNow();
                s.canSave    = safe->canSaveTakeNow();
                s.sweeping   = safe->sweepActive;
                s.pct        = safe->sweepPct;
                s.editOn     = safe->editMode;
                s.canEdit    = safe->canEditNow();
                s.canAlign   = safe->canAlignNow();
            }
            return s;
        };
        cbs.setStem   = [safe] (bool v) { if (safe) safe->setStemMode (v); };
        cbs.setEdit   = [safe] (bool v) { if (safe) safe->editMode = v; };
        cbs.onAnalyse = [safe]()
        {
            if (! safe) return;
            if (safe->sweepActive) safe->cancelStemSweep();
            else                   safe->startStemSweep();
        };
        cbs.onSave    = [safe]() { if (safe) safe->saveCurrentTake(); };
        cbs.onAlign   = [safe]() { if (safe) safe->alignToAudio(); };

        auto panel   = std::make_unique<ActionsPanel> (std::move (cbs));
        auto content = std::make_unique<SettingsScroller> (std::move (panel),
                                                           juce::jmax (100, getHeight() - 50));
        // Editor-parented, exactly like the Settings popup — see the CallOutBox gotcha.
        juce::CallOutBox::launchAsynchronously (std::move (content),
                                                actionsButton.getBoundsInParent(),
                                                this);
    };
    addAndMakeVisible (actionsButton);

    // ── Spectrogram button (heatmap popup) ────────────────────────────────────
    // Polled like Actions; the status text is composed here, from spectrogramState(), so
    // the popup holds no knowledge of the cache.
    spectrogramButton.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
    spectrogramButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    spectrogramButton.setTooltip ("A heatmap of this track's audio behind the notes - note "
                                  "lengths, pitch and harmonies. REAPER only.");
    spectrogramButton.onClick = [this]()
    {
        SpectrogramPanel::Callbacks cbs;
        auto safe = juce::Component::SafePointer<RBVocalSingAudioProcessorEditor> (this);

        cbs.getState = [safe]() -> SpecPanelState
        {
            SpecPanelState s;
            if (! safe)
                return s;

            const auto& api  = safe->audioProcessor.reaperApi;
            const auto& spec = safe->audioProcessor.spectrogram;
            const auto  st   = safe->spectrogramState();

            s.on            = safe->audioProcessor.spectrogramOn;
            s.hideNotes     = safe->audioProcessor.spectrogramHideNotes;
            s.checkView     = (int) safe->audioProcessor.spectrogramCheckChart;
            s.canUse        = api.canAnalyzeOffline();
            s.canRegenerate = s.on && spec.isAttached();
            s.stale         = (st == SpecState::Stale);
            // Amber for every status that means the heatmap cannot show what it should: out
            // of date, a track with no audio items, a track that cannot be read. The
            // Regenerate button stays amber for out of date only - it is the fix for that one.
            s.warn          = s.stale || st == SpecState::NoAudio || st == SpecState::NoTrack;

            // Every message fits the status area's two lines with room to spare, on wider
            // fonts too: the area is sized for two, so the button below it never moves.
            switch (st)
            {
                case SpecState::Off:
                    if (! s.canUse)
                        s.status = api.isLoaded() ? "Not available: this REAPER version cannot read track audio."
                                                  : "REAPER only: it reads this track's audio through REAPER.";
                    // No promise about what showing it again costs: a Resolution change made
                    // while hidden rebuilds the whole song on show, an edit marks it out of
                    // date, and a build hidden half-way carries on.
                    else if (spec.isAttached() && spec.readyBlocks() > 0)
                        s.status = "Hidden.";
                    else
                        s.status = "Off.";
                    break;
                case SpecState::NoTrack:  s.status = "Cannot read this track's audio."; break;
                // Also a MIDI-only track (Cache::trackHasAudio), the likely way to land here:
                // the plugin is often placed on the vocal MIDI track.
                case SpecState::NoAudio:  s.status = "No audio on this track: the spectrogram reads audio items, not MIDI."; break;
                case SpecState::Building:
                    s.status = "Building... " + juce::String (spec.percentReady())
                             + "%. The part on screen comes first.";
                    break;
                case SpecState::Ready:    s.status = "Ready."; break;
                case SpecState::Stale:
                    s.status = "Out of date: the audio changed. Press Regenerate to analyse it again.";
                    break;
            }
            return s;
        };
        cbs.setOn        = [safe] (bool v) { if (safe) safe->setSpectrogramOn (v); };
        cbs.onRegenerate = [safe]()        { if (safe) safe->regenerateSpectrogram(); };
        cbs.setHideNotes = [safe] (bool v) { if (safe) safe->setChartNotesHidden (v); };
        cbs.setCheckView = [safe] (int v)
        {
            if (safe) safe->setChartCheckView ((ChartCheckView) juce::jlimit (0, 3, v));
        };
        cbs.getTuning    = [safe]()        { return safe ? safe->specTuning : rbspec::Tuning {}; };
        cbs.setTuning    = [safe] (const rbspec::Tuning& t)
        {
            if (safe) safe->setSpectrogramTuning (t);
        };

        auto panel   = std::make_unique<SpectrogramPanel> (std::move (cbs));
        auto content = std::make_unique<SettingsScroller> (std::move (panel),
                                                           juce::jmax (100, getHeight() - 50));
        // Editor-parented, exactly like the Settings popup — see the CallOutBox gotcha.
        juce::CallOutBox::launchAsynchronously (std::move (content),
                                                spectrogramButton.getBoundsInParent(),
                                                this);
    };
    addAndMakeVisible (spectrogramButton);
    addChildComponent (specBadge);   // after the button, so it paints over its corner
    confirm = std::make_unique<ConfirmOverlay>();
    addChildComponent (*confirm);

    setWantsKeyboardFocus (true);

    // Pitch detection fixed to MPM.
    audioProcessor.pitchMethod.store (2, std::memory_order_relaxed);

    // Mode persists in the processor across editor reopen — reflect it in the buttons.
    if (harmoniesMode())
    {
        vocalHarmBtn.setToggleState (true, juce::dontSendNotification);
        vocalSoloBtn.setToggleState (false, juce::dontSendNotification);
    }

    // Restore persisted settings from the processor.
    targetFrameInterval = audioProcessor.savedFrameInterval;
    reaperPriority      = audioProcessor.savedReaperPriority;
    octaveWrap          = audioProcessor.savedOctaveWrap;
    pitchTolCents       = juce::jlimit (25, 100, audioProcessor.savedPitchTolCents.load());
    pitchTrailOn        = audioProcessor.savedPitchTrail;
    smoothPlayheadOn    = audioProcessor.savedSmoothPlayhead;
    autoLeadOn          = audioProcessor.savedAutoLead;
    stemMode            = audioProcessor.savedStemMode;   // the popup reads this when opened
    specTuning          = rbspec::sanitise (audioProcessor.savedSpecResolution.load(),
                                            audioProcessor.savedSpecGainDb.load(),
                                            audioProcessor.savedSpecContrastPct.load(),
                                            audioProcessor.savedSpecPalette.load(),
                                            audioProcessor.savedSpecRange.load());
    latencyOffsetMs     = audioProcessor.savedLatencyOffsetMs;
    inputOffsetMs       = audioProcessor.savedInputOffsetMs;
    pixPerSec           = audioProcessor.savedPixPerSec;
    lyricScale          = audioProcessor.savedLyricScale;
    squashGuard         = (SquashMode) juce::jlimit (0, 3, audioProcessor.savedSquashGuard.load());
    noteMarkings        = (NoteMarkings) juce::jlimit (0, 3, audioProcessor.savedNoteMarkings.load());
    pitchLabels         = (PitchLabels)  juce::jlimit (0, 1, audioProcessor.savedPitchLabels.load());
    laneShading         = (rbhighway::LaneShading) juce::jlimit (0, 2, audioProcessor.savedLaneShading.load());

    if (audioProcessor.savedRenderer == 2)
        glContext.attachTo (*this);

    if (audioProcessor.savedLyricMode == 1)
    {
        lyricStaticBtn.setToggleState  (true,  juce::dontSendNotification);
        lyricScrollBtn.setToggleState  (false, juce::dontSendNotification);
        lyricMode = LyricMode::Static;
    }

    tooltipLaf = std::make_unique<TooltipLAF>();
    tooltipWindow.setLookAndFeel (tooltipLaf.get());
    tooltipWindow.setMillisecondsBeforeTipAppears (600);
    // JUCE marks a tooltip windowIgnoresMouseClicks only on its *desktop* path; an
    // editor-parented one like ours is an ordinary child, so it would swallow a click on
    // whatever it covers. Making it hit-test transparent also means it can never become
    // the component under the mouse, which is the loop the placement rule already avoids
    // (mouseEnter -> hideTip -> immediate re-show). Dismissal is unaffected: the tooltip
    // gets mouseDown/mouseWheelMove from the global mouse listener it registers itself,
    // not from hit-testing.
    tooltipWindow.setInterceptsMouseClicks (false, false);

    setOpaque (true);
    setSize (kWindowW, harmoniesMode() ? windowHHarm() : windowH());
    setResizable (true, true);
    setResizeLimits (kWindowW, windowH(), 10000, 10000);

    vblankAttachment = juce::VBlankAttachment (this, [this]() { onFrame(); });
}

RBVocalSingAudioProcessorEditor::~RBVocalSingAudioProcessorEditor()
{
    tooltipWindow.setLookAndFeel (nullptr);
    glContext.detach();
}

bool RBVocalSingAudioProcessorEditor::harmoniesMode() const
{
    return audioProcessor.vocalMode.load (std::memory_order_relaxed)
               == (int) VocalMode::Harmonies;
}

// ─── Lyrics size setting ──────────────────────────────────────────────────────

void RBVocalSingAudioProcessorEditor::applyLyricScale (float newScale)
{
    if (newScale == lyricScale) return;

    const int oldStripH = lyricStripH();
    lyricScale = newScale;
    audioProcessor.savedLyricScale = newScale;

    // Delta-based resize: grow/shrink by the strip-height change × visible strips so
    // a user-resized window keeps its custom height (unlike the vocal-mode toggles,
    // which reset to the default). Capture the target height before setResizeLimits —
    // it clamps the current bounds to the new minimum, which would double-count the
    // delta when scaling up from the default height.
    const int nStrips = harmoniesMode() ? 2 : 1;
    const int targetH = getHeight() + (lyricStripH() - oldStripH) * nStrips;
    setResizeLimits (kWindowW, windowH(), 10000, 10000);
    setSize (getWidth(), targetH);
    resized();
    repaint();
}

// ─── Highway area helper ──────────────────────────────────────────────────────

juce::Rectangle<int> RBVocalSingAudioProcessorEditor::getHighwayArea() const
{
    const int topStripH = harmoniesMode() ? lyricStripH() : 0;
    return getLocalBounds()
               .withTop    (topStripH)
               .withBottom (getHeight() - kControlsH - kMessageH - kStatusH - kStatsH - lyricStripH());
}

// ─── Mouse / keyboard transport controls ──────────────────────────────────────

// Returns the chartNotes index of the editable note under a component-space point, or -1.
// Uses the geometry cached by the last drawHighway() so the hit zone matches the screen.
int RBVocalSingAudioProcessorEditor::hitTestNote (juce::Point<int> pt) const
{
    if (lastHighwayArea.isEmpty() || ! lastHighwayArea.contains (pt)) return -1;
    if (chartNotesHidden()) return -1;   // nothing on screen to grab
    if (lastNoteH <= 0.0f) return -1;

    const auto&  notes = audioProcessor.getChartNotes();
    const float  phX   = (float) lastHighwayArea.getX() + (float) lastHighwayArea.getWidth() * 0.3f;
    const double t     = drawTime();

    auto pitchY = [&] (int p) -> float {
        return (float) lastHighwayArea.getBottom() - ((float) p - lastFMinP + 0.5f) * lastNoteH;
    };

    // Test in z-order — Main on top, then Harm2, then Harm3 (matches draw priority, so the
    // lead wins an overlap). In Solo mode only Main is visible.
    const VocalPart order[] = { VocalPart::Main, VocalPart::Harm2, VocalPart::Harm3 };
    const bool harm = harmoniesMode();

    for (VocalPart part : order)
    {
        if (! harm && part != VocalPart::Main) continue;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            if (n.part != part)          continue;
            if (n.sourceTake == nullptr) continue;  // file-based note → not editable

            const float x1 = phX + (float) (n.startTime - t) * pixPerSec;
            const float x2 = phX + (float) (n.endTime   - t) * pixPerSec;
            if ((float) pt.x < x1 || (float) pt.x > x2) continue;

            const float cy     = pitchY (n.pitch);
            const float barH   = (lastNoteH - 1.0f) * n.thickScale;
            const float halfH  = std::max (barH * 0.5f, 4.0f);  // min grab height for thin lanes
            if ((float) pt.y < cy - halfH || (float) pt.y > cy + halfH) continue;

            return i;
        }
    }
    return -1;
}

void RBVocalSingAudioProcessorEditor::mouseDown (const juce::MouseEvent& e)
{
    if (! audioProcessor.reaperApi.isLoaded()) return;

    const auto highway = getHighwayArea();
    if (! highway.contains (e.getPosition())) return;

    // Edit mode: a press on a note bar starts a vertical pitch drag instead of seeking.
    if (editMode && audioProcessor.reaperApi.canEdit())
    {
        const int idx = hitTestNote (e.getPosition());
        if (idx >= 0)
        {
            if (auto* n = audioProcessor.mutableChartNoteForEdit (idx))
            {
                dragActive      = true;
                dragNoteIndex   = idx;
                dragAnchorPitch = n->pitch;
                dragNewPitch    = n->pitch;
                dragAnchorY     = e.y;
                return;
            }
        }
    }

    // Otherwise: seek the playhead (unchanged).
    if (! audioProcessor.reaperApi.SetEditCurPos) return;

    // Map through the same calibrated time the highway is drawn with (and hitTestNote
    // uses), so a click lands on the note the user sees, not a calibration away.
    const float  phX      = (float) highway.getX() + (float) highway.getWidth() * 0.3f;
    const double seekTime = drawTime()
                          + (e.x - phX) / (double) pixPerSec;

    audioProcessor.reaperApi.SetEditCurPos (std::max (0.0, seekTime), true, true);
}

void RBVocalSingAudioProcessorEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragActive || lastNoteH <= 0.0f) return;

    // Up = higher pitch. Snap the vertical travel to whole semitones.
    const int delta = (int) std::lround ((double) (dragAnchorY - e.y) / (double) lastNoteH);

    // Clamp to the visible lanes intersected with a safe singable band so a drag can never
    // land on a reserved marker pitch (kRangeShiftPitch, kLyricShiftPitch,
    // kPhraseMarkerPitch/kOverdrivePitch, >= kFirstReservedPitch) and silently vanish on the
    // next reload. The floor is one above the highest *low* marker, so it tracks
    // kLyricShiftPitch rather than kRangeShiftPitch — pitch 1 is a marker too.
    const int lo = std::max ((int) std::ceil  (lastFMinP), kLyricShiftPitch + 1);
    const int hi = std::min ((int) std::floor (lastFMaxP), kFirstReservedPitch - 1);
    if (hi < lo) return;

    const int newPitch = juce::jlimit (lo, hi, dragAnchorPitch + delta);
    if (newPitch == dragNewPitch) return;

    if (auto* n = audioProcessor.mutableChartNoteForEdit (dragNoteIndex))
    {
        n->pitch     = newPitch;   // live preview (message thread, same as paint)
        dragNewPitch = newPitch;
        repaint();
    }
}

void RBVocalSingAudioProcessorEditor::mouseUp (const juce::MouseEvent&)
{
    if (! dragActive) return;

    if (dragNewPitch != dragAnchorPitch)
    {
        if (auto* n = audioProcessor.mutableChartNoteForEdit (dragNoteIndex))
        {
            auto& api = audioProcessor.reaperApi;
            if (api.canEdit() && n->sourceTake != nullptr)
            {
                api.Undo_BeginBlock2 (nullptr);
                int pitch = dragNewPitch;  // MIDI_SetNote needs a mutable address; NULL = unchanged
                api.MIDI_SetNote (n->sourceTake, n->sourceNoteIndex,
                                  nullptr, nullptr, nullptr, nullptr, nullptr,
                                  &pitch, nullptr, nullptr);
                api.MarkTrackItemsDirty (n->sourceTrack, n->sourceItem);
                api.Undo_EndBlock2 (nullptr, "Edit vocal note pitch", -1);
                lastStateCount = -1;  // force a clean reload/re-sync on the next poll
            }
        }
    }

    dragActive    = false;
    dragNoteIndex = -1;
}

bool RBVocalSingAudioProcessorEditor::keyPressed (const juce::KeyPress& key)
{
#if RB_PAINT_PROFILE
    // Profile builds: 'S' cycles fixed window-size presets so measurement-grid rows use
    // identical geometry across sessions (manual resizing isn't reproducible). Sits
    // before the REAPER-API guard — resizing needs no API.
    if (key.getTextCharacter() == 's' || key.getTextCharacter() == 'S')
    {
        const int defaultH = harmoniesMode() ? windowHHarm() : windowH();
        profSizePreset = (profSizePreset + 1) % 3;
        if      (profSizePreset == 0) setSize (kWindowW,     defaultH);
        else if (profSizePreset == 1) setSize (kWindowW * 2, defaultH);
        else                          setSize (3200,         1800);
        return true;
    }
#endif

    // Escape closes the confirmation even after a click elsewhere took its keyboard focus.
    if (key == juce::KeyPress::escapeKey && confirm != nullptr && confirm->isVisible())
    {
        confirm->cancel();
        return true;
    }

    if (! audioProcessor.reaperApi.isLoaded()) return false;

    // Shift+Left / Shift+Right: the previous / next note the chart check says needs a fix.
    // Shift beside the plain arrows' 5 s seek, so a press without it is a harmless seek, and
    // REAPER's own Shift+arrows are nothing destructive either should the focus be there.
    {
        const auto m = key.getModifiers();
        const int  code = key.getKeyCode();
        if ((code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
            && m.isShiftDown() && ! (m.isCtrlDown() || m.isAltDown() || m.isCommandDown()))
        {
            stepToNoteToCheck (code == juce::KeyPress::rightKey);
            return true;
        }
    }

    if (key == juce::KeyPress::leftKey)
    {
        if (audioProcessor.reaperApi.SetEditCurPos)
            audioProcessor.reaperApi.SetEditCurPos (std::max (0.0, cachedPlayTime - 5.0), true, true);
        return true;
    }
    if (key == juce::KeyPress::rightKey)
    {
        if (audioProcessor.reaperApi.SetEditCurPos)
            audioProcessor.reaperApi.SetEditCurPos (cachedPlayTime + 5.0, true, true);
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        if (audioProcessor.reaperApi.CSurf_OnPlayRateChange)
        {
            cachedPlayRate = stepRateDown (cachedPlayRate);
            audioProcessor.reaperApi.CSurf_OnPlayRateChange (cachedPlayRate);
        }
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        if (audioProcessor.reaperApi.CSurf_OnPlayRateChange)
        {
            cachedPlayRate = stepRateUp (cachedPlayRate);
            audioProcessor.reaperApi.CSurf_OnPlayRateChange (cachedPlayRate);
        }
        return true;
    }

    // H: Hide chart notes, the Spectrogram popup's checkbox. Plain H only - with Ctrl, Alt
    // or Cmd held the key is left to REAPER's own shortcuts. Only where the heatmap can
    // exist at all, matching the checkbox. With the heatmap off nothing on screen changes,
    // so a flash says what the key did; with it on, the notes and the corner note do.
    const auto mods = key.getModifiers();
    if ((key.getTextCharacter() == 'h' || key.getTextCharacter() == 'H')
        && ! (mods.isCtrlDown() || mods.isAltDown() || mods.isCommandDown())
        && audioProcessor.reaperApi.canAnalyzeOffline())
    {
        const bool hide = ! audioProcessor.spectrogramHideNotes;
        setChartNotesHidden (hide);
        if (! audioProcessor.spectrogramOn)
            flashMsg (hide ? "Hide chart notes on - applies while the spectrogram is shown"
                           : "Hide chart notes off");
        return true;
    }

    return false;
}

// ─── Message-bar flash ────────────────────────────────────────────────────────
// Shared by the take export and the stem sweep. Wall clock, like the octave chip hold:
// this is feedback for a reader, so it belongs on the reader's clock rather than the
// project's, and it participates in the idle-repaint gate so it both appears and expires
// while the transport sits idle.

void RBVocalSingAudioProcessorEditor::flashMsg (const juce::String& msg)
{
    flashMessage = msg;
    flashUntil   = juce::Time::getMillisecondCounterHiRes() * 0.001 + 4.0;
    repaint();
}

// ─── Frame loop (VBlank-driven) ─────────────────────────────────────────────────

void RBVocalSingAudioProcessorEditor::onFrame()
{
    // Counted before the throttle below, so this measures how often REAPER hands us the
    // VBlank callback at all rather than how often we chose to act on it. That is the one
    // signal here independent of what the picture is doing, and the only witness if the
    // host stops dispatching to us during a drag.
    ++frameTicks;

    // Playback-position changes, for the large-buffer hint. Per tick and ahead of the
    // throttle for the same reason as frameTicks: this asks how often the picture *could*
    // move, which the Frame cap must not distort. REAPER path only - the play state that
    // tells a large buffer from a paused transport is a REAPER poll. lastIsPlaying is the
    // previous poll's answer, which is fine at window granularity.
    if (audioProcessor.reaperApi.isLoaded() && lastIsPlaying)
    {
        const double pos = audioProcessor.currentPlaybackTime.load (std::memory_order_relaxed);
        if (pos != lastSeenPlayPos)
        {
            ++positionChanges;
            lastSeenPlayPos = pos;
        }
    }
    else
    {
        positionWindowPlaying = false;   // a window with any stopped tick is not judged
    }

    // ── Frame throttle ──────────────────────────────────────────────────────
    const double ticksPerSec = (double) juce::Time::getHighResolutionTicksPerSecond();
    const juce::int64 now = juce::Time::getHighResolutionTicks();

    const double paintBudgetFloor = reaperPriority ? (lastPaintSeconds * kBusyFactor) : 0.0;

    // The gate the throttle below compares against. A Frame cap equal to the
    // display refresh — the default 60 on a 60 Hz monitor, i.e. the common case — puts every
    // VBlank within a few tens of microseconds of the target interval, so a strict
    // comparison rejected roughly one in six and delivered ~50 fps for a 60 fps cap. The old
    // modelled fps figure reported a contented 60 throughout and hid it; measuring delivery
    // surfaced it immediately (2026-08-29). kFrameSlack is applied to the requested cap
    // only, never to the REAPER-priority budget floor, which is a load-shedding limit rather
    // than a cadence and must not be loosened.
    const double frameGate = juce::jmax (targetFrameInterval * (1.0 - kFrameSlack),
                                         paintBudgetFloor);

    // ── Frame accounting (~1 s window) ──────────────────────────────────────
    // Ahead of the throttle return, so the numbers keep moving at a low Frame cap and the
    // tick rate stays honest. Unsigned wraparound subtracts correctly, as in the hop-rate
    // block below, so no overflow handling is needed.
    if (lastRateTicks == 0)
    {
        lastRateTicks = now;
    }
    else if (const double since = (now - lastRateTicks) / ticksPerSec; since >= 1.0)
    {
        const uint32_t deliveredNow = paintsDelivered.load (std::memory_order_relaxed);

        tickFps      = (double) (uint32_t) (frameTicks      - snapTicks)     / since;
        requestedFps = (double) (uint32_t) (paintsRequested - snapRequested) / since;
        displayFps   = (double) (uint32_t) (deliveredNow    - snapDelivered) / since;

        snapTicks     = frameTicks;
        snapRequested = paintsRequested;
        snapDelivered = deliveredNow;
        lastRateTicks = now;

        // The best rate paint and the REAPER-priority budget allow. Still modelled, and
        // deliberately so: it answers "what could we manage", which is a different
        // question from "what did we manage" and is not observable by counting.
        const double capInterval = 1.0 / capFps();
        const double achievable  = juce::jmax (capInterval,
                                               reaperPriority ? (lastPaintSeconds * kBusyFactor)
                                                              :  lastPaintSeconds);
        achievableFps = (achievable > 1.0e-6) ? (1.0 / achievable) : 0.0;

        rbperf::FrameStats fs;
        fs.capFps        = capFps();
        fs.achievableFps = achievableFps;
        fs.requestedFps  = requestedFps;
        fs.deliveredFps  = displayFps;
        fs.tickFps       = tickFps;

        frameVerdict = rbperf::classifyFrames (fs);
        fpsIdle      = requestedFps < rbperf::kMinRequestedFps;

        // Arm (or re-arm) the held warning. Wall clock, like the take-export flash: this is
        // a legibility hold for a reader, not a project-time deadline.
        if (frameVerdict != rbperf::FrameVerdict::Healthy)
        {
            frameWarnUntil = juce::Time::getMillisecondCounterHiRes() * 0.001
                                 + kFrameWarnHoldSec;
            warnVerdict    = frameVerdict;
            warnDelivered  = displayFps;
            warnRequested  = requestedFps;
            warnAchievable = achievableFps;
        }

        // Large-buffer hint: judged only on a window that was playing throughout, against
        // the rate the cap can deliver on this display (the tick rate stands in for the
        // refresh rate). Advice rather than a fault, so it needs several windows in a row.
        positionFps = (double) (uint32_t) (positionChanges - snapPositionChanges) / since;
        snapPositionChanges = positionChanges;

        const double target  = rbperf::deliverableFps (capFps(), targetFrameInterval <= 0.0, tickFps);
        // Not judged while Smooth playhead is on: the user has already taken the advice,
        // and the picture is no longer limited by the block rate.
        const bool   limited = positionWindowPlaying && ! smoothPlayheadOn
                            && rbperf::positionLimited (positionFps, target);
        positionWindowPlaying = true;   // the next window starts clean

        if (bufferStreak.update (limited))
        {
            bufferHintUntil = juce::Time::getMillisecondCounterHiRes() * 0.001
                                  + kFrameWarnHoldSec;
            hintPositionFps = positionFps;
            hintBlockSize   = audioProcessor.lastBlockSize.load (std::memory_order_relaxed);
        }
    }

    if (frameGate > 0.0)
    {
        const double elapsed = (now - lastFrameTicks) / ticksPerSec;
        if (elapsed < frameGate)
            return;
        lastFrameTicks = now;
    }

    // Detector hop rate: differentiate the processor's monotonic counter over ~1 s.
    // Unsigned wraparound subtracts correctly, so no overflow handling is needed.
#if RB_PITCH_PROFILE
    {
        const double since = (now - lastHopRateTicks) / ticksPerSec;
        if (lastHopRateTicks == 0)
        {
            lastHopRateTicks = now;
            lastHopCountSnap = audioProcessor.profDetectCount.load (std::memory_order_relaxed);
        }
        else if (since >= 1.0)
        {
            const uint32_t nowCount = audioProcessor.profDetectCount.load (std::memory_order_relaxed);
            displayHopsPerSec = (double) (uint32_t) (nowCount - lastHopCountSnap) / since;
            lastHopCountSnap  = nowCount;
            lastHopRateTicks  = now;
        }
    }
#endif

    const bool apiReady = audioProcessor.reaperApi.isLoaded();

    if (apiReady)
    {
        const bool doPoll = (now - lastPollTicks) / ticksPerSec >= 0.05;
        if (doPoll)
        {
            lastPollTicks = now;

            // The REAPER handover can complete after the editor is constructed, so the
            // constructor's one-time "Allow edits" enablement may have seen a not-yet-
            // loaded API. Re-evaluate here (two pointer checks) so the toggle wakes up
            // without a close/reopen. (2026-07 code review, 1.3)
            // Greying the toggle is the popup's job (it polls canEditNow); this is the
            // separate one of forcing the *mode* off if the write API goes away, which
            // must happen whether or not the popup is open — otherwise a highway click
            // would still try to drag a note.
            if (editMode && ! canEditNow())
                editMode = false;

            // Suppress chart reload while a pitch drag is in flight — a rebuild would
            // invalidate the dragged note's index mid-drag. mouseUp forces a clean
            // re-sync afterwards by setting lastStateCount = -1.
            if (! dragActive && audioProcessor.reaperApi.GetProjectStateChangeCount)
            {
                const int stateCount = audioProcessor.reaperApi.GetProjectStateChangeCount (nullptr);
                if (stateCount != lastStateCount)
                {
                    lastStateCount = stateCount;
                    audioProcessor.readChartFromReaper();
                }
            }

            const int playState = audioProcessor.reaperApi.GetPlayState
                                      ? audioProcessor.reaperApi.GetPlayState() : 0;

            // Playing = bit 0 set and NOT paused (bit 1). REAPER can report paused
            // playback with both bits set; a paused transport must never count as
            // playing here — audio isn't running, so no sung time can accumulate and
            // the deferred highlight reset must not fire on paused cursor moves.
            const bool nowPlaying = (playState & 1) != 0 && (playState & 2) == 0;

            // Every playback start is a new sung pass: clear the note-hit highlights.
            // Explicit alongside updateNoteHits()'s jump detection so the reset
            // doesn't depend on REAPER's cursor-on-stop preference (stop-in-place
            // would otherwise continue the old take).
            if (nowPlaying && ! lastIsPlaying)
            {
                hitResetPending = true;
                leadFilter.settle();  // skip the unsettled first readings, keep the value
            }

            lastIsPlaying = nowPlaying;
            leadSamplePending = nowPlaying;

            if (! lastIsPlaying && audioProcessor.reaperApi.GetCursorPosition)
                cachedPlayTime = audioProcessor.reaperApi.GetCursorPosition();

            if (audioProcessor.reaperApi.Master_GetPlayRate)
                cachedPlayRate = audioProcessor.reaperApi.Master_GetPlayRate (nullptr);

            // Stem mode needs the accessor API, which an older REAPER may not resolve.
            // The Actions popup greys its own toggle from canStemModeNow(); this is the
            // separate job of forcing the *mode* off, which must happen whether or not
            // the popup is open.
            if (stemMode && ! canStemModeNow())
                setStemMode (false);

            // A sweep is a stopped-transport operation: if playback starts underneath it
            // the accessor reads would race the listener and the trail would be half swept,
            // half sung. Abandon rather than blend.
            if (sweepActive && lastIsPlaying)
                cancelStemSweep();

            // Reads only when the cursor has actually moved, so parking costs nothing;
            // scrubbing costs one 150 ms analysis per poll tick. Deliberately inside the
            // poll gate rather than the frame loop — at 60 fps this would be three times
            // the live detector's work for no extra information.
            if (stemReadoutActive())
                updateStemReadout();

            // Track follow and media-edit invalidation for the spectrogram overlay. Poll
            // rate is plenty: an edit shows within 50 ms, and validation is one call.
            updateSpectrogramSource();
        }

        if (lastIsPlaying)
            cachedPlayTime = audioProcessor.currentPlaybackTime.load (std::memory_order_relaxed);
    }
    else
    {
        cachedPlayTime = audioProcessor.currentPlaybackTime.load (std::memory_order_relaxed);
    }

    // The drawn position for this frame. Smoothing off (or stopped) hands back
    // cachedPlayTime unchanged and resets the estimator, so switching it on starts clean.
    // Drawing only: scoring below keeps reading cachedPlayTime on the detection timeline.
    displayPlayTime = smoothEstimator.update (cachedPlayTime,
                                              juce::Time::getMillisecondCounterHiRes() * 0.001,
                                              cachedPlayRate, smoothingNow());

    // Sample the audible lead against the position actually drawn this frame (not the
    // block-stale cachedPlayTime), so the lead is the right correction in either Smooth
    // playhead mode. Poll rate only: the flag is set by the poll gate above.
    if (leadSamplePending)
    {
        leadSamplePending = false;
        if (lastIsPlaying && audioProcessor.reaperApi.GetPlayPosition)
            leadFilter.push (displayPlayTime - audioProcessor.reaperApi.GetPlayPosition());
    }

    // The sweep runs every frame rather than on the poll gate: it is a bounded burst of
    // work the user is waiting on, so it should finish as fast as the budget allows.
    if (sweepActive)
        advanceStemSweep();

    // Every frame for the same reason, but budgeted far tighter while playing. After
    // displayPlayTime, so on-screen blocks are judged against this frame's drawn position.
    advanceSpectrogram();

    // After the build step, so blocks that just arrived are read this frame. On-screen notes
    // first, within its own small budget.
    advanceChartCheck();
    updateCheckReadout();

    // Accumulate note-hit coverage and the pitch trail against this frame's final
    // play time.
    updateNoteHits();

    const float livePitch    = audioProcessor.currentMidiFloat.load (std::memory_order_relaxed);
    const int   curLyricMode = (int) lyricMode;
    // Flash visibility participates in the idle gate so the message-bar flash both
    // appears and expires while the transport sits idle (nothing else would repaint).
    const bool  flashActive  = juce::Time::getMillisecondCounterHiRes() * 0.001 < flashUntil;
    // Same reasoning for the held frame warning, and the same need: the hold exists so it
    // can be read after the fault clears, which is precisely when nothing else repaints.
    frameWarnActive = juce::Time::getMillisecondCounterHiRes() * 0.001 < frameWarnUntil;
    bufferHintActive = juce::Time::getMillisecondCounterHiRes() * 0.001 < bufferHintUntil;

    // Octave-guard chip persistence. Rival evidence arrives per hop (~94/s) and a note can
    // easily produce a rival on one hop and none on the next, so the chip was changing
    // faster than the number could be read. Latch each real reading and keep showing it for
    // kOctChipHoldSec — the value still updates live while readings keep arriving, so a
    // genuinely fluctuating number still moves; only the *gaps* are bridged. Held across
    // unvoiced hops too, which is the other half of the flicker (brief consonants would
    // otherwise blank the chip entirely). Wall clock, like the message-bar flash: this is a
    // legibility effect, so it belongs on the reader's clock rather than the project's.
    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    float heardPitch = -1.0f;
    {
        const auto heardNow = heardDetection();
        // The gate below watches this rather than only currentMidiFloat, because in stem
        // mode the two diverge completely: nothing reaches the audio thread while stopped,
        // so the atomic never moves while the readout changes at every cursor position.
        heardPitch = heardNow.pitch;
        if (heardNow.octaveRatio > 0.0f)
        {
            heldOctRatio = heardNow.octaveRatio;
            heldOctDoubt = heardNow.octaveDoubt;
            heldOctUntil = nowSec + kOctChipHoldSec;
        }
        // The "no rival here" state gets the same hold, for the same reason: keyed
        // straight off voicing it would blink out on every consonant.
        if (heardNow.pitch >= 0.0f)
            heldOctVoicedUntil = nowSec + kOctChipHoldSec;
    }
    // Read by drawStats so the picture matches what the gate below decided, rather than
    // re-testing the deadlines a few ms later during paint.
    octChipVisible = nowSec < heldOctUntil;
    octChipDashVisible = nowSec < heldOctVoicedUntil;

    // Spectrogram overlay inputs (see lastPaintSpecState). A block finishing on screen must
    // repaint a parked editor, since nothing else moves; one finishing off screen changes
    // only the progress bar, which is repainted in kSpecProgressStepPct steps.
    const SpecState specState    = spectrogramState();
    int             specVisReady = 0;
    int             specStep     = 0;
    std::uint32_t   specLayout   = 0;
    if (specState != SpecState::Off)
    {
        const auto& spec = audioProcessor.spectrogram;
        specLayout = spec.layoutVersion();

        const auto vis = visibleSpecBlocks();
        for (int k = vis.first; k <= vis.last; ++k)
            if (spec.block (k) != nullptr)
                ++specVisReady;

        if (specState == SpecState::Building)
            specStep = spec.percentReady() / kSpecProgressStepPct;
    }
    // Not a paint input: the badge is its own component and repaints when shown or hidden.
    // One "!" for both things the popup can fix: a heatmap out of date, and hidden notes.
    specBadge.setVisible (specState == SpecState::Stale || chartNotesHidden());
    const auto checkView = chartCheckView();

    const bool changed = (displayPlayTime != lastPaintTime)
                      || (specState       != lastPaintSpecState)
                      || (specVisReady    != lastPaintSpecVisReady)
                      || (specStep        != lastPaintSpecStep)
                      || (specLayout      != lastPaintSpecLayout)
                      || (checkView       != lastPaintCheckView)
                      || (checkShownVersion != lastPaintCheckShown)
                      || (readoutTextVersion != lastPaintReadoutText)
                      || (heldOctRatio    != lastPaintOctRatio)
                      || (heldOctDoubt    != lastPaintOctDoubt)
                      || (octChipVisible  != lastPaintOctVisible)
                      || (octChipDashVisible != lastPaintOctDash)
                      || (livePitch       != lastPaintPitch)
                      || (heardPitch      != lastPaintHeardPitch)
                      || (lastStateCount  != lastPaintStateCount)
                      || (frameWarnActive != lastPaintWarnActive)
                      || (bufferHintActive != lastPaintBufferHint)
                      || (warnVerdict     != lastPaintWarnVerdict)
                      || (fpsIdle         != lastPaintFpsIdle)
                      || (curLyricMode    != lastPaintLyricMode)
                      || (cachedPlayRate  != lastPaintRate)
                      || (flashActive     != lastPaintFlash)
                      || (lastIsPlaying   != lastPaintPlaying);

    if (changed)
    {
        lastPaintTime       = displayPlayTime;
        lastPaintSpecState    = specState;
        lastPaintSpecVisReady = specVisReady;
        lastPaintSpecStep     = specStep;
        lastPaintSpecLayout   = specLayout;
        lastPaintCheckView    = checkView;
        lastPaintCheckShown   = checkShownVersion;
        lastPaintReadoutText  = readoutTextVersion;
        lastPaintPitch      = livePitch;
        lastPaintHeardPitch = heardPitch;
        lastPaintStateCount = lastStateCount;
        lastPaintWarnActive  = frameWarnActive;
        lastPaintBufferHint  = bufferHintActive;
        lastPaintWarnVerdict = warnVerdict;
        lastPaintFpsIdle     = fpsIdle;
        lastPaintLyricMode  = curLyricMode;
        lastPaintRate       = cachedPlayRate;
        lastPaintFlash      = flashActive;
        lastPaintPlaying    = lastIsPlaying;
        lastPaintOctRatio   = heldOctRatio;
        lastPaintOctDoubt   = heldOctDoubt;
        lastPaintOctVisible = octChipVisible;
        lastPaintOctDash    = octChipDashVisible;

        // Dirty only the dynamic areas — controls panel is static widgets that repaint themselves
        ++paintsRequested;
        repaint (getLocalBounds().withBottom (getHeight() - kControlsH));

        // Draw it now instead of waiting for Windows to feel like it.
        //
        // repaint() only queues the region; the peer flushes it to InvalidateRect at the next
        // VBlank and the drawing then waits for WM_PAINT, which Windows synthesizes only once
        // the thread's message queue is otherwise empty. Our editor is a child window on
        // REAPER's UI thread, so dragging the playhead floods that queue and the highway can
        // sit frozen for the length of the drag. performAnyPendingRepaintsNow() flushes the
        // deferred region and then retrieves the paint with a *filtered* PeekMessage, which
        // is not subject to that ordering. JUCE documents the method for precisely this case:
        // "mainly for special purposes like supporting audio plugins where the host's event
        // loop is out of our control".
        //
        // This is inside the idle gate and downstream of the frame throttle, so it forces at
        // most the frames we had already decided to draw — the Frame cap and the
        // REAPER-priority budget still govern the rate. What changes is that a frame we asked
        // for actually happens, instead of being coalesced away while the host is busy.
        //
        // Skipped under OpenGL, which renders from its own thread and never waits on
        // WM_PAINT.
        //
        // Also skipped under **REAPER priority**, which is the escape hatch rather than a
        // new setting. That switch already means "yield the shared UI thread to the host",
        // and forcing a paint is the one thing here that takes host time back — so the two
        // belong together. Measured on one rig as costing REAPER nothing, but that is one
        // rig, and a user whose machine does suffer already has the switch they would reach
        // for. A dedicated toggle was considered and dropped: a fix that only works for
        // people who find and enable it is mostly a fix nobody gets.
        //
        // MUST BE THE LAST STATEMENT. PeekMessage can dispatch sent messages, so the editor
        // can be destroyed inside this call — JUCE guards its own component with a
        // WeakReference. Touch no member afterwards.
        if (! reaperPriority && ! glContext.isAttached())
            if (auto* peer = getPeer())
                peer->performAnyPendingRepaintsNow();
    }
}

// ─── File chooser (fallback for non-Reaper hosts) ─────────────────────────────

void RBVocalSingAudioProcessorEditor::openMidiFile()
{
    fileChooser = std::make_unique<juce::FileChooser> (
        "Select PART VOCALS MIDI file",
        juce::File::getSpecialLocation (juce::File::userDesktopDirectory),
        "*.mid,*.midi");

    fileChooser->launchAsync (
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto result = fc.getResult();
            if (result.existsAsFile())
                audioProcessor.loadMidiFile (result);
        });
}

// ─── Layout ───────────────────────────────────────────────────────────────────

void RBVocalSingAudioProcessorEditor::resized()
{
    const int panelW = std::min (getWidth(), kWindowW);
    static constexpr int kRowH      = 28;
    static constexpr int kVocalSegW = 95;   // "Harmonies" is wider; "Solo" matches
    static constexpr int kLyricSegW = 85;   // "Scrolling" is wider; "Static" matches
    static constexpr int kBtnW      = 100;

    const int thirdW = panelW / 3;
    const int bandTop = getHeight() - kControlsH;
    const int rowY    = bandTop + (kControlsRowH - kRowH) / 2;                  // row 1
    const int rowY2   = bandTop + kControlsRowH + (kControlsRowH - kRowH) / 2;  // row 2

    // ── Left third: Vocal pair centred ───────────────────────────────────────
    {
        const auto slot = juce::Rectangle<int> (0, rowY, thirdW, kRowH);
        const auto area = slot.withSizeKeepingCentre (2 * kVocalSegW, kRowH);
        vocalSoloBtn.setBounds (area.withWidth (kVocalSegW));
        vocalHarmBtn.setBounds (area.withWidth (kVocalSegW).withX (area.getX() + kVocalSegW));
    }

    // ── Middle third: Lyric pair centred ─────────────────────────────────────
    {
        const auto slot = juce::Rectangle<int> (thirdW, rowY, thirdW, kRowH);
        const auto area = slot.withSizeKeepingCentre (2 * kLyricSegW, kRowH);
        lyricScrollBtn.setBounds (area.withWidth (kLyricSegW));
        lyricStaticBtn.setBounds (area.withWidth (kLyricSegW).withX (area.getX() + kLyricSegW));
    }

    // ── Right third: [<< 38px][4px][Settings 100px][4px][>> 38px] centred ───
    // settingsX is hoisted out of the setBounds call because row 2 aligns Advanced to it.
    // Two literals that happened to agree would drift the moment this group is retuned.
    static constexpr int kNavW   = 38;
    static constexpr int kNavGap = 4;
    const int settingsX = [&]
    {
        const int groupW = kNavW + kNavGap + kBtnW + kNavGap + kNavW;
        const int slotX  = 2 * thirdW;
        return slotX + (thirdW - groupW) / 2 + kNavW + kNavGap;
    }();

    rewindBtn     .setBounds (settingsX - kNavGap - kNavW, rowY, kNavW, kRowH);
    settingsButton.setBounds (settingsX,                   rowY, kBtnW, kRowH);
    forwardBtn    .setBounds (settingsX + kBtnW + kNavGap, rowY, kNavW, kRowH);

    // ── Row 2: the three popups, one per column ──────────────────────────────
    // Spectrogram (the heatmap), Actions (the take/stem chain plus note editing) and
    // Advanced (expert tuning), each centred in its third so all sit on a column
    // established by row 1. Row 2 carries popups only: two earlier iterations put working
    // controls here and both read as half of a broken segmented pair. The left third stood
    // empty until the spectrogram, for the same reason — an empty column is quieter than a
    // wrong one, and a popup button is not a wrong one.
    //
    // The right third's centre is also settingsX, because row 1's nav group is itself
    // centred there — so Advanced lands directly under Settings, which is what we want
    // (two popups, one corner). Asserted rather than assumed: see the jassert.
    {
        const auto slotFor = [&] (int third)
        {
            return juce::Rectangle<int> (third * thirdW, rowY2, thirdW, kRowH)
                       .withSizeKeepingCentre (kBtnW, kRowH);
        };

        spectrogramButton.setBounds (slotFor (0));
        actionsButton    .setBounds (slotFor (1));
        advancedButton   .setBounds (slotFor (2));

        jassert (advancedButton.getX() == settingsX);   // Advanced must sit under Settings

        // Straddling the button's top-right corner, where it reads as part of the button
        // without covering its text.
        constexpr int kBadge = 14;
        specBadge.setBounds (spectrogramButton.getRight() - kBadge + 5,
                             spectrogramButton.getY() - 5, kBadge, kBadge);
    }

    placeConfirm();
}

// The bands above the message bar, so the bar's answer to the choice stays in view.
void RBVocalSingAudioProcessorEditor::placeConfirm()
{
    if (confirm != nullptr && confirm->isVisible())
        confirm->place (getLocalBounds().withBottom (getHeight() - kControlsH - kMessageH - kStatusH));
}

// ─── Paint ────────────────────────────────────────────────────────────────────

void RBVocalSingAudioProcessorEditor::paint (juce::Graphics& g)
{
    const juce::int64 paintStart = juce::Time::getHighResolutionTicks();

    g.setColour (kControlsBg);
    g.fillRect  (juce::Rectangle<int> (0, getHeight() - kControlsH, getWidth(), kControlsH));

    // Every band chains off getHighwayArea() so paint() can't drift from the layout
    // used by resized() and mouse hit-testing (2026-07 code review, 2.6). The top strip is
    // whatever sits above the highway — empty in Solo mode.
    const auto highwayArea = getHighwayArea();
    const auto topArea     = getLocalBounds().withBottom (highwayArea.getY());
    const auto lyricArea   = juce::Rectangle<int> (0, highwayArea.getBottom(), getWidth(), lyricStripH());
    const auto statsArea   = juce::Rectangle<int> (0, lyricArea.getBottom(),   getWidth(), kStatsH);
    const auto statusArea  = juce::Rectangle<int> (0, statsArea.getBottom(),   getWidth(), kStatusH);
    const auto messageArea = juce::Rectangle<int> (0, statusArea.getBottom(),  getWidth(), kMessageH);

    const double t = drawTime();

    // Per-section timing (RB_PAINT_PROFILE builds only): accumulate raw ms per section
    // this frame, folded into the prof* EMAs after the draws. The whole-paint EMA at
    // the bottom (lastPaintSeconds — the duty-cycle cap's input) stays untouched.
#if RB_PAINT_PROFILE
    auto timed = [] (double& accumMs, auto&& drawFn)
    {
        const juce::int64 s = juce::Time::getHighResolutionTicks();
        drawFn();
        accumMs += (juce::Time::getHighResolutionTicks() - s) * 1000.0
                       / (double) juce::Time::getHighResolutionTicksPerSecond();
    };
#else
    auto timed = [] (double&, auto&& drawFn) { drawFn(); };
#endif
    double msHw = 0.0, msLy = 0.0, msSt = 0.0, msBar = 0.0;

    if (! topArea.isEmpty())
        timed (msLy, [&] { drawLyricStrip (g, topArea, t, true); });

    timed (msHw,  [&] { drawHighway (g, highwayArea, t); });

    timed (msLy,  [&] { drawLyricStrip (g, lyricArea, t, false); });

    timed (msSt,  [&] { drawStats (g, statsArea, t); });

    timed (msBar, [&] { drawStatusBar (g, statusArea); });

    timed (msBar, [&] { drawMessageBar (g, messageArea); });

#if RB_PAINT_PROFILE
    profHighwayMs = 0.5 * profHighwayMs + 0.5 * msHw;
    profLyricsMs  = 0.5 * profLyricsMs  + 0.5 * msLy;
    profStatsMs   = 0.5 * profStatsMs   + 0.5 * msSt;
    profBarsMs    = 0.5 * profBarsMs    + 0.5 * msBar;
#endif

    const double paintSec = (juce::Time::getHighResolutionTicks() - paintStart)
                                / (double) juce::Time::getHighResolutionTicksPerSecond();
    lastPaintSeconds = 0.5 * lastPaintSeconds + 0.5 * paintSec;

    // A frame actually reached the screen. This is the only place that can say so: onFrame
    // knows what was asked for, not what Windows chose to deliver.
    paintsDelivered.fetch_add (1, std::memory_order_relaxed);
}
