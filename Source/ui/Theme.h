#pragma once

#include <JuceHeader.h>
#include "../Params.h"
#include "../../../Design/Code/MangrooveStyle.h"   // the look every Mangroove plugin shares

namespace mangroove::spectro::ui
{

/*  The Mangroove look, shared by every plugin (../../../Design/Design System.md). The tokens are the shared
    ones under this plugin's names. The picture itself is the only other colour on screen. */
namespace colours
{
    using style::colours::bg;
    using style::colours::surface;
    inline const juce::Colour raised        = style::colours::surfaceRaised;
    inline const juce::Colour inset         = style::colours::surfaceInset;
    using style::colours::stroke;
    using style::colours::strokeStrong;
    using style::colours::text;
    using style::colours::textDim;
    using style::colours::textFaint;
    using style::colours::accent;           // leaf green
    using style::colours::time;             // playhead
    using style::colours::light;            // grid lines over the picture
}

namespace fonts
{
    juce::Font legend (float height);    // Inter SemiBold, tracked
    juce::Font display (float height);   // Inter Bold, wide tracking (logo)
    juce::Font mono (float height);      // JetBrains Mono (values)
}

/** The colour maps. t is 0 (quietest) to 1 (loudest). */
enum class ColourMap { Magma, Inferno, Viridis, Turbo, Leaf, Mono };
juce::Colour colourFromMap (ColourMap, float t);

} // namespace mangroove::spectro::ui
