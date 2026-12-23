#pragma once
#include "PanelBase.h"
#include "PluginProcessor.h"

// ─── Renderer setting ─────────────────────────────────────────────────────────
// The renderer lives in two encodings: the Settings combo item IDs (1/2/3) and the
// processor's persisted savedRenderer (0 = CPU, 2 = GL-persist). These helpers are
// the only place the mapping exists. Invariant: GLSession is NEVER persisted -
// savedRenderer's legal domain is {0, 2}, so a session-only GL choice deliberately
// reverts to CPU on the next editor open - which is what "session only" promises.

enum class Renderer { CPU, GLSession, GLPersist };

inline int rendererToComboId (Renderer r)
{
    switch (r)
    {
        case Renderer::GLSession: return 2;
        case Renderer::GLPersist: return 3;
        default:                  return 1;  // CPU
    }
}

inline Renderer rendererFromComboId (int id)
{
    return id == 2 ? Renderer::GLSession
         : id == 3 ? Renderer::GLPersist
                   : Renderer::CPU;
}

// Which of the three modes the editor is actually in right now.
inline Renderer rendererFromState (bool glAttached, int savedRenderer)
{
    if (! glAttached)       return Renderer::CPU;
    if (savedRenderer == 2) return Renderer::GLPersist;
    return Renderer::GLSession;
}

// ─── Settings Popup ───────────────────────────────────────────────────────────
// Opened as a CallOutBox by the Settings button: the configure-once controls.

class SettingsPanel : public PanelBase
{
public:
    struct Callbacks
    {
        double                      initFrameInterval  { 1.0 / 60.0 };
        std::function<void(double)> setFrameInterval;
        bool                        initReaperPriority { false };
        std::function<void(bool)>   setReaperPriority;
        bool                        initSmoothPlayhead { false };
        std::function<void(bool)>   setSmoothPlayhead;
        int                        initRenderer        { 1 };   // combo item ID: 1=CPU, 2=session-only, 3=persist
        std::function<void(int)>   setRenderer;
        bool                        initAutoLead       { true };
        std::function<void(bool)>   setAutoLead;
        int                         initCalib          { 0 };
        std::function<void(int)>    setCalib;
        int                         initInputCalib     { 0 };
        std::function<void(int)>    setInputCalib;
        bool                        initLiveMic        { false };
        std::function<void(bool)>   setLiveMic;
        float                       initSpeed          { 200.0f };
        std::function<void(float)>  setSpeed;
        int                         initNoteMarkings   { 3 };   // 0=Off 1=Lyric 2=Pitch 3=Both
        std::function<void(int)>    setNoteMarkings;
        int                         initPitchLabels    { 0 };   // 0=Ends only 1=Every lane
        std::function<void(int)>    setPitchLabels;
        int                         initLaneShading    { 0 };   // 0=Off 1=Piano keys 2=Every other lane
        std::function<void(int)>    setLaneShading;
        float                       initLyricScale     { 1.0f };
        std::function<void(float)>  setLyricScale;
        int                         initSquashGuard    { 0 };   // 0=Off 1=Spacing 2=Auto-shrink 3=Hybrid
        std::function<void(int)>    setSquashGuard;
        bool                        initWrap           { true };
        std::function<void(bool)>   setWrap;
        int                         initPitchTol       { 50 };
        std::function<void(int)>    setPitchTol;
        bool                        initPitchTrail     { true };
        std::function<void(bool)>   setPitchTrail;
        int                         initOctaveGuard    { 0 };   // 0=Off 1=Warn 2=Warn+correct
        std::function<void(int)>    setOctaveGuard;
        int                         initOctaveThresh   { 80 };  // percent
        std::function<void(int)>    setOctaveThresh;
        bool                        showLoadMidi       { false };
        std::function<void()>       loadMidi;
    };

    explicit SettingsPanel (RBVocalSingAudioProcessor& proc, Callbacks cbs)
        : proc (proc), cbs (std::move (cbs))
    {
        // ── Section headers ───────────────────────────────────────────────────
        setupHeader (perfHeader,    "PERFORMANCE");
        setupHeader (highwayHeader, "HIGHWAY");
        setupHeader (singingHeader, "SINGING");

        // ── Performance ───────────────────────────────────────────────────────
        static const juce::String kTipRate =
            "Limit redraws per second. Lower values reduce CPU load on REAPER's UI "
            "thread.\n\n"
            "Your monitor's refresh rate is the real clock: a frame lasts a whole "
            "number of refreshes, so a 60 fps cap draws 48 on a 144 Hz monitor (3 "
            "refreshes each) and a clean 60 on a 60 Hz one.\n\n"
            "Pick Uncapped, or a cap that divides your refresh rate.";
        static const juce::String kTipPriority =
            "Yields the shared UI thread to REAPER: skips frames when paint takes "
            "too long, and stops the plugin forcing its redraws through while "
            "REAPER is busy.\n\n"
            "Recommended at large window sizes. Leave it off for the smoothest "
            "playhead dragging.";
        static const juce::String kTipSmooth =
            "Estimates the playhead between audio blocks, so the highway scrolls "
            "smoothly even with a large audio buffer.\n\n"
            "Lowering the block size in REAPER's audio settings is the better fix "
            "when you can.\n\n"
            "Detected pitch still updates once per block, and while playing the "
            "time readout drops its milliseconds.";
        static const juce::String kTipRenderer =
            "CPU: software rendering (default).\n"
            "OpenGL: GPU rendering, may help at large window sizes.\n\n"
            "Session only reverts to CPU on the next load; persist saves the "
            "choice.";
        static const juce::String kTipAutoLead =
            "REAPER plays audio a little after it processes it: the audio buffer, "
            "plus up to a few hundred ms of anticipative FX processing.\n\n"
            "When on, the highway is shifted by that delay automatically (the "
            "status bar shows it as 'lead'), so the notes meet the playhead when "
            "you hear them and Output calibration can usually stay at 0 ms.\n\n"
            "Sessions calibrated before this existed load with it off; switch it on "
            "and set Output calibration back to about 0.";
        static const juce::String kTipCalib =
            "Shifts the chart to compensate for how late the song reaches your ears "
            "(audio output latency).\n"
            "Positive = notes appear later, negative = earlier.\n\n"
            "Applies only while playing, so parking the edit cursor on a note start "
            "always puts that note on the playhead line.";
        static const juce::String kTipInCalib =
            "Shifts your detected pitch to compensate for how late it is measured: "
            "your mic/interface input latency plus the analysis window (about 5 ms "
            "into a note, 30 ms on a mid-phrase syllable).\n\n"
            "Raise this until the pitch trail sits on the notes. Do not use Output "
            "calibration for that, or the chart will drift off the song.";
        static const juce::String kTipLiveMic =
            "Tick when you sing into a mic: your voice reaches the plugin late by "
            "the output latency as well, because you sing to what you hear, so "
            "Output calibration is added to Input calibration for detection.\n\n"
            "Leave it off when the plugin listens to playback (a vocal stem or a "
            "recorded take): that audio is already at its true project time.\n\n"
            "No effect when Output calibration is 0 ms.";
        static const juce::String kTipSpeed    = "How fast notes scroll across the highway. Higher = notes spread further apart.";
        static const juce::String kTipMarkings =
            "What is written above each note on the highway: the lyric, the note's "
            "pitch in brackets, both, or nothing.\n\n"
            "In Harmonies mode a harmony's marking is dropped where there is no "
            "room to draw it without covering the part above. The lead is never "
            "dropped.";
        static const juce::String kTipLyricSize = "Size of the lyric-strip text. The strips (and the default window height) grow or shrink to match.";
        static const juce::String kTipSquash =
            "What scrolling lyrics do when packed words would overlap.\n"
            "Spacing: push them apart.\n"
            "Auto-shrink: squeeze the text to fit.\n"
            "Hybrid: squeeze a little, then push the rest apart.";
        static const juce::String kTipWrap     = "Wraps your detected pitch by octave to match the chart range when you sing an octave too high or low.";
        static const juce::String kTipPitchTol = "How close to the note you must sing to score GREAT, in cents (100 = one semitone). Twice this distance still counts as CLOSE.";
        static const juce::String kTipTrail    = "Draws the pitch you actually sang as a faint contour on the highway (no snapping), so scoops and drift are visible. Clears when the next pass starts.";
        static const juce::String kTipGate     = "Minimum mic volume before pitch detection activates. Raise if background noise triggers false readings.";
        static const juce::String kTipOctGuard =
            "Marks places where the detector is UNSURE which octave it heard - not "
            "a claim that the octave is wrong. Red means a competing pitch an "
            "octave up fit the sound almost as well, which happens on AI-separated "
            "stems.\n\n"
            "Warn only: colours those red and shows the evidence strength in the "
            "stats bar, without changing the pitch.\n"
            "Warn + correct: also moves them up an octave, in the readout, the "
            "trail and saved takes. Check the red marks look right before trusting "
            "it.\n\n"
            "It cannot detect the opposite error.";
        static const juce::String kTipOctThresh =
            "How strong the competing octave has to be before the guard marks it, "
            "as a percentage of the pitch it did report.\n\n"
            "The stats chip shows this same number, so set this just below one you "
            "have seen on a note you know is wrong.\n\n"
            "Lower catches more and misfires more. Above about 90 nothing is caught "
            "at all, because a real octave error cannot score that high.";

        setupLabel (rateLabel, "Frame cap", kTipRate);
        rateCombo.addItem ("20 fps",   1);
        rateCombo.addItem ("30 fps",   2);
        rateCombo.addItem ("50 fps",   3);
        rateCombo.addItem ("60 fps",   4);
        rateCombo.addItem ("Uncapped", 5);
        {
            const double ivs[] = { 1.0/20, 1.0/30, 1.0/50, 1.0/60, 0.0 };
            int selId = 4;  // default 60 fps
            for (int i = 0; i < 5; ++i)
                if (std::abs (this->cbs.initFrameInterval - ivs[i]) < 1e-9)
                    { selId = i + 1; break; }
            rateCombo.setSelectedId (selId, juce::dontSendNotification);
        }
        styleCombo (rateCombo);
        rateCombo.setTooltip (kTipRate);
        rateCombo.onChange = [this]
        {
            const double ivs[] = { 1.0/20, 1.0/30, 1.0/50, 1.0/60, 0.0 };
            const int idx = rateCombo.getSelectedId() - 1;
            if (idx >= 0 && idx < 5) this->cbs.setFrameInterval (ivs[idx]);
        };
        addAndMakeVisible (rateCombo);

        setupLabel (reaperPriorityLabel, "REAPER priority", kTipPriority);
        setupToggle (reaperPriorityToggle, this->cbs.initReaperPriority, kTipPriority);
        reaperPriorityToggle.onClick = [this]
        {
            this->cbs.setReaperPriority (reaperPriorityToggle.getToggleState());
        };

        setupLabel (smoothLabel, "Smooth playhead", kTipSmooth);
        setupToggle (smoothToggle, this->cbs.initSmoothPlayhead, kTipSmooth);
        smoothToggle.onClick = [this]
        {
            this->cbs.setSmoothPlayhead (smoothToggle.getToggleState());
        };

        setupLabel (rendererLabel, "Renderer", kTipRenderer);
        rendererCombo.addItem ("CPU (software)",       1);
        rendererCombo.addItem ("OpenGL - session only", 2);
        rendererCombo.addItem ("OpenGL - persist",      3);
        rendererCombo.setSelectedId (this->cbs.initRenderer, juce::dontSendNotification);
        styleCombo (rendererCombo);
        rendererCombo.setTooltip (kTipRenderer);
        rendererCombo.onChange = [this]
        {
            this->cbs.setRenderer (rendererCombo.getSelectedId());
        };
        addAndMakeVisible (rendererCombo);

        // ── Highway ───────────────────────────────────────────────────────────
        setupLabel (autoLeadLabel, "Compensate REAPER latency", kTipAutoLead);
        setupToggle (autoLeadToggle, this->cbs.initAutoLead, kTipAutoLead);
        autoLeadToggle.onClick = [this]
        {
            this->cbs.setAutoLead (autoLeadToggle.getToggleState());
        };

        setupLabel (calibLabel, "Output calib", kTipCalib);
        setupStepper (calibSlider, -200, 500, 20, " ms", kTipCalib);
        calibSlider.setValue (this->cbs.initCalib, juce::dontSendNotification);
        calibSlider.onValueChange = [this]
        {
            this->cbs.setCalib ((int) calibSlider.getValue());
        };

        // Finer steps than the output slider: the analysis chain alone accounts for
        // 5-30 ms, so a 20 ms step could not resolve it.
        setupLabel (inCalibLabel, "Input calib", kTipInCalib);
        setupStepper (inCalibSlider, -50, 250, 5, " ms", kTipInCalib);
        inCalibSlider.setValue (this->cbs.initInputCalib, juce::dontSendNotification);
        inCalibSlider.onValueChange = [this]
        {
            this->cbs.setInputCalib ((int) inCalibSlider.getValue());
        };

        setupLabel (liveMicLabel, "Live-mic used", kTipLiveMic);
        setupToggle (liveMicToggle, this->cbs.initLiveMic, kTipLiveMic);
        liveMicToggle.onClick = [this]
        {
            this->cbs.setLiveMic (liveMicToggle.getToggleState());
        };

        setupLabel (speedLabel, "Note Speed", kTipSpeed);
        setupStepper (noteSpeedSlider, 100, 400, 25, " px/s", kTipSpeed);
        noteSpeedSlider.setValue (this->cbs.initSpeed, juce::dontSendNotification);
        noteSpeedSlider.onValueChange = [this]
        {
            this->cbs.setSpeed ((float) noteSpeedSlider.getValue());
        };

        setupLabel (markingsLabel, "Note markings", kTipMarkings);
        markingsCombo.addItem ("Off",        1);
        markingsCombo.addItem ("Lyric only", 2);
        markingsCombo.addItem ("Pitch only", 3);
        markingsCombo.addItem ("Both",       4);
        markingsCombo.setSelectedId (this->cbs.initNoteMarkings + 1, juce::dontSendNotification);
        styleCombo (markingsCombo);
        markingsCombo.setTooltip (kTipMarkings);
        markingsCombo.onChange = [this]
        {
            this->cbs.setNoteMarkings (markingsCombo.getSelectedId() - 1);
        };
        addAndMakeVisible (markingsCombo);

        static const juce::String kTipPitchLabels =
            "Note names down the left edge of the highway. Handy for reading pitch "
            "off the spectrogram.\n\n"
            "Ends only: the lowest and highest lane.\n"
            "Every lane: as many as fit - on a tall range every 2nd, 3rd, 4th, 6th "
            "or 12th lane, always including the C's.";
        setupLabel (pitchLabelsLabel, "Pitch labels", kTipPitchLabels);
        pitchLabelsCombo.addItem ("Ends only",  1);
        pitchLabelsCombo.addItem ("Every lane", 2);
        pitchLabelsCombo.setSelectedId (this->cbs.initPitchLabels + 1, juce::dontSendNotification);
        styleCombo (pitchLabelsCombo);
        pitchLabelsCombo.setTooltip (kTipPitchLabels);
        pitchLabelsCombo.onChange = [this]
        {
            this->cbs.setPitchLabels (pitchLabelsCombo.getSelectedId() - 1);
        };
        addAndMakeVisible (pitchLabelsCombo);

        static const juce::String kTipLaneShading =
            "Shade some lanes so you can tell which note a lane - or a line in the "
            "spectrogram - is on.\n\n"
            "Piano keys: the sharps (C#, D#, F#, G#, A#), like the black keys of a "
            "piano roll.\n"
            "Every other lane: alternating from C, so neighbouring notes such as C "
            "and C# always differ.\n\n"
            "The shading sits behind the notes, and in the spectrogram only where "
            "the audio is quiet, so it never changes the colour of a heat line.";
        setupLabel (laneShadingLabel, "Lane shading", kTipLaneShading);
        laneShadingCombo.addItem ("Off",              1);
        laneShadingCombo.addItem ("Piano keys",       2);
        laneShadingCombo.addItem ("Every other lane", 3);
        laneShadingCombo.setSelectedId (this->cbs.initLaneShading + 1, juce::dontSendNotification);
        styleCombo (laneShadingCombo);
        laneShadingCombo.setTooltip (kTipLaneShading);
        laneShadingCombo.onChange = [this]
        {
            this->cbs.setLaneShading (laneShadingCombo.getSelectedId() - 1);
        };
        addAndMakeVisible (laneShadingCombo);

        setupLabel (lyricSizeLabel, "Lyrics Size", kTipLyricSize);
        setupStepper (lyricSizeSlider, 50, 200, 10, " %", kTipLyricSize);
        lyricSizeSlider.setValue (juce::roundToInt (this->cbs.initLyricScale * 100.0f),
                                  juce::dontSendNotification);
        lyricSizeSlider.onValueChange = [this]
        {
            this->cbs.setLyricScale ((float) lyricSizeSlider.getValue() / 100.0f);
        };

        setupLabel (squashLabel, "Squash Guard", kTipSquash);
        squashCombo.addItem ("Off",         1);
        squashCombo.addItem ("Spacing",     2);
        squashCombo.addItem ("Auto-shrink", 3);
        squashCombo.addItem ("Hybrid",      4);
        squashCombo.setSelectedId (this->cbs.initSquashGuard + 1, juce::dontSendNotification);
        styleCombo (squashCombo);
        squashCombo.setTooltip (kTipSquash);
        squashCombo.onChange = [this]
        {
            this->cbs.setSquashGuard (squashCombo.getSelectedId() - 1);
        };
        addAndMakeVisible (squashCombo);

        // ── Singing ───────────────────────────────────────────────────────────
        setupLabel (wrapLabel, "Octave Wrapping", kTipWrap);
        setupToggle (wrapToggle, this->cbs.initWrap, kTipWrap);
        wrapToggle.onClick = [this]
        {
            this->cbs.setWrap (wrapToggle.getToggleState());
        };

        setupLabel (trailLabel, "Pitch Trail", kTipTrail);
        setupToggle (trailToggle, this->cbs.initPitchTrail, kTipTrail);
        trailToggle.onClick = [this]
        {
            this->cbs.setPitchTrail (trailToggle.getToggleState());
        };

        setupLabel (pitchTolLabel, "Pitch Tolerance", kTipPitchTol);
        setupStepper (pitchTolSlider, 25, 100, 25, " cents", kTipPitchTol);
        pitchTolSlider.setValue (this->cbs.initPitchTol, juce::dontSendNotification);
        pitchTolSlider.onValueChange = [this]
        {
            this->cbs.setPitchTol ((int) pitchTolSlider.getValue());
        };

        setupLabel (octGuardLabel, "Octave Guard", kTipOctGuard);
        octGuardCombo.addItem ("Off",            1);
        octGuardCombo.addItem ("Warn only",      2);
        octGuardCombo.addItem ("Warn + correct", 3);
        octGuardCombo.setSelectedId (this->cbs.initOctaveGuard + 1, juce::dontSendNotification);
        styleCombo (octGuardCombo);
        octGuardCombo.setTooltip (kTipOctGuard);
        octGuardCombo.onChange = [this]
        {
            this->cbs.setOctaveGuard (octGuardCombo.getSelectedId() - 1);
        };
        addAndMakeVisible (octGuardCombo);

        setupLabel (octThreshLabel, "Octave Threshold", kTipOctThresh);
        setupStepper (octThreshSlider, 60, 90, 5, " %", kTipOctThresh);
        octThreshSlider.setValue (this->cbs.initOctaveThresh, juce::dontSendNotification);
        octThreshSlider.onValueChange = [this]
        {
            this->cbs.setOctaveThresh ((int) octThreshSlider.getValue());
        };

        // The one slider that isn't a stepper, so it can't use setupStepper - but the
        // tooltip still has to be set before setTextBoxStyle, or its value box (a child
        // component, like a stepper's) is created without one. See setupStepper.
        setupLabel (gateLabel, "Mic Gate", kTipGate);
        gateSlider.setTooltip (kTipGate);
        gateSlider.setRange (0.001, 0.05, 0.0);
        gateSlider.setValue (proc.gateThreshold.load (std::memory_order_relaxed),
                             juce::dontSendNotification);
        gateSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        gateSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 55, 28);
        gateSlider.setNumDecimalPlacesToDisplay (3);
        noWheel (gateSlider);
        gateSlider.onValueChange = [this]
        {
            this->proc.gateThreshold.store ((float) gateSlider.getValue(),
                                            std::memory_order_relaxed);
        };
        addAndMakeVisible (gateSlider);

        // ── Non-Reaper (only when REAPER API is unavailable) ──────────────────
        if (this->cbs.showLoadMidi)
        {
            setupHeader (nonReaperHeader, "NON-REAPER");
            loadMidiBtn.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
            loadMidiBtn.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
            loadMidiBtn.setTooltip ("Load a MIDI file containing PART VOCALS / HARM tracks.");
            loadMidiBtn.onClick = [this] { this->cbs.loadMidi(); };
            addAndMakeVisible (loadMidiBtn);
        }

        // The NON-REAPER section: a gap, a header, and one gapless button row.
        static constexpr int kExtraH = settingsLayout::kSecGap + settingsLayout::kHdrH
                                     + settingsLayout::kHdrGap + settingsLayout::kRowH;
        setSize (kW, kH + (this->cbs.showLoadMidi ? kExtraH : 0));
    }

    void resized() override
    {
        using namespace settingsLayout;

        auto area     = getLocalBounds().reduced (kPad);
        const int w   = area.getWidth();
        const int lblW = w * 42 / 100;          // 42% for right-aligned label
        const int ctrlW = w - lblW - kLblGap;   // rest for control

        // Lay out one labelled control row, optionally overriding the control width.
        auto layoutRow = [&] (juce::Label& lbl, juce::Component& ctrl, int ctrlWOvr = -1)
        {
            auto row = area.removeFromTop (kRowH);
            lbl.setBounds (row.removeFromLeft (lblW));
            row.removeFromLeft (kLblGap);
            ctrl.setBounds (row.removeFromLeft (ctrlWOvr > 0 ? ctrlWOvr : ctrlW));
            area.removeFromTop (kRowGap);
        };
        auto layoutHdr = [&] (juce::Label& hdr)
        {
            hdr.setBounds (area.removeFromTop (kHdrH));
            area.removeFromTop (kHdrGap);
        };

        layoutHdr (perfHeader);
        layoutRow (rateLabel,           rateCombo,             130);
        layoutRow (reaperPriorityLabel, reaperPriorityToggle,  24);
        layoutRow (smoothLabel,         smoothToggle,          24);
        layoutRow (rendererLabel,       rendererCombo,         160);

        area.removeFromTop (kSecGap);
        layoutHdr (highwayHeader);
        layoutRow (autoLeadLabel, autoLeadToggle, 24);
        layoutRow (calibLabel, calibSlider);
        layoutRow (inCalibLabel, inCalibSlider);
        layoutRow (liveMicLabel, liveMicToggle, 24);
        layoutRow (speedLabel, noteSpeedSlider);
        layoutRow (markingsLabel, markingsCombo, 130);
        layoutRow (pitchLabelsLabel, pitchLabelsCombo, 130);
        layoutRow (laneShadingLabel, laneShadingCombo, 130);
        layoutRow (lyricSizeLabel, lyricSizeSlider);
        layoutRow (squashLabel, squashCombo, 130);

        area.removeFromTop (kSecGap);
        layoutHdr (singingHeader);
        layoutRow (wrapLabel, wrapToggle, 24);
        layoutRow (trailLabel, trailToggle, 24);
        layoutRow (pitchTolLabel, pitchTolSlider);
        layoutRow (octGuardLabel, octGuardCombo, 150);
        layoutRow (octThreshLabel, octThreshSlider);
        layoutRow (gateLabel, gateSlider);

        if (cbs.showLoadMidi)
        {
            area.removeFromTop (kSecGap);
            layoutHdr (nonReaperHeader);
            auto row = area.removeFromTop (kRowH);
            loadMidiBtn.setBounds (row);
        }
    }

    ~SettingsPanel() override = default;

    static constexpr int kW = 360;
    // PERFORMANCE (4 rows) + HIGHWAY (10) + SINGING (6), two inter-section gaps,
    // padding top and bottom. The optional NON-REAPER section adds kExtraH (ctor).
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::sectionH (4)
                            + settingsLayout::kSecGap + settingsLayout::sectionH (10)
                            + settingsLayout::kSecGap + settingsLayout::sectionH (6);

private:
    RBVocalSingAudioProcessor& proc;
    Callbacks                  cbs;

    juce::Label         perfHeader, highwayHeader, singingHeader;

    juce::Label         rateLabel;
    juce::ComboBox      rateCombo;
    juce::Label         reaperPriorityLabel;
    juce::ToggleButton  reaperPriorityToggle;
    juce::Label         smoothLabel;
    juce::ToggleButton  smoothToggle;
    juce::Label         rendererLabel;
    juce::ComboBox      rendererCombo;

    juce::Label         autoLeadLabel;
    juce::ToggleButton  autoLeadToggle;
    juce::Label         calibLabel;
    juce::Slider        calibSlider;
    juce::Label         inCalibLabel;
    juce::Slider        inCalibSlider;
    juce::Label         liveMicLabel;
    juce::ToggleButton  liveMicToggle;
    juce::Label         speedLabel;
    juce::Slider        noteSpeedSlider;
    juce::Label         markingsLabel;
    juce::ComboBox      markingsCombo;
    juce::Label         pitchLabelsLabel;
    juce::ComboBox      pitchLabelsCombo;
    juce::Label         laneShadingLabel;
    juce::ComboBox      laneShadingCombo;
    juce::Label         lyricSizeLabel;
    juce::Slider        lyricSizeSlider;
    juce::Label         squashLabel;
    juce::ComboBox      squashCombo;

    juce::Label         wrapLabel;
    juce::ToggleButton  wrapToggle;
    juce::Label         trailLabel;
    juce::ToggleButton  trailToggle;
    juce::Label         pitchTolLabel;
    juce::Slider        pitchTolSlider;
    juce::Label         octGuardLabel;
    juce::ComboBox      octGuardCombo;
    juce::Label         octThreshLabel;
    juce::Slider        octThreshSlider;
    juce::Label         gateLabel;
    juce::Slider        gateSlider;

    juce::Label         nonReaperHeader;
    juce::TextButton    loadMidiBtn    { "Load MIDI File" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPanel)
};
