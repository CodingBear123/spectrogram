/*  SpectrogramTests: checks the analysis against signals with a known answer, plus editor snapshots and a benchmark.

        SpectrogramTests                  run the tests (exit 1 on a failure)
        SpectrogramTests snapshot <png> [option=value ...]
                                          play a generated test piece through the real plugin and write the editor to a PNG
        SpectrogramTests bench            how long a frame takes at each setting

    The test piece is generated here: a sweep, a chord, a kick and hats at 120 BPM. */

#include "../PluginProcessor.h"
#include "../PluginEditor.h"
#include <iostream>

using namespace mangroove::spectro;

namespace
{
    int failures = 0, checks = 0;

    void check (bool ok, const juce::String& what)
    {
        ++checks;
        if (! ok)
        {
            ++failures;
            std::cout << "FAIL: " << what << std::endl;
        }
    }

    constexpr double testRate = 48000.0;

    /** Runs a signal through an analyser and returns the store. */
    template <typename Signal>
    void analyse (ColumnStore& store, SpectrumAnalyser::Settings settings, double seconds, Signal&& signal, double rate = testRate)
    {
        SpectrumAnalyser analyser (store);
        analyser.prepare (rate);
        analyser.configure (settings);

        std::vector<float> block (512);
        const auto total = (int) (seconds * rate);
        for (int n = 0; n < total; n += (int) block.size())
        {
            for (size_t i = 0; i < block.size(); ++i)
                block[i] = (float) signal (n + (int) i);
            analyser.push (block.data(), (int) block.size());
        }
    }

    struct Peak { int row = 0; float db = -200.0f; };

    Peak loudestRow (const ColumnStore& store, uint64_t column)
    {
        Peak peak;
        const auto* cells = store.column (column);
        for (int r = 0; r < ColumnStore::numRows; ++r)
            if (level::toDb ((float) cells[r]) > peak.db)
                peak = { r, level::toDb ((float) cells[r]) };
        return peak;
    }

    SpectrumAnalyser::Settings makeSettings (int order, params::Window window, bool sharp)
    {
        SpectrumAnalyser::Settings s;
        s.fftOrder = order;
        s.window = window;
        s.sharp = sharp;
        return s;
    }

    void testSineLevelAndPitch()
    {
        const RowGrid grid (testRate);

        for (const auto window : { params::Window::Hann, params::Window::BlackmanHarris })
            for (const auto sharp : { false, true })
                for (const auto order : { 10, 12, 14 })
                    for (const auto hz : { 110.0, 997.0, 6283.0, 15000.0 })
                    {
                        // A bin narrower than the note's width is needed for the low tones.
                        if (hz < 200.0 && order < 12)
                            continue;

                        ColumnStore store;
                        analyse (store, makeSettings (order, window, sharp), 1.0, [hz] (int n)
                                 { return std::sin (juce::MathConstants<double>::twoPi * hz * n / testRate); });

                        const auto name = juce::String (hz) + " Hz, FFT " + juce::String (1 << order)
                                        + (window == params::Window::Hann ? " Hann" : " Blackman") + (sharp ? " sharp" : "");

                        check (store.count() > 100, name + ": columns made");
                        const auto peak = loudestRow (store, store.count() - 2);
                        const auto foundHz = grid.rowToHz (peak.row);
                        const auto cents = 1200.0 * std::abs (std::log2 (foundHz / hz));

                        // Plain mode with a bin between rows loses at most the window's scalloping (1.4 dB for Hann).
                        check (peak.db > -2.0f && peak.db < 1.0f, name + ": full-scale sine read " + juce::String (peak.db, 2) + " dB");
                        // Plain mode knows a tone's pitch to about half a bin; SHARP to within a row or so.
                        const auto halfBin = testRate / (double) (1 << order) * 0.5;
                        check (sharp ? cents < 40.0 : std::abs (foundHz - hz) < halfBin + (grid.rowToHz (peak.row + 1) - foundHz), name + ": peak at " + juce::String (foundHz, 1) + " Hz");
                    }
    }

    void testSharpIsSharper()
    {
        const auto toneRows = [] (bool sharp)
        {
            ColumnStore store;
            analyse (store, makeSettings (12, params::Window::Hann, sharp), 0.5, [] (int n)
                     { return std::sin (juce::MathConstants<double>::twoPi * 1003.7 * n / testRate); });

            const auto peak = loudestRow (store, store.count() - 2);
            const auto* cells = store.column (store.count() - 2);
            auto rows = 0;
            for (int r = 0; r < ColumnStore::numRows; ++r)
                if (level::toDb ((float) cells[r]) > peak.db - 12.0f)
                    ++rows;
            return rows;
        };

        const auto plain = toneRows (false), sharp = toneRows (true);
        std::cout << "tone within 12 dB of its peak: " << plain << " rows plain, " << sharp << " rows sharp" << std::endl;
        check (sharp * 3 < plain, "SHARP narrows a tone (" + juce::String (plain) + " rows to " + juce::String (sharp) + ")");

        // A click at a known time: count how many columns light up at 5 kHz.
        const auto clickColumns = [] (bool sharp, int& loudest)
        {
            ColumnStore store;
            const auto clickAt = (int) (0.5 * testRate);
            analyse (store, makeSettings (12, params::Window::Hann, sharp), 1.0, [clickAt] (int n)
                     { return n == clickAt ? 1.0 : 0.0; });

            const RowGrid grid (testRate);
            const auto row = juce::roundToInt (grid.hzToRow (5000.0));
            auto best = -200.0f;
            for (uint64_t c = 0; c < store.count(); ++c)
                for (int r = row - 3; r <= row + 3; ++r)
                    if (const auto db = level::toDb ((float) store.column (c)[r]); db > best)
                    {
                        best = db;
                        loudest = (int) c;
                    }

            auto lit = 0;
            for (uint64_t c = 0; c < store.count(); ++c)
            {
                auto columnBest = -200.0f;
                for (int r = row - 3; r <= row + 3; ++r)
                    columnBest = juce::jmax (columnBest, level::toDb ((float) store.column (c)[r]));
                if (columnBest > best - 12.0f)
                    ++lit;
            }
            return lit;
        };

        int plainAt = 0, sharpAt = 0;
        const auto plainLit = clickColumns (false, plainAt);
        const auto sharpLit = clickColumns (true, sharpAt);
        std::cout << "click within 12 dB of its peak: " << plainLit << " columns plain, " << sharpLit << " columns sharp" << std::endl;
        check (sharpLit * 3 < plainLit, "SHARP narrows a click (" + juce::String (plainLit) + " columns to " + juce::String (sharpLit) + ")");

        // Column c is centred on sample (c + 1) * hop - fftSize / 2.
        const auto expected = (0.5 * testRate + 2048.0) / 128.0 - 1.0;
        check (std::abs ((double) sharpAt - expected) <= 2.0,
               "SHARP puts a click at the right time: column " + juce::String (sharpAt) + ", expected " + juce::String (expected, 1));
        check (std::abs ((double) plainAt - expected) <= 2.0,
               "plain mode centres a click on its time: column " + juce::String (plainAt) + ", expected " + juce::String (expected, 1));
    }

    void testSilenceAndRates()
    {
        ColumnStore silent;
        analyse (silent, makeSettings (12, params::Window::Hann, false), 0.5, [] (int) { return 0.0; });
        auto anything = false;
        for (uint64_t c = 0; c < silent.count(); ++c)
            for (int r = 0; r < ColumnStore::numRows; ++r)
                anything = anything || silent.column (c)[r] != 0;
        check (! anything, "digital silence stores nothing");

        for (const auto rate : { 44100.0, 96000.0, 192000.0 })
        {
            ColumnStore store;
            analyse (store, makeSettings (12, params::Window::Hann, false), 1.0, [rate] (int n)
                     { return std::sin (juce::MathConstants<double>::twoPi * 3000.0 * n / rate); }, rate);
            check (std::abs (store.columnRate() - ColumnStore::columnsPerSecond) < 2.0,
                   "column rate holds at " + juce::String (rate) + " Hz: " + juce::String (store.columnRate()));
            const RowGrid grid (rate);
            const auto peak = loudestRow (store, store.count() - 2);
            check (std::abs (grid.rowToHz (peak.row) - 3000.0) < 40.0,
                   "3 kHz found at " + juce::String (rate) + " Hz sample rate: " + juce::String (grid.rowToHz (peak.row)));
        }
    }

    void testSettingsChangesMidStream()
    {
        ColumnStore store;
        SpectrumAnalyser analyser (store);
        analyser.prepare (testRate);

        std::vector<float> block (777);
        juce::Random random (42);
        uint64_t lastCount = 0;
        for (int i = 0; i < 400; ++i)
        {
            for (auto& s : block)
                s = random.nextFloat() * 0.5f - 0.25f;
            if (i % 13 == 0)
                analyser.configure (makeSettings (9 + random.nextInt (6), random.nextBool() ? params::Window::Hann : params::Window::BlackmanHarris,
                                                  random.nextBool()));
            analyser.push (block.data(), (int) block.size());
            check (store.count() >= lastCount, "published count never goes back");
            lastCount = store.count();
        }
        check (store.count() > 1000, "columns keep coming through setting changes: " + juce::String ((juce::int64) store.count()));

        // Past the capacity, on to a wrap of the store.
        analyser.configure (makeSettings (9, params::Window::Hann, true));
        for (int i = 0; i < 6000; ++i)
        {
            for (auto& s : block)
                s = random.nextFloat() * 0.5f - 0.25f;
            analyser.push (block.data(), (int) block.size());
        }
        check (store.count() > (uint64_t) ColumnStore::capacity, "the store wraps");
        check (store.oldestReadable() + ColumnStore::capacity > store.count(), "the reader stays out of the slots being written");
    }

    void testFreeze()
    {
        ColumnStore store;
        SpectrumAnalyser analyser (store);
        analyser.prepare (testRate);
        analyser.configure (makeSettings (10, params::Window::Hann, true));

        std::vector<float> block (512, 0.1f);
        for (int i = 0; i < 100; ++i)
            analyser.push (block.data(), 512);
        analyser.setFrozen (true);
        const auto frozenAt = store.count();
        for (int i = 0; i < 100; ++i)
            analyser.push (block.data(), 512);
        check (store.count() == frozenAt, "no new columns while frozen");
        analyser.setFrozen (false);
        for (int i = 0; i < 100; ++i)
            analyser.push (block.data(), 512);
        check (store.count() > frozenAt, "columns resume after freeze");
    }

    void testScaleRoundTrips()
    {
        for (const auto scale : { params::Scale::Log, params::Scale::Mel, params::Scale::Erb, params::Scale::Linear })
            for (const auto hz : { 10.0, 100.0, 1000.0, 20000.0 })
                check (std::abs (warp::inverse (scale, warp::forward (scale, hz)) - hz) < hz * 1.0e-6, "scale round trip");

        const RowGrid grid (testRate);
        check (std::abs (grid.rowToHz (grid.hzToRow (440.0)) - 440.0) < 0.01, "row grid round trip");
        check (std::abs (grid.rowToHz (ColumnStore::numRows - 1) - 24000.0) < 0.5, "last row is Nyquist");
        check (grid.hzToRow (40.0) - grid.hzToRow (20.0) > 60.0, "low octave has enough rows");
    }

    void testProcessorPassesAudioThrough()
    {
        SpectrogramProcessor processor;
        processor.setRateAndBufferSizeDetails (testRate, 512);
        processor.prepareToPlay (testRate, 512);

        juce::AudioBuffer<float> buffer (2, 512), copy (2, 512);
        juce::Random random (1);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                buffer.setSample (c, i, random.nextFloat() - 0.5f);
        copy.makeCopyOf (buffer);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        auto same = true;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                same = same && juce::exactlyEqual (buffer.getSample (c, i), copy.getSample (c, i));
        check (same, "audio passes through untouched");
        check (! processor.tap.isActive(), "nothing is tapped with no editor");
        check (processor.tap.numReady() == 0, "no samples queued with no editor");

        // State round trip.
        processor.state.getParameter (params::fftSize)->setValueNotifyingHost (1.0f);
        processor.state.getParameter (params::freeze)->setValueNotifyingHost (1.0f);
        juce::MemoryBlock saved;
        processor.getStateInformation (saved);

        SpectrogramProcessor other;
        other.setStateInformation (saved.getData(), (int) saved.getSize());
        check (juce::exactlyEqual (other.state.getRawParameterValue (params::fftSize)->load(), 5.0f), "state restores the FFT size");
        check (other.state.getRawParameterValue (params::freeze)->load() < 0.5f, "a restored session isn't frozen");
    }

    //==============================================================================

    /** A little piece to look at: sweep, chord, kick, hats, a snare and a vocal-ish glide at 120 BPM. */
    struct TestPiece
    {
        double sweepPhase = 0.0, glidePhase = 0.0;
        juce::Random noise { 7 };

        std::pair<float, float> next (int n, double rate)
        {
            const auto t = n / rate;
            const auto beat = t * 2.0;
            const auto tau = juce::MathConstants<double>::twoPi;
            const auto beatPos = beat - std::floor (beat);
            const auto beatIndex = (int) std::floor (beat);
            const auto beatTime = beatPos / 2.0;
            const auto eighthPos = beat * 2.0 - std::floor (beat * 2.0);
            const auto eighthTime = eighthPos / 4.0;

            auto out = 0.0;

            // Kick on every beat: pitch falling to 50 Hz.
            const auto kickHz = 50.0 + 200.0 * std::exp (-beatTime * 30.0);
            kickPhase += tau * kickHz / rate;
            out += 0.55 * std::sin (kickPhase) * std::exp (-beatTime * 8.0);

            // Snare on the backbeat.
            if (beatIndex % 2 == 1)
                out += (0.3 * (noise.nextDouble() * 2.0 - 1.0) + 0.2 * std::sin (tau * 190.0 * t)) * std::exp (-beatTime * 18.0);

            // Hats on eighths, high-passed by differencing the noise.
            const auto white = noise.nextDouble() * 2.0 - 1.0;
            out += 0.18 * (white - lastWhite) * std::exp (-eighthTime * 45.0);
            lastWhite = white;

            // A chord with overtones, changing each bar.
            static constexpr double roots[] { 220.0, 174.61, 261.63, 196.0 };
            const auto root = roots[((int) (beat / 4.0)) % 4];
            for (const auto ratio : { 1.0, 1.2, 1.5 })
                for (int h = 1; h <= 6; ++h)
                    out += 0.035 / h * std::sin (tau * root * ratio * h * t);

            // A slow sweep up the whole range, every 8 bars... and a glide with vibrato.
            const auto sweep = std::fmod (t, 8.0) / 8.0;
            sweepPhase += tau * 40.0 * std::pow (400.0, sweep) / rate;
            out += 0.03 * std::sin (sweepPhase);

            const auto glideHz = 900.0 * std::pow (2.0, std::sin (tau * 0.25 * t)) + 15.0 * std::sin (tau * 5.5 * t);
            glidePhase += tau * glideHz / rate;
            out += 0.07 * std::sin (glidePhase);

            const auto pan = 0.5 + 0.3 * std::sin (tau * 0.5 * t);
            return { (float) (out * (1.3 - pan)), (float) (out * (0.7 + pan)) };
        }

        double kickPhase = 0.0, lastWhite = 0.0;
    };

    struct FakeHost : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (120.0);
            info.setTimeSignature (TimeSignature { 4, 4 });
            info.setPpqPosition (seconds * 2.0);
            info.setIsPlaying (playing);
            return info;
        }
        double seconds = 0.0;
        bool playing = true;
    };

    void testEditorReopenFollowsHost()
    {
        SpectrogramProcessor processor;
        processor.setRateAndBufferSizeDetails (testRate, 512);
        processor.prepareToPlay (testRate, 512);
        FakeHost host;
        processor.setPlayHead (&host);

        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();
        juce::MidiBuffer midi;
        auto samples = 0;

        const auto play = [&] (int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                host.seconds = samples / testRate;
                processor.processBlock (buffer, midi);
                samples += 512;
                juce::Thread::sleep (1);
            }
        };

        for (int open = 0; open < 3; ++open)
        {
            std::unique_ptr<juce::AudioProcessorEditor> base (processor.createEditorAndMakeActive());
            auto* editor = dynamic_cast<SpectrogramEditor*> (base.get());

            play (200);
            while (processor.tap.numReady() > 0)
                juce::Thread::sleep (1);
            juce::Thread::sleep (30);

            const auto& store = editor->getStore();
            check (store.count() > 10, "columns made on open " + juce::String (open));

            if (store.count() > 10)
            {
                const auto ppq = store.columnPpq (store.count() - 1);
                const auto expected = (samples - 2048) / testRate * 2.0;
                check (std::isfinite (ppq) && std::abs (ppq - expected) < 0.05,
                       "host position on open " + juce::String (open) + ": " + juce::String (ppq, 3) + ", expected " + juce::String (expected, 3));
            }

            processor.editorBeingDeleted (base.get());
            base.reset();
            check (! processor.tap.isActive(), "closing the editor stops the tap");
            play (50);   // played with the editor shut
        }
    }

    void testWindowSizes()
    {
        SpectrogramProcessor processor;
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
        check (editor->getWidth() == 1160 && editor->getHeight() == 660,
               "a new editor opens at the default size: " + editor->getBounds().toString());

        for (const auto width : { 560, 700, 900, 1100, 1160, 2400 })
        {
            editor->setSize (width, 500);
            const auto name = " at width " + juce::String (width);
            std::vector<juce::Rectangle<int>> controls;
            auto view = juce::Rectangle<int>();
            for (auto* child : editor->getChildren())
            {
                if (dynamic_cast<ui::SpectrogramView*> (child) != nullptr)
                    view = child->getBounds();
                else if (dynamic_cast<juce::ComboBox*> (child) != nullptr || dynamic_cast<juce::TextButton*> (child) != nullptr)
                    controls.push_back (child->getBounds());
            }

            check (controls.size() == 14, "all the controls are there" + name);
            check (view.getWidth() == width && view.getBottom() == 500 && view.getHeight() > 100, "the picture fills what's left" + name);
            for (size_t i = 0; i < controls.size(); ++i)
            {
                check (controls[i].getRight() <= width && controls[i].getBottom() <= view.getY(), "a control stays in the header" + name);
                for (size_t j = i + 1; j < controls.size(); ++j)
                    check (! controls[i].intersects (controls[j]), "controls don't overlap" + name);
            }
        }

        editor->setSize (1000, 500);
        processor.editorBeingDeleted (editor.get());
        editor.reset();
        editor.reset (processor.createEditorAndMakeActive());
        check (editor->getWidth() == 1000 && editor->getHeight() == 500, "reopening keeps the size: " + editor->getBounds().toString());
        processor.editorBeingDeleted (editor.get());
    }

    void testFreezeResetAndTransport()
    {
        SpectrogramProcessor processor;
        processor.setRateAndBufferSizeDetails (testRate, 512);
        processor.prepareToPlay (testRate, 512);
        FakeHost host;
        processor.setPlayHead (&host);

        std::unique_ptr<juce::AudioProcessorEditor> base (processor.createEditorAndMakeActive());
        auto* editor = dynamic_cast<SpectrogramEditor*> (base.get());
        auto& view = editor->getView();
        const auto& store = editor->getStore();

        juce::AudioBuffer<float> buffer (2, 512);
        for (int i = 0; i < 512; ++i)
            buffer.setSample (0, i, 0.1f), buffer.setSample (1, i, 0.1f);
        juce::MidiBuffer midi;

        const auto play = [&]
        {
            for (int b = 0; b < 100; ++b)
            {
                processor.processBlock (buffer, midi);
                juce::Thread::sleep (1);
                view.tick();
            }
            while (processor.tap.numReady() > 0)
                juce::Thread::sleep (1);
            juce::Thread::sleep (30);
            view.tick();
        };
        const auto isFrozen = [&] { return processor.state.getRawParameterValue (params::freeze)->load() > 0.5f; };
        const juce::KeyPress space (juce::KeyPress::spaceKey);

        // Space holds exactly what's on screen.
        play();
        check (store.count() > 10 && view.getNewestShownColumn() > 0, "the picture runs");
        check (editor->keyPressed (space) && isFrozen(), "space freezes");
        const auto shown = view.getNewestShownColumn();
        play();
        check (view.getNewestShownColumn() == shown, "a freeze holds what's on screen");
        check (editor->keyPressed (space) && ! isFrozen(), "space lets go");
        play();
        check (view.getNewestShownColumn() > shown, "the picture carries on");
        check (! editor->keyPressed (juce::KeyPress ('a')), "other keys are left alone");

        // The transport: the changes count, not the state.
        editor->followTransport();
        check (! isFrozen(), "already playing: still live");
        host.playing = false;
        processor.processBlock (buffer, midi);
        editor->followTransport();
        check (isFrozen(), "stopping freezes");
        host.playing = true;
        processor.processBlock (buffer, midi);
        editor->followTransport();
        check (! isFrozen(), "starting lets go");

        host.playing = false;
        processor.processBlock (buffer, midi);
        editor->followTransport();
        editor->keyPressed (space);
        check (! isFrozen(), "you can let go while stopped");
        editor->followTransport();
        check (! isFrozen(), "and it stays live while stopped");

        editor->keyPressed (space);
        host.playing = true;
        processor.processBlock (buffer, midi);
        editor->followTransport();
        check (isFrozen(), "a freeze of your own survives starting");
        host.playing = false;
        processor.processBlock (buffer, midi);
        editor->followTransport();

        // Reset empties the picture and the cursor waits at the start until play.
        if (auto* wipe = processor.state.getParameter (params::mode))
            wipe->setValueNotifyingHost (wipe->convertTo0to1 ((float) params::Mode::Wipe));
        view.tick();
        check (isFrozen() && store.count() > 10 && view.getCursorPixel() > 0, "something on screen before the reset");
        editor->resetPicture();
        check (isFrozen(), "reset while stopped holds");
        for (int i = 0; i < 500 && store.count() > 0; ++i)
            juce::Thread::sleep (1);
        check (store.count() == 0, "reset empties the history");
        view.tick();
        check (view.getNewestShownColumn() == -1, "reset empties the picture");
        check (view.getCursorPixel() == 0, "the cursor goes back to the start");
        play();
        check (store.count() == 0 && view.getCursorPixel() == 0, "the cursor stays there while audio comes in, until play");
        editor->followTransport();
        check (isFrozen(), "and still does with the transport stopped");

        host.playing = true;
        processor.processBlock (buffer, midi);
        editor->followTransport();
        check (! isFrozen(), "play lets go");
        play();
        check (view.getNewestShownColumn() > 0 && view.getCursorPixel() > 0, "the picture starts again after a reset");

        // With the transport running there's nothing to wait for.
        editor->resetPicture();
        check (! isFrozen(), "reset while playing stays live");
        play();
        check (view.getNewestShownColumn() > 0, "and carries straight on");

        // Space is the play button where there's no transport.
        processor.tap.hostPlaying.store (-1);
        processor.setPlayHead (nullptr);
        editor->resetPicture();
        check (isFrozen(), "reset with no transport holds");
        check (editor->keyPressed (space) && ! isFrozen(), "space lets go after a reset");

        processor.editorBeingDeleted (base.get());
        base.reset();
        processor.setPlayHead (nullptr);
    }

    void testMouseGestures()
    {
        SpectrogramProcessor processor;
        processor.setRateAndBufferSizeDetails (testRate, 512);
        processor.prepareToPlay (testRate, 512);

        std::unique_ptr<juce::AudioProcessorEditor> base (processor.createEditorAndMakeActive());
        auto* editor = dynamic_cast<SpectrogramEditor*> (base.get());
        auto& view = editor->getView();
        view.catchUp();

        const auto value = [&processor] (const juce::String& id) { return processor.state.getRawParameterValue (id)->load(); };
        const auto event = [&view] (int x, int y, int downX, int downY, int clicks = 1)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float> ((float) x, (float) y),
                                     juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &view, &view, now,
                                     juce::Point<float> ((float) downX, (float) downY), now, clicks, x != downX || y != downY);
        };
        const auto drag = [&] (int x, int y0, int y1)
        {
            view.mouseDown (event (x, y0, x, y0));
            view.mouseDrag (event (x, y1, x, y0));
            view.mouseUp (event (x, y1, x, y0));
            view.catchUp();
        };

        const auto barX = view.getWidth() - 40;
        const auto height = view.getHeight() - 22;   // the colour bar stops at the time axis
        const auto dbY = [height] (float db) { return juce::roundToInt (juce::jmap (db, 6.0f, -120.0f, 10.0f, (float) height - 10.0f)); };

        drag (barX, dbY (-90.0f), dbY (-60.0f));
        check (std::abs (value (params::floorDb) + 60.0f) < 1.5f, "dragging the floor handle: " + juce::String (value (params::floorDb)));
        check (std::abs (value (params::ceilDb)) < 0.01f, "dragging the floor leaves the ceiling alone");

        drag (barX, dbY (0.0f), dbY (-20.0f));
        check (std::abs (value (params::ceilDb) + 20.0f) < 1.5f, "dragging the ceiling handle: " + juce::String (value (params::ceilDb)));

        drag (barX, dbY (-40.0f), dbY (-50.0f));
        check (std::abs (value (params::floorDb) + 70.0f) < 2.0f && std::abs (value (params::ceilDb) + 30.0f) < 2.0f,
               "dragging between the handles moves both");

        drag (barX, dbY (value (params::ceilDb)), dbY (-110.0f));
        check (value (params::ceilDb) - value (params::floorDb) >= params::minDbSpan - 0.2f, "the handles can't cross");

        view.mouseDoubleClick (event (barX, dbY (-40.0f), barX, dbY (-40.0f), 2));
        view.catchUp();
        check (std::abs (value (params::floorDb) - params::defaultFloor) < 0.06f && std::abs (value (params::ceilDb) - params::defaultCeil) < 0.06f,
               "double click on the bar resets the range");

        const auto plotX = view.getWidth() / 2, plotMid = height / 2;
        const auto ratio = [&value] { return value (params::freqHi) / value (params::freqLo); };

        const auto before = ratio();
        juce::MouseWheelDetails wheel {};
        wheel.deltaY = 0.5f;
        view.mouseWheelMove (event (plotX, plotMid, plotX, plotMid), wheel);
        view.catchUp();
        check (ratio() < before * 0.5f, "wheel up zooms in on frequency");

        const auto zoomedLo = value (params::freqLo), zoomedHi = value (params::freqHi);
        drag (plotX, plotMid, plotMid + 60);
        check (value (params::freqLo) > zoomedLo && value (params::freqHi) > zoomedHi, "dragging down shows higher frequencies");
        check (std::abs (value (params::freqHi) / value (params::freqLo) - zoomedHi / zoomedLo) < 0.1f, "panning keeps the zoom");

        for (int i = 0; i < 30; ++i)
        {
            view.mouseWheelMove (event (plotX, plotMid, plotX, plotMid), wheel);
            view.catchUp();
        }
        check (ratio() >= params::minFreqRatio * 0.99f, "zoom in stops at the limit: " + juce::String (ratio()));

        wheel.deltaY = -1.0f;
        for (int i = 0; i < 30; ++i)
        {
            view.mouseWheelMove (event (plotX, plotMid, plotX, plotMid), wheel);
            view.catchUp();
        }
        check (value (params::freqHi) <= 24000.5f && value (params::freqLo) >= 9.99f, "zoom out stops at the whole range");

        view.mouseDoubleClick (event (plotX, plotMid, plotX, plotMid, 2));
        view.catchUp();
        check (std::abs (value (params::freqLo) - params::defaultLo) < 0.01f && std::abs (value (params::freqHi) - params::defaultHi) < 0.5f,
               "double click on the picture resets the zoom");

        processor.editorBeingDeleted (base.get());
        base.reset();
    }

    int snapshot (const juce::File& target, const juce::StringArray& options)
    {
        SpectrogramProcessor processor;
        processor.setRateAndBufferSizeDetails (testRate, 512);
        processor.prepareToPlay (testRate, 512);

        FakeHost host;
        processor.setPlayHead (&host);

        auto seconds = 9.0;
        int width = 1160, height = 660;
        juce::Point<int> readout { -1, -1 };

        for (const auto& option : options)
        {
            const auto key = option.upToFirstOccurrenceOf ("=", false, false);
            const auto value = option.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
            if (key == "seconds")      seconds = value;
            else if (key == "width")   width = (int) value;
            else if (key == "height")  height = (int) value;
            else if (key == "readoutX") readout.x = (int) value;
            else if (key == "readoutY") readout.y = (int) value;
            else if (auto* p = processor.state.getParameter (key))
                p->setValueNotifyingHost (p->convertTo0to1 (value));
            else
                std::cout << "unknown option " << key << std::endl;
        }

        std::unique_ptr<juce::AudioProcessorEditor> base (processor.createEditorAndMakeActive());
        auto* editor = dynamic_cast<SpectrogramEditor*> (base.get());
        editor->setSize (width, height);
        editor->getView().setRenderScale (2.0f);

        TestPiece piece;
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        const auto total = (int) (seconds * testRate);
        for (int n = 0; n < total; n += 512)
        {
            host.seconds = n / testRate;
            for (int i = 0; i < 512; ++i)
            {
                const auto [l, r] = piece.next (n + i, testRate);
                buffer.setSample (0, i, l);
                buffer.setSample (1, i, r);
            }
            processor.processBlock (buffer, midi);

            while (processor.tap.numReady() > 1 << 16)   // the analysis runs on its own thread: keep the FIFO from filling
                juce::Thread::sleep (1);
        }

        while (processor.tap.numReady() > 0)
            juce::Thread::sleep (2);
        juce::Thread::sleep (100);

        editor->getView().catchUp();
        if (readout.x >= 0)
            editor->getView().showReadoutAt (readout);

        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        target.deleteFile();
        juce::FileOutputStream out (target);
        juce::PNGImageFormat png;
        const auto ok = out.openedOk() && png.writeImageToStream (image, out);
        std::cout << (ok ? "wrote " : "failed ") << target.getFullPathName() << " ("
                  << (juce::int64) editor->getStore().count() << " columns)" << std::endl;

        processor.editorBeingDeleted (base.get());
        base.reset();
        return ok ? 0 : 1;
    }

    int bench()
    {
        juce::Random random (3);
        std::vector<float> noise ((size_t) (testRate * 2.0));
        for (auto& s : noise)
            s = random.nextFloat() - 0.5f;

        for (const auto sharp : { false, true })
            for (const auto order : { 9, 10, 11, 12, 13, 14 })
            {
                ColumnStore store;
                SpectrumAnalyser analyser (store);
                analyser.prepare (testRate);
                analyser.configure (makeSettings (order, params::Window::Hann, sharp));

                const auto start = juce::Time::getMillisecondCounterHiRes();
                for (size_t i = 0; i + 512 <= noise.size(); i += 512)
                    analyser.push (noise.data() + i, 512);
                const auto ms = juce::Time::getMillisecondCounterHiRes() - start;

                std::cout << "FFT " << (1 << order) << (sharp ? " sharp" : " plain") << ": "
                          << juce::String (ms / 2000.0 * 100.0, 1) << " % of one core" << std::endl;
            }
        return 0;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;

    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (argv[i]);

    if (args[0] == "snapshot" && args.size() >= 2)
    {
        juce::StringArray options (args);
        options.removeRange (0, 2);
        return snapshot (juce::File::getCurrentWorkingDirectory().getChildFile (args[1]), options);
    }

    if (args[0] == "bench")
        return bench();

    testScaleRoundTrips();
    testSineLevelAndPitch();
    testSharpIsSharper();
    testSilenceAndRates();
    testSettingsChangesMidStream();
    testFreeze();
    testProcessorPassesAudioThrough();
    testEditorReopenFollowsHost();
    testMouseGestures();
    testWindowSizes();
    testFreezeResetAndTransport();

    std::cout << checks << " checks, " << failures << " failures" << std::endl;
    return failures == 0 ? 0 : 1;
}
