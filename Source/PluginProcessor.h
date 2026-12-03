#pragma once

#include "Params.h"
#include "dsp/AudioTap.h"

namespace mangroove::spectro
{

/** Passes audio through untouched. While the editor is open it also copies it to the tap for analysis. */
class SpectrogramProcessor : public juce::AudioProcessor
{
public:
    SpectrogramProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override  {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override  { return true; }

    const juce::String getName() const override  { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override  { return false; }
    bool isMidiEffect() const override  { return false; }
    double getTailLengthSeconds() const override  { return 0.0; }

    int getNumPrograms() override  { return 1; }
    int getCurrentProgram() override  { return 0; }
    void setCurrentProgram (int) override  {}
    const juce::String getProgramName (int) override  { return {}; }
    void changeProgramName (int, const juce::String&) override  {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState state;
    AudioTap tap;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramProcessor)
};

} // namespace mangroove::spectro
