#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// The look of every standard control in the window: one dark colour scheme
// with gold as the only accent, and how much room a text needs. The layout
// asks for that room instead of guessing, because the system fonts differ
// (Lucida Grande / Verdana / DejaVu Sans are up to 20 % apart).

class ReaBeatLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ReaBeatLookAndFeel()
        : LookAndFeel_V4(ColourScheme(0xff1e1e1e,    // window
                                      0xff2a2a2a,    // widgets
                                      0xff2a2a2a,    // menus
                                      0xff6a6a6a,    // outline
                                      0xffe8e8e8,    // text
                                      0xffc8a040,    // fill
                                      0xff1e1e1e,    // text on the highlight
                                      0xffc8a040,    // highlight
                                      0xffe8e8e8))   // menu text
    {
        setColour(juce::TextButton::buttonColourId, juce::Colour(0xff3a3a3a));
        setColour(juce::TextEditor::highlightedTextColourId, juce::Colour(0xffe8e8e8));
        setColour(juce::TextEditor::focusedOutlineColourId, juce::Colour(0xffc8a040));
        setColour(juce::Slider::backgroundColourId, juce::Colour(0xff4a4a4a));
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::ScrollBar::thumbColourId, juce::Colour(0xffa8a8a8));
        setColour(juce::TooltipWindow::backgroundColourId, juce::Colour(0xff2a2a2a));
        setColour(juce::TooltipWindow::textColourId, juce::Colour(0xffe8e8e8));
        setColour(juce::TooltipWindow::outlineColourId, juce::Colour(0xff6a6a6a));
    }

    // --- Room for a text ---

    static int textWidth(const juce::Font& font, const juce::String& text)
    {
        return juce::GlyphArrangement::getStringWidthInt(font, text);
    }
    static int widthOf(const juce::Label& label)
    {
        return textWidth(label.getFont(), label.getText()) + label.getBorderSize().getLeftAndRight() + 1;
    }
    int widthOf(juce::TextButton& button, const juce::String& text, int height)
    {
        return textWidth(getTextButtonFont(button, height), text) + 2 * kButtonTextIndent + 2;
    }
    static int widthOf(const juce::ToggleButton& button)
    {
        return textWidth(toggleFont(kToggleH), button.getButtonText()) + toggleTextX(kToggleH) + 2;
    }
    // The closed list shows any of its entries in full
    static int widthOf(juce::ComboBox& combo)
    {
        int w = 0;
        for (int i = 0; i < combo.getNumItems(); ++i)
            w = std::max(w, comboTextWidth(combo.getItemText(i)));
        return w;
    }
    static int comboTextWidth(const juce::String& text)
    {
        return textWidth(comboFont(), text) + kComboArrowW + 2 * kComboTextIndent + 2;
    }

    static constexpr int kButtonTextIndent = 5;
    static constexpr int kComboArrowW = 20, kComboTextIndent = 5;
    static constexpr int kToggleH = 22;

    // --- Drawing ---

    // Radio buttons are circles, everything else is a box with a tick
    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& btn, bool, bool) override
    {
        const float size = toggleFont(btn.getHeight()).getHeight() * 1.1f;
        const juce::Rectangle<float> r(4.0f, (static_cast<float>(btn.getHeight()) - size) * 0.5f, size, size);
        const juce::Colour fill(0xff3a3a3a), outline(0xff6a6a6a), accent(0xffc8a040);

        if (btn.getRadioGroupId() > 0)
        {
            g.setColour(fill);
            g.fillEllipse(r);
            g.setColour(outline);
            g.drawEllipse(r.reduced(0.5f), 1.0f);
            g.setColour(accent);
            if (btn.getToggleState()) g.fillEllipse(r.reduced(size * 0.25f));
        }
        else
        {
            g.setColour(fill);
            g.fillRoundedRectangle(r, 2.0f);
            g.setColour(outline);
            g.drawRoundedRectangle(r.reduced(0.5f), 2.0f, 1.0f);
            if (btn.getToggleState())
            {
                g.setColour(accent);
                const auto tick = r.reduced(3.0f);
                g.drawLine(tick.getX(), tick.getCentreY(), tick.getCentreX(), tick.getBottom(), 2.0f);
                g.drawLine(tick.getCentreX(), tick.getBottom(), tick.getRight(), tick.getY(), 2.0f);
            }
        }

        g.setColour(btn.findColour(juce::ToggleButton::textColourId));
        g.setFont(toggleFont(btn.getHeight()));
        g.drawFittedText(btn.getButtonText(), btn.getLocalBounds().withTrimmedLeft(toggleTextX(btn.getHeight())),
                         juce::Justification::centredLeft, 1);
    }

    // The percentage is dark on the gold part and light on the rest
    void drawProgressBar(juce::Graphics& g, juce::ProgressBar& bar, int width, int height,
                         double progress, const juce::String& text) override
    {
        {
            const juce::Graphics::ScopedSaveState saved(g);
            LookAndFeel_V4::drawProgressBar(g, bar, width, height, progress, {});
        }
        const int filled = juce::roundToInt(std::clamp(progress, 0.0, 1.0) * width);
        g.setFont(juce::FontOptions(static_cast<float>(height) * 0.75f));
        for (const bool onGold : {true, false})
        {
            const juce::Graphics::ScopedSaveState saved(g);
            if (!g.reduceClipRegion(onGold ? 0 : filled, 0, onGold ? filled : width - filled, height)) continue;
            g.setColour(juce::Colour(onGold ? 0xff1e1e1e : 0xffe8e8e8));
            g.drawText(text, 0, 0, width, height, juce::Justification::centred, false);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool) override
    {
        g.setFont(getTextButtonFont(button, button.getHeight()));
        g.setColour(button.findColour(juce::TextButton::textColourOffId)
                        .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.5f));
        g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(kButtonTextIndent, 1),
                         juce::Justification::centred, 1);
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override { return comboFont(); }

    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds(1, 1, box.getWidth() - kComboArrowW, box.getHeight() - 2);
        label.setBorderSize({1, kComboTextIndent, 1, kComboTextIndent});
        label.setFont(comboFont());
    }

    void drawComboBox(juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
    {
        const auto bounds = juce::Rectangle<int>(width, height).toFloat();
        g.setColour(box.findColour(juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle(bounds, 3.0f);
        g.setColour(box.findColour(juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);

        const float x = static_cast<float>(width) - 11.0f, y = static_cast<float>(height) * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath(x - 4.5f, y - 2.0f);
        arrow.lineTo(x, y + 2.5f);
        arrow.lineTo(x + 4.5f, y - 2.0f);
        g.setColour(box.findColour(juce::ComboBox::arrowColourId));
        g.strokePath(arrow, juce::PathStrokeType(1.5f));
    }

    juce::Label* createSliderTextBox(juce::Slider& slider) override
    {
        auto* label = LookAndFeel_V4::createSliderTextBox(slider);
        label->setFont(juce::FontOptions(12.0f));
        label->setBorderSize({1, 0, 1, 0});
        return label;
    }

private:
    static juce::Font comboFont() { return juce::FontOptions(13.0f); }
    static juce::Font toggleFont(int height)
    {
        return juce::FontOptions(juce::jmin(15.0f, static_cast<float>(height) * 0.75f));
    }
    static int toggleTextX(int height)
    {
        return static_cast<int>(toggleFont(height).getHeight() * 1.1f + 8.0f);
    }
};
