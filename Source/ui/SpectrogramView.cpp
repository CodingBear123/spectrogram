#include "SpectrogramView.h"

namespace mangroove::spectro::ui
{

namespace
{
    constexpr int axisWidth = 46, timeHeight = 22, barWidth = 58;
    constexpr float dbTop = 6.0f, dbBottom = -120.0f;   // the whole range of the colour bar

    juce::String hzLabel (double hz)
    {
        if (hz >= 1000.0)
        {
            const auto k = hz / 1000.0;
            return juce::String (k, std::abs (k - std::round (k)) < 0.01 ? 0 : 1) + "k";
        }
        return juce::String (juce::roundToInt (hz));
    }

    juce::String noteName (int midi)
    {
        return juce::MidiMessage::getMidiNoteName (midi, true, true, 4);
    }

    double hzOfMidi (int midi) noexcept   { return 440.0 * std::pow (2.0, (midi - 69) / 12.0); }
}

bool SpectrogramView::DisplaySettings::operator== (const DisplaySettings& o) const
{
    return scale == o.scale && map == o.map && mode == o.mode && timeChoice == o.timeChoice
        && juce::exactlyEqual (floorDb, o.floorDb) && juce::exactlyEqual (ceilDb, o.ceilDb)
        && juce::exactlyEqual (tilt, o.tilt) && juce::exactlyEqual (lo, o.lo) && juce::exactlyEqual (hi, o.hi)
        && juce::exactlyEqual (spanSeconds, o.spanSeconds) && juce::exactlyEqual (spanBeats, o.spanBeats)
        && juce::exactlyEqual (rate, o.rate) && juce::exactlyEqual (nyquist, o.nyquist) && generation == o.generation;
}

SpectrogramView::SpectrogramView (juce::AudioProcessorValueTreeState& s, AudioTap& t, ColumnStore& c)
    : state (s), tap (t), store (c)
{
    setOpaque (true);
    merged.resize (ColumnStore::numRows);
    vblank.emplace (this, [this] { tick(); });
    setRepaintsOnMouseActivity (false);
}

float SpectrogramView::getFloat (const juce::String& id) const
{
    return state.getRawParameterValue (id)->load();
}

int SpectrogramView::getChoice (const juce::String& id) const   { return juce::roundToInt (getFloat (id)); }
bool SpectrogramView::getBool (const juce::String& id) const    { return getFloat (id) > 0.5f; }

void SpectrogramView::setParam (const juce::String& id, float value)
{
    if (auto* p = state.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
}

void SpectrogramView::beginGesture (const juce::String& id)  { if (auto* p = state.getParameter (id)) p->beginChangeGesture(); }
void SpectrogramView::endGesture (const juce::String& id)    { if (auto* p = state.getParameter (id)) p->endChangeGesture(); }

SpectrogramView::DisplaySettings SpectrogramView::readSettings() const
{
    DisplaySettings d;
    d.scale = (params::Scale) getChoice (params::scale);
    d.map = (ColourMap) getChoice (params::colour);
    d.mode = (params::Mode) getChoice (params::mode);
    d.timeChoice = getChoice (params::time);
    d.tilt = params::tiltForChoice (getChoice (params::tilt));
    d.rate = store.columnRate();
    d.nyquist = store.getSampleRate() * 0.5;
    d.generation = store.getGeneration();

    d.floorDb = getFloat (params::floorDb);
    d.ceilDb = juce::jmax (getFloat (params::ceilDb), d.floorDb + params::minDbSpan);

    d.lo = juce::jlimit ((float) RowGrid::lowestHz, (float) d.nyquist / params::minFreqRatio, getFloat (params::freqLo));
    d.hi = juce::jlimit (d.lo * params::minFreqRatio, (float) d.nyquist, getFloat (params::freqHi));

    const auto span = params::timeSpanForChoice (d.timeChoice);
    const auto historySeconds = (double) (ColumnStore::capacity - 512) / d.rate;
    if (span.bars > 0)
    {
        const auto num = juce::jmax (1, tap.timeSigNumerator.load (std::memory_order_relaxed));
        const auto den = juce::jmax (1, tap.timeSigDenominator.load (std::memory_order_relaxed));
        const auto bpm = juce::jmax (1.0, tap.bpm.load (std::memory_order_relaxed));
        d.spanBeats = span.bars * num * 4.0 / den;
        d.spanSeconds = juce::jmin (historySeconds, d.spanBeats * 60.0 / bpm);
    }
    else
    {
        d.spanSeconds = juce::jmin (historySeconds, (double) span.seconds);
    }
    return d;
}

void SpectrogramView::resized()
{
    auto area = getLocalBounds();
    colourBar = area.removeFromRight (barWidth);
    freqAxis = area.removeFromLeft (axisWidth);
    timeAxis = area.removeFromBottom (timeHeight);
    plot = area;
    freqAxis = freqAxis.withBottom (plot.getBottom());
    colourBar = colourBar.withBottom (plot.getBottom());
    needsRender = true;
    axesDirty = true;
}

void SpectrogramView::showReadoutAt (juce::Point<int> position)
{
    hover = position;
    repaint();
}

void SpectrogramView::setRenderScale (float scale)
{
    renderScale = scale;
    scaleOverridden = true;
    needsRender = true;
}

void SpectrogramView::ensureImage()
{
    if (! scaleOverridden)
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
            renderScale = (float) display->scale * juce::Component::getApproximateScaleFactorForComponent (this);

    // Past this the picture has more pixels than the history has detail, and painting gets expensive.
    const auto scale = juce::jlimit (1.0f, 2.0f, renderScale);
    const auto w = juce::jmax (1, juce::roundToInt ((float) plot.getWidth() * scale));
    const auto h = juce::jmax (1, juce::roundToInt ((float) plot.getHeight() * scale));

    if (w != imageW || h != imageH)
    {
        imageW = w;
        imageH = h;
        tileWriter.reset();
        writerTile = -1;
        tiles.clear();
        for (int x = 0; x < imageW; x += tileWidth)
            tiles.emplace_back (juce::Image::ARGB, juce::jmin (tileWidth, imageW - x), imageH, false);
        needsRender = true;
    }
}

void SpectrogramView::rebuildMaps()
{
    for (size_t i = 0; i < lut.size(); ++i)
    {
        const auto c = colourFromMap (settings.map, (float) i / 255.0f);
        lut[i] = juce::PixelARGB (255, c.getRed(), c.getGreen(), c.getBlue());
    }

    const RowGrid grid (store.getSampleRate());
    const auto loW = warp::forward (settings.scale, settings.lo);
    const auto hiW = warp::forward (settings.scale, settings.hi);

    pixelRows.resize ((size_t) imageH);
    for (int y = 0; y < imageH; ++y)
    {
        auto& p = pixelRows[(size_t) y];
        const auto t0 = (double) (imageH - y - 1) / imageH;
        const auto t1 = (double) (imageH - y) / imageH;
        const auto tc = (t0 + t1) * 0.5;
        const auto hz0 = warp::inverse (settings.scale, loW + (hiW - loW) * t0);
        const auto hz1 = warp::inverse (settings.scale, loW + (hiW - loW) * t1);
        const auto hzC = warp::inverse (settings.scale, loW + (hiW - loW) * tc);

        const auto r0 = grid.hzToRow (juce::jmax (hz0, RowGrid::lowestHz));
        const auto r1 = grid.hzToRow (juce::jmax (hz1, RowGrid::lowestHz));

        p.interpolate = (r1 - r0) <= 1.0;
        if (p.interpolate)
        {
            const auto centre = juce::jlimit (0.0, (double) ColumnStore::numRows - 1.001, (r0 + r1) * 0.5);
            p.row0 = (int) centre;
            p.row1 = p.row0 + 1;
            p.frac = (float) (centre - p.row0);
        }
        else
        {
            p.row0 = juce::jlimit (0, ColumnStore::numRows - 1, (int) std::ceil (r0));
            p.row1 = juce::jlimit (p.row0, ColumnStore::numRows - 1, (int) std::floor (r1));
        }

        p.tiltDb = settings.tilt * (float) std::log2 (juce::jmax (hzC, 1.0) / 1000.0);
    }
}

bool SpectrogramView::usesHostPosition() const noexcept
{
    return settings.mode == params::Mode::Wipe && settings.spanBeats > 0.0;
}

int SpectrogramView::pixelOf (uint64_t column) const noexcept
{
    if (usesHostPosition())
    {
        const auto ppq = store.columnPpq (column);
        if (std::isfinite (ppq))
        {
            const auto turns = ppq / settings.spanBeats;
            return juce::jlimit (0, imageW - 1, (int) ((turns - std::floor (turns)) * imageW));
        }
    }

    const auto spanColumns = settings.spanSeconds * settings.rate;
    const auto pixel = (uint64_t) ((double) column * (double) imageW / spanColumns);
    return (int) (pixel % (uint64_t) imageW);
}

void SpectrogramView::flushPixel (int x, uint64_t first, uint64_t end)
{
    if (const auto tile = x / tileWidth; tile != writerTile)
    {
        tileWriter.reset();
        tileWriter.emplace (tiles[(size_t) tile], juce::Image::BitmapData::readWrite);
        writerTile = tile;
    }
    const auto tileX = x % tileWidth;
    auto& data = *tileWriter;

    constexpr int rows = ColumnStore::numRows;
    std::memcpy (merged.data(), store.column (first), (size_t) rows);
    for (auto c = first + 1; c < end; ++c)
    {
        const auto* col = store.column (c);
        for (int r = 0; r < rows; ++r)
            merged[(size_t) r] = juce::jmax (merged[(size_t) r], col[r]);
    }

    const auto scale = 255.0f / (settings.ceilDb - settings.floorDb);
    const auto floorDb = settings.floorDb;
    const auto* row = pixelRows.data();

    for (int y = 0; y < imageH; ++y)
    {
        const auto& p = row[y];
        float stored;
        if (p.interpolate)
        {
            const auto a = (float) merged[(size_t) p.row0], b = (float) merged[(size_t) p.row1];
            stored = a + (b - a) * p.frac;
        }
        else
        {
            auto peak = merged[(size_t) p.row0];
            for (auto r = p.row0 + 1; r <= p.row1; ++r)
                peak = juce::jmax (peak, merged[(size_t) r]);
            stored = (float) peak;
        }

        auto index = 0;
        if (stored >= 0.5f)     // 0 is "nothing", which must stay black whatever the tilt
            index = juce::jlimit (0, 255, (int) ((level::toDb (stored) + p.tiltDb - floorDb) * scale));

        *reinterpret_cast<juce::PixelARGB*> (data.getPixelPointer (tileX, y)) = lut[(size_t) index];
    }
}

void SpectrogramView::paintColumns (uint64_t upTo)
{
    if (imageW <= 0 || imageH <= 0 || (int64_t) upTo <= paintedUpTo)
        return;

    const auto oldest = store.oldestReadable();
    auto first = (uint64_t) (paintedUpTo + 1);
    if (first < oldest)
    {
        first = oldest;
        currentX = -1;
    }
    if (currentX >= 0 && currentFirst < oldest)
        currentX = -1;

    for (auto c = first; c <= upTo; ++c)
    {
        const auto x = pixelOf (c);
        if (x == currentX)
            continue;

        if (currentX >= 0)
        {
            flushPixel (currentX, currentFirst, c);

            // Short views have fewer columns than pixels: the pixels between two columns repeat the older one.
            auto gap = x - currentX;
            if (gap < 0)
                gap += imageW;
            if (gap > 1 && gap < imageW / 8)
                for (int i = 1; i < gap; ++i)
                    flushPixel ((currentX + i) % imageW, currentFirst, c);
        }
        currentX = x;
        currentFirst = c;
    }

    // Show the pixel at the head before it's full; it gets painted again as more columns arrive.
    if (currentX >= 0)
    {
        flushPixel (currentX, currentFirst, upTo + 1);
        headX = currentX;
        anyPainted = true;
    }

    tileWriter.reset();     // hands the tile back, so it's fresh when it's next drawn
    writerTile = -1;

    paintedUpTo = (int64_t) upTo;
}

void SpectrogramView::renderAll()
{
    settings = readSettings();
    rebuildMaps();
    tileWriter.reset();
    writerTile = -1;
    for (auto& tile : tiles)
        tile.clear (tile.getBounds(), juce::Colour (lut[0].getNativeARGB()));

    currentX = -1;
    anyPainted = false;

    const auto count = store.count();
    if (count == 0)
    {
        paintedUpTo = -1;
        displayColumn = -1.0;
        headX = 0;
    }
    else
    {
        const auto newest = juce::jmax (0.0, displayColumn < 0.0 ? (double) count - 1.0
                                                                 : juce::jmin (displayColumn, (double) count - 1.0));
        const auto upTo = (uint64_t) newest;
        const auto spanColumns = (uint64_t) (settings.spanSeconds * settings.rate);
        const auto oldest = store.oldestReadable();
        const auto start = upTo > spanColumns ? juce::jmax (oldest, upTo - spanColumns) : oldest;
        paintedUpTo = (int64_t) start - 1;
        displayColumn = newest;
        paintColumns (upTo);
    }

    needsRender = false;
    axesDirty = true;
    repaint();
}

void SpectrogramView::tick()
{
    if (plot.isEmpty())
        return;

    ensureImage();

    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto dt = juce::jlimit (0.0, 0.1, (now - lastTickMs) * 0.001);
    lastTickMs = now;

    const auto current = readSettings();
    if (! (current == settings))
        needsRender = true;

    if (needsRender)
    {
        renderAll();
        return;
    }

    // Audio arrives in blocks, the screen wants an even flow. The display runs on its own clock, slightly behind the
    // newest column, and is steered back gently. Big blocks would otherwise show as a stutter.
    const auto count = store.count();
    if (count > 0)
    {
        const auto newest = (double) count - 1.0;
        const auto rate = settings.rate;

        if (getBool (params::freeze))
        {
            // Hold what's on screen. What's published but not shown yet carries on from here after the freeze.
            if (displayColumn < 0.0)
                displayColumn = newest;
        }
        else
        {
            // Keep a small cushion (about 60 ms) between what's shown and what's published, so a late block doesn't
            // starve the display. Steer both ways: run a little slow when the cushion is thin, a little fast when it's
            // fat. (Steering only one way let the cushion drain to nothing, and every late block showed as a stutter.)
            const auto target = rate * 0.06;
            const auto lead = newest - displayColumn;
            if (lead > rate * 0.25)
            {
                displayColumn = newest - target;
            }
            else
            {
                const auto speed = juce::jlimit (0.75, 1.25, 1.0 + (lead - target) / (rate * 0.2));
                displayColumn += dt * rate * speed;
                if (displayColumn > newest)
                    displayColumn = newest;
            }
        }

        const auto before = paintedUpTo;
        const auto headBefore = headX;
        paintColumns ((uint64_t) displayColumn);

        if (paintedUpTo != before)
        {
            // Scroll moves everything. Wipe only changes what the playhead just passed, unless the readout's up.
            if (settings.mode == params::Mode::Wipe && ! plot.contains (hover) && headX >= headBefore)
            {
                const auto toScreen = [this] (int pixel) { return plot.getX() + pixel * plot.getWidth() / imageW; };
                repaint (juce::Rectangle<int>::leftTopRightBottom (toScreen (headBefore) - 2, plot.getY(),
                                                                   toScreen (headX) + 3, plot.getBottom()));
            }
            else
            {
                repaint (plot.getUnion (timeAxis));
            }
        }
    }
}

void SpectrogramView::catchUp()
{
    ensureImage();
    const auto count = store.count();
    if (count > 0)
        displayColumn = (double) count - 1.0;
    renderAll();
}

//==============================================================================

float SpectrogramView::yOfHz (double hz) const noexcept
{
    const auto lo = warp::forward (settings.scale, settings.lo);
    const auto hi = warp::forward (settings.scale, settings.hi);
    return (float) plot.getBottom() - (float) ((warp::forward (settings.scale, hz) - lo) / (hi - lo)) * (float) plot.getHeight();
}

double SpectrogramView::hzOfY (float y) const noexcept
{
    const auto lo = warp::forward (settings.scale, settings.lo);
    const auto hi = warp::forward (settings.scale, settings.hi);
    return warp::inverse (settings.scale, lo + (hi - lo) * (double) (((float) plot.getBottom() - y) / (float) plot.getHeight()));
}

float SpectrogramView::yOfDb (float db) const noexcept
{
    const auto top = (float) colourBar.getY() + 10.0f, bottom = (float) colourBar.getBottom() - 10.0f;
    return juce::jmap (db, dbTop, dbBottom, top, bottom);
}

float SpectrogramView::dbOfY (float y) const noexcept
{
    const auto top = (float) colourBar.getY() + 10.0f, bottom = (float) colourBar.getBottom() - 10.0f;
    return juce::jmap (y, top, bottom, dbTop, dbBottom);
}

std::vector<SpectrogramView::Tick> SpectrogramView::timeTicks() const
{
    std::vector<Tick> ticks;
    const auto width = (float) plot.getWidth();
    const auto span = settings.spanSeconds;
    const auto scrolling = settings.mode == params::Mode::Scroll;

    if (settings.spanBeats > 0.0)
    {
        const auto num = juce::jmax (1, tap.timeSigNumerator.load (std::memory_order_relaxed));
        const auto den = juce::jmax (1, tap.timeSigDenominator.load (std::memory_order_relaxed));
        const auto beat = 4.0 / den, bar = num * beat;
        const auto bars = settings.spanBeats / bar;
        const auto showBeats = width / settings.spanBeats * beat > 14.0f;

        if (usesHostPosition())
        {
            for (int b = 0; b < juce::roundToInt (settings.spanBeats / beat); ++b)
            {
                const auto pos = b * beat;
                const auto isBar = std::abs (std::fmod (pos, bar)) < 1.0e-6;
                if (isBar || showBeats)
                    ticks.push_back ({ (float) (pos / settings.spanBeats) * width,
                                       isBar ? juce::String (juce::roundToInt (pos / bar) + 1) : juce::String(), isBar });
            }
            return ticks;
        }

        if (paintedUpTo >= 0)
        {
            const auto newestPpq = store.columnPpq ((uint64_t) paintedUpTo);
            if (scrolling && std::isfinite (newestPpq))
            {
                for (auto n = std::floor (newestPpq / beat); n * beat > newestPpq - settings.spanBeats; n -= 1.0)
                {
                    const auto pos = n * beat;
                    const auto isBar = std::abs (std::fmod (pos, bar)) < 1.0e-6;
                    if (isBar || showBeats)
                        ticks.push_back ({ width * (float) (1.0 - (newestPpq - pos) / settings.spanBeats),
                                           isBar ? juce::String (juce::roundToInt (pos / bar) + 1) : juce::String(), isBar });
                }
                return ticks;
            }
        }

        // No host position to lock to: bars counted back from now.
        for (int b = 0; b <= juce::roundToInt (bars); ++b)
            ticks.push_back ({ width * (float) (1.0 - b / bars), b == 0 ? juce::String ("0") : "-" + juce::String (b), true });
        return ticks;
    }

    auto step = 10.0;
    for (const auto s : { 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0 })
        if (width / span * s >= 64.0f)
        {
            step = s;
            break;
        }

    const auto decimals = step < 0.1 ? 2 : (step < 1.0 ? 1 : 0);
    for (int n = 0; n * step <= span + 1.0e-6; ++n)
    {
        const auto t = n * step;
        if (scrolling)
            ticks.push_back ({ width * (float) (1.0 - t / span), n == 0 ? juce::String ("0 s") : "-" + juce::String (t, decimals), true });
        else
            ticks.push_back ({ width * (float) (t / span), juce::String (t, decimals) + (n == 0 ? " s" : ""), true });
    }
    return ticks;
}

void SpectrogramView::drawImageLayer (juce::Graphics& g)
{
    if (tiles.empty())
    {
        g.setColour (colours::inset);
        g.fillRect (plot);
        return;
    }

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (plot);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);

    const auto sx = (float) plot.getWidth() / (float) imageW;
    const auto sy = (float) plot.getHeight() / (float) imageH;
    const auto clip = g.getClipBounds();

    const auto draw = [&] (const juce::Image& tile, int offset)
    {
        const auto left = (float) plot.getX() + (float) offset * sx;
        const auto width = (float) tile.getWidth() * sx;
        if (left + width > (float) clip.getX() && left < (float) clip.getRight())
            g.drawImageTransformed (tile, juce::AffineTransform::scale (sx, sy).translated (left, (float) plot.getY()));
    };

    // Scroll rotates the ring so the head is at the right edge; a tile near the seam shows on both sides of it.
    const auto shift = settings.mode == params::Mode::Scroll ? imageW - (headX + 1) : 0;
    for (size_t i = 0; i < tiles.size(); ++i)
    {
        const auto offset = (int) i * tileWidth + shift;
        draw (tiles[i], offset);
        if (shift > 0)
            draw (tiles[i], offset - imageW);
    }
}

void SpectrogramView::drawFreqAxis (juce::Graphics& g)
{
    g.setColour (colours::bg);
    g.fillRect (freqAxis);
    g.setFont (fonts::mono (10.5f));

    const auto gridOn = getBool (params::grid);
    const auto x0 = (float) plot.getX(), x1 = (float) plot.getRight();
    const auto label = [&] (float y, const juce::String& text, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawText (text, freqAxis.getX(), juce::roundToInt (y) - 7, freqAxis.getWidth() - 7, 14,
                    juce::Justification::centredRight, false);
    };
    const auto line = [&] (float y, float alpha)
    {
        if (gridOn && y > (float) plot.getY() && y < (float) plot.getBottom())
        {
            g.setColour (colours::light.withAlpha (alpha));
            g.drawHorizontalLine (juce::roundToInt (y), x0, x1);
        }
    };

    if (getBool (params::notes))
    {
        const auto semitone = std::abs (yOfHz (hzOfMidi (61)) - yOfHz (hzOfMidi (60)));
        const auto showAll = semitone >= 13.0f;
        for (int midi = 0; midi <= 132; ++midi)
        {
            const auto hz = hzOfMidi (midi);
            if (hz < settings.lo || hz > settings.hi)
                continue;
            const auto isC = midi % 12 == 0;
            if (! isC && ! showAll)
                continue;
            const auto y = yOfHz (hz);
            line (y, isC ? 0.16f : 0.07f);
            if (y > (float) plot.getY() + 6.0f && y < (float) plot.getBottom() - 6.0f)
                label (y, noteName (midi), isC ? colours::textDim : colours::textFaint);
        }
        return;
    }

    std::vector<double> candidates;
    if (settings.scale == params::Scale::Linear)
    {
        auto step = 10000.0;
        for (const auto s : { 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            if (std::abs (yOfHz (settings.lo + s) - yOfHz (settings.lo)) >= 34.0f)
            {
                step = s;
                break;
            }
        for (auto hz = std::ceil (settings.lo / step) * step; hz <= settings.hi; hz += step)
            candidates.push_back (hz);
    }
    else
    {
        const auto octaves = std::log2 (settings.hi / settings.lo);
        const std::vector<double> fine { 1, 1.5, 2, 3, 4, 5, 6, 7, 8 }, coarse { 1, 2, 5 };
        for (auto decade = 1.0; decade <= 100000.0; decade *= 10.0)
            for (const auto m : (octaves < 5.0 ? fine : coarse))
                if (const auto hz = m * decade; hz >= settings.lo && hz <= settings.hi)
                    candidates.push_back (hz);
    }

    auto lastY = std::numeric_limits<float>::max();
    for (const auto hz : candidates)
    {
        const auto y = yOfHz (hz);
        if (lastY - y < 22.0f)
            continue;
        lastY = y;
        line (y, std::abs (std::log10 (hz) - std::round (std::log10 (hz))) < 1.0e-4 ? 0.16f : 0.09f);
        if (y > (float) plot.getY() + 6.0f && y < (float) plot.getBottom() - 6.0f)
            label (y, hzLabel (hz), colours::textDim);
    }
}

void SpectrogramView::drawTimeAxis (juce::Graphics& g)
{
    g.setColour (colours::bg);
    g.fillRect (timeAxis);
    g.setFont (fonts::mono (10.5f));

    const auto gridOn = getBool (params::grid);
    auto lastRight = -1000.0f;
    auto ticks = timeTicks();
    std::sort (ticks.begin(), ticks.end(), [] (const Tick& a, const Tick& b) { return a.x < b.x; });

    for (const auto& t : ticks)
    {
        const auto x = (float) plot.getX() + t.x;
        if (gridOn)
        {
            g.setColour (colours::light.withAlpha (t.major ? 0.13f : 0.06f));
            g.drawVerticalLine (juce::roundToInt (x), (float) plot.getY(), (float) plot.getBottom());
        }

        if (t.label.isNotEmpty())
        {
            const auto width = 44.0f;
            const auto left = juce::jlimit ((float) plot.getX(), (float) plot.getRight() - width, x - width * 0.5f);
            if (left > lastRight)
            {
                g.setColour (colours::textDim);
                g.drawText (t.label, juce::Rectangle<float> (left, (float) timeAxis.getY() + 3.0f, width, 15.0f),
                            x < (float) plot.getX() + 20.0f ? juce::Justification::centredLeft
                            : x > (float) plot.getRight() - 20.0f ? juce::Justification::centredRight
                                                                  : juce::Justification::centred, false);
                lastRight = left + width;
            }
        }
    }
}

void SpectrogramView::drawPlayhead (juce::Graphics& g)
{
    if (settings.mode == params::Mode::Wipe && imageW > 0)
    {
        // With nothing painted it waits at the very start.
        const auto x = (float) plot.getX() + (anyPainted ? (float) (headX + 1) * (float) plot.getWidth() / (float) imageW : 0.0f);
        g.setColour (colours::time);
        g.drawVerticalLine (juce::roundToInt (x), (float) plot.getY(), (float) plot.getBottom());
    }
}

void SpectrogramView::drawColourBar (juce::Graphics& g)
{
    g.setColour (colours::bg);
    g.fillRect (colourBar.withBottom (getHeight()));

    const auto strip = juce::Rectangle<int> (colourBar.getX() + 7, colourBar.getY() + 10, 12, colourBar.getHeight() - 20);
    const auto floorY = yOfDb (settings.floorDb), ceilY = yOfDb (settings.ceilDb);

    for (int y = strip.getY(); y < strip.getBottom(); ++y)
    {
        const auto t = (floorY - (float) y) / juce::jmax (1.0f, floorY - ceilY);
        g.setColour (colourFromMap (settings.map, juce::jlimit (0.0f, 1.0f, t)));
        g.fillRect (strip.getX(), y, strip.getWidth(), 1);
    }

    g.setFont (fonts::mono (10.0f));
    for (int db = 0; db >= -120; db -= 20)
    {
        const auto y = yOfDb ((float) db);
        g.setColour (colours::strokeStrong);
        g.fillRect ((float) strip.getRight(), y - 0.5f, 3.0f, 1.0f);
        g.setColour (colours::textFaint);
        g.drawText (juce::String (db), strip.getRight() + 5, juce::roundToInt (y) - 6, 28, 12,
                    juce::Justification::centredLeft, false);
    }

    const auto handle = [&] (float y, float db)
    {
        juce::Path p;
        const auto x = (float) strip.getX() - 1.0f;
        p.addTriangle (x - 5.0f, y - 4.0f, x - 5.0f, y + 4.0f, x, y);
        g.setColour (colours::accent);
        g.fillPath (p);
        g.fillRect ((float) strip.getX(), y - 0.5f, (float) strip.getWidth(), 1.0f);

        g.setColour (colours::surface);
        const auto tag = juce::Rectangle<float> ((float) strip.getRight() + 3.0f, y - 7.0f, 34.0f, 14.0f);
        g.fillRoundedRectangle (tag, 2.0f);
        g.setColour (colours::accent);
        g.drawText (juce::String (juce::roundToInt (db)), tag, juce::Justification::centred, false);
    };
    handle (ceilY, settings.ceilDb);
    handle (floorY, settings.floorDb);
}

void SpectrogramView::drawReadout (juce::Graphics& g)
{
    if (! plot.contains (hover) || drag != Drag::None)
        return;

    const auto x = (float) hover.x, y = (float) hover.y;
    g.setColour (colours::light.withAlpha (0.35f));
    g.drawHorizontalLine (hover.y, (float) plot.getX(), (float) plot.getRight());
    g.drawVerticalLine (hover.x, (float) plot.getY(), (float) plot.getBottom());

    const auto hz = hzOfY (y);
    const auto midiExact = 69.0 + 12.0 * std::log2 (juce::jmax (hz, 1.0) / 440.0);
    const auto midi = juce::roundToInt (midiExact);
    const auto cents = juce::roundToInt ((midiExact - midi) * 100.0);

    const auto fraction = (x - (float) plot.getX()) / (float) plot.getWidth();
    auto age = settings.mode == params::Mode::Scroll ? 1.0 - fraction
                                                     : (double) (headX + 1) / imageW - fraction;
    if (age < 0.0)
        age += 1.0;
    const auto seconds = age * settings.spanSeconds;

    juce::String levelText ("--");
    if (paintedUpTo >= 0)
    {
        const auto column = (int64_t) paintedUpTo - (int64_t) (seconds * settings.rate);
        if (column >= (int64_t) store.oldestReadable() && column >= 0)
        {
            const RowGrid grid (store.getSampleRate());
            const auto stored = store.column ((uint64_t) column)[juce::jlimit (0, ColumnStore::numRows - 1,
                                                                               juce::roundToInt (grid.hzToRow (hz)))];
            levelText = stored > 0 ? juce::String (level::toDb ((float) stored), 1) + " dB" : "< -120 dB";
        }
    }

    const auto text = (hz >= 1000.0 ? juce::String (hz / 1000.0, 2) + " kHz" : juce::String (hz, 1) + " Hz")
                    + "  " + noteName (midi) + (cents >= 0 ? " +" : " ") + juce::String (cents) + "c"
                    + "  " + levelText + "  -" + juce::String (seconds, 2) + " s";

    const auto font = fonts::mono (11.5f);
    g.setFont (font);
    const auto width = juce::GlyphArrangement::getStringWidth (font, text) + 16.0f;
    auto box = juce::Rectangle<float> (x + 10.0f, y - 26.0f, width, 20.0f);
    if (box.getRight() > (float) plot.getRight() - 4.0f)  box.setX (x - 10.0f - width);
    if (box.getY() < (float) plot.getY() + 4.0f)          box.setY (y + 8.0f);

    g.setColour (colours::inset.withAlpha (0.88f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (colours::text);
    g.drawText (text, box, juce::Justification::centred, false);
}

void SpectrogramView::ensureAxesLayer()
{
    AxesKey key;
    key.grid = getBool (params::grid);
    key.notes = getBool (params::notes);
    key.num = tap.timeSigNumerator.load (std::memory_order_relaxed);
    key.den = tap.timeSigDenominator.load (std::memory_order_relaxed);
    key.w = getWidth();
    key.h = getHeight();
    key.scale = juce::jmax (1.0f, renderScale);

    if (! axesDirty && axesLayer.isValid() && key == axesKey)
        return;

    axesKey = key;
    axesDirty = false;
    axesLayer = juce::Image (juce::Image::ARGB, juce::roundToInt ((float) key.w * key.scale),
                             juce::roundToInt ((float) key.h * key.scale), true);
    juce::Graphics ag (axesLayer);
    ag.addTransform (juce::AffineTransform::scale (key.scale));
    drawFreqAxis (ag);
    drawTimeAxis (ag);
}

void SpectrogramView::paint (juce::Graphics& g)
{
    // Runs at the display rate, so the axes only redraw when something in them does.
    const auto clip = g.getClipBounds();

    g.setColour (colours::bg);
    g.fillRect (getLocalBounds().withRight (plot.getX()).withTop (plot.getBottom()));

    if (clip.intersects (plot))
        drawImageLayer (g);

    if (clip.intersects (freqAxis) || clip.intersects (timeAxis) || clip.intersects (plot))
    {
        ensureAxesLayer();
        if (axesLayer.isValid())
        {
            juce::Graphics::ScopedSaveState save (g);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageTransformed (axesLayer, juce::AffineTransform::scale (1.0f / axesKey.scale));
        }
        drawPlayhead (g);
    }

    if (clip.intersects (colourBar.withBottom (getHeight())))
        drawColourBar (g);

    if (clip.intersects (plot))
        drawReadout (g);

    g.setColour (colours::stroke);
    g.drawRect (plot.expanded (1));
}

//==============================================================================

void SpectrogramView::mouseMove (const juce::MouseEvent& e)
{
    hover = e.getPosition();
    setMouseCursor (plot.contains (hover) ? juce::MouseCursor::CrosshairCursor
                    : colourBar.contains (hover) ? juce::MouseCursor::UpDownResizeCursor
                    : freqAxis.contains (hover) ? juce::MouseCursor::UpDownResizeCursor
                                                : juce::MouseCursor::NormalCursor);
    repaint (plot);
}

void SpectrogramView::mouseExit (const juce::MouseEvent&)
{
    hover = { -1, -1 };
    repaint (plot);
}

void SpectrogramView::mouseDown (const juce::MouseEvent& e)
{
    dragLoWarp = warp::forward (settings.scale, settings.lo);
    dragHiWarp = warp::forward (settings.scale, settings.hi);
    dragFloor = settings.floorDb;
    dragCeil = settings.ceilDb;

    if (colourBar.contains (e.getPosition()))
    {
        const auto y = (float) e.y;
        const auto toFloor = std::abs (y - yOfDb (settings.floorDb)), toCeil = std::abs (y - yOfDb (settings.ceilDb));
        if (juce::jmin (toFloor, toCeil) <= 10.0f)
            drag = toFloor < toCeil ? Drag::Floor : Drag::Ceil;
        else if (y > yOfDb (settings.ceilDb) && y < yOfDb (settings.floorDb))
            drag = Drag::Range;
        else
            drag = Drag::None;

        if (drag == Drag::Floor || drag == Drag::Range)  beginGesture (params::floorDb);
        if (drag == Drag::Ceil  || drag == Drag::Range)  beginGesture (params::ceilDb);
    }
    else if (plot.contains (e.getPosition()) || freqAxis.contains (e.getPosition()))
    {
        drag = Drag::Pan;
        beginGesture (params::freqLo);
        beginGesture (params::freqHi);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
}

void SpectrogramView::mouseDrag (const juce::MouseEvent& e)
{
    const auto y0 = (float) e.getMouseDownY();
    const auto deltaDb = dbOfY ((float) e.y) - dbOfY (y0);

    switch (drag)
    {
        case Drag::Floor:
            setParam (params::floorDb, juce::jlimit (dbBottom, dragCeil - params::minDbSpan, dragFloor + deltaDb));
            break;

        case Drag::Ceil:
            setParam (params::ceilDb, juce::jlimit (dragFloor + params::minDbSpan, dbTop, dragCeil + deltaDb));
            break;

        case Drag::Range:
        {
            const auto move = juce::jlimit (dbBottom - dragFloor, dbTop - dragCeil, deltaDb);
            setParam (params::floorDb, dragFloor + move);
            setParam (params::ceilDb, dragCeil + move);
            break;
        }

        case Drag::Pan:
        {
            const auto lowest = warp::forward (settings.scale, RowGrid::lowestHz);
            const auto highest = warp::forward (settings.scale, settings.nyquist);
            const auto perPixel = (dragHiWarp - dragLoWarp) / plot.getHeight();
            const auto shift = juce::jlimit (lowest - dragLoWarp, highest - dragHiWarp, (double) (e.y - e.getMouseDownY()) * perPixel);
            setFreqRange (warp::inverse (settings.scale, dragLoWarp + shift), warp::inverse (settings.scale, dragHiWarp + shift));
            break;
        }

        case Drag::None:
            break;
    }

    hover = e.getPosition();
}

void SpectrogramView::mouseUp (const juce::MouseEvent& e)
{
    if (drag == Drag::Floor || drag == Drag::Range)  endGesture (params::floorDb);
    if (drag == Drag::Ceil  || drag == Drag::Range)  endGesture (params::ceilDb);
    if (drag == Drag::Pan)
    {
        endGesture (params::freqLo);
        endGesture (params::freqHi);
    }
    drag = Drag::None;
    mouseMove (e);
}

void SpectrogramView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (colourBar.contains (e.getPosition()))
    {
        setParam (params::floorDb, params::defaultFloor);
        setParam (params::ceilDb, params::defaultCeil);
    }
    else
    {
        setFreqRange (params::defaultLo, params::defaultHi);
    }
}

void SpectrogramView::setFreqRange (double lo, double hi)
{
    // Order matters only for the host's display: the view clamps either way.
    setParam (params::freqLo, (float) lo);
    setParam (params::freqHi, (float) hi);
}

void SpectrogramView::zoomAround (float y, double factor)
{
    const auto lo = warp::forward (settings.scale, settings.lo);
    const auto hi = warp::forward (settings.scale, settings.hi);
    const auto lowest = warp::forward (settings.scale, RowGrid::lowestHz);
    const auto highest = warp::forward (settings.scale, settings.nyquist);
    const auto anchor = juce::jlimit (0.0, 1.0, (double) (((float) plot.getBottom() - y) / (float) plot.getHeight()));
    const auto point = lo + (hi - lo) * anchor;

    auto newLo = point - (point - lo) * factor;
    auto newHi = point + (hi - point) * factor;
    if (newHi > highest)  { newLo -= newHi - highest;  newHi = highest; }
    if (newLo < lowest)   { newHi += lowest - newLo;   newLo = lowest; }
    newHi = juce::jmin (newHi, highest);

    const auto hzLo = warp::inverse (settings.scale, newLo), hzHi = warp::inverse (settings.scale, newHi);
    if (hzHi / hzLo >= (double) params::minFreqRatio)
        setFreqRange (hzLo, hzHi);
}

void SpectrogramView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (plot.contains (e.getPosition()) || freqAxis.contains (e.getPosition()))
        zoomAround ((float) e.y, std::pow (2.0, (double) -wheel.deltaY * (wheel.isReversed ? -1.0 : 1.0)));
}

void SpectrogramView::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    if (plot.contains (e.getPosition()) || freqAxis.contains (e.getPosition()))
        zoomAround ((float) e.y, 1.0 / (double) juce::jmax (0.01f, scaleFactor));
}

} // namespace mangroove::spectro::ui
