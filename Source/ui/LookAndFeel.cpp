#include "LookAndFeel.h"

namespace mangroove::spectro::ui
{

LookAndFeel::LookAndFeel() = default;   // colours and menus come from the shared base

void LookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown, int, int, int, int,
                                juce::ComboBox& box)
{
    const auto area = juce::Rectangle<int> (width, height).toFloat();
    style::drawWell (g, area);
    if (isButtonDown || box.isMouseOver (true))
    {
        g.setColour (colours::strokeStrong);
        g.drawRoundedRectangle (area.reduced (0.5f), 4.0f, 1.0f);
    }

    juce::Path arrow;
    const auto cx = (float) width - 9.0f, cy = (float) height * 0.5f;
    arrow.addTriangle (cx - 3.0f, cy - 1.5f, cx + 3.0f, cy - 1.5f, cx, cy + 2.0f);
    g.setColour (colours::textDim);
    g.fillPath (arrow);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (0, 0, box.getWidth() - 12, box.getHeight());
    label.setBorderSize (juce::BorderSize<int> (0, 7, 0, 0));
    label.setFont (getComboBoxFont (box));
}

juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox&)  { return fonts::mono (11.5f); }
juce::Font LookAndFeel::getPopupMenuFont()                 { return fonts::legend (14.5f); }

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&, bool highlighted, bool down)
{
    style::drawKeyFace (g, button.getLocalBounds().toFloat().reduced (1.0f), button.getToggleState() ? 1.0f : 0.0f,
                        colours::accent, down, highlighted, button.isEnabled());
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (fonts::legend (10.0f));
    g.setColour (button.getToggleState() ? colours::text : colours::text.withAlpha (0.8f));
    g.drawText (button.getButtonText().toUpperCase(), button.getLocalBounds().withTrimmedTop (4), juce::Justification::centred, false);
}

void LookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool mouseOver, bool dragging)
{
    g.setColour (mouseOver || dragging ? colours::accent : colours::textDim);
    for (auto reach : { 5.0f, 9.0f, 13.0f })
        g.drawLine ((float) w - 2.0f, (float) h - reach, (float) w - reach, (float) h - 2.0f, 1.2f);
}

} // namespace mangroove::spectro::ui
