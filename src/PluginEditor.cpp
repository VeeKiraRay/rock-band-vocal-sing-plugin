#include "PluginEditor.h"
#include "EditorVisuals.h"
#include "TooltipBounds.h"   // rbtip::tooltipBounds — pure tooltip placement rule

// The four draw routines (drawHighway/drawStats/drawStatusBar and drawLyricStrip)
// live in PluginEditorHighway.cpp and PluginEditorLyrics.cpp. This file holds the
// editor's lifecycle, the VBlank frame loop, layout, and the paint dispatcher.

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

// ─── Renderer setting ─────────────────────────────────────────────────────────
// The renderer lives in two encodings: the Settings combo item IDs (1/2/3) and the
// processor's persisted savedRenderer (0 = CPU, 2 = GL-persist). These helpers are
// the only place the mapping exists. Invariant: GLSession is NEVER persisted —
// savedRenderer's legal domain is {0, 2}, so a session-only GL choice deliberately
// reverts to CPU on the next editor open - which is what "session only" promises.

enum class Renderer { CPU, GLSession, GLPersist };

static int rendererToComboId (Renderer r)
{
    switch (r)
    {
        case Renderer::GLSession: return 2;
        case Renderer::GLPersist: return 3;
        default:                  return 1;  // CPU
    }
}

static Renderer rendererFromComboId (int id)
{
    return id == 2 ? Renderer::GLSession
         : id == 3 ? Renderer::GLPersist
                   : Renderer::CPU;
}

// Which of the three modes the editor is actually in right now.
static Renderer rendererFromState (bool glAttached, int savedRenderer)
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

// ─── Confirmation overlay ─────────────────────────────────────────────────────

// A question asked in the plugin's own style, centred over the bands above the message bar.
// Not modal, unlike a juce::AlertWindow, so the resize corner, the transport and the highway
// keep working while it is open; whatever a choice acts on is re-checked when it is clicked.
// Escape or Cancel closes it. The editor keeps one instance and shows it again for each
// question, so a click never deletes the component the button lives in.
class ConfirmOverlay : public juce::Component
{
public:
    struct Line   { juce::String text; juce::Colour colour; };
    struct Choice { juce::String label; std::function<void()> action; bool enabled { true }; };

    ConfirmOverlay()
    {
        setWantsKeyboardFocus (true);
        for (auto& b : buttons)
        {
            b.setColour (juce::TextButton::buttonColourId,  juce::Colour (0xff2a2a2a));
            b.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
            addChildComponent (b);
        }
    }

    // Up to two choices; Cancel is added after them, named Close when every choice is disabled
    // and the overlay is only a report.
    void show (juce::String newTitle, std::vector<Line> newLines, std::vector<Choice> newChoices)
    {
        jassert (newChoices.size() < buttons.size());
        title   = std::move (newTitle);
        lines   = std::move (newLines);
        choices = std::move (newChoices);
        const bool any = std::any_of (choices.begin(), choices.end(),
                                      [] (const Choice& c) { return c.enabled; });
        for (std::size_t i = 0; i < buttons.size(); ++i)
        {
            auto& b = buttons[i];
            b.setVisible (i <= choices.size());
            b.setEnabled (i >= choices.size() || choices[i].enabled);
            b.setButtonText (i < choices.size() ? choices[i].label
                                                : juce::String (any ? "Cancel" : "Close"));
            b.onClick = [this, i] { choose (i); };
        }
        setVisible (true);
        toFront (true);   // and take the keyboard focus, for Escape
    }

    void cancel() { choose (buttons.size()); }

    // Centred in area, at the height the text needs for the width it gets.
    void place (juce::Rectangle<int> area)
    {
        const int w = juce::jmin (area.getWidth() - 2 * kMargin, kMaxW);
        const int h = juce::jmin (area.getHeight() - 2 * kMargin, layoutText (w - 2 * kPad));
        setBounds (area.withSizeKeepingCentre (w, h));
        resized();   // new button labels at an unchanged size
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1e1e1e));
        g.setColour (juce::Colour (0xff4a4a4a));
        g.drawRect (getLocalBounds());
        float y = (float) kPad;
        for (std::size_t i = 0; i < layouts.size(); ++i)
        {
            layouts[i].draw (g, { (float) kPad, y, layouts[i].getWidth(), layouts[i].getHeight() });
            y += std::ceil (layouts[i].getHeight()) + (i == 0 ? kTitleGap : kLineGap);
        }
    }

    void resized() override
    {
        const juce::Font font (14.0f);
        int total = 0;
        for (std::size_t i = 0; i <= choices.size() && i < buttons.size(); ++i)
            total += juce::jmax (kMinBtnW, font.getStringWidth (buttons[i].getButtonText()) + 32);
        total += kBtnGap * (int) choices.size();
        int x = (getWidth() - total) / 2;
        const int y = getHeight() - kPad - kBtnH;
        for (std::size_t i = 0; i <= choices.size() && i < buttons.size(); ++i)
        {
            const int bw = juce::jmax (kMinBtnW, font.getStringWidth (buttons[i].getButtonText()) + 32);
            buttons[i].setBounds (x, y, bw, kBtnH);
            x += bw + kBtnGap;
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey)
            return false;   // everything else still reaches the editor
        cancel();
        return true;
    }

private:
    static constexpr int kMargin = 12, kMaxW = 520, kPad = 14, kTitleGap = 10, kLineGap = 6,
                         kBtnTop = 14, kBtnH = 28, kBtnGap = 10, kMinBtnW = 90;

    // Lays the title and lines out at textW and returns the overlay's height.
    int layoutText (int textW)
    {
        layouts.clear();
        auto add = [&] (const juce::String& text, const juce::Font& font, juce::Colour colour)
        {
            juce::AttributedString a;
            a.append (text, font, colour);
            a.setWordWrap (juce::AttributedString::byWord);
            layouts.emplace_back();
            layouts.back().createLayout (a, (float) juce::jmax (1, textW));
        };
        add (title, juce::Font (16.0f, juce::Font::bold), juce::Colours::white);
        for (const auto& l : lines)
            add (l.text, juce::Font (14.0f), l.colour);

        int h = kPad;
        for (std::size_t i = 0; i < layouts.size(); ++i)
            h += (int) std::ceil (layouts[i].getHeight()) + (i == 0 ? kTitleGap : kLineGap);
        return h - kLineGap + kBtnTop + kBtnH + kPad;
    }

    void choose (std::size_t i)
    {
        auto action = i < choices.size() ? choices[i].action : std::function<void()>{};
        setVisible (false);
        choices.clear();
        if (action)
            action();
    }

    juce::String                     title;
    std::vector<Line>                lines;
    std::vector<Choice>              choices;
    std::vector<juce::TextLayout>    layouts;
    std::array<juce::TextButton, 3>  buttons;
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

// The bands above the message bar, so the bar's answer to the choice stays in view.
void RBVocalSingAudioProcessorEditor::placeConfirm()
{
    if (confirm != nullptr && confirm->isVisible())
        confirm->place (getLocalBounds().withBottom (getHeight() - kControlsH - kMessageH - kStatusH));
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
