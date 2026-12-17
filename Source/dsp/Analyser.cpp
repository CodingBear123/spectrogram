#include "Analyser.h"

namespace mangroove::spectro
{

namespace
{
    constexpr float minPower = 1.0e-12f;   // -120 dB
    constexpr int quartersPerBin = 4;

    float powerToDb (float p) noexcept
    {
        return p > minPower ? 10.0f * std::log10 (p) : -130.0f;
    }

    int hopForRate (double sampleRate) noexcept
    {
        return juce::jmax (1, (int) std::lround (sampleRate / ColumnStore::columnsPerSecond));
    }
}

SpectrumAnalyser::SpectrumAnalyser (ColumnStore& s, std::function<double (uint64_t)> ppq)
    : store (s), ppqAt (std::move (ppq))
{
    ring.assign (1 << 15, 0.0f);
    prepare (48000.0);
}

void SpectrumAnalyser::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    grid = RowGrid (sampleRate);
    hop = hopForRate (sampleRate);
    store.restart (sampleRate, hop);
    nextColumn = nextToPublish = 0;
    sinceFrame = 0;
    std::fill (ring.begin(), ring.end(), 0.0f);

    const auto current = settings;
    settings.fftOrder = 0;   // force the rebuild
    configure (current);
}

void SpectrumAnalyser::configure (const Settings& next)
{
    if (next == settings)
        return;

    flushPending();
    settings = next;
    fftSize = 1 << settings.fftOrder;
    fft = std::make_unique<juce::dsp::FFT> (settings.fftOrder);

    frame.assign ((size_t) fftSize * 2, 0.0f);
    frameTime.assign ((size_t) fftSize * 2, 0.0f);
    frameDeriv.assign ((size_t) fftSize * 2, 0.0f);
    power.assign ((size_t) fftSize / 2 + 1, 0.0f);
    binDb.assign ((size_t) fftSize / 2 + 1, 0.0f);

    buildWindow();
    buildRowMaps();

    reach = settings.sharp ? (fftSize / 2) / hop + 1 : 0;
    pendingColumns = settings.sharp ? reach * 2 + 2 : 1;
    pending.assign (settings.sharp ? (size_t) pendingColumns * ColumnStore::numRows : 0u, 0.0f);
}

void SpectrumAnalyser::buildWindow()
{
    const auto n = (size_t) fftSize;
    win.resize (n);
    winTime.resize (n);
    winDeriv.resize (n);

    const auto tau = juce::MathConstants<double>::twoPi;
    for (size_t i = 0; i < n; ++i)
    {
        const auto phase = tau * (double) i / (double) n;   // periodic: right for a spectrum, and the centre is sample n/2
        win[i] = settings.window == params::Window::Hann
                     ? (float) (0.5 - 0.5 * std::cos (phase))
                     : (float) (0.35875 - 0.48829 * std::cos (phase) + 0.14128 * std::cos (2.0 * phase)
                                - 0.01168 * std::cos (3.0 * phase));
    }

    double sum = 0.0, sumSquares = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        sum += win[i];
        sumSquares += win[i] * win[i];
        winTime[i] = win[i] * ((float) i - (float) n * 0.5f);
        winDeriv[i] = (win[(i + 1) % n] - win[(i + n - 1) % n]) * 0.5f;
    }

    // A full-scale sine reads 0 dB, whatever the window and size.
    powerNorm = (float) juce::square (2.0 / sum);

    // SHARP sums the whole main lobe into one row, so take the lobe's total back out.
    enbw = (float) ((double) n * sumSquares / (sum * sum));
}

void SpectrumAnalyser::buildRowMaps()
{
    const auto binHz = sampleRate / (double) fftSize;
    const auto lastBin = fftSize / 2;

    rowMaps.resize ((size_t) ColumnStore::numRows);
    lastInterpolatedBin = -1;

    for (int r = 0; r < ColumnStore::numRows; ++r)
    {
        auto& m = rowMaps[(size_t) r];
        const auto loBin = grid.rowToHz ((double) r - 0.5) / binHz;
        const auto hiBin = grid.rowToHz ((double) r + 0.5) / binHz;

        m.interpolate = (hiBin - loBin) <= 1.0;
        if (m.interpolate)
        {
            const auto centre = juce::jlimit (0.0, (double) lastBin - 1.0e-6, grid.rowToHz ((double) r) / binHz);
            m.lo = (int) centre;
            m.frac = (float) (centre - m.lo);
            m.hi = m.lo + 1;
            lastInterpolatedBin = juce::jmax (lastInterpolatedBin, juce::jmin (m.hi + 1, lastBin));
        }
        else
        {
            m.lo = juce::jlimit (0, lastBin, (int) std::ceil (loBin));
            m.hi = juce::jlimit (m.lo, lastBin, (int) std::floor (hiBin));
        }
    }

    binToRow.resize ((size_t) (lastBin * quartersPerBin + 2));
    for (size_t i = 0; i < binToRow.size(); ++i)
        binToRow[i] = (float) grid.hzToRow ((double) i / quartersPerBin * binHz);
}

void SpectrumAnalyser::setFrozen (bool shouldFreeze)
{
    if (shouldFreeze == frozen)
        return;

    frozen = shouldFreeze;
    if (frozen)
        flushPending();
}

void SpectrumAnalyser::push (const float* samples, int numSamples)
{
    const auto mask = ring.size() - 1;
    for (int i = 0; i < numSamples; ++i)
    {
        ring[ringPos] = samples[i];
        ringPos = (ringPos + 1) & mask;
        ++streamPos;

        if (++sinceFrame >= hop)
        {
            sinceFrame = 0;
            if (! frozen)
                makeFrame();
        }
    }
}

void SpectrumAnalyser::makeFrame()
{
    const auto mask = ring.size() - 1;
    const auto n = (size_t) fftSize;
    auto read = (ringPos + ring.size() - n) & mask;

    for (size_t i = 0; i < n; ++i)
    {
        const auto s = ring[read];
        read = (read + 1) & mask;
        frame[i] = s * win[i];
        if (settings.sharp)
        {
            frameTime[i] = s * winTime[i];
            frameDeriv[i] = s * winDeriv[i];
        }
    }

    const auto column = nextColumn++;
    store.setColumnPpq (column, ppqAt ? ppqAt (streamPos - juce::jmin (streamPos, (uint64_t) n / 2))
                                      : std::numeric_limits<double>::quiet_NaN());

    fft->performRealOnlyForwardTransform (frame.data(), true);

    if (settings.sharp)
    {
        fft->performRealOnlyForwardTransform (frameTime.data(), true);
        fft->performRealOnlyForwardTransform (frameDeriv.data(), true);
        sharpFrame();
        publishFinishedColumns();
    }
    else
    {
        plainFrame (store.columnForWriting (column));
        if (column == nextToPublish)
        {
            store.publish (column);
            nextToPublish = column + 1;
        }
    }
}

void SpectrumAnalyser::plainFrame (uint8_t* column)
{
    const auto bins = fftSize / 2;
    for (int k = 0; k <= bins; ++k)
        power[(size_t) k] = (juce::square (frame[(size_t) k * 2]) + juce::square (frame[(size_t) k * 2 + 1])) * powerNorm;

    // Only the low bins that rows interpolate between need a log of their own.
    for (int k = 0; k <= lastInterpolatedBin && k <= bins; ++k)
        binDb[(size_t) k] = powerToDb (power[(size_t) k]);

    for (int r = 0; r < ColumnStore::numRows; ++r)
    {
        const auto& m = rowMaps[(size_t) r];
        float db;
        if (m.interpolate)
        {
            // A curve through the bins (Catmull-Rom), so low partials stay smooth and peak where they really are
            // rather than on a bin. Rows here are finer than the FFT, so a straight line would show as diamonds.
            // The outer two are limited so a cliff next to a partial (a Hann window's lobe ends dead) can't overshoot.
            const auto y1 = binDb[(size_t) m.lo], y2 = binDb[(size_t) m.hi];
            const auto y0 = juce::jmax (binDb[(size_t) juce::jmax (m.lo - 1, 0)], y1 - 24.0f);
            const auto y3 = juce::jmax (binDb[(size_t) juce::jmin (m.hi + 1, bins)], y2 - 24.0f);
            const auto t = m.frac;
            db = y1 + 0.5f * t * ((y2 - y0) + t * ((2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3) + t * (3.0f * (y1 - y2) + y3 - y0)));
        }
        else
        {
            auto peak = 0.0f;
            for (int k = m.lo; k <= m.hi; ++k)
                peak = juce::jmax (peak, power[(size_t) k]);
            db = powerToDb (peak);
        }
        column[r] = level::fromDb (db);
    }
}

float* SpectrumAnalyser::pendingColumn (uint64_t column) noexcept
{
    return pending.data() + (size_t) (column % (uint64_t) pendingColumns) * ColumnStore::numRows;
}

void SpectrumAnalyser::sharpFrame()
{
    const auto current = nextColumn - 1;
    const auto bins = fftSize / 2;
    const auto toBins = (float) fftSize / juce::MathConstants<float>::twoPi;
    const auto hopF = (float) hop;
    const auto lastQuarter = (float) (binToRow.size() - 1);

    for (int k = 1; k < bins; ++k)
    {
        const auto re = frame[(size_t) k * 2], im = frame[(size_t) k * 2 + 1];
        const auto mag2 = re * re + im * im;
        const auto p = mag2 * powerNorm;
        if (p < minPower)
            continue;

        const auto tr = frameTime[(size_t) k * 2], ti = frameTime[(size_t) k * 2 + 1];
        const auto dr = frameDeriv[(size_t) k * 2], di = frameDeriv[(size_t) k * 2 + 1];

        const auto timeOffset = (tr * re + ti * im) / mag2;                 // samples from the frame's centre
        const auto binPosition = (float) k - (di * re - dr * im) / mag2 * toBins;

        if (binPosition < 0.0f || binPosition > (float) bins)
            continue;

        const auto q = juce::jmin (binPosition * quartersPerBin, lastQuarter - 1.0f);
        const auto qi = (size_t) q;
        const auto rowF = binToRow[qi] + (binToRow[qi + 1] - binToRow[qi]) * (q - (float) qi);
        const auto row = (int) (rowF + 0.5f);
        if (row < 0 || row >= ColumnStore::numRows)
            continue;

        const auto move = juce::jlimit (-reach, reach, (int) std::lround (timeOffset / hopF));
        if (move < 0 && (uint64_t) -move > current)
            continue;

        const auto target = current + (uint64_t) (int64_t) move;
        if (target < nextToPublish)
            continue;

        pendingColumn (target)[row] += p;
    }
}

void SpectrumAnalyser::publishFinishedColumns()
{
    // A later frame can only reach back to its own column minus `reach`.
    while (nextToPublish + (uint64_t) reach < nextColumn)
    {
        auto* source = pendingColumn (nextToPublish);
        auto* target = store.columnForWriting (nextToPublish);
        for (int r = 0; r < ColumnStore::numRows; ++r)
        {
            target[r] = level::fromDb (powerToDb (source[r] / enbw));
            source[r] = 0.0f;
        }
        store.publish (nextToPublish);
        ++nextToPublish;
    }
}

void SpectrumAnalyser::flushPending()
{
    if (pending.empty())
        return;

    const auto savedReach = reach;
    reach = 0;
    publishFinishedColumns();
    reach = savedReach;
    std::fill (pending.begin(), pending.end(), 0.0f);
}

//==============================================================================

AnalyserThread::AnalyserThread (AudioTap& t, ColumnStore& s, Controls c)
    : juce::Thread ("Mangroove Spectrogram analysis"), tap (t), store (s), controls (std::move (c)),
      analyser (s, [this] (uint64_t position) { return ppqAt (streamBase + position); })
{
}

AnalyserThread::~AnalyserThread()
{
    stop();
}

void AnalyserThread::start()
{
    tap.setActive (false);
    tap.drain();
    streamBase = tap.streamPosition();
    numPoints = 0;
    currentRate = 0.0;
    tap.setActive (true);
    startThread (juce::Thread::Priority::normal);
}

void AnalyserThread::stop()
{
    tap.setActive (false);
    stopThread (2000);
}

void AnalyserThread::pullTransport()
{
    AudioTap::TransportPoint point;
    while (tap.pullTransport (point))
        points[(numPoints++) % points.size()] = point;
}

double AnalyserThread::ppqAt (uint64_t position) const
{
    // Newest first: a frame's centre is never far behind what's just been read.
    const auto available = juce::jmin (numPoints, points.size());
    for (size_t i = 0; i < available; ++i)
    {
        const auto& p = points[(numPoints - 1 - i) % points.size()];
        if (p.streamPos <= position)
        {
            if (! p.playing)
                break;
            return p.ppq + (double) (position - p.streamPos) / currentRate * p.bpm / 60.0;
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

void AnalyserThread::run()
{
    constexpr int chunk = 1024;
    std::array<float, chunk> left, right;

    while (! threadShouldExit())
    {
        const auto rate = tap.sampleRate.load();
        if (rate != currentRate && rate > 0.0)
        {
            currentRate = rate;
            analyser.prepare (rate);
        }

        // prepare() restarts the store, and only this thread may write to it. The stream position carries on, so
        // what comes next still finds its place on the host's timeline.
        if (clearRequested.exchange (false) && currentRate > 0.0)
            analyser.prepare (currentRate);

        analyser.configure (controls.settings());
        analyser.setFrozen (controls.frozen());
        pullTransport();

        const auto input = controls.input();
        auto got = 0;
        while ((got = tap.pullAudio (left.data(), right.data(), chunk)) > 0 && ! threadShouldExit())
        {
            for (int i = 0; i < got; ++i)
            {
                const auto l = left[(size_t) i], r = right[(size_t) i];
                switch (input)
                {
                    case params::Input::Mid:   left[(size_t) i] = (l + r) * 0.5f; break;
                    case params::Input::Side:  left[(size_t) i] = (l - r) * 0.5f; break;
                    case params::Input::Left:  break;
                    case params::Input::Right: left[(size_t) i] = r; break;
                }
            }
            pullTransport();
            analyser.push (left.data(), got);
        }

        wait (4);
    }
}

} // namespace mangroove::spectro
