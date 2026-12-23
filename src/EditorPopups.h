#pragma once
#include "PluginEditor.h"

// The editor's four popups - Settings, Advanced, Actions and Spectrogram - plus the
// row styling and scroller they share. Each opens as an editor-parented CallOutBox from
// its button in PluginEditor.cpp, the one file that includes this header.

// ─── Renderer setting ─────────────────────────────────────────────────────────
// The renderer lives in two encodings: the Settings combo item IDs (1/2/3) and the
// processor's persisted savedRenderer (0 = CPU, 2 = GL-persist). These helpers are
// the only place the mapping exists. Invariant: GLSession is NEVER persisted —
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
// Launched as a CalloutBox when the user clicks "⚙ Settings". Owns all the
// "configure-once" controls that were formerly in the always-visible panel.

// Layout constants shared by SettingsPanel::resized() and its height calculation,
// so the panel height can't drift from the row layout (2026-07 code review, 2.4). File
// scope (not class members) because MSVC won't evaluate an in-class-defined
// constexpr function inside a static data member initializer.
namespace settingsLayout
{
    constexpr int kPad    = 14;
    constexpr int kRowH   = 28;
    constexpr int kRowGap = 6;
    constexpr int kSecGap = 14;
    constexpr int kHdrH   = 18;
    constexpr int kHdrGap = 6;
    constexpr int kLblGap = 8;

    // Height of one section: header + gap + N control rows (each row includes its
    // trailing row gap, as laid out by layoutRow).
    constexpr int sectionH (int rows) { return kHdrH + kHdrGap + rows * (kRowH + kRowGap); }
}

// Styling shared by the Settings and Advanced popups. A base class rather than free
// functions purely so the call sites do not change: both panels build rows the same way,
// and the point of sharing is that they cannot drift apart visually.
class PanelBase : public juce::Component
{
public:
    // Both popups paint their own opaque background. Without it the CallOutBox draws its
    // own lighter, rounded backdrop instead and the panel looks like a different plugin —
    // which is what happened to the Advanced panel before this moved here from
    // SettingsPanel (2026-08-28).
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1e1e1e));
    }

protected:
    void setupHeader (juce::Label& lbl, const juce::String& text)
    {
        lbl.setText (text, juce::dontSendNotification);
        lbl.setFont (juce::Font (11.0f, juce::Font::bold));
        lbl.setColour (juce::Label::textColourId, juce::Colour (0xffcc8844));
        lbl.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (lbl);
    }

    void setupLabel (juce::Label& lbl, const juce::String& text,
                     const juce::String& tooltip = {})
    {
        lbl.setText (text, juce::dontSendNotification);
        lbl.setFont (juce::Font (15.0f));
        lbl.setColour (juce::Label::textColourId, juce::Colour (0xffaaaaaa));
        lbl.setJustificationType (juce::Justification::centredRight);
        if (tooltip.isNotEmpty()) lbl.setTooltip (tooltip);
        addAndMakeVisible (lbl);
    }

    void setupToggle (juce::ToggleButton& btn, bool state, const juce::String& tip)
    {
        btn.setButtonText ("");
        btn.setToggleState (state, juce::dontSendNotification);
        btn.setTooltip (tip);
        addAndMakeVisible (btn);
    }

    // An IncDecButtons value stepper — the shape every numeric row in both popups uses.
    //
    // THE TOOLTIP MUST BE SET FIRST. A slider is not one component: setSliderStyle and
    // setTextBoxStyle each recreate the value box and the +/- buttons as child components
    // and copy the slider's tooltip *as it is at that moment*
    // (juce::Slider::Pimpl::lookAndFeelChanged). Setting it afterwards leaves those three
    // children with an empty tooltip — and on an IncDecButtons stepper they cover the
    // whole control, so the mouse never touches the slider body that has the text. The
    // tooltip then only appeared on the row's Label, which is what gave it away
    // (found 2026-08-29). Ordering it here rather than at each call site means a row added
    // later cannot reintroduce it; any further recreation re-copies the tooltip correctly.
    void setupStepper (juce::Slider& s, double lo, double hi, double interval,
                       const juce::String& suffix, const juce::String& tip)
    {
        s.setTooltip (tip);
        s.setSliderStyle (juce::Slider::IncDecButtons);
        s.setRange (lo, hi, interval);
        s.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 65, 28);
        s.setTextValueSuffix (suffix);
        noWheel (s);
        addAndMakeVisible (s);
    }

    // The mouse wheel scrolls the panel, never a value. A juce::Slider takes the wheel by
    // default, so scrolling a tall panel changed whichever row passed under the cursor -
    // and a change that resizes or repaints the editor (Lyrics Size, Note Speed) closed
    // the popup mid-scroll. A slider with the wheel off forwards it to its parent, which
    // is the SettingsScroller viewport. Combos already default to off; it is set anyway so
    // a JUCE default change cannot bring the problem back.
    static void noWheel (juce::Slider& s)   { s.setScrollWheelEnabled (false); }
    static void noWheel (juce::ComboBox& c) { c.setScrollWheelEnabled (false); }

    static void styleCombo (juce::ComboBox& cb)
    {
        noWheel (cb);
        cb.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff2a2a2a));
        cb.setColour (juce::ComboBox::textColourId,       juce::Colours::white);
        cb.setColour (juce::ComboBox::arrowColourId,      juce::Colours::lightgrey);
    }
};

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
        static const juce::String kTipRate     = "Limit redraws per second. Lower values reduce CPU load on REAPER's UI thread. Your monitor's refresh rate is the real clock: a frame lasts a whole number of refreshes, so a 60 fps cap draws 48 on a 144 Hz monitor (3 refreshes each) and a clean 60 on a 60 Hz one. Pick Uncapped, or a cap that divides your refresh rate.";
        static const juce::String kTipPriority = "Yields the shared UI thread to REAPER: skips frames when paint takes too long, and stops the plugin forcing its redraws through while REAPER is busy. Recommended at large window sizes. Leave it off for the smoothest playhead dragging.";
        static const juce::String kTipSmooth   = "Estimates the playhead between audio blocks, so the highway scrolls smoothly even with a large audio buffer. Lowering the block size in REAPER's audio settings is the better fix when you can. Detected pitch still updates once per block, and while playing the time readout drops its milliseconds.";
        static const juce::String kTipRenderer = "CPU: software renderer (default). OpenGL: GPU rendering, may help at large window sizes. 'session only' reverts on next load; 'persist' saves the choice.";
        static const juce::String kTipAutoLead = "REAPER plays audio a little after it processes it: the audio buffer, plus up to a few hundred ms of anticipative FX processing. When on, the highway is shifted by that delay automatically (the status bar shows it as 'lead'), so the notes meet the playhead when you hear them and Output calibration can usually stay at 0 ms. Sessions calibrated before this existed load with it off; switch it on and set Output calibration back to about 0.";
        static const juce::String kTipCalib    = "Shifts the chart to compensate for how late the song reaches your ears (audio output latency). Positive = notes appear later, negative = earlier. Applies only while playing, so parking the edit cursor on a note start always puts that note on the playhead line.";
        static const juce::String kTipInCalib  = "Shifts your detected pitch to compensate for how late it is measured: your mic/interface input latency plus the analysis window (about 5 ms into a note, 30 ms on a mid-phrase syllable). Raise this until the pitch trail sits on the notes - do not use Output calibration for that, or the chart will drift off the song.";
        static const juce::String kTipLiveMic  = "Tick when you sing into a mic: your voice reaches the plugin late by the output latency as well, because you sing to what you hear - so Output calibration is added to Input calibration for detection. Leave it off when the plugin listens to playback (a vocal stem or a recorded take) - that audio is already at its true project time. No effect when Output calibration is 0 ms.";
        static const juce::String kTipSpeed    = "How fast notes scroll across the highway. Higher = notes spread further apart.";
        static const juce::String kTipMarkings = "What is written above each note on the highway: the lyric, the note's pitch in brackets, both, or nothing. In Harmonies mode a harmony's marking is dropped where there is no room to draw it without covering the part above - the lead is never dropped.";
        static const juce::String kTipLyricSize = "Size of the lyric-strip text. The strips (and the default window height) grow or shrink to match.";
        static const juce::String kTipSquash    = "What scrolling lyrics do when packed words would overlap: push them apart (Spacing), squeeze the text to fit (Auto-shrink), or squeeze a little then push the rest (Hybrid).";
        static const juce::String kTipWrap     = "Wraps your detected pitch by octave to match the chart range when you sing an octave too high or low.";
        static const juce::String kTipPitchTol = "How close to the note you must sing to score GREAT, in cents (100 = one semitone). Twice this distance still counts as CLOSE.";
        static const juce::String kTipTrail    = "Draws the pitch you actually sang as a faint contour on the highway (no snapping), so scoops and drift are visible. Clears when the next pass starts.";
        static const juce::String kTipGate     = "Minimum mic volume before pitch detection activates. Raise if background noise triggers false readings.";
        static const juce::String kTipOctGuard = "Marks places where the detector is UNSURE which octave it heard - it is not a claim that the octave is wrong. Red means a competing pitch an octave up fit the sound almost as well, which happens on AI-separated stems. \"Warn only\" colours those red and shows the evidence strength in the stats bar without changing the pitch; \"Warn + correct\" also moves them up an octave, in the readout, the trail and saved takes - check the red marks look right before trusting it. It cannot detect the opposite error.";
        static const juce::String kTipOctThresh = "How strong the competing octave has to be before the guard marks it, as a percentage of the pitch it did report. The stats chip shows this same number, so set this just below one you have seen on a note you know is wrong. Lower catches more and misfires more; above about 90 nothing is caught at all, because a real octave error cannot score that high.";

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
            "Note names down the left edge of the highway. Ends only: the lowest and highest "
            "lane. Every lane: as many as fit - on a tall range every 2nd, 3rd, 4th, 6th or "
            "12th lane, always including the C's. Handy for reading pitch off the "
            "spectrogram.";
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
            "Shade some lanes so you can tell which note a lane - or a line in the spectrogram "
            "- is on. Piano keys: the sharps (C#, D#, F#, G#, A#), like the black keys of a "
            "piano roll. Every other lane: alternating from C, so neighbouring notes such as "
            "C and C# always differ. The shading sits behind the notes, and in the "
            "spectrogram only where the audio is quiet, so it never changes the colour of a "
            "heat line.";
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

        // The one slider that isn't a stepper, so it can't use setupStepper — but the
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

// Wraps a settings popup in a vertical-scroll viewport sized to the space the editor
// can offer: when the panel fits, this renders identically to the bare panel (no
// scrollbar, same size); when it doesn't (small window, or the panel outgrew the
// default height as settings rows were added), it scrolls instead of clipping.
class SettingsScroller : public juce::Component
{
public:
    SettingsScroller (std::unique_ptr<juce::Component> panel, int maxHeight)
    {
        const int panelW = panel->getWidth();
        const int panelH = panel->getHeight();
        viewport.setViewedComponent (panel.release(), true);   // viewport takes ownership
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        const bool scrolling = panelH > maxHeight;
        setSize (panelW + (scrolling ? viewport.getScrollBarThickness() : 0),
                 juce::jmin (panelH, maxHeight));
    }

    void resized() override { viewport.setBounds (getLocalBounds()); }

private:
    juce::Viewport viewport;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsScroller)
};

// ─── Advanced popup ───────────────────────────────────────────────────────────
// Expert detection and segmentation tuning, behind a master switch that is off by
// default. Separate from Settings for two reasons: these can make detection worse, and
// the Settings panel's height is a hand-maintained row count that four more rows would
// push into permanent scrolling.
//
// Unlike SettingsPanel this needs no Callbacks struct — every value it edits lives on the
// processor as an atomic, so it reads and writes them directly.

class AdvancedPanel : public PanelBase
{
public:
    explicit AdvancedPanel (RBVocalSingAudioProcessor& p) : proc (p)
    {
        using namespace settingsLayout;

        static const juce::String kTipEnable =
            "Master switch for everything below. While this is off the plugin uses its "
            "standard, tested detection settings no matter what the sliders say.";
        static const juce::String kTipRestore =
            "Put the sliders below back to the values the plugin ships with. Leaves the "
            "switch above alone.";
        static const juce::String kTipClarity =
            "How clean a sound has to be before it counts as a sung note. Lower lets more "
            "through - breathy notes and consonants - at the cost of more false pitches. "
            "Raise it if a rough stem produces spikes between words.";
        static const juce::String kTipMinNote =
            "Shortest note the take export will keep. Lower it to catch fast syllables; "
            "raise it to drop detection blips.";
        static const juce::String kTipGapMerge =
            "Gaps shorter than this inside a held note are bridged instead of splitting it. "
            "Raise it if consonants are breaking one word into several notes.";
        static const juce::String kTipSplit =
            "How far the pitch must move before the export starts a new note. Lower splits "
            "more readily; raise it to keep vibrato as one note.";

        setupHeader (advHeader, "ADVANCED TUNING");

        noteLabel.setText ("Expert controls for rough audio. Nothing here applies until "
                           "the switch below is on.",
                           juce::dontSendNotification);
        noteLabel.setFont (juce::Font (15.0f));
        noteLabel.setColour (juce::Label::textColourId, juce::Colour (0xffaaaaaa));
        noteLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (noteLabel);

        setupLabel (enableLabel, "Enable advanced tuning", kTipEnable);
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
            proc.restoreAdvancedDefaults();
            pullFromProcessor();
        };
        addAndMakeVisible (restoreBtn);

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

    ~AdvancedPanel() override = default;

    static constexpr int kW = 360;
    // Header + note line + 6 rows (enable, restore, and the four values), padded.
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::kHdrH + settingsLayout::kHdrGap
                            + 2 * settingsLayout::kRowH + settingsLayout::kRowGap  // note, 2 lines
                            + 6 * (settingsLayout::kRowH + settingsLayout::kRowGap);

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

        noteLabel.setBounds (area.removeFromTop (2 * kRowH));
        area.removeFromTop (kRowGap);

        layoutRow (enableLabel,  enableToggle, 24);
        layoutRow (restoreLabel, restoreBtn,   90);
        layoutRow (clarityLabel, claritySlider);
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

    juce::Label        advHeader, noteLabel;
    juce::Label        enableLabel,  restoreLabel, clarityLabel,
                       minNoteLabel, gapLabel,     splitLabel;
    juce::ToggleButton enableToggle;
    juce::TextButton   restoreBtn;
    juce::Slider       claritySlider, minNoteSlider, gapSlider, splitSlider;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AdvancedPanel)
};

// ─── Actions Popup ────────────────────────────────────────────────────────────
// The three-step take workflow — read the stem, sweep it into a take, write the take
// out as MIDI. Grouped here because they are one chain (README: "load the stem, press
// Analyse, press Save take"), and kept out of Advanced because that panel is expert
// tuning behind a master switch and would imply it gates these too.
//
// Everything the panel shows is *derived* state that moves without the user touching
// this panel — the transport starts, a sweep advances, a sung pass fills the trail — so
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
            "Read the vocal stem on this track instead of the microphone. While stopped, "
            "move the edit cursor and the pitch readout follows the stem under it - no "
            "playback needed.";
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

        // Same colours as Restore in Advanced and Load MIDI File in Settings, the other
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
        // workflow, and a set-once one — which is why it lives in here at all instead of
        // taking a permanent slot on the controls row.
        static const juce::String kTipEdit =
            "Drag a note bar up/down on the highway to change its pitch. Off: clicking "
            "the highway only moves the playhead.";

        setupHeader (editHeader, "NOTE EDITING");
        setupLabel (editLabel, "Allow edits", kTipEdit);
        setupToggle (editToggle, false, kTipEdit);
        editToggle.onClick = [this]
        {
            if (cbs.setEdit) cbs.setEdit (editToggle.getToggleState());
            refreshFromEditor();   // Align to audio depends on it - do not wait for the tick
        };

        static const juce::String kTipAlign =
            "Move the notes the chart check finds off to the pitch the audio shows. A "
            "confirmation lists how many first, and one undo reverts it. Needs Allow edits, "
            "Solo mode, and Check chart on a built spectrogram.";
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

// ─── Spectrogram popup ────────────────────────────────────────────────────────
// The heatmap's switch, what it is doing, and Regenerate. It polls the editor like the
// Actions popup and for the same reason: everything it shows moves without the user
// touching it — a build advancing, an audio edit marking the heatmap out of date.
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
            "Draw a heatmap of this track's audio behind the notes: where a vowel starts and "
            "stops, the pitch it sits on, and any second voice. Built in the background. "
            "Turning it off only hides it and keeps the analysis. Off again the next time the "
            "project is opened.";
        static const juce::String kTipHide =
            "Hide the chart's notes - the bars, their labels and percussion - to look at the "
            "heatmap alone. Only while the heatmap is shown. Scoring carries on, and notes "
            "cannot be dragged while hidden. Shortcut: H, with the plugin window focused. "
            "Off again the next time the project is opened.";
        static const juce::String kTipCheck =
            "Mark each note with what the heatmap holds at its pitch, in a strip along the "
            "bottom of the bar: green where a voice sits on the note, red where the nearest "
            "voice is a few semitones off, yellow where it is an octave off, black where there is "
            "audio but no voice near the note. Precision colours every moment, so scoops, "
            "vibrato and consonants show too. Soft start does the same, but the first 50 ms of "
            "each note (a fifth of a short one), where a singer is still arriving on the pitch, "
            "takes the colour of what follows. Median gives each note one colour, from where its "
            "voice mostly sits, leaving out that same start. Every part, the whole song, ahead of "
            "the playhead too. Evidence "
            "from the audio, not a score: it cannot tell which singer it heard. Only while the "
            "heatmap is shown. Off again the next time the project is opened.";
        static const juce::String kTipRegen =
            "Analyse this track's audio again. Needed after the audio changes - an item "
            "moved, trimmed or replaced, or an undo of one. The old heatmap stays on screen "
            "until you press this, so a run of edits is analysed once.";
        static const juce::String kTipRes =
            "What the analysis favours. Note timing: crisp starts and ends, blurred pitch. "
            "Pitch & harmonies: sharp pitch lines and close voices told apart, smeared "
            "starts and ends. Balanced sits between them. Combined runs both and keeps only "
            "what they agree on - sharp lines cut to their real length - at the cost of a "
            "slower build; pick a faster one first on a slow computer. If a passage looks "
            "patchy or faint in one, try another. Changing it analyses the whole song again.";
        static const juce::String kTipBright =
            "Lifts or lowers the whole heatmap. Raise it for a quiet track; lower it if "
            "everything glows.";
        static const juce::String kTipContrast =
            "Higher makes the voice's lines brighter and thinner and drops faint detail into "
            "the background. Lower brings out faint detail, such as a quiet second voice, "
            "with dimmer lines and a busier background.";
        static const juce::String kTipPalette =
            "Muted stays darker than the notes, the pitch trail and the markers drawn over "
            "it. Heat is a black - red - yellow ramp: livelier, but the overlays stand out "
            "less against it.";
        static const juce::String kTipRange =
            "How much of the pitch axis to show while the heatmap is on. Full range: the "
            "whole vocal range, C1 to C5, fixed - room for every voice and octave error. "
            "Follow chart: the highway's usual range, moving with the chart's range shifts. "
            "Chart + 1 or 2 octaves: the same with half or a whole octave more above and "
            "below, for harmonies and overtones near the melody. Never re-analyses.";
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

        setupLabel (hideLabel, "Hide chart notes", kTipHide);
        setupToggle (hideToggle, false, kTipHide);
        hideToggle.onClick = [this]
        {
            if (cbs.setHideNotes) cbs.setHideNotes (hideToggle.getToggleState());
            refreshFromEditor();
        };

        setupLabel (checkLabel, "Check chart", kTipCheck);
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
        // Centred in an area sized for two lines: a one-line status ("Ready.") sits in the
        // middle of it rather than leaving a line-sized hole above the button.
        statusText.setJustificationType (juce::Justification::centredLeft);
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
    // Two lines of the 15 pt status text plus the Label's border: every message is written to
    // fit in two (it was 2 rows = room for three, which left a hole under "Ready.").
    static constexpr int kStatusH = 40;
    // Header + a 2-line note + the three switches + a 2-line status + Regenerate, then the
    // TUNING section (Resolution, Brightness, Contrast, Palette, Pitch range, Restore), padded.
    static constexpr int kH = 2 * settingsLayout::kPad
                            + settingsLayout::kHdrH + settingsLayout::kHdrGap
                            + 2 * settingsLayout::kRowH + settingsLayout::kRowGap  // note
                            + 3 * (settingsLayout::kRowH + settingsLayout::kRowGap)  // show, hide, check
                            + kStatusH + settingsLayout::kRowGap                   // status
                            + (settingsLayout::kRowH + settingsLayout::kRowGap)      // Regenerate
                            + settingsLayout::kSecGap
                            + settingsLayout::sectionH (6);                          // TUNING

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
        layoutRow (hideLabel, hideToggle, 24);
        layoutRow (checkLabel, checkCombo);

        // Full width rather than a labelled row: "out of date" has to say what to do about
        // it, which does not fit beside a label.
        statusText.setBounds (area.removeFromTop (kStatusH));
        area.removeFromTop (kRowGap);

        layoutRow (regenLabel, regenBtn, 130);

        area.removeFromTop (kSecGap);
        tuneHeader.setBounds (area.removeFromTop (kHdrH));
        area.removeFromTop (kHdrGap);

        layoutRow (resLabel,      resCombo);
        layoutRow (brightLabel,   brightSlider);
        layoutRow (contrastLabel, contrastSlider);
        layoutRow (paletteLabel,  paletteCombo);
        layoutRow (rangeLabel,    rangeCombo);
        layoutRow (restoreLabel,  restoreBtn, 90);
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

    juce::Label        specHeader, noteLabel, showLabel, hideLabel, checkLabel, statusText,
                       regenLabel;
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
