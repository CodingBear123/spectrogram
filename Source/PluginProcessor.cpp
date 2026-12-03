#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace mangroove::spectro
{

SpectrogramProcessor::SpectrogramProcessor()
    : juce::AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                             .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "SpectrogramState", params::createLayout())
{
}

bool SpectrogramProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void SpectrogramProcessor::prepareToPlay (double sampleRate, int)
{
    tap.sampleRate.store (sampleRate);
}

void SpectrogramProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    if (! tap.isActive() || buffer.getNumChannels() == 0)
        return;

    AudioTap::TransportPoint point;
    point.streamPos = tap.streamPosition();

    if (auto* head = getPlayHead())
    {
        if (const auto position = head->getPosition())
        {
            tap.hostPlaying.store (position->getIsPlaying() ? 1 : 0, std::memory_order_relaxed);

            if (const auto bpm = position->getBpm())
            {
                point.bpm = *bpm;
                tap.bpm.store (*bpm, std::memory_order_relaxed);
            }
            if (const auto sig = position->getTimeSignature())
            {
                tap.timeSigNumerator.store (sig->numerator, std::memory_order_relaxed);
                tap.timeSigDenominator.store (sig->denominator, std::memory_order_relaxed);
            }
            if (const auto ppq = position->getPpqPosition())
            {
                point.ppq = *ppq;
                point.playing = position->getIsPlaying();
            }
        }
    }

    tap.pushTransport (point);

    const auto* left = buffer.getReadPointer (0);
    const auto* right = buffer.getReadPointer (buffer.getNumChannels() > 1 ? 1 : 0);
    tap.pushAudio (left, right, buffer.getNumSamples());
}

juce::AudioProcessorEditor* SpectrogramProcessor::createEditor()
{
    return new SpectrogramEditor (*this);
}

void SpectrogramProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (const auto xml = state.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void SpectrogramProcessor::setStateInformation (const void* data, int size)
{
    if (const auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (state.state.getType()))
            state.replaceState (juce::ValueTree::fromXml (*xml));

    // There's nothing to look at in a frozen view of a session that has only just opened.
    if (auto* freeze = state.getParameter (params::freeze))
        freeze->setValueNotifyingHost (0.0f);
}

} // namespace mangroove::spectro

#if ! SPECTROGRAM_TESTS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new mangroove::spectro::SpectrogramProcessor();
}
#endif
