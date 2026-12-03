#include "Params.h"

namespace mangroove::spectro::params
{

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using Choice = juce::AudioParameterChoice;
    using Float  = juce::AudioParameterFloat;
    using Bool   = juce::AudioParameterBool;
    using Range  = juce::NormalisableRange<float>;
    using PID    = juce::ParameterID;

    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<Choice> (PID { input, 1 }, "Input", juce::StringArray { "Mid", "Side", "Left", "Right" }, 0));
    layout.add (std::make_unique<Choice> (PID { fftSize, 1 }, "FFT Size",
                                          juce::StringArray { "512", "1024", "2048", "4096", "8192", "16384" }, 3));
    layout.add (std::make_unique<Choice> (PID { window, 1 }, "Window", juce::StringArray { "Hann", "Blackman" }, 0));
    layout.add (std::make_unique<Choice> (PID { scale, 1 }, "Scale", juce::StringArray { "Log", "Mel", "ERB", "Linear" }, 0));
    layout.add (std::make_unique<Choice> (PID { colour, 1 }, "Colour",
                                          juce::StringArray { "Magma", "Inferno", "Viridis", "Turbo", "Leaf", "Mono" }, 0));
    layout.add (std::make_unique<Choice> (PID { mode, 1 }, "Mode", juce::StringArray { "Scroll", "Wipe" }, 0));
    layout.add (std::make_unique<Choice> (PID { time, 1 }, "Time",
                                          juce::StringArray { "1 s", "2 s", "4 s", "8 s", "16 s", "32 s",
                                                              "1 bar", "2 bars", "4 bars", "8 bars" }, 2));
    layout.add (std::make_unique<Choice> (PID { tilt, 1 }, "Tilt",
                                          juce::StringArray { "0 dB", "1.5 dB", "3 dB", "4.5 dB", "6 dB" }, 2));

    const auto dbAttributes = juce::AudioParameterFloatAttributes().withLabel ("dB");
    layout.add (std::make_unique<Float> (PID { floorDb, 1 }, "Floor", Range (-120.0f, -12.0f, 0.1f), defaultFloor, dbAttributes));
    layout.add (std::make_unique<Float> (PID { ceilDb, 1 }, "Ceiling", Range (-108.0f, 6.0f, 0.1f), defaultCeil, dbAttributes));

    Range freq (10.0f, 96000.0f);
    freq.setSkewForCentre (1000.0f);
    const auto hzAttributes = juce::AudioParameterFloatAttributes().withLabel ("Hz");
    layout.add (std::make_unique<Float> (PID { freqLo, 1 }, "Low Frequency", freq, defaultLo, hzAttributes));
    layout.add (std::make_unique<Float> (PID { freqHi, 1 }, "High Frequency", freq, defaultHi, hzAttributes));

    layout.add (std::make_unique<Bool> (PID { sharp, 1 }, "Sharp", false));
    layout.add (std::make_unique<Bool> (PID { notes, 1 }, "Notes", false));
    layout.add (std::make_unique<Bool> (PID { grid, 1 }, "Grid", true));
    layout.add (std::make_unique<Bool> (PID { freeze, 1 }, "Freeze", false));

    return layout;
}

} // namespace mangroove::spectro::params
