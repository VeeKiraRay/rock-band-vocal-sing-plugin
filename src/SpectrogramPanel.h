#pragma once
#include "PanelBase.h"
#include "PluginProcessor.h"
#include "Spectrogram.h"

// ─── Spectrogram popup ────────────────────────────────────────────────────────
// The heatmap's switch, what it is doing, and Regenerate. It polls the editor like the
// Actions popup and for the same reason: everything it shows moves without the user
// touching it - a build advancing, an audio edit marking the heatmap out of date.
//
// The switch is session-only: the heatmap is rebuilt from the audio each session, so a
// remembered "on" would start a build every time the project opened.

struct SpecPanelState
{
    bool         on            { false };
    bool         canUse        { false };   // REAPER, with the audio-reading API
    bool         canRegenerate { false };   // on, and reading a track
    bool         stale         { false };
    bool         warn          { false };   // the status is a problem to act on: amber
    bool         hideNotes     { false };
    int          checkView     { 0 };       // ChartCheckView
    juce::String status;
};

class SpectrogramPanel : public PanelBase,
                         private juce::Timer
{
public:
    struct Callbacks
    {
        std::function<SpecPanelState()>            getState;
        std::function<void(bool)>                  setOn;
        std::function<void(bool)>                  setHideNotes;
        std::function<void(int)>                   setCheckView;
        std::function<void()>                      onRegenerate;
        std::function<rbspec::Tuning()>            getTuning;
        std::function<void(const rbspec::Tuning&)> setTuning;
    };

    explicit SpectrogramPanel (Callbacks c)
        : cbs (std::move (c))
    {
        static const juce::String kTipShow =
            "Draw a heatmap of this track's audio behind the notes: where a vowel "
            "starts and stops, the pitch it sits on, and any second voice. Built in "
            "the background.\n\n"
            "Turning it off only hides it and keeps the analysis. Off again the "
            "next time the project is opened.";
        static const juce::String kTipHide =
            "Hide the chart's notes - the bars, their labels and percussion - to "
            "look at the heatmap alone. Only while the heatmap is shown.\n\n"
            "Scoring carries on, and notes cannot be dragged while hidden.\n\n"
            "Shortcut: H, with the plugin window focused. Off again the next time "
            "the project is opened.";
        static const juce::String kTipCheck =
            "Mark each note with what the heatmap holds at its pitch, in a strip "
            "along the bottom of the bar.\n"
            "Green: a voice sits on the note.\n"
            "Blue-green: a voice slightly off it, under three quarters of a "
            "semitone.\n"
            "Red: the nearest voice is further off, up to a few semitones.\n"
            "Yellow: the voice is an octave off.\n"
            "Black: audio, but no voice near the note.\n\n"
            "Precision: every moment, so scoops, vibrato and consonants show too.\n"
            "Soft start: the same, but the first 50 ms of each note (a fifth of a "
            "short one), where a singer is still arriving on the pitch, takes the "
            "colour of what follows.\n"
            "Median: one colour per note, from where its voice mostly sits, leaving "
            "out that same start.\n\n"
            "Every part, the whole song, ahead of the playhead too. Evidence from "
            "the audio, not a score: it cannot tell which singer it heard.\n\n"
            "Only while the heatmap is shown. Off again the next time the project "
            "is opened.";
        static const juce::String kTipRegen =
            "Analyse this track's audio again. Needed after the audio changes - an "
            "item moved, trimmed or replaced, or an undo of one.\n\n"
            "The old heatmap stays on screen until you press this, so a run of "
            "edits is analysed once.";
        static const juce::String kTipRes =
            "What the analysis favours.\n"
            "Note timing: crisp starts and ends, blurred pitch.\n"
            "Pitch & harmonies: sharp pitch lines and close voices told apart, "
            "smeared starts and ends.\n"
            "Balanced: between the two.\n"
            "Combined: runs both and keeps only what they agree on - sharp lines "
            "cut to their real length - at the cost of a slower build.\n\n"
            "On a slow computer, pick a faster one first. If a passage looks patchy "
            "or faint in one, try another. Changing it analyses the whole song "
            "again.";
        static const juce::String kTipBright =
            "Lifts or lowers the whole heatmap. Raise it for a quiet track; lower it if "
            "everything glows.";
        static const juce::String kTipContrast =
            "Higher: brighter, thinner voice lines, with faint detail dropped into "
            "the background.\n"
            "Lower: faint detail, such as a quiet second voice, brought out, with "
            "dimmer lines and a busier background.";
        static const juce::String kTipPalette =
            "Muted: stays darker than the notes, the pitch trail and the markers "
            "drawn over it.\n"
            "Heat: a black - red - yellow ramp, livelier, but the overlays stand "
            "out less against it.";
        static const juce::String kTipRange =
            "How much of the pitch axis to show while the heatmap is on.\n"
            "Full range: the whole vocal range, C1 to C5, fixed - room for every "
            "voice and octave error.\n"
            "Follow chart: the highway's usual range, moving with the chart's range "
            "shifts.\n"
            "Chart + 1 or 2 octaves: the same with half or a whole octave more "
            "above and below, for harmonies and overtones near the melody.\n\n"
            "Changing it never re-analyses.";
        static const juce::String kTipRestore =
            "Put the settings above back to the values the plugin ships with. If that "
            "changes Resolution, the song is analysed again.";

        setupHeader (specHeader, "SPECTROGRAM");

        noteLabel.setText ("A heatmap of this track's audio. Bright lines are the voice's "
                           "pitch and its overtones, one octave and more above it.",
                           juce::dontSendNotification);
        noteLabel.setFont (juce::Font (15.0f));
        noteLabel.setColour (juce::Label::textColourId, juce::Colour (0xffaaaaaa));
        noteLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (noteLabel);

        setupLabel (showLabel, "Show spectrogram", kTipShow);
        setupToggle (showToggle, false, kTipShow);
        showToggle.onClick = [this]
        {
            if (cbs.setOn) cbs.setOn (showToggle.getToggleState());
            refreshFromEditor();
        };

        setupHeader (chartHeader, "CHART NOTES");

        setupLabel (hideLabel, "Hide notes", kTipHide);
        setupToggle (hideToggle, false, kTipHide);
        hideToggle.onClick = [this]
        {
            if (cbs.setHideNotes) cbs.setHideNotes (hideToggle.getToggleState());
            refreshFromEditor();
        };

        setupLabel (checkLabel, "Compare to audio", kTipCheck);
        checkCombo.addItem ("Off",        1);
        checkCombo.addItem ("Precision",  2);
        checkCombo.addItem ("Soft start", 3);
        checkCombo.addItem ("Median",     4);
        styleCombo (checkCombo);
        checkCombo.setTooltip (kTipCheck);
        addAndMakeVisible (checkCombo);
        checkCombo.onChange = [this]
        {
            if (cbs.setCheckView) cbs.setCheckView (checkCombo.getSelectedId() - 1);
            refreshFromEditor();
        };

        statusText.setFont (juce::Font (15.0f));
        // Top of an area sized for two lines, directly under Show spectrogram, whose state it
        // reports: a one-line status ("Ready.") leaves its spare line below it, apart from
        // the CHART NOTES section.
        statusText.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (statusText);

        setupLabel (regenLabel, "Rebuild", kTipRegen);
        // Same colours as the other TextButtons living inside a popup.
        regenBtn.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2a2a));
        regenBtn.setTooltip (kTipRegen);
        regenBtn.onClick = [this]
        {
            if (cbs.onRegenerate) cbs.onRegenerate();
            refreshFromEditor();
        };
        addAndMakeVisible (regenBtn);

        // ── Tuning ───────────────────────────────────────────────────────────
        // Every row pushes the whole Tuning, so the editor has one entry point and one place
        // that decides what a change costs (a rebuild for Resolution, a colour table for the
        // rest). The values are pulled once, here and after Restore: nothing else changes
        // them while the popup is open, unlike the status above.
        setupHeader (tuneHeader, "TUNING");

        setupLabel (resLabel, "Resolution", kTipRes);
        resCombo.addItem ("Note timing",       1);
        resCombo.addItem ("Balanced",          2);
        resCombo.addItem ("Pitch & harmonies", 3);
        resCombo.addItem ("Combined",          4);
        styleCombo (resCombo);
        resCombo.setTooltip (kTipRes);
        addAndMakeVisible (resCombo);

        setupLabel (brightLabel, "Brightness", kTipBright);
        setupStepper (brightSlider, rbspec::kMinGainDb, rbspec::kMaxGainDb,
                      rbspec::kGainStepDb, " dB", kTipBright);

        setupLabel (contrastLabel, "Contrast", kTipContrast);
        setupStepper (contrastSlider, rbspec::kMinContrastPct, rbspec::kMaxContrastPct,
                      rbspec::kContrastStepPct, " %", kTipContrast);

        setupLabel (paletteLabel, "Palette", kTipPalette);
        paletteCombo.addItem ("Muted", 1);
        paletteCombo.addItem ("Heat",  2);
        styleCombo (paletteCombo);
        paletteCombo.setTooltip (kTipPalette);
        addAndMakeVisible (paletteCombo);

        setupLabel (rangeLabel, "Pitch range", kTipRange);
        rangeCombo.addItem ("Full range",        1);
        rangeCombo.addItem ("Follow chart",      2);
        rangeCombo.addItem ("Chart + 1 octave",  3);
        rangeCombo.addItem ("Chart + 2 octaves", 4);
        styleCombo (rangeCombo);
        rangeCombo.setTooltip (kTipRange);
        addAndMakeVisible (rangeCombo);

        setupLabel (restoreLabel, "Defaults", kTipRestore);
        restoreBtn.setButtonText ("Restore");
        restoreBtn.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
        restoreBtn.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
        restoreBtn.setTooltip (kTipRestore);
        addAndMakeVisible (restoreBtn);

        // Pulled before the handlers exist, so filling the rows pushes nothing back.
        pullTuning();

        resCombo.onChange           = [this] { pushTuning(); };
        brightSlider.onValueChange   = [this] { pushTuning(); };
        contrastSlider.onValueChange = [this] { pushTuning(); };
        paletteCombo.onChange       = [this] { pushTuning(); };
        rangeCombo.onChange         = [this] { pushTuning(); };
        restoreBtn.onClick = [this]
        {
            if (cbs.setTuning) cbs.setTuning (rbspec::Tuning {});
            pullTuning();
            refreshFromEditor();
        };

        refreshFromEditor();
        startTimerHz (10);
        setSize (kW, kH);
    }

    ~SpectrogramPanel() override = default;

    static constexpr int kW = 340;
    // Two lines of the 15 pt status text plus the Label's border: every message is written
    // to fit in two.
    static constexpr int kStatusH = 40;
    // Header + a 2-line note + Show + a 2-line status, then the CHART NOTES section (Hide
    // notes, Compare to audio), the TUNING section (Resolution, Brightness, Contrast,
    // Palette, Pitch range, Restore) and Regenerate, padded.
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::kHdrH + settingsLayout::kHdrGap
                            + 2 * settingsLayout::kRowH + settingsLayout::kRowGap  // note
                            + (settingsLayout::kRowH + settingsLayout::kRowGap)      // Show
                            + kStatusH                                             // status (see resized)
                            + settingsLayout::sectionH (2)                           // CHART NOTES
                            + settingsLayout::kSecGap
                            + settingsLayout::sectionH (6)                           // TUNING
                            + settingsLayout::kSecGap
                            + (settingsLayout::kRowH + settingsLayout::kRowGap);     // Regenerate

    void resized() override
    {
        using namespace settingsLayout;

        auto area       = getLocalBounds().reduced (kPad);
        const int w     = area.getWidth();
        const int lblW  = w * 42 / 100;
        const int ctrlW = w - lblW - kLblGap;

        auto layoutRow = [&] (juce::Label& lbl, juce::Component& ctrl, int ctrlWOvr = -1)
        {
            auto row = area.removeFromTop (kRowH);
            lbl.setBounds (row.removeFromLeft (lblW));
            row.removeFromLeft (kLblGap);
            ctrl.setBounds (row.removeFromLeft (ctrlWOvr > 0 ? ctrlWOvr : ctrlW));
            area.removeFromTop (kRowGap);
        };

        specHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        noteLabel.setBounds (area.removeFromTop (2 * kRowH));
        area.removeFromTop (kRowGap);

        layoutRow (showLabel, showToggle, 24);

        // Full width rather than a labelled row: "out of date" has to say what to do about
        // it, which does not fit beside a label. Directly under the Show row, whose row gap
        // moves below the status; a row gap rather than a section gap before CHART NOTES,
        // since the status area's spare line already separates a one-line status from the
        // header.
        area.setTop (area.getY() - kRowGap);
        statusText.setBounds (area.removeFromTop (kStatusH));
        area.removeFromTop (kRowGap);

        chartHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        layoutRow (hideLabel, hideToggle, 24);
        layoutRow (checkLabel, checkCombo);

        area.removeFromTop (kSecGap);
        tuneHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        layoutRow (resLabel,      resCombo);
        layoutRow (brightLabel,   brightSlider);
        layoutRow (contrastLabel, contrastSlider);
        layoutRow (paletteLabel,  paletteCombo);
        layoutRow (rangeLabel,    rangeCombo);
        layoutRow (restoreLabel,  restoreBtn, 90);

        // Last: needed only when the audio changed, and the out-of-date status says where
        // it is.
        area.removeFromTop (kSecGap);
        layoutRow (regenLabel, regenBtn, 130);
    }

private:
    void timerCallback() override { refreshFromEditor(); }

    void refreshFromEditor()
    {
        if (! cbs.getState)
            return;

        const auto s = cbs.getState();

        showToggle.setToggleState (s.on, juce::dontSendNotification);
        showToggle.setEnabled (s.canUse);

        // Live whenever the heatmap could be, like the tuning rows: it can be set before the
        // heatmap is shown, and simply does nothing until then. Followed on every poll, so the
        // H key shows up here while the popup is open.
        hideToggle.setToggleState (s.hideNotes, juce::dontSendNotification);
        hideToggle.setEnabled (s.canUse);
        checkCombo.setSelectedId (s.checkView + 1, juce::dontSendNotification);
        checkCombo.setEnabled (s.canUse);

        // Only touched when it changes: setText on every tick would repaint the label 10
        // times a second for nothing.
        if (statusText.getText() != s.status)
            statusText.setText (s.status, juce::dontSendNotification);
        statusText.setColour (juce::Label::textColourId,
                              s.warn ? juce::Colour (0xffffb030) : juce::Colour (0xffaaaaaa));

        // Out of date is the moment this button matters, so it says so in the same amber.
        regenBtn.setEnabled (s.canRegenerate);
        regenBtn.setColour (juce::TextButton::textColourOffId,
                            s.stale ? juce::Colour (0xffffb030) : juce::Colours::lightgrey);

        // Tuning is live whenever the heatmap could be: set it up before switching on, or
        // adjust it while looking. Outside REAPER there is nothing for it to act on.
        juce::Component* const tuning[] { &resCombo, &brightSlider, &contrastSlider,
                                          &paletteCombo, &rangeCombo, &restoreBtn };
        for (auto* c : tuning)
            c->setEnabled (s.canUse);
    }

    void pullTuning()
    {
        if (! cbs.getTuning)
            return;

        const auto t = cbs.getTuning();
        resCombo.setSelectedId     ((int) t.resolution + 1, juce::dontSendNotification);
        brightSlider.setValue      (t.gainDb,               juce::dontSendNotification);
        contrastSlider.setValue    (t.contrastPct,          juce::dontSendNotification);
        paletteCombo.setSelectedId ((int) t.palette + 1,    juce::dontSendNotification);
        rangeCombo.setSelectedId   ((int) t.range + 1,      juce::dontSendNotification);
    }

    void pushTuning()
    {
        if (! cbs.setTuning)
            return;

        // The editor sanitises whatever arrives, so an unset combo (id 0) cannot store an
        // enum value that does not exist.
        rbspec::Tuning t;
        t.resolution  = (rbspec::Resolution) (resCombo.getSelectedId() - 1);
        t.gainDb      = (float) brightSlider.getValue();
        t.contrastPct = juce::roundToInt (contrastSlider.getValue());
        t.palette     = (rbspec::Palette) (paletteCombo.getSelectedId() - 1);
        t.range       = (rbspec::PitchRange) (rangeCombo.getSelectedId() - 1);
        cbs.setTuning (t);
    }

    Callbacks cbs;

    juce::Label        specHeader, noteLabel, showLabel, statusText, regenLabel;
    juce::Label        chartHeader, hideLabel, checkLabel;
    juce::ToggleButton showToggle, hideToggle;
    juce::ComboBox     checkCombo;
    juce::TextButton   regenBtn { "Regenerate" };

    juce::Label        tuneHeader, resLabel, brightLabel, contrastLabel, paletteLabel, rangeLabel,
                       restoreLabel;
    juce::ComboBox     resCombo, paletteCombo, rangeCombo;
    juce::Slider       brightSlider, contrastSlider;
    juce::TextButton   restoreBtn;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramPanel)
};
