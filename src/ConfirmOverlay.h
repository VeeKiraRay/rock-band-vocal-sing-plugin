#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <functional>
#include <vector>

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
