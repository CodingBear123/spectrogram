#pragma once

#include <JuceHeader.h>
#include "../Params.h"

namespace mangroove::spectro
{

/*  Frequency warps for the display, and the fixed grid the history is stored on.

    History is stored on one fixed grid so the scale, range and zoom can change instantly, even on frozen audio,
    without running the FFTs again. The grid is log(1 + f / 50 Hz): log-like where bass needs the room, near-linear up
    top so a linear display still has detail. 2048 rows give about 85 rows an octave at 20 Hz and 235 at 10 kHz. */
namespace warp
{
    inline double hzToErb (double hz) noexcept   { return 21.4 * std::log10 (1.0 + 0.00437 * hz); }
    inline double erbToHz (double e) noexcept    { return (std::pow (10.0, e / 21.4) - 1.0) / 0.00437; }

    inline double hzToMel (double hz) noexcept   { return 2595.0 * std::log10 (1.0 + hz / 700.0); }
    inline double melToHz (double m) noexcept    { return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0); }

    inline double forward (params::Scale s, double hz) noexcept
    {
        switch (s)
        {
            case params::Scale::Log:    return std::log (juce::jmax (hz, 1.0));
            case params::Scale::Mel:    return hzToMel (hz);
            case params::Scale::Erb:    return hzToErb (hz);
            case params::Scale::Linear: return hz;
        }
        return hz;
    }

    inline double inverse (params::Scale s, double w) noexcept
    {
        switch (s)
        {
            case params::Scale::Log:    return std::exp (w);
            case params::Scale::Mel:    return melToHz (w);
            case params::Scale::Erb:    return erbToHz (w);
            case params::Scale::Linear: return w;
        }
        return w;
    }
}

/** Maps Hz to rows of the history grid: row 0 is 10 Hz, the last row is Nyquist. */
class RowGrid
{
public:
    static constexpr int numRows = 2048;
    static constexpr double lowestHz = 10.0;

    explicit RowGrid (double sampleRate = 48000.0) noexcept
        : lowest (forward (lowestHz)),
          perRow ((forward (sampleRate * 0.5) - lowest) / (double) (numRows - 1))
    {}

    double hzToRow (double hz) const noexcept   { return (forward (hz) - lowest) / perRow; }
    double rowToHz (double row) const noexcept  { return (std::exp (lowest + row * perRow) - 1.0) * knee; }

private:
    static constexpr double knee = 50.0;
    static double forward (double hz) noexcept  { return std::log (1.0 + hz / knee); }

    double lowest, perRow;
};

/** Levels are stored as one byte per cell: half-dB steps from -120 dB, which is 0 and means "nothing". */
namespace level
{
    inline uint8_t fromDb (float db) noexcept
    {
        return (uint8_t) juce::jlimit (0, 255, (int) std::lround ((db + 120.0f) * 2.0f));
    }

    inline float toDb (float stored) noexcept   { return stored * 0.5f - 120.0f; }
}

} // namespace mangroove::spectro
