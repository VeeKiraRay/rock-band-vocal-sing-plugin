#pragma once
#include <JuceHeader.h>

// Shared by the editor's popups (Settings, Detection, Actions, Spectrogram): the row layout
// constants, PanelBase's row styling, and the viewport every popup opens in.

// Layout constants shared by SettingsPanel::resized() and its height calculation, so the
// panel height cannot drift from the row layout. File scope (not class members) because
// MSVC won't evaluate an in-class-defined constexpr function inside a static data member
// initializer.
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

// Styling shared by every popup, so they build rows the same way and cannot drift apart
// visually.
class PanelBase : public juce::Component
{
public:
    // An opaque background. Without it the CallOutBox draws its own lighter, rounded
    // backdrop and the panel looks like a different plugin.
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

    // An IncDecButtons value stepper, the shape of every numeric row in the popups.
    //
    // THE TOOLTIP MUST BE SET FIRST. setSliderStyle and setTextBoxStyle recreate the value
    // box and the +/- buttons as child components and copy the slider's tooltip as it is at
    // that moment (juce::Slider::Pimpl::lookAndFeelChanged). Set afterwards, those children
    // have none, and on a stepper they cover the whole control, so the tooltip would show
    // only on the row's Label. Ordering it here keeps every row right.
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
    // default, which would change whichever row passes under the cursor, and a change that
    // resizes the editor (Lyrics Size, Note Speed) closes the popup mid-scroll. With the
    // wheel off a slider forwards it to its parent, the SettingsScroller viewport. Combos
    // default to off already; it is set on them anyway, in case that default changes.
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

// Wraps a popup in a vertical-scroll viewport sized to the space the editor can offer.
// A panel that fits renders exactly as the bare panel (no scrollbar, same size); a taller
// one, or any panel in a small window, scrolls instead of clipping.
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
