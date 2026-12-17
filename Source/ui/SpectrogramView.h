#pragma once

#include "Theme.h"
#include "../dsp/Analyser.h"

namespace mangroove::spectro::ui
{

/*  The picture: a ring-buffer image, axes, a colour bar with the level range on it, and the hover readout.

    Only pixels that have new columns get painted each frame; everything else is reused. A pixel column maps to a fixed
    span of history columns (the loudest of them wins, so a click never vanishes in a long view). Scroll draws the
    ring rotated so the newest pixel is at the right edge; Wipe draws it as is, with a playhead. In Wipe with a bar
    span the pixel comes from the host position instead of the clock, so every bar lines up with the one before.

    Every display setting is applied at paint time from the stored columns, so range, scale, zoom and colour all work
    instantly, on frozen audio too. */
class SpectrogramView : public juce::Component
{
public:
    SpectrogramView (juce::AudioProcessorValueTreeState&, AudioTap&, ColumnStore&);

    /** Called every display frame. */
    void tick();

    /** Paints everything published so far, with no display smoothing (for snapshots). */
    void catchUp();

    /** Overrides the screen's pixel density (for snapshots). */
    void setRenderScale (float scale);

    /** Puts the hover readout somewhere without a mouse (for snapshots). */
    void showReadoutAt (juce::Point<int> position);

    /** The newest column on screen, -1 if there's none. */
    int64_t getNewestShownColumn() const noexcept  { return paintedUpTo; }
    int getCursorPixel() const noexcept            { return anyPainted ? headX : 0; }

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

private:
    struct DisplaySettings
    {
        params::Scale scale {};
        ColourMap map {};
        params::Mode mode {};
        int timeChoice = 0;
        float floorDb = 0, ceilDb = 0, tilt = 0, lo = 0, hi = 0;
        double spanSeconds = 0, spanBeats = 0, rate = 0, nyquist = 0;
        int generation = 0;
        bool operator== (const DisplaySettings&) const;
    };

    struct PixelRow
    {
        bool interpolate = false;
        int row0 = 0, row1 = 0;
        float frac = 0.0f, tiltDb = 0.0f;
    };

    enum class Drag { None, Pan, Floor, Ceil, Range };

    DisplaySettings readSettings() const;
    void ensureImage();
    void rebuildMaps();
    void renderAll();
    void paintColumns (uint64_t upTo);
    void flushPixel (int x, uint64_t firstColumn, uint64_t endColumn);
    int pixelOf (uint64_t column) const noexcept;
    bool usesHostPosition() const noexcept;

    float yOfHz (double hz) const noexcept;
    double hzOfY (float y) const noexcept;
    float yOfDb (float db) const noexcept;
    float dbOfY (float y) const noexcept;
    float getFloat (const juce::String&) const;
    int getChoice (const juce::String&) const;
    bool getBool (const juce::String&) const;
    void setParam (const juce::String&, float value);
    void beginGesture (const juce::String&);
    void endGesture (const juce::String&);
    void setFreqRange (double lo, double hi);
    void zoomAround (float y, double factor);

    struct Tick { float x; juce::String label; bool major; };
    std::vector<Tick> timeTicks() const;
    void drawImageLayer (juce::Graphics&);
    void drawFreqAxis (juce::Graphics&);
    void drawTimeAxis (juce::Graphics&);
    void drawPlayhead (juce::Graphics&);
    void ensureAxesLayer();
    void drawColourBar (juce::Graphics&);
    void drawReadout (juce::Graphics&);

    juce::AudioProcessorValueTreeState& state;
    AudioTap& tap;
    ColumnStore& store;

    juce::Rectangle<int> plot, freqAxis, timeAxis, colourBar;

    float renderScale = 1.0f;
    bool scaleOverridden = false;

    // The ring is cut into tiles because the OS copies an image each time it changes: this way, only the tile at the
    // head gets copied each frame rather than the whole picture. It cut the time in paint() to about a third.
    static constexpr int tileWidth = 256;
    std::vector<juce::Image> tiles;
    std::optional<juce::Image::BitmapData> tileWriter;
    int writerTile = -1;
    int imageW = 0, imageH = 0;

    DisplaySettings settings;
    bool needsRender = true;
    std::array<juce::PixelARGB, 256> lut;
    std::vector<PixelRow> pixelRows;
    std::vector<uint8_t> merged;

    double displayColumn = -1.0, lastTickMs = 0.0;
    int64_t paintedUpTo = -1;       // newest column painted
    int currentX = -1;
    uint64_t currentFirst = 0;      // first column of the pixel being filled
    int headX = 0;
    bool anyPainted = false;

    Drag drag = Drag::None;
    juce::Point<int> hover { -1, -1 };
    double dragLoWarp = 0, dragHiWarp = 0;
    float dragFloor = 0, dragCeil = 0;

    // Axes and grid only change with the settings, so they're drawn once into this image and blitted each frame
    // (text layout every frame was the biggest cost in Scroll, where the whole plot repaints).
    struct AxesKey
    {
        bool grid = false, notes = false;
        int num = 0, den = 0, w = 0, h = 0;
        float scale = 0.0f;
        bool operator== (const AxesKey&) const = default;
    };
    juce::Image axesLayer;
    AxesKey axesKey;
    bool axesDirty = true;

    std::optional<juce::VBlankAttachment> vblank;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramView)
};

} // namespace mangroove::spectro::ui
