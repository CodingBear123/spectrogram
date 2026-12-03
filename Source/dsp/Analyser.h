#pragma once

#include "AudioTap.h"
#include "FreqScale.h"

namespace mangroove::spectro
{

/*  The history: columns of RowGrid::numRows one-byte levels. One writer (the analysis thread), one reader (the view).
    A column is immutable from the moment it's published; the reader stays clear of the oldest ones, which the writer
    is about to reuse. It's about 30 MB, so it only exists while an editor is open. */
class ColumnStore
{
public:
    static constexpr int numRows = RowGrid::numRows;
    static constexpr int capacity = 15000;   // 40 s at the column rate
    static constexpr int columnsPerSecond = 375;

    ColumnStore() : cells ((size_t) numRows * capacity), ppq ((size_t) capacity, 0.0)  {}

    const uint8_t* column (uint64_t index) const noexcept  { return cells.data() + (size_t) (index % capacity) * numRows; }
    uint8_t* columnForWriting (uint64_t index) noexcept    { return cells.data() + (size_t) (index % capacity) * numRows; }

    /** Host position of a column in quarter notes; NaN if the host wasn't playing. */
    double columnPpq (uint64_t index) const noexcept       { return ppq[(size_t) (index % capacity)]; }
    void setColumnPpq (uint64_t index, double value) noexcept  { ppq[(size_t) (index % capacity)] = value; }

    uint64_t count() const noexcept  { return published.load (std::memory_order_acquire); }
    void publish (uint64_t index) noexcept  { published.store (index + 1, std::memory_order_release); }

    uint64_t oldestReadable() const noexcept
    {
        const auto n = count();
        const auto usable = (uint64_t) (capacity - 256);
        return n > usable ? n - usable : 0;
    }

    /** Called when the sample rate changes: everything stored so far is meaningless. */
    void restart (double newSampleRate, int newHop) noexcept
    {
        published.store (0, std::memory_order_release);
        sampleRate.store (newSampleRate);
        hop.store (newHop);
        generation.fetch_add (1);
    }

    double getSampleRate() const noexcept  { return sampleRate.load(); }
    double columnRate() const noexcept     { return sampleRate.load() / (double) hop.load(); }
    int getGeneration() const noexcept     { return generation.load(); }

private:
    std::vector<uint8_t> cells;
    std::vector<double> ppq;
    std::atomic<uint64_t> published { 0 };
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<int> hop { 128 }, generation { 0 };
};

/*  Turns a mono stream into columns. Each frame is one or (SHARP) three FFTs on the newest samples.

    Plain mode shows |X|^2 per bin. Where rows are narrower than a bin (the low end) it curves through the bins in dB; where
    they're wider (the top end) it takes the loudest bin, so a narrow partial never fades when it falls between rows.

    SHARP is time-frequency reassignment: each bin's energy moves to the centre of gravity of what's actually there,
    worked out from two more FFTs with the window's derivative and a time-ramped window (Auger & Flandrin). Partials
    collapse to lines and transients to edges. The moved energy can land in up to half a window's worth of earlier
    or later columns, so a column is only published once no frame can reach it any more, which delays the display by
    half a window on top of the half a window every FFT costs. */
class SpectrumAnalyser
{
public:
    struct Settings
    {
        int fftOrder = 12;
        params::Window window = params::Window::Hann;
        bool sharp = false;

        bool operator== (const Settings& o) const noexcept
        {
            return fftOrder == o.fftOrder && window == o.window && sharp == o.sharp;
        }
    };

    /** ppqAt: the host position at a stream position, NaN if not playing. */
    SpectrumAnalyser (ColumnStore&, std::function<double (uint64_t)> ppqAt = {});

    void prepare (double sampleRate);
    void configure (const Settings&);

    /** While frozen the stream is still followed, so unfreezing starts with a full window, but no columns are made. */
    void setFrozen (bool);

    void push (const float* samples, int numSamples);

    int getFftSize() const noexcept   { return fftSize; }

private:
    void buildWindow();
    void buildRowMaps();
    void makeFrame();
    void plainFrame (uint8_t* column);
    void sharpFrame();
    void publishFinishedColumns();
    void flushPending();
    float* pendingColumn (uint64_t column) noexcept;

    ColumnStore& store;
    std::function<double (uint64_t)> ppqAt;

    double sampleRate = 48000.0;
    RowGrid grid { 48000.0 };
    Settings settings;
    bool frozen = false;

    int fftSize = 4096, hop = 128;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> ring;
    size_t ringPos = 0;
    uint64_t streamPos = 0;
    int sinceFrame = 0;

    std::vector<float> win, winTime, winDeriv, frame, frameTime, frameDeriv, power, binDb;
    float powerNorm = 1.0f, enbw = 1.5f;

    struct RowMap
    {
        bool interpolate = false;
        int lo = 0, hi = 0;
        float frac = 0.0f;
    };
    std::vector<RowMap> rowMaps;
    int lastInterpolatedBin = -1;
    std::vector<float> binToRow;   // row of each quarter of a bin (for SHARP, where looking up a log per bin would add up)

    uint64_t nextColumn = 0, nextToPublish = 0;
    int reach = 0;                 // columns a frame's energy can land away from its own (0 when not SHARP)
    std::vector<float> pending;    // summed power per row, per column still in reach
    int pendingColumns = 1;

};

/** The thread that follows the tap and feeds the analyser. */
class AnalyserThread : private juce::Thread
{
public:
    struct Controls
    {
        std::function<SpectrumAnalyser::Settings()> settings;
        std::function<params::Input()> input;
        std::function<bool()> frozen;
    };

    AnalyserThread (AudioTap&, ColumnStore&, Controls);
    ~AnalyserThread() override;

    void start();
    void stop();

    /** Empties the history. Safe from any thread: the analysis thread does it the next time round. */
    void requestClear() noexcept  { clearRequested.store (true); }

private:
    void run() override;
    double ppqAt (uint64_t position) const;
    void pullTransport();

    AudioTap& tap;
    ColumnStore& store;
    Controls controls;
    SpectrumAnalyser analyser;

    std::array<AudioTap::TransportPoint, 2048> points;
    size_t numPoints = 0;
    uint64_t streamBase = 0;   // the tap's position when this analyser's stream began
    double currentRate = 0.0;
    std::atomic<bool> clearRequested { false };
};

} // namespace mangroove::spectro
