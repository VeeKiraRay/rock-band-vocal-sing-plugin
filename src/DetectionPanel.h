#pragma once
#include "PanelBase.h"
#include "PluginProcessor.h"

// ─── Detection popup ──────────────────────────────────────────────────────────
// Expert tuning of the pitch detector (MPM) and of how Save take segments the trail into
// notes, behind a master switch that is off by default. Separate from Settings for two reasons: these can make detection worse, and
// the Settings panel's height is a hand-maintained row count that four more rows would
// push into permanent scrolling.
//
// Unlike SettingsPanel this needs no Callbacks struct - every value it edits lives on the
// processor as an atomic, so it reads and writes them directly.

class DetectionPanel : public PanelBase
{
public:
    explicit DetectionPanel (RBVocalSingAudioProcessor& p) : proc (p)
    {
        using namespace settingsLayout;

        static const juce::String kTipEnable =
            "Master switch for everything below. While this is off the plugin uses its "
            "standard, tested detection settings no matter what the sliders say.";
        static const juce::String kTipRestore =
            "Put the sliders below back to the values the plugin ships with. Leaves the "
            "switch above alone.";
        static const juce::String kTipClarity =
            "How clean a sound has to be before it counts as a sung note.\n\n"
            "Lower lets more through - breathy notes and consonants - at the cost "
            "of more false pitches. Raise it if a rough stem produces spikes "
            "between words.";
        static const juce::String kTipMinNote =
            "Shortest note the take export will keep. Lower it to catch fast syllables; "
            "raise it to drop detection blips.";
        static const juce::String kTipGapMerge =
            "Gaps shorter than this inside a held note are bridged instead of splitting it. "
            "Raise it if consonants are breaking one word into several notes.";
        static const juce::String kTipSplit =
            "How far the pitch must move before the export starts a new note. Lower splits "
            "more readily; raise it to keep vibrato as one note.";

        setupHeader (advHeader, "PITCH DETECTION");

        noteLabel.setText ("Tunes the pitch detector (MPM, the McLeod Pitch Method) and how "
                           "Save take cuts the trail into notes. Not the spectrogram, which "
                           "has its own settings. Applies only while the switch below is on.",
                           juce::dontSendNotification);
        noteLabel.setFont (juce::Font (15.0f));
        noteLabel.setColour (juce::Label::textColourId, juce::Colour (0xffaaaaaa));
        noteLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (noteLabel);

        setupLabel (enableLabel, "Enable custom tuning", kTipEnable);
        setupToggle (enableToggle,
                     proc.advTuningEnabled.load (std::memory_order_relaxed), kTipEnable);
        enableToggle.onClick = [this]
        {
            proc.advTuningEnabled.store (enableToggle.getToggleState(),
                                         std::memory_order_relaxed);
            refreshEnablement();
        };

        setupLabel (restoreLabel, "Defaults", kTipRestore);
        restoreBtn.setButtonText ("Restore");
        // Same colours as the Load MIDI File button in Settings - the only other
        // TextButton living inside a popup.
        restoreBtn.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
        restoreBtn.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
        restoreBtn.setTooltip (kTipRestore);
        restoreBtn.onClick = [this]
        {
            proc.restoreDetectionDefaults();
            pullFromProcessor();
        };
        addAndMakeVisible (restoreBtn);

        setupHeader (detectorHeader, "DETECTOR");
        setupHeader (takeHeader,     "SAVE TAKE");

        // Clarity as a percentage, matching how Octave Threshold presents its 0-1 ratio.
        setupLabel (clarityLabel, "Clarity Gate", kTipClarity);
        setupStepper (claritySlider, 50, 95, 5, " %", kTipClarity);
        claritySlider.onValueChange = [this]
        {
            proc.advClarityThreshold.store ((float) (claritySlider.getValue() / 100.0),
                                            std::memory_order_relaxed);
        };

        setupLabel (minNoteLabel, "Min Note Length", kTipMinNote);
        setupStepper (minNoteSlider, 20, 500, 10, " ms", kTipMinNote);
        minNoteSlider.onValueChange = [this]
        {
            proc.advMinNoteLen.store (minNoteSlider.getValue() / 1000.0,
                                      std::memory_order_relaxed);
        };

        setupLabel (gapLabel, "Gap Merge", kTipGapMerge);
        setupStepper (gapSlider, 0, 500, 10, " ms", kTipGapMerge);
        gapSlider.onValueChange = [this]
        {
            proc.advMaxGapMerge.store (gapSlider.getValue() / 1000.0,
                                       std::memory_order_relaxed);
        };

        setupLabel (splitLabel, "Split Hysteresis", kTipSplit);
        setupStepper (splitSlider, 0.10, 2.00, 0.05, " st", kTipSplit);
        splitSlider.setNumDecimalPlacesToDisplay (2);
        splitSlider.onValueChange = [this]
        {
            proc.advSplitHysteresis.store (splitSlider.getValue(), std::memory_order_relaxed);
        };

        pullFromProcessor();
        setSize (kW, kH);
    }

    ~DetectionPanel() override = default;

    static constexpr int kW = 360;
    // Header + a 4-line note + 2 rows (enable, restore), then the DETECTOR section (1 row)
    // and the SAVE TAKE section (3 rows), padded.
    static constexpr int kNoteH = 3 * settingsLayout::kRowH;
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::kHdrH + settingsLayout::kHdrGap
                            + kNoteH + settingsLayout::kRowGap                      // note
                            + 2 * (settingsLayout::kRowH + settingsLayout::kRowGap)  // enable, restore
                            + settingsLayout::kSecGap + settingsLayout::sectionH (1) // DETECTOR
                            + settingsLayout::kSecGap + settingsLayout::sectionH (3);// SAVE TAKE

    void resized() override
    {
        using namespace settingsLayout;

        auto area      = getLocalBounds().reduced (kPad);
        const int w    = area.getWidth();
        const int lblW = w * 42 / 100;
        const int ctrlW = w - lblW - kLblGap;

        auto layoutRow = [&] (juce::Label& lbl, juce::Component& ctrl, int ctrlWOvr = -1)
        {
            auto row = area.removeFromTop (kRowH);
            lbl.setBounds (row.removeFromLeft (lblW));
            row.removeFromLeft (kLblGap);
            ctrl.setBounds (row.removeFromLeft (ctrlWOvr > 0 ? ctrlWOvr : ctrlW));
            area.removeFromTop (kRowGap);
        };

        advHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        noteLabel.setBounds (area.removeFromTop (kNoteH));
        area.removeFromTop (kRowGap);

        layoutRow (enableLabel,  enableToggle, 24);
        layoutRow (restoreLabel, restoreBtn,   90);

        auto section = [&] (juce::Label& header)
        {
            area.removeFromTop (kSecGap);
            header.setBounds (area.removeFromTop (kHdrH));
            area.removeFromTop (kHdrGap);
        };

        section (detectorHeader);
        layoutRow (clarityLabel, claritySlider);

        section (takeHeader);
        layoutRow (minNoteLabel, minNoteSlider);
        layoutRow (gapLabel,     gapSlider);
        layoutRow (splitLabel,   splitSlider);
    }

private:
    // Reads every value back out of the processor. Used at construction and after
    // Restore, which changes the processor values behind the sliders.
    void pullFromProcessor()
    {
        claritySlider.setValue (juce::roundToInt (
                                   proc.advClarityThreshold.load (std::memory_order_relaxed) * 100.0f),
                                juce::dontSendNotification);
        minNoteSlider.setValue (proc.advMinNoteLen.load (std::memory_order_relaxed) * 1000.0,
                                juce::dontSendNotification);
        gapSlider.setValue     (proc.advMaxGapMerge.load (std::memory_order_relaxed) * 1000.0,
                                juce::dontSendNotification);
        splitSlider.setValue   (proc.advSplitHysteresis.load (std::memory_order_relaxed),
                                juce::dontSendNotification);
        refreshEnablement();
    }

    // The sliders grey out while the switch is off, so "does nothing until enabled" is
    // visible rather than something the user has to read and remember. Restore stays
    // live: resetting before switching on is a reasonable thing to want.
    void refreshEnablement()
    {
        const bool on = proc.advTuningEnabled.load (std::memory_order_relaxed);
        claritySlider.setEnabled (on);
        minNoteSlider.setEnabled (on);
        gapSlider.setEnabled     (on);
        splitSlider.setEnabled   (on);
    }

    RBVocalSingAudioProcessor& proc;

    juce::Label        advHeader, noteLabel, detectorHeader, takeHeader;
    juce::Label        enableLabel,  restoreLabel, clarityLabel,
                       minNoteLabel, gapLabel,     splitLabel;
    juce::ToggleButton enableToggle;
    juce::TextButton   restoreBtn;
    juce::Slider       claritySlider, minNoteSlider, gapSlider, splitSlider;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DetectionPanel)
};
