#pragma once
#include "PanelBase.h"

// ─── Actions Popup ────────────────────────────────────────────────────────────
// The take workflow - read the stem, sweep it into a take, write the take out as MIDI -
// plus NOTE EDITING (Allow edits, Align to audio). Kept out of Detection, whose master
// switch would imply it gates these too.
//
// Everything the panel shows is *derived* state that moves without the user touching
// this panel - the transport starts, a sweep advances, a sung pass fills the trail - so
// rather than have the editor push updates into a popup the user can dismiss at any
// moment, the panel polls the editor through getState on a timer and owns no back
// pointer. 10 Hz matches the editor's own REAPER poll gate closely enough that a button
// never looks stale, and the timer only runs while the popup is open.

struct ActionState
{
    bool stemOn     { false };
    bool canStem    { false };
    bool canAnalyse { false };
    bool canSave    { false };
    bool sweeping   { false };
    int  pct        { 0 };
    bool editOn     { false };
    bool canEdit    { false };
    bool canAlign   { false };
};

class ActionsPanel : public PanelBase,
                     private juce::Timer
{
public:
    struct Callbacks
    {
        std::function<ActionState()> getState;
        std::function<void(bool)>    setStem;
        std::function<void()>        onAnalyse;   // also cancels, while a sweep runs
        std::function<void()>        onSave;
        std::function<void(bool)>    setEdit;
        std::function<void()>        onAlign;
    };

    explicit ActionsPanel (Callbacks c)
        : cbs (std::move (c))
    {
        static const juce::String kTipStem =
            "Read the vocal stem on this track instead of the microphone.\n\n"
            "While stopped, move the edit cursor and the pitch readout follows the "
            "stem under it - no playback needed.";
        static const juce::String kTipAnalyse =
            "Read the whole stem on this track and fill the pitch trail from it, without "
            "playing anything. Then press Save take to write it out as a reference MIDI.";
        static const juce::String kTipSave =
            "Save the current take (the pitch trail) as MIDI notes on a new track below "
            "this one. Stop playback first - stopping freezes the take.";

        setupHeader (actHeader, "TAKE & STEM");

        noteLabel.setText ("Read the stem, sweep it into a take, then write the take out "
                           "as MIDI. Works with a sung take too.",
                           juce::dontSendNotification);
        noteLabel.setFont (juce::Font (15.0f));
        noteLabel.setColour (juce::Label::textColourId, juce::Colour (0xffaaaaaa));
        noteLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (noteLabel);

        setupLabel (stemLabel, "Stem readout", kTipStem);
        setupToggle (stemToggle, false, kTipStem);
        stemToggle.onClick = [this]
        {
            if (cbs.setStem) cbs.setStem (stemToggle.getToggleState());
            refreshFromEditor();   // Analyse stem depends on it - do not wait for the tick
        };

        // Same colours as Restore in Detection and Load MIDI File in Settings, the other
        // TextButtons living inside a popup.
        const auto stylePopupBtn = [] (juce::TextButton& b, const juce::String& tip)
        {
            b.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
            b.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
            b.setTooltip (tip);
        };

        setupLabel (analyseLabel, "Whole stem", kTipAnalyse);
        stylePopupBtn (analyseBtn, kTipAnalyse);
        analyseBtn.onClick = [this]
        {
            if (cbs.onAnalyse) cbs.onAnalyse();
            refreshFromEditor();
        };
        addAndMakeVisible (analyseBtn);

        setupLabel (saveLabel, "Export", kTipSave);
        stylePopupBtn (saveBtn, kTipSave);
        saveBtn.onClick = [this]
        {
            if (cbs.onSave) cbs.onSave();
            refreshFromEditor();
        };
        addAndMakeVisible (saveBtn);

        // Its own section, below the take chain: it is a mode rather than a step in that
        // workflow, and a set-once one - which is why it lives in here at all instead of
        // taking a permanent slot on the controls row.
        static const juce::String kTipEdit =
            "On: drag a note bar up or down on the highway to change its pitch.\n"
            "Off: clicking the highway only moves the playhead.";

        setupHeader (editHeader, "NOTE EDITING");
        setupLabel (editLabel, "Allow edits", kTipEdit);
        setupToggle (editToggle, false, kTipEdit);
        editToggle.onClick = [this]
        {
            if (cbs.setEdit) cbs.setEdit (editToggle.getToggleState());
            refreshFromEditor();   // Align to audio depends on it - do not wait for the tick
        };

        static const juce::String kTipAlign =
            "Move the notes the chart check finds off to the pitch the audio shows. "
            "A confirmation lists how many first, and one undo reverts it.\n\n"
            "Needs Allow edits, Solo mode, and Compare to audio on a built "
            "spectrogram.";
        setupLabel (alignLabel, "Pitches", kTipAlign);
        stylePopupBtn (alignBtn, kTipAlign);
        alignBtn.onClick = [this]
        {
            // The confirmation opens over the editor; the popup would only sit under it.
            auto onAlign = cbs.onAlign;
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
            if (onAlign) onAlign();
        };
        addAndMakeVisible (alignBtn);

        refreshFromEditor();
        startTimerHz (10);
        setSize (kW, kH);
    }

    ~ActionsPanel() override = default;

    static constexpr int kW = 340;
    // Header + a 2-line note + 3 control rows, then the NOTE EDITING section, padded.
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::kHdrH + settingsLayout::kHdrGap
                            + 2 * settingsLayout::kRowH + settingsLayout::kRowGap  // note
                            + 3 * (settingsLayout::kRowH + settingsLayout::kRowGap)
                            + settingsLayout::kSecGap
                            + settingsLayout::sectionH (2);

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

        actHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        noteLabel.setBounds (area.removeFromTop (2 * kRowH));
        area.removeFromTop (kRowGap);

        layoutRow (stemLabel,    stemToggle, 24);
        layoutRow (analyseLabel, analyseBtn, 130);
        layoutRow (saveLabel,    saveBtn,    130);

        area.removeFromTop (kSecGap);
        editHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);
        layoutRow (editLabel, editToggle, 24);
        layoutRow (alignLabel, alignBtn, 150);
    }

private:
    void timerCallback() override { refreshFromEditor(); }

    void refreshFromEditor()
    {
        if (! cbs.getState)
            return;

        const auto s = cbs.getState();

        stemToggle.setToggleState (s.stemOn, juce::dontSendNotification);
        stemToggle.setEnabled (s.canStem);

        // The sweep button doubles as Cancel and carries the percentage, so the popup
        // stays useful if it is left open across a long stem.
        analyseBtn.setButtonText (s.sweeping ? "Cancel " + juce::String (s.pct) + "%"
                                             : "Analyse stem");
        analyseBtn.setEnabled (s.sweeping || s.canAnalyse);
        saveBtn   .setEnabled (s.canSave);

        // Polled like the rest: the REAPER handover can complete after the editor is
        // built, so this wakes up on its own rather than needing a reopen.
        editToggle.setToggleState (s.editOn, juce::dontSendNotification);
        editToggle.setEnabled (s.canEdit);
        alignBtn  .setEnabled (s.canAlign);
    }

    Callbacks cbs;

    juce::Label        actHeader, noteLabel;
    juce::Label        stemLabel, analyseLabel, saveLabel;
    juce::ToggleButton stemToggle;
    juce::TextButton   analyseBtn { "Analyse stem" }, saveBtn { "Save take" };
    juce::Label        editHeader, editLabel, alignLabel;
    juce::ToggleButton editToggle;
    juce::TextButton   alignBtn { "Align to audio..." };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ActionsPanel)
};
