#pragma once

#include "Theme.h"

namespace mangroove::spectro::ui
{

class LookAndFeel : public style::BaseLookAndFeel
{
public:
    LookAndFeel();

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawCornerResizer (juce::Graphics&, int w, int h, bool mouseOver, bool dragging) override;
};

} // namespace mangroove::spectro::ui
