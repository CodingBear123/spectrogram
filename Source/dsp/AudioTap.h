#pragma once

#include <JuceHeader.h>

namespace mangroove::spectro
{

/*  The hand-off from the audio thread to the analysis thread: lock-free single-producer, single-consumer FIFOs for
    the samples and for where they sit on the host's timeline. The audio thread only copies, and only while an editor
    is open; if the reader falls behind, samples are dropped, never waited for. */
class AudioTap
{
public:
    struct TransportPoint
    {
        uint64_t streamPos = 0;   // samples pushed before this block
        double ppq = 0.0, bpm = 120.0;
        bool playing = false;
    };

    AudioTap()
    {
        for (auto& c : channels)
            c.assign ((size_t) audioFifo.getTotalSize(), 0.0f);
    }

    // Audio thread ---------------------------------------------------------------------------------------------
    bool isActive() const noexcept   { return active.load (std::memory_order_relaxed); }

    void pushTransport (const TransportPoint& point) noexcept
    {
        const auto scope = transportFifo.write (1);
        if (scope.blockSize1 > 0)        transport[(size_t) scope.startIndex1] = point;
        else if (scope.blockSize2 > 0)   transport[(size_t) scope.startIndex2] = point;
    }

    void pushAudio (const float* left, const float* right, int numSamples) noexcept
    {
        const auto scope = audioFifo.write (numSamples);
        const auto copy = [this, left, right] (int dest, int source, int count)
        {
            if (count <= 0)
                return;
            juce::FloatVectorOperations::copy (channels[0].data() + dest, left + source, count);
            juce::FloatVectorOperations::copy (channels[1].data() + dest, right + source, count);
        };
        copy (scope.startIndex1, 0, scope.blockSize1);
        copy (scope.startIndex2, scope.blockSize1, scope.blockSize2);
        written.store (written.load (std::memory_order_relaxed) + (uint64_t) (scope.blockSize1 + scope.blockSize2),
                       std::memory_order_release);
    }

    uint64_t streamPosition() const noexcept   { return written.load (std::memory_order_acquire); }

    std::atomic<double> sampleRate { 48000.0 }, bpm { 120.0 };
    std::atomic<int> timeSigNumerator { 4 }, timeSigDenominator { 4 };
    std::atomic<int> hostPlaying { -1 };   // 1 playing, 0 stopped, -1 not known (no host transport, or nothing heard yet)

    // Analysis thread ------------------------------------------------------------------------------------------
    void setActive (bool shouldBeActive) noexcept   { active.store (shouldBeActive, std::memory_order_relaxed); }

    int numReady() const noexcept   { return audioFifo.getNumReady(); }

    /** Reads up to numSamples into left and right. Returns how many it read. */
    int pullAudio (float* left, float* right, int numSamples) noexcept
    {
        const auto scope = audioFifo.read (numSamples);
        const auto copy = [this, left, right] (int source, int dest, int count)
        {
            if (count <= 0)
                return;
            juce::FloatVectorOperations::copy (left + dest, channels[0].data() + source, count);
            juce::FloatVectorOperations::copy (right + dest, channels[1].data() + source, count);
        };
        copy (scope.startIndex1, 0, scope.blockSize1);
        copy (scope.startIndex2, scope.blockSize1, scope.blockSize2);
        return scope.blockSize1 + scope.blockSize2;
    }

    bool pullTransport (TransportPoint& point) noexcept
    {
        const auto scope = transportFifo.read (1);
        if (scope.blockSize1 > 0)        point = transport[(size_t) scope.startIndex1];
        else if (scope.blockSize2 > 0)   point = transport[(size_t) scope.startIndex2];
        else                             return false;
        return true;
    }

    /** Throws away anything left over from before this reader started. */
    void drain() noexcept
    {
        audioFifo.finishedRead (audioFifo.getNumReady());
        transportFifo.finishedRead (transportFifo.getNumReady());
    }

private:
    juce::AbstractFifo audioFifo { 1 << 17 };   // nearly 3 s at 48 kHz
    std::array<std::vector<float>, 2> channels;

    juce::AbstractFifo transportFifo { 1024 };
    std::array<TransportPoint, 1024> transport;

    std::atomic<uint64_t> written { 0 };
    std::atomic<bool> active { false };
};

} // namespace mangroove::spectro
