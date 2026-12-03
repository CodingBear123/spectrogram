#pragma once

#include "PluginProcessor.h"
#include "dsp/Analyser.h"
#include "ui/LookAndFeel.h"
#include "ui/SpectrogramView.h"

namespace mangroove::spectro
{

/** The analysis and its history only exist while the editor is open: a closed spectrogram costs nothing. */
class SpectrogramEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
{
public:
    explicit SpectrogramEditor (SpectrogramProcessor&);
    ~SpectrogramEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Empties the picture and holds at the start until play, or starts straight away if the transport is running. */
    void resetPicture();

    /** Freezes when the host's transport stops, and lets go when it starts again. Called on a timer. */
    void followTransport();

    ui::SpectrogramView& getView() noexcept  { return view; }
    const ColumnStore& getStore() const noexcept  { return store; }

private:
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Control
    {
        juce::String legend;
        juce::ComboBox box;
        std::unique_ptr<ComboAttachment> attachment;
    };

    struct Toggle
    {
        juce::TextButton button;
        std::unique_ptr<ButtonAttachment> attachment;
    };

    /** A strip along the window's right or bottom edge that drags that edge; lights up under the mouse. */
    struct EdgeHandle : juce::ResizableEdgeComponent
    {
        using juce::ResizableEdgeComponent::ResizableEdgeComponent;
        void paint (juce::Graphics&) override;
    };

    void addControl (Control&, const juce::String& legend, const juce::String& paramId, const juce::String& tooltip);
    void addToggle (Toggle&, const juce::String& text, const juce::String& paramId, const juce::String& tooltip);
    void savePicture();
    void setFreeze (bool);
    void timerCallback() override;

    SpectrogramProcessor& processor;
    ui::LookAndFeel lookAndFeel;

    ColumnStore store;
    ui::SpectrogramView view;
    AnalyserThread analyser;

    Control input, fft, window, scale, colour, mode, time, tilt;
    Toggle sharp, notes, grid, freeze;
    juce::TextButton reset { "Reset" }, savePng { "PNG" };
    EdgeHandle rightEdge { this, getConstrainer(), juce::ResizableEdgeComponent::rightEdge },
               bottomEdge { this, getConstrainer(), juce::ResizableEdgeComponent::bottomEdge };
    int headerBottom = 54;
    style::StaticLayer staticLayer;   // the header

    int lastHostPlaying = -1;
    bool frozenByTransport = false;

    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramEditor)
};

} // namespace mangroove::spectro
