#include "Theme.h"

namespace mangroove::spectro::ui
{

namespace
{
    juce::Typeface::Ptr loadEmbedded (const char* resourceName)
    {
       #if __has_include ("BinaryData.h")
        int size = 0;
        if (const auto* data = BinaryData::getNamedResource (resourceName, size))
            return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
       #endif
        juce::ignoreUnused (resourceName);
        return nullptr;
    }

    // Evenly spaced stops of each map. Magma, Inferno and Viridis are the matplotlib maps, Turbo is Google's: all made
    // so equal steps in level look like equal steps. Leaf is the same idea in Mangroove's own green.
    template <size_t N>
    juce::Colour lookUp (const uint32_t (&stops)[N], float t)
    {
        const auto position = juce::jlimit (0.0f, 1.0f, t) * (float) (N - 1);
        const auto index = juce::jmin ((size_t) position, N - 2);
        return juce::Colour (stops[index]).interpolatedWith (juce::Colour (stops[index + 1]), position - (float) index);
    }

    constexpr uint32_t magma[] { 0xff000004, 0xff140e36, 0xff3b0f70, 0xff641a80, 0xff8c2981, 0xffb73779,
                                 0xffde4968, 0xfff7705c, 0xfffe9f6d, 0xfffecf92, 0xfffcfdbf };
    constexpr uint32_t inferno[] { 0xff000004, 0xff1b0c41, 0xff4a0c6b, 0xff781c6d, 0xffa52c60,
                                   0xffcf4446, 0xffed6925, 0xfffb9b06, 0xfff7d13d, 0xfffcffa4 };
    constexpr uint32_t viridis[] { 0xff440154, 0xff482878, 0xff3e4989, 0xff31688e, 0xff26828e,
                                   0xff1f9e89, 0xff35b779, 0xff6ece58, 0xffb5de2b, 0xfffde725 };
    constexpr uint32_t turbo[] { 0xff30123b, 0xff4662d7, 0xff36aaf9, 0xff1ae4b6, 0xff72fe5e,
                                 0xffc8ef34, 0xfffaba39, 0xfff66b19, 0xffcb2a04, 0xff7a0403 };
    constexpr uint32_t leaf[] { 0xff050606, 0xff0b1a12, 0xff123022, 0xff1d4a2c, 0xff356b32,
                                0xff5f9440, 0xff8fbf55, 0xffb2e46e, 0xffd9f2ad, 0xfff7fbea };
    constexpr uint32_t mono[] { 0xff000000, 0xffffffff };
}

juce::Font fonts::legend (float height)
{
    static auto tf = loadEmbedded ("InterSemiBold_ttf");
    if (tf != nullptr)
        return juce::Font (juce::FontOptions (tf).withHeight (height).withKerningFactor (0.04f));
    return juce::Font (juce::FontOptions (height));
}

juce::Font fonts::display (float height)
{
    static auto tf = loadEmbedded ("InterBold_ttf");
    if (tf != nullptr)
        return juce::Font (juce::FontOptions (tf).withHeight (height).withKerningFactor (0.22f));
    return juce::Font (juce::FontOptions (height).withStyle ("Bold"));
}

juce::Font fonts::mono (float height)
{
    static auto tf = loadEmbedded ("JetBrainsMonoRegular_ttf");
    if (tf != nullptr)
        return juce::Font (juce::FontOptions (tf).withHeight (height));
    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), height, juce::Font::plain));
}

juce::Colour colourFromMap (ColourMap map, float t)
{
    switch (map)
    {
        case ColourMap::Magma:   return lookUp (magma, t);
        case ColourMap::Inferno: return lookUp (inferno, t);
        case ColourMap::Viridis: return lookUp (viridis, t);
        case ColourMap::Turbo:   return lookUp (turbo, t);
        case ColourMap::Leaf:    return lookUp (leaf, t);
        case ColourMap::Mono:    return lookUp (mono, t);
    }
    return juce::Colours::black;
}

} // namespace mangroove::spectro::ui
