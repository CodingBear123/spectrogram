#include "PluginEditor.h"

namespace mangroove::spectro
{

namespace
{
    constexpr int minWidth = 560, minHeight = 340, defaultWidth = 1160, defaultHeight = 660;
    constexpr int edgeThickness = 5, cornerSize = 18;
    constexpr float brandScale = 0.8f;   // the family mark, a little smaller in this slim header
    const juce::Identifier uiWidth { "uiWidth" }, uiHeight { "uiHeight" };

    bool isInHost (const juce::AudioProcessor& p)
    {
        return p.wrapperType != juce::AudioProcessor::wrapperType_Standalone
            && p.wrapperType != juce::AudioProcessor::wrapperType_Undefined;
    }
}

SpectrogramEditor::SpectrogramEditor (SpectrogramProcessor& p)
    : juce::AudioProcessorEditor (p), processor (p),
      view (p.state, p.tap, store),
      analyser (p.tap, store, AnalyserThread::Controls {
          [&s = p.state]
          {
              SpectrumAnalyser::Settings settings;
              settings.fftOrder = params::fftOrderForChoice (juce::roundToInt (s.getRawParameterValue (params::fftSize)->load()));
              settings.window = (params::Window) juce::roundToInt (s.getRawParameterValue (params::window)->load());
              settings.sharp = s.getRawParameterValue (params::sharp)->load() > 0.5f;
              return settings;
          },
          [&s = p.state] { return (params::Input) juce::roundToInt (s.getRawParameterValue (params::input)->load()); },
          [&s = p.state] { return s.getRawParameterValue (params::freeze)->load() > 0.5f; } })
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (view);

    addControl (input,  "Input",  params::input,   "What to analyse: Mid is L+R, Side is L-R");
    addControl (fft,    "FFT",    params::fftSize, "Bigger: finer pitch, blurrier time. Smaller: the reverse");
    addControl (window, "Window", params::window,  "Blackman: cleaner around loud partials, slightly wider lines");
    addControl (scale,  "Scale",  params::scale,   "How frequency is spread up the screen");
    addControl (colour, "Colour", params::colour,  "Colour map");
    addControl (mode,   "Mode",   params::mode,    "Scroll: newest at the right. Wipe: a playhead sweeps over the old picture");
    addControl (time,   "Time",   params::time,    "Time across the view. In Wipe, bars lock to the host's bars");
    addControl (tilt,   "Tilt",   params::tilt,    "dB per octave around 1 kHz, so highs show up like they sound. The readout ignores it");

    addToggle (sharp,  "Sharp",  params::sharp,  "Reassignment: sharpens both partials and transients, at 3x the CPU");
    addToggle (notes,  "Notes",  params::notes,  "Label the frequency axis with notes");
    addToggle (grid,   "Grid",   params::grid,   "Grid lines over the picture");
    addToggle (freeze, "Freeze", params::freeze, "Hold the picture (Space). Everything else still works on it. Stopping the host does this too");

    reset.setTooltip ("Clear the picture and wait at the start until you press play");
    reset.onClick = [this] { resetPicture(); };
    addAndMakeVisible (reset);

    savePng.setTooltip ("Save the picture as a PNG");
    savePng.onClick = [this] { savePicture(); };
    addAndMakeVisible (savePng);

    // A focused button or box would take Space for itself.
    for (auto* child : getChildren())
        child->setWantsKeyboardFocus (false);

    // In a host Space belongs to the host, so the editor stays out of the way and follows the transport instead.
    setWantsKeyboardFocus (! isInHost (p));

    // Read first: setting the limits resizes the editor, and resized() stores the size.
    const auto savedWidth = (int) p.state.state.getProperty (uiWidth, defaultWidth);
    const auto savedHeight = (int) p.state.state.getProperty (uiHeight, defaultHeight);

    setResizable (true, true);
    setResizeLimits (minWidth, minHeight, 4000, 2500);

    for (auto* edge : { &rightEdge, &bottomEdge })
    {
        edge->setAlwaysOnTop (true);
        edge->setRepaintsOnMouseActivity (true);
        addAndMakeVisible (edge);
    }

    setSize (savedWidth, savedHeight);

    p.tap.hostPlaying.store (-1);   // whatever it was when the last editor closed is old news
    analyser.start();
    startTimerHz (30);
}

SpectrogramEditor::~SpectrogramEditor()
{
    stopTimer();
    analyser.stop();
    setLookAndFeel (nullptr);
}

void SpectrogramEditor::addControl (Control& control, const juce::String& legend, const juce::String& paramId,
                                    const juce::String& tooltip)
{
    control.legend = legend;
    auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (processor.state.getParameter (paramId));
    jassert (parameter != nullptr);
    control.box.addItemList (parameter->choices, 1);
    control.box.setTooltip (tooltip);
    control.attachment = std::make_unique<ComboAttachment> (processor.state, paramId, control.box);
    addAndMakeVisible (control.box);
}

void SpectrogramEditor::addToggle (Toggle& toggle, const juce::String& text, const juce::String& paramId,
                                   const juce::String& tooltip)
{
    toggle.button.setButtonText (text);
    toggle.button.setClickingTogglesState (true);
    toggle.button.setTooltip (tooltip);
    toggle.attachment = std::make_unique<ButtonAttachment> (processor.state, paramId, toggle.button);
    addAndMakeVisible (toggle.button);
}

void SpectrogramEditor::paint (juce::Graphics& g)
{
    // The header is the only part of the editor that shows (the view covers the rest), and it only changes with
    // the layout: the clay body, the family mark and the legends are rendered once per size.
    const juce::Rectangle<int> headerArea (getWidth(), juce::jmax (1, headerBottom));
    staticLayer.draw (g, headerArea, headerArea.getHeight(), [this, headerArea] (juce::Graphics& layer)
    {
        style::drawBody (layer, headerArea.toFloat().withHeight (juce::jmax (270.0f, (float) headerArea.getHeight())));

        {
            const juce::Graphics::ScopedSaveState save (layer);
            layer.addTransform (juce::AffineTransform::scale (brandScale));
            style::drawBrand (layer, { -4.0f, 0.0f }, "Spectro", "Spectrogram", ui::fonts::display (19.0f), ui::fonts::legend (8.5f));
        }

        layer.setFont (ui::fonts::legend (9.5f));
        layer.setColour (ui::colours::textFaint);
        for (const auto* control : { &input, &fft, &window, &scale, &colour, &mode, &time, &tilt })
        {
            const auto box = control->box.getBounds();
            layer.drawText (control->legend.toUpperCase(), box.getX() + 1, box.getY() - 14, box.getWidth(), 12,
                            juce::Justification::centredLeft, false);
        }

        style::drawSketchLine (layer, { 10.0f, (float) headerArea.getBottom() - 1.0f },
                               { (float) headerArea.getRight() - 10.0f, (float) headerArea.getBottom() - 1.0f }, ui::colours::strokeStrong);
    });
}

void SpectrogramEditor::resized()
{
    processor.state.state.setProperty (uiWidth, getWidth(), nullptr);
    processor.state.state.setProperty (uiHeight, getHeight(), nullptr);

    // The header wraps onto more rows when the window is too narrow for one. The boxes run left to right after the
    // name; the buttons keep together at the right-hand end of the last row.
    constexpr int firstX = 204, wrappedX = 14, firstY = 21, rowPitch = 45, rowHeight = 24, gap = 5, buttonGap = 3;
    const auto right = getWidth() - 12;
    auto x = firstX, y = firstY;

    const auto wrapIfNeeded = [&] (int width)
    {
        if (x + width > right)
        {
            x = wrappedX;
            y += rowPitch;
        }
    };

    const auto placeBox = [&] (juce::Component& c, int width)
    {
        wrapIfNeeded (width);
        c.setBounds (x, y, width, rowHeight);
        x += width + gap;
    };

    placeBox (input.box, 66);
    placeBox (fft.box, 66);
    placeBox (window.box, 84);
    placeBox (scale.box, 70);
    placeBox (colour.box, 80);
    placeBox (mode.box, 72);
    placeBox (time.box, 74);
    placeBox (tilt.box, 72);

    const std::array<std::pair<juce::Component*, int>, 6> buttons { { { &sharp.button, 52 }, { &notes.button, 52 }, { &grid.button, 44 },
                                                                      { &freeze.button, 54 }, { &reset, 50 }, { &savePng, 50 } } };
    auto buttonsWidth = buttonGap * (int) (buttons.size() - 1);
    for (const auto& button : buttons)
        buttonsWidth += button.second;

    wrapIfNeeded (buttonsWidth);
    x = right - buttonsWidth;
    for (const auto& button : buttons)
    {
        button.first->setBounds (x, y, button.second, rowHeight);
        x += button.second + buttonGap;
    }

    headerBottom = y + rowHeight + 9;
    view.setBounds (getLocalBounds().withTrimmedTop (headerBottom));

    rightEdge.setBounds (getWidth() - edgeThickness, 0, edgeThickness, getHeight() - cornerSize);
    bottomEdge.setBounds (0, getHeight() - edgeThickness, getWidth() - cornerSize, edgeThickness);

    repaint();
}

void SpectrogramEditor::EdgeHandle::paint (juce::Graphics& g)
{
    if (isMouseOverOrDragging())
        g.fillAll (ui::colours::accent.withAlpha (0.5f));
}

bool SpectrogramEditor::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress (juce::KeyPress::spaceKey) || isInHost (processor))
        return false;

    setFreeze (! (processor.state.getRawParameterValue (params::freeze)->load() > 0.5f));
    frozenByTransport = false;
    return true;
}

void SpectrogramEditor::setFreeze (bool shouldFreeze)
{
    if (auto* parameter = processor.state.getParameter (params::freeze))
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (shouldFreeze ? 1.0f : 0.0f);
        parameter->endChangeGesture();
    }
}

void SpectrogramEditor::resetPicture()
{
    // Back at the start, and it stays there until play. With the transport already running, that's now.
    const auto hold = processor.tap.hostPlaying.load (std::memory_order_relaxed) != 1;
    setFreeze (hold);
    frozenByTransport = hold;
    analyser.requestClear();
}

void SpectrogramEditor::followTransport()
{
    const auto frozen = processor.state.getRawParameterValue (params::freeze)->load() > 0.5f;

    // Let go by hand, and it's no longer the transport's to let go. A freeze of your own survives stop and start.
    if (! frozen)
        frozenByTransport = false;

    const auto playing = processor.tap.hostPlaying.load (std::memory_order_relaxed);
    if (playing < 0 || playing == lastHostPlaying)
        return;

    const auto first = lastHostPlaying < 0;
    lastHostPlaying = playing;

    // Only the moments it changes count: opening the editor on a stopped transport stays live, and you can unfreeze
    // while stopped to watch something played in.
    if (first)
        return;

    if (playing == 0 && ! frozen)
    {
        setFreeze (true);
        frozenByTransport = true;
    }
    else if (playing == 1 && frozenByTransport)
    {
        setFreeze (false);
        frozenByTransport = false;
    }
}

void SpectrogramEditor::timerCallback()
{
    followTransport();

    // The Standalone has no other way of getting the keyboard: nothing else in the window wants it.
    if (getWantsKeyboardFocus() && ! hasKeyboardFocus (true) && isShowing()
        && juce::Process::isForegroundProcess() && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0)
        grabKeyboardFocus();
}

void SpectrogramEditor::savePicture()
{
    const auto name = "Spectrogram " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S") + ".png";
    chooser = std::make_unique<juce::FileChooser> ("Save the picture",
                                                   juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile (name),
                                                   "*.png");

    const auto image = view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [image] (const juce::FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (file == juce::File())
                                  return;

                              file.deleteFile();
                              juce::FileOutputStream out (file);
                              juce::PNGImageFormat png;
                              if (out.openedOk())
                                  png.writeImageToStream (image, out);
                          });
}

} // namespace mangroove::spectro
