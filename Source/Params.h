#pragma once

#include <JuceHeader.h>

namespace mangroove::spectro::params
{

inline const juce::String input { "input" }, fftSize { "fft" }, window { "window" }, scale { "scale" },
    colour { "colour" }, mode { "mode" }, time { "time" }, tilt { "tilt" }, floorDb { "floor" }, ceilDb { "ceil" },
    freqLo { "freqLo" }, freqHi { "freqHi" }, sharp { "sharp" }, notes { "notes" }, grid { "grid" }, freeze { "freeze" };

enum class Input  { Mid, Side, Left, Right };
enum class Window { Hann, BlackmanHarris };
enum class Scale  { Log, Mel, Erb, Linear };
enum class Mode   { Scroll, Wipe };

inline constexpr float defaultFloor = -90.0f, defaultCeil = 0.0f, defaultLo = 20.0f, defaultHi = 20000.0f;
inline constexpr float minDbSpan = 12.0f;
inline constexpr float minFreqRatio = 1.2f;

/** FFT size for a choice index of the "fft" parameter: 512 ... 16384. */
inline int fftOrderForChoice (int choice) noexcept   { return 9 + juce::jlimit (0, 5, choice); }

/** The TIME choices: seconds across the view, or bars when `bars` isn't zero. */
struct TimeSpan { float seconds = 4.0f; int bars = 0; };
inline TimeSpan timeSpanForChoice (int choice) noexcept
{
    static constexpr TimeSpan spans[] { { 1.0f, 0 }, { 2.0f, 0 }, { 4.0f, 0 }, { 8.0f, 0 }, { 16.0f, 0 }, { 32.0f, 0 },
                                        { 0.0f, 1 }, { 0.0f, 2 }, { 0.0f, 4 }, { 0.0f, 8 } };
    return spans[juce::jlimit (0, 9, choice)];
}

/** dB per octave for a choice index of the "tilt" parameter. */
inline float tiltForChoice (int choice) noexcept   { return (float) juce::jlimit (0, 4, choice) * 1.5f; }

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

} // namespace mangroove::spectro::params
