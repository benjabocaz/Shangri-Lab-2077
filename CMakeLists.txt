#include "PluginEditor.h"

#if HAS_CUSTOM_ASSETS
 #include "BinaryData.h"
#endif

namespace
{
    juce::Image fitImageToMax (const juce::Image& img, int maxW, int maxH)
    {
        if (! img.isValid()) return img;
        const int w = img.getWidth();
        const int h = img.getHeight();
        if (w <= maxW && h <= maxH) return img;

        const float scale = std::min (static_cast<float> (maxW) / static_cast<float> (w),
                                      static_cast<float> (maxH) / static_cast<float> (h));
        const int nw = std::max (1, static_cast<int> (std::round (w * scale)));
        const int nh = std::max (1, static_cast<int> (std::round (h * scale)));
        return img.rescaled (nw, nh, juce::Graphics::highResamplingQuality);
    }

    bool imageAlreadyHasTransparentCorners (const juce::Image& img)
    {
        if (! img.isValid() || ! img.hasAlphaChannel()) return false;
        const int w = img.getWidth();
        const int h = img.getHeight();
        if (w < 8 || h < 8) return false;

        juce::Image::BitmapData data (img, juce::Image::BitmapData::readOnly);
        int transparentCorners = 0;
        const std::array<std::pair<int, int>, 4> pts {{
            { 2, 2 }, { w - 3, 2 }, { 2, h - 3 }, { w - 3, h - 3 }
        }};
        for (const auto& pt : pts)
            if (data.getPixelColour (pt.first, pt.second).getAlpha() < 24)
                ++transparentCorners;
        return transparentCorners >= 3;
    }

    void removeGreenScreen (juce::Image& img, bool trimBottomBand = false)
    {
        if (! img.isValid()) return;

        juce::Image argb = img.convertedToFormat (juce::Image::ARGB);
        const int w = argb.getWidth();
        const int h = argb.getHeight();
        const int effectiveBottom = trimBottomBand ? static_cast<int> (h * 0.84f) : h;

        juce::Image::BitmapData data (argb, juce::Image::BitmapData::readWrite);

        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                if (y >= effectiveBottom)
                {
                    data.setPixelColour (x, y, juce::Colour (0x00000000));
                    continue;
                }

                const auto px = data.getPixelColour (x, y);
                const int r = static_cast<int> (px.getRed());
                const int g = static_cast<int> (px.getGreen());
                const int b = static_cast<int> (px.getBlue());
                const int excessGreen = g - std::max (r, b);

                if (g > 85 && excessGreen > 34)
                {
                    data.setPixelColour (x, y, juce::Colour (0x00000000));
                }
                else if (g > 70 && excessGreen > 14)
                {
                    const float spill = std::clamp ((static_cast<float> (excessGreen) - 14.0f) / 22.0f, 0.0f, 1.0f);
                    const int newAlpha = static_cast<int> (std::round (px.getAlpha() * (1.0f - spill)));
                    const int clampedG = std::min (g, std::max (r, b) + 12);
                    data.setPixelColour (x, y, juce::Colour::fromRGBA (static_cast<juce::uint8> (r),
                                                                      static_cast<juce::uint8> (clampedG),
                                                                      static_cast<juce::uint8> (b),
                                                                      static_cast<juce::uint8> (std::clamp (newAlpha, 0, 255))));
                }
            }
        }

        img = argb;
    }

    // Eliminador inteligente de fondo para .jpg (Green Screen, Fondo Blanco, Gris oscuro o Cuadricula)
    void removeSmartBackground (juce::Image& img, bool trimBottomBand = false)
    {
        if (! img.isValid()) return;
        if (imageAlreadyHasTransparentCorners (img)) return;

        juce::Image argb = img.convertedToFormat (juce::Image::ARGB);
        const int w = argb.getWidth();
        const int h = argb.getHeight();
        if (w < 8 || h < 8) return;

        int greenHits = 0, whiteHits = 0, darkHits = 0, totalSamples = 0;
        int darkMinLum = 255, darkMaxLum = 0;
        {
            juce::Image::BitmapData ro (argb, juce::Image::BitmapData::readOnly);
            const int patch = std::min ({ 22, w / 6, h / 6 });
            auto samplePatch = [&] (int x0, int y0)
            {
                for (int y = y0; y < y0 + patch; y += 2)
                {
                    for (int x = x0; x < x0 + patch; x += 2)
                    {
                        const auto px = ro.getPixelColour (x, y);
                        const int r = static_cast<int> (px.getRed());
                        const int g = static_cast<int> (px.getGreen());
                        const int b = static_cast<int> (px.getBlue());
                        const int maxC = std::max ({ r, g, b });
                        const int minC = std::min ({ r, g, b });
                        const int sat  = maxC - minC;
                        const int lum  = (r * 3 + g * 6 + b) / 10;

                        ++totalSamples;
                        if (g > 85 && (g - std::max (r, b)) > 34)
                            ++greenHits;
                        else if (lum > 205 && sat < 24)
                            ++whiteHits;
                        else if (lum < 72 && sat < 22)
                        {
                            ++darkHits;
                            darkMinLum = std::min (darkMinLum, lum);
                            darkMaxLum = std::max (darkMaxLum, lum);
                        }
                    }
                }
            };
            samplePatch (0, 0);
            samplePatch (w - patch, 0);
            samplePatch (0, h - patch);
            samplePatch (w - patch, h - patch);
        }

        if (totalSamples <= 0) return;

        if (greenHits * 2 >= totalSamples)
        {
            removeGreenScreen (img, trimBottomBand);
            return;
        }

        const bool isWhiteBg = (whiteHits * 2 >= totalSamples);
        const bool isDarkBg  = (! isWhiteBg) && (darkHits * 2 >= totalSamples);
        if (! isWhiteBg && ! isDarkBg)
            return;

        juce::Image::BitmapData bm (argb, juce::Image::BitmapData::readWrite);
        const size_t numPx = static_cast<size_t> (w) * static_cast<size_t> (h);
        std::vector<std::uint8_t> bgMask (numPx, 0);
        std::vector<int> queue;
        queue.reserve (numPx / 2);

        const int darkHiCap = std::clamp (darkMaxLum + 10, 28, 56);
        const int darkLoCap = std::max (0, darkMinLum - 12);

        auto matchesBg = [&] (int x, int y) -> bool
        {
            const auto px = bm.getPixelColour (x, y);
            const int r = static_cast<int> (px.getRed());
            const int g = static_cast<int> (px.getGreen());
            const int b = static_cast<int> (px.getBlue());
            const int maxC = std::max ({ r, g, b });
            const int minC = std::min ({ r, g, b });
            const int sat  = maxC - minC;
            const int lum  = (r * 3 + g * 6 + b) / 10;

            if (isWhiteBg)
                return (lum >= 202 && sat <= 26);

            return (sat <= 18 && lum >= darkLoCap && lum <= darkHiCap);
        };

        auto enqueueIfBg = [&] (int x, int y)
        {
            const size_t idx = static_cast<size_t> (y) * static_cast<size_t> (w) + static_cast<size_t> (x);
            if (bgMask[idx] == 0 && matchesBg (x, y))
            {
                bgMask[idx] = 1;
                queue.push_back (static_cast<int> (idx));
            }
        };

        for (int x = 0; x < w; ++x)
        {
            enqueueIfBg (x, 0);
            enqueueIfBg (x, h - 1);
        }
        for (int y = 1; y < h - 1; ++y)
        {
            enqueueIfBg (0, y);
            enqueueIfBg (w - 1, y);
        }

        size_t head = 0;
        while (head < queue.size())
        {
            const int idx = queue[head++];
            const int x = idx % w;
            const int y = idx / w;

            if (x > 0)     enqueueIfBg (x - 1, y);
            if (x + 1 < w) enqueueIfBg (x + 1, y);
            if (y > 0)     enqueueIfBg (x, y - 1);
            if (y + 1 < h) enqueueIfBg (x, y + 1);
        }

        if (isWhiteBg)
        {
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    const size_t idx = static_cast<size_t> (y) * static_cast<size_t> (w) + static_cast<size_t> (x);
                    if (bgMask[idx] != 0) continue;
                    const auto px = bm.getPixelColour (x, y);
                    const int r = static_cast<int> (px.getRed());
                    const int g = static_cast<int> (px.getGreen());
                    const int b = static_cast<int> (px.getBlue());
                    const int maxC = std::max ({ r, g, b });
                    const int minC = std::min ({ r, g, b });
                    if (minC >= 224 && (maxC - minC) <= 14)
                        bgMask[idx] = 1;
                }
            }
        }

        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                const size_t idx = static_cast<size_t> (y) * static_cast<size_t> (w) + static_cast<size_t> (x);
                if (bgMask[idx] != 0)
                {
                    bm.setPixelColour (x, y, juce::Colour (0x00000000));
                    continue;
                }

                int bgNeighbors = 0;
                if (x > 0     && bgMask[idx - 1] != 0) ++bgNeighbors;
                if (x + 1 < w && bgMask[idx + 1] != 0) ++bgNeighbors;
                if (y > 0     && bgMask[idx - static_cast<size_t> (w)] != 0) ++bgNeighbors;
                if (y + 1 < h && bgMask[idx + static_cast<size_t> (w)] != 0) ++bgNeighbors;

                if (bgNeighbors > 0)
                {
                    const auto px = bm.getPixelColour (x, y);
                    int r = static_cast<int> (px.getRed());
                    int g = static_cast<int> (px.getGreen());
                    int b = static_cast<int> (px.getBlue());
                    const int lum = (r * 3 + g * 6 + b) / 10;

                    if (isWhiteBg && lum > 155)
                    {
                        const float feather = std::clamp ((230.0f - static_cast<float> (lum)) / 85.0f, 0.12f, 0.82f);
                        const float darken  = 0.72f;
                        r = static_cast<int> (std::round (r * darken));
                        g = static_cast<int> (std::round (g * darken));
                        b = static_cast<int> (std::round (b * darken));
                        const int a = static_cast<int> (std::round (255.0f * feather));
                        bm.setPixelColour (x, y, juce::Colour::fromRGBA (static_cast<juce::uint8> (r),
                                                                         static_cast<juce::uint8> (g),
                                                                         static_cast<juce::uint8> (b),
                                                                         static_cast<juce::uint8> (std::clamp (a, 0, 255))));
                    }
                    else if (isDarkBg && lum < darkHiCap + 22)
                    {
                        const int a = (bgNeighbors >= 2) ? 110 : 175;
                        bm.setPixelColour (x, y, juce::Colour::fromRGBA (static_cast<juce::uint8> (r),
                                                                         static_cast<juce::uint8> (g),
                                                                         static_cast<juce::uint8> (b),
                                                                         static_cast<juce::uint8> (a)));
                    }
                }
            }
        }

        img = argb;
    }

    void applyCyberNightTint (juce::Image& img)
    {
        if (! img.isValid()) return;
        juce::Image argb = img.convertedToFormat (juce::Image::ARGB);
        const int w = argb.getWidth();
        const int h = argb.getHeight();
        juce::Image::BitmapData bm (argb, juce::Image::BitmapData::readWrite);

        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                const auto px = bm.getPixelColour (x, y);
                const auto a = px.getAlpha();
                if (a == 0) continue;

                const float r = static_cast<float> (px.getRed())   * 0.80f + 4.0f;
                const float g = static_cast<float> (px.getGreen()) * 0.90f + 8.0f;
                const float b = static_cast<float> (px.getBlue())  * 1.06f + 14.0f;

                bm.setPixelColour (x, y, juce::Colour::fromRGBA (
                    static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (r)), 0, 255)),
                    static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (g)), 0, 255)),
                    static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (b)), 0, 255)),
                    a));
            }
        }
        img = argb;
    }
}

//==============================================================================
// Shared2077Assets (Lazy Loading de salas y 7 fuentes -> ~70% menos RAM UI!)
//==============================================================================
juce::Image Shared2077Assets::loadBinaryResourceImage (int resIdx)
{
#if HAS_CUSTOM_ASSETS
    if (resIdx < 0 || resIdx >= BinaryData::namedResourceListSize)
        return {};
    int dataSize = 0;
    if (const char* data = BinaryData::getNamedResource (BinaryData::namedResourceList[resIdx], dataSize))
        return juce::ImageFileFormat::loadFrom (data, static_cast<size_t> (dataSize));
#else
    (void) resIdx;
#endif
    return {};
}

Shared2077Assets::Shared2077Assets()
{
#if HAS_CUSTOM_ASSETS
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        const juce::String resName (BinaryData::namedResourceList[i]);

        // 1. Fuentes experimentales 2077 primero (antes de "subway" para evitar colision con el fondo!)
        if (resName.containsIgnoreCase ("subway_pa"))
            sourceResIdx[10] = i;
        else if (resName.containsIgnoreCase ("arcade"))
            sourceResIdx[11] = i;
        else if (resName.containsIgnoreCase ("walkie"))
            sourceResIdx[12] = i;
        else if (resName.containsIgnoreCase ("boombox"))
            sourceResIdx[13] = i;
        else if (resName.containsIgnoreCase ("frfr_guitar") || (resName.containsIgnoreCase ("frfr") && ! resName.containsIgnoreCase ("bass")))
        {
            sourceResIdx[8] = i;
            sourceResIdx[9] = i;
        }
        else if (resName.containsIgnoreCase ("frfr") && sourceResIdx[8] < 0)
        {
            sourceResIdx[8] = i;
            sourceResIdx[9] = i;
        }
        else if ((resName.containsIgnoreCase ("line_direct")
                  || resName.containsIgnoreCase ("line_mono")
                  || resName.containsIgnoreCase ("source_line")
                  || resName.containsIgnoreCase ("src_line")
                  || resName.startsWithIgnoreCase ("line"))
                 && ! resName.containsIgnoreCase ("linearray"))
        {
            sourceResIdx[7] = i;
        }
        // 2. Fondos de Dimensiones (Neon Alley & Underworld Subway)
        else if (resName.containsIgnoreCase ("underworld") || resName.containsIgnoreCase ("subway"))
            roomResIdx[1] = i;
        else if (resName.containsIgnoreCase ("alley") || resName.containsIgnoreCase ("neon"))
            roomResIdx[0] = i;
        // 3. Microfonos de Underworld & Neon Alley
        else if (resName.containsIgnoreCase ("sub_core"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 420, 560); removeSmartBackground (m); subMicImgs[0] = m; }
        }
        else if (resName.containsIgnoreCase ("sub_harm"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 420, 560); removeSmartBackground (m); subMicImgs[1] = m; }
        }
        else if (resName.containsIgnoreCase ("sub_far_l"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 420, 560); removeSmartBackground (m); subMicImgs[2] = m; }
        }
        else if (resName.containsIgnoreCase ("sub_far_r"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 420, 560); removeSmartBackground (m); subMicImgs[3] = m; }
        }
        else if (resName.containsIgnoreCase ("main_mono"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 460, 460); removeSmartBackground (m); applyCyberNightTint (m); alleyMicImgs[0] = m; }
        }
        else if (resName.containsIgnoreCase ("main_xy"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 460, 460); removeSmartBackground (m); applyCyberNightTint (m); alleyMicImgs[1] = m; }
        }
        else if (resName.containsIgnoreCase ("stereo_pair"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 460, 460); removeSmartBackground (m); applyCyberNightTint (m); alleyMicImgs[2] = m; }
        }
        else if (resName.containsIgnoreCase ("far_l"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 460, 460); removeSmartBackground (m); applyCyberNightTint (m); alleyFarImgs[0] = m; }
        }
        else if (resName.containsIgnoreCase ("far_r"))
        {
            if (auto img = loadBinaryResourceImage (i); img.isValid())
            { auto m = fitImageToMax (img, 460, 460); removeSmartBackground (m); applyCyberNightTint (m); alleyFarImgs[1] = m; }
        }
        // 4. Fuentes clasicas 0..6
        else if (resName.containsIgnoreCase ("vocals"))       sourceResIdx[0] = i;
        else if (resName.containsIgnoreCase ("drums"))        sourceResIdx[1] = i;
        else if (resName.containsIgnoreCase ("synth") || resName.containsIgnoreCase ("ensemble")) sourceResIdx[2] = i;
        else if (resName.containsIgnoreCase ("monitors"))     sourceResIdx[3] = i;
        else if (resName.containsIgnoreCase ("guitar_mono"))  sourceResIdx[4] = i;
        else if (resName.containsIgnoreCase ("guitar_stereo"))sourceResIdx[5] = i;
        else if (resName.containsIgnoreCase ("bass"))         sourceResIdx[6] = i;
    }
#endif
}

juce::Image Shared2077Assets::loadRoomRawTemp (int roomIdx) const
{
    const auto slot = static_cast<size_t> (std::clamp (roomIdx, 0, 1));
    if (roomResIdx[slot] >= 0)
        if (auto img = loadBinaryResourceImage (roomResIdx[slot]); img.isValid())
            return fitImageToMax (img, 1440, 720);
    return {};
}

const juce::Image& Shared2077Assets::getSourceImage (int idx)
{
    const auto u = static_cast<size_t> (std::clamp (idx, 0, 13));
    if (! sourceImgs[u].isValid() && sourceResIdx[u] >= 0)
    {
        // Si 9 (FRFR Stereo) comparte recurso con 8 (FRFR Mono), reutiliza exactamente la misma imagen en RAM!
        if (u == 9 && sourceImgs[8].isValid() && sourceResIdx[9] == sourceResIdx[8])
            return sourceImgs[8];

        if (auto img = loadBinaryResourceImage (sourceResIdx[u]); img.isValid())
        {
            const int maxD = (u < 4 || u >= 10) ? 500 : 460;
            auto s = fitImageToMax (img, maxD, maxD);
            removeSmartBackground (s, u == 5);
            // Las fuentes 10..13 ya tienen iluminacion cyberpunk nativa con LEDs cian/ambar!
            if (u < 10)
                applyCyberNightTint (s);
            sourceImgs[u] = s;
        }
    }
    return (u == 9 && ! sourceImgs[9].isValid() && sourceImgs[8].isValid()) ? sourceImgs[8] : sourceImgs[u];
}

const juce::Image& Shared2077Assets::getOrCreateKnobCapCache (int diameterPx)
{
    const int d = std::clamp (diameterPx, 16, 160);
    auto it = knobCapCache.find (d);
    if (it != knobCapCache.end())
        return it->second;

    constexpr int scale = 2;
    const int pad = 6 * scale;
    const int imgSize = d * scale + pad * 2;
    juce::Image img (juce::Image::ARGB, imgSize, imgSize, true);

    const float cx = static_cast<float> (imgSize) * 0.5f;
    const float cy = static_cast<float> (imgSize) * 0.5f;
    const float R  = static_cast<float> (d * scale) * 0.5f;
    const float capR = R * 0.72f;

    {
        juce::Graphics g (img);
        for (int s = 3; s >= 1; --s)
        {
            const float spread = static_cast<float> (s) * 2.2f;
            const float alpha  = 0.22f * static_cast<float> (4 - s);
            g.setColour (juce::Colours::black.withAlpha (alpha));
            g.fillEllipse (cx - R + 1.0f, cy - R + 3.0f * scale + spread * 0.35f,
                           R * 2.0f + spread * 0.25f, R * 2.0f + spread * 0.25f);
        }

        juce::ColourGradient skirt (juce::Colour (0xff2a3240), cx - R * 0.55f, cy - R * 0.55f,
                                    juce::Colour (0xff07090f), cx + R * 0.65f, cy + R * 0.65f, true);
        g.setGradientFill (skirt);
        g.fillEllipse (cx - R, cy - R, R * 2.0f, R * 2.0f);

        g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.34f));
        g.drawEllipse (cx - R + 1.0f, cy - R + 1.0f, R * 2.0f - 2.0f, R * 2.0f - 2.0f, 1.5f);
    }

    {
        juce::Image::BitmapData bm (img, juce::Image::BitmapData::readWrite);
        const int x0 = std::max (0, static_cast<int> (std::floor (cx - capR - 2.0f)));
        const int x1 = std::min (imgSize - 1, static_cast<int> (std::ceil  (cx + capR + 2.0f)));
        const int y0 = std::max (0, static_cast<int> (std::floor (cy - capR - 2.0f)));
        const int y1 = std::min (imgSize - 1, static_cast<int> (std::ceil  (cy + capR + 2.0f)));

        for (int py = y0; py <= y1; ++py)
        {
            const float dy = static_cast<float> (py) - cy;
            for (int px = x0; px <= x1; ++px)
            {
                const float dx = static_cast<float> (px) - cx;
                const float dist = std::hypot (dx, dy);
                if (dist > capR + 1.0f) continue;

                const float ang = std::atan2 (dy, dx);
                const float c2 = std::cos (2.0f * (ang + 0.72f));
                const float c1 = std::cos (ang + 2.35f);
                const float rNorm = std::clamp (dist / capR, 0.0f, 1.0f);
                const float rings = 0.025f * std::sin (dist * 1.55f);

                float lum = 0.30f + 0.16f * c2 + 0.08f * c1 + rings;
                if (rNorm > 0.88f)
                    lum += (rNorm - 0.88f) * 1.15f;
                lum = std::clamp (lum, 0.10f, 0.68f);

                const auto rCol = static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (lum * 165.0f)), 0, 255));
                const auto gCol = static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (lum * 205.0f)), 0, 255));
                const auto bCol = static_cast<juce::uint8> (std::clamp (static_cast<int> (std::round (lum * 240.0f)), 0, 255));

                if (dist <= capR - 0.6f)
                {
                    bm.setPixelColour (px, py, juce::Colour::fromRGBA (rCol, gCol, bCol, 255));
                }
                else
                {
                    const float edgeAlpha = std::clamp (capR + 0.6f - dist, 0.0f, 1.0f);
                    const auto existing = bm.getPixelColour (px, py);
                    bm.setPixelColour (px, py, existing.interpolatedWith (juce::Colour::fromRGBA (rCol, gCol, bCol, 255), edgeAlpha));
                }
            }
        }
    }

    {
        juce::Graphics g (img);
        g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.55f));
        g.drawEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 1.4f);
    }

    auto res = knobCapCache.emplace (d, std::move (img));
    return res.first->second;
}

const juce::Image& Shared2077Assets::getOrCreateVuFaceplate (int width, int height, bool showGR)
{
    const int w = std::max (16, width);
    const int h = std::max (16, height);

    juce::Image& target = showGR ? vuFaceGr : vuFaceOut;
    int& cachedW = showGR ? vuGrW : vuOutW;
    int& cachedH = showGR ? vuGrH : vuOutH;

    if (target.isValid() && cachedW == w && cachedH == h)
        return target;

    constexpr int retinaScale = 2;
    target = juce::Image (juce::Image::RGB, w * retinaScale, h * retinaScale, true);
    juce::Graphics g (target);
    g.addTransform (juce::AffineTransform::scale (static_cast<float> (retinaScale)));

    g.fillAll (juce::Colour (0xff070a10));

    auto r = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h)).reduced (1.0f);
    g.setColour (juce::Colour (0xff0b1018));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (showGR ? juce::Colour (0xffff3bd4).withAlpha (0.72f) : juce::Colour (0xff2cf5ff).withAlpha (0.72f));
    g.drawRoundedRectangle (r, 5.0f, 1.4f);

    auto glass = r.reduced (3.5f);
    juce::ColourGradient screen (juce::Colour (0xff122030), glass.getCentreX(), glass.getBottom(),
                                 juce::Colour (0xff070b12), glass.getCentreX(), glass.getY(), true);
    g.setGradientFill (screen);
    g.fillRoundedRectangle (glass, 3.0f);

    const float pivotX = glass.getCentreX();
    const float pivotY = glass.getBottom() + 14.0f;
    const float rad = glass.getHeight() + 5.0f;

    juce::Path scaleArc;
    scaleArc.addCentredArc (pivotX, pivotY, rad * 0.86f, rad * 0.86f, 0.0f, -0.75f, 0.75f, true);
    g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.65f));
    g.strokePath (scaleArc, juce::PathStrokeType (1.5f));

    juce::Path redArc;
    redArc.addCentredArc (pivotX, pivotY, rad * 0.86f, rad * 0.86f, 0.0f, 0.35f, 0.75f, true);
    g.setColour (juce::Colour (0xffff3bd4));
    g.strokePath (redArc, juce::PathStrokeType (2.4f));

    g.setColour (juce::Colour (0xffd5f7ff));
    g.setFont (juce::Font (juce::FontOptions (9.2f).withStyle ("Bold")));
    g.drawText (showGR ? "GR  dB" : "VU  OUT", glass.reduced (6.0f, 2.0f), juce::Justification::bottomLeft);
    g.setColour (juce::Colour (0xff9ec7d6));
    g.drawText ("-20    -10    -5    0   +3", glass.reduced (8.0f, 3.0f), juce::Justification::centredTop);

    cachedW = w;
    cachedH = h;
    return target;
}

const juce::Image& Shared2077Assets::getOrCreateEditorBg (int width, int height, CyberViewMode viewMode)
{
    const int w = std::max (1, width);
    const int h = std::max (1, height);

    juce::Image& target = (viewMode == CyberViewMode::Rack)  ? bgRack
                        : (viewMode == CyberViewMode::Stage) ? bgExpanded
                                                             : bgNormal;
    int& cachedW = (viewMode == CyberViewMode::Rack)  ? bgRackW
                 : (viewMode == CyberViewMode::Stage) ? bgExpW
                                                      : bgNormW;
    int& cachedH = (viewMode == CyberViewMode::Rack)  ? bgRackH
                 : (viewMode == CyberViewMode::Stage) ? bgExpH
                                                      : bgNormH;

    if (target.isValid() && cachedW == w && cachedH == h)
        return target;

    constexpr int retinaScale = 2;
    target = juce::Image (juce::Image::RGB, w * retinaScale, h * retinaScale, true);
    juce::Graphics g (target);
    g.addTransform (juce::AffineTransform::scale (static_cast<float> (retinaScale)));

    juce::Rectangle<int> bounds (0, 0, w, h);

    juce::ColourGradient bg (juce::Colour (0xff101521), 0.0f, 0.0f,
                             juce::Colour (0xff07090f), 0.0f, static_cast<float> (h), false);
    g.setGradientFill (bg);
    g.fillRect (bounds);

    auto drawCyberRail = [&] (juce::Rectangle<int> r, bool isLeft)
    {
        juce::ColourGradient metal (juce::Colour (0xff182030), static_cast<float> (r.getX()), 0.0f,
                                    juce::Colour (0xff090c14), static_cast<float> (r.getRight()), 0.0f, false);
        g.setGradientFill (metal);
        g.fillRect (r);
        g.setColour ((isLeft ? juce::Colour (0xff2cf5ff) : juce::Colour (0xffff3bd4)).withAlpha (0.42f));
        const int lineX = isLeft ? (r.getRight() - 2) : (r.getX() + 1);
        g.drawVerticalLine (lineX, 0.0f, static_cast<float> (h));
    };
    drawCyberRail (bounds.removeFromLeft (18), true);
    drawCyberRail (bounds.removeFromRight (18), false);

    auto header = bounds.removeFromTop (68);
    g.setColour (juce::Colour (0xff080b12).withAlpha (0.94f));
    g.fillRect (header);
    g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.48f));
    g.drawHorizontalLine (header.getBottom() - 1, static_cast<float> (header.getX()), static_cast<float> (header.getRight()));

    g.setColour (juce::Colour (0xffeef9ff));
    g.setFont (juce::Font (juce::FontOptions (22.0f).withStyle ("Bold")));
    g.drawText ("SHANGRI-LAB", juce::Rectangle<int> (header.getX() + 16, header.getY() + 10, 175, 28), juce::Justification::centredLeft);

    g.setColour (juce::Colour (0xffff3bd4).withAlpha (0.35f));
    g.setFont (juce::Font (juce::FontOptions (25.0f).withStyle ("Bold")));
    g.drawText ("2077", juce::Rectangle<int> (header.getX() + 189, header.getY() + 9, 95, 30), juce::Justification::centredLeft);
    g.setColour (juce::Colour (0xff2cf5ff));
    g.setFont (juce::Font (juce::FontOptions (23.5f).withStyle ("Bold")));
    g.drawText ("2077", juce::Rectangle<int> (header.getX() + 190, header.getY() + 9, 95, 30), juce::Justification::centredLeft);

    g.setColour (juce::Colour (0xff8ab4c9));
    g.setFont (juce::Font (juce::FontOptions (8.9f).withStyle ("Bold")));
    g.drawText ("CYBER ACOUSTIC STAGE  |  FLIP GRAVITY  |  LO-FI GRAPHIC EQ",
                juce::Rectangle<int> (header.getX() + 16, header.getY() + 45, 362, 14),
                juce::Justification::centredLeft);

    auto presetBar = bounds.removeFromTop (32);
    g.setColour (juce::Colour (0xff0c111b));
    g.fillRect (presetBar);
    g.setColour (juce::Colour (0xff243348));
    g.drawHorizontalLine (presetBar.getBottom() - 1, static_cast<float> (presetBar.getX()), static_cast<float> (presetBar.getRight()));

    auto drawPanel = [&] (juce::Rectangle<int> r, const juce::String& title, juce::Colour accent)
    {
        g.setColour (juce::Colour (0xff0d121c).withAlpha (0.90f));
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (accent.withAlpha (0.45f));
        g.drawRoundedRectangle (r.toFloat(), 6.0f, 1.15f);

        g.setColour (accent.withAlpha (0.78f));
        g.fillEllipse (static_cast<float> (r.getX() + 7),      static_cast<float> (r.getY() + 7), 4.5f, 4.5f);
        g.fillEllipse (static_cast<float> (r.getRight() - 12), static_cast<float> (r.getY() + 7), 4.5f, 4.5f);

        g.setColour (accent);
        g.setFont (juce::Font (juce::FontOptions (10.0f).withStyle ("Bold")));
        g.drawText (title, r.reduced (18, 5).removeFromTop (16), juce::Justification::centredLeft);
    };

    const juce::Colour cCyan    (0xff2cf5ff);
    const juce::Colour cMagenta (0xffff3bd4);

    if (viewMode == CyberViewMode::Rack)
    {
        // Modo Rack 2077 (1260x470): 5 modulos oscuros con bordes neon Cian / Magenta y 6 faders altos al centro!
        drawPanel ({ 24,   108, 178, 350 }, "CYBER FX & DRIVE",  cMagenta);
        drawPanel ({ 210,  108, 496, 350 }, "LO-FI GRAPHIC EQ",  cCyan);
        drawPanel ({ 714,  108, 192, 350 }, "CYBER DYNAMICS",    cMagenta);
        drawPanel ({ 914,  108, 190, 350 }, "GLITCH & SHIMMER",  cCyan);
        drawPanel ({ 1112, 108, 124, 350 }, "MASTER",            cMagenta);
    }
    else if (viewMode == CyberViewMode::Stage)
    {
        drawPanel ({ 24, 108, 1212, 668 }, "CYBER 3D STAGE", cCyan);
    }
    else
    {
        drawPanel ({ 24,   108, 256, 450 }, "CYBER FX & DRIVE",          cMagenta);
        drawPanel ({ 292,  108, 656, 450 }, "CYBER 3D STAGE",            cCyan);
        drawPanel ({ 960,  108, 276, 450 }, "GLITCH & SHIMMER",          cMagenta);
        drawPanel ({ 24,   568, 576, 208 }, "LO-FI GRAPHIC EQ",          cCyan);
        drawPanel ({ 612,  568, 476, 208 }, "CYBER DYNAMICS & PARALLEL", cMagenta);
        drawPanel ({ 1100, 568, 136, 208 }, "MASTER",                    cCyan);

        g.setColour (juce::Colour (0xff26384d).withAlpha (0.75f));
        g.drawHorizontalLine (280, 36.0f, 268.0f);
        g.drawHorizontalLine (400, 36.0f, 268.0f);
        g.drawVerticalLine (916, 598.0f, 766.0f);
    }

    cachedW = w;
    cachedH = h;
    return target;
}

const juce::Image& Shared2077Assets::getOrCreateStageRoomBg (int roomIdx, int width, int height)
{
    const int r = std::clamp (roomIdx, 0, 1);
    const int w = std::max (1, width);
    const int h = std::max (1, height);
    const size_t sizeSlot = (w > 900) ? 1u : 0u;
    const size_t idx = static_cast<size_t> (r) * 2u + sizeSlot;

    if (stageRoomCache[idx].isValid() && stageRoomW[idx] == w && stageRoomH[idx] == h)
        return stageRoomCache[idx];

    juce::Image activeRoom = loadRoomRawTemp (r);
    if (! activeRoom.isValid())
        activeRoom = loadRoomRawTemp (1 - r);

    if (activeRoom.isValid())
    {
        constexpr int retinaScale = 2;
        stageRoomCache[idx] = juce::Image (juce::Image::RGB, w * retinaScale, h * retinaScale, false);
        juce::Graphics bgG (stageRoomCache[idx]);
        bgG.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        bgG.drawImage (activeRoom,
                       juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w * retinaScale), static_cast<float> (h * retinaScale)),
                       juce::RectanglePlacement::fillDestination);
    }
    else
    {
        stageRoomCache[idx] = {};
    }

    stageRoomW[idx] = w;
    stageRoomH[idx] = h;
    return stageRoomCache[idx];
}

//==============================================================================
// Cyber2077LookAndFeel
//==============================================================================
Cyber2077LookAndFeel::Cyber2077LookAndFeel()
{
    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0c121d));
    setColour (juce::ComboBox::textColourId,       juce::Colour (0xffe8f8ff));
    setColour (juce::ComboBox::outlineColourId,    juce::Colour (0xff2a445e));
    setColour (juce::PopupMenu::backgroundColourId,            juce::Colour (0xff0c111b));
    setColour (juce::PopupMenu::textColourId,                  juce::Colour (0xffe8f8ff));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff2cf5ff));
    setColour (juce::PopupMenu::highlightedTextColourId,       juce::Colour (0xff070a10));
    setColour (juce::TextButton::textColourOffId, juce::Colour (0xffd8eef8));
    setColour (juce::TextButton::textColourOnId,  juce::Colour (0xff070a10));
}

void Cyber2077LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                             float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                                             juce::Slider&)
{
    auto bounds = juce::Rectangle<float> (static_cast<float> (x), static_cast<float> (y),
                                          static_cast<float> (width), static_cast<float> (height)).reduced (7.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    const float arcR = radius + 4.0f;
    juce::Path bgArc;
    bgArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (juce::Colour (0xff1d2a3a));
    g.strokePath (bgArc, juce::PathStrokeType (2.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (sliderPos > 0.005f)
    {
        juce::Path valArc;
        valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
        g.setColour (sliderPos > 0.78f ? juce::Colour (0xffff3bd4) : juce::Colour (0xff2cf5ff));
        g.strokePath (valArc, juce::PathStrokeType (2.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const int diamInt = std::max (16, static_cast<int> (std::round (radius * 2.0f)));
    const auto& capImg = assets->getOrCreateKnobCapCache (diamInt);
    const float drawSize = static_cast<float> (diamInt) + 12.0f;
    g.drawImage (capImg,
                 juce::Rectangle<float> (cx - drawSize * 0.5f, cy - drawSize * 0.5f, drawSize, drawSize),
                 juce::RectanglePlacement::stretchToFit);

    juce::Path pointer;
    pointer.addRoundedRectangle (-1.4f, -radius * 0.84f, 2.8f, radius * 0.44f, 1.2f);
    pointer.applyTransform (juce::AffineTransform::rotation (angle).translated (cx, cy));
    g.setColour (juce::Colour (0xff2cf5ff));
    g.fillPath (pointer);
}

void Cyber2077LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                             float sliderPos, float, float,
                                             juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearVertical)
    {
        juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, 0.0f, 0.0f, style, slider);
        return;
    }

    const float cx = static_cast<float> (x) + static_cast<float> (width) * 0.5f;
    const float trackW = 5.0f;
    const float topY = static_cast<float> (y) + 6.0f;
    const float botY = static_cast<float> (y + height) - 6.0f;
    const float midY = 0.5f * (topY + botY);

    g.setColour (juce::Colour (0xff070a10));
    g.fillRoundedRectangle (cx - trackW * 0.5f, topY, trackW, botY - topY, 2.5f);
    g.setColour (juce::Colour (0xff213147));
    g.drawRoundedRectangle (cx - trackW * 0.5f, topY, trackW, botY - topY, 2.5f, 0.9f);

    g.setColour (juce::Colour (0xff56728c));
    g.drawHorizontalLine (static_cast<int> (std::round (midY)), cx - 11.0f, cx + 11.0f);

    const float clampedPos = std::clamp (sliderPos, topY, botY);
    const bool isBoost = (clampedPos <= midY);
    const juce::Colour neon = isBoost ? juce::Colour (0xff2cf5ff) : juce::Colour (0xffff3bd4);
    const float fillTop = std::min (clampedPos, midY);
    const float fillH   = std::abs (midY - clampedPos);
    if (fillH > 1.0f)
    {
        g.setColour (neon.withAlpha (0.28f));
        g.fillRoundedRectangle (cx - trackW, fillTop, trackW * 2.0f, fillH, 2.5f);
        g.setColour (neon);
        g.fillRoundedRectangle (cx - trackW * 0.5f, fillTop, trackW, fillH, 2.0f);
    }

    const float thumbW = 18.0f;
    const float thumbH = 10.0f;
    juce::Rectangle<float> thumb (cx - thumbW * 0.5f, clampedPos - thumbH * 0.5f, thumbW, thumbH);
    g.setColour (juce::Colour (0xff192333));
    g.fillRoundedRectangle (thumb, 2.5f);
    g.setColour (neon);
    g.drawRoundedRectangle (thumb, 2.5f, 1.2f);
    g.drawHorizontalLine (static_cast<int> (std::round (clampedPos)), thumb.getX() + 3.0f, thumb.getRight() - 3.0f);
}

void Cyber2077LookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool,
                                         int, int, int, int, juce::ComboBox&)
{
    auto area = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height)).reduced (0.5f);
    g.setColour (juce::Colour (0xff0a1019));
    g.fillRoundedRectangle (area, 4.0f);
    g.setColour (juce::Colour (0xff2c4560));
    g.drawRoundedRectangle (area, 4.0f, 1.0f);

    juce::Path arrow;
    const float ax = static_cast<float> (width) - 13.0f;
    const float ay = static_cast<float> (height) * 0.5f - 2.0f;
    arrow.addTriangle (ax, ay, ax + 7.0f, ay, ax + 3.5f, ay + 4.5f);
    g.setColour (juce::Colour (0xff2cf5ff));
    g.fillPath (arrow);
}

void Cyber2077LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                                 const juce::Colour&, bool isHighlighted, bool isDown)
{
    auto area = button.getLocalBounds().toFloat().reduced (0.5f);
    const bool toggled  = button.getToggleState();
    const bool isKeycap = static_cast<bool> (button.getProperties().getWithDefault ("consoleKeycap", false));

    if (isKeycap)
    {
        const bool lit = toggled || isDown;
        g.setColour (lit ? juce::Colour (0xff0d2834) : (isHighlighted ? juce::Colour (0xff152233) : juce::Colour (0xff0a1019)));
        g.fillRoundedRectangle (area, 3.5f);
        g.setColour (lit ? juce::Colour (0xff2cf5ff) : (isHighlighted ? juce::Colour (0xff3c6180) : juce::Colour (0xff25384d)));
        g.drawRoundedRectangle (area, 3.5f, lit ? 1.25f : 0.9f);

        const float ledW = std::min (area.getWidth() * 0.54f, 22.0f);
        const juce::Rectangle<float> ledBar (area.getCentreX() - ledW * 0.5f, area.getY() + 2.0f, ledW, 1.8f);
        if (lit)
        {
            g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.38f));
            g.fillRoundedRectangle (ledBar.expanded (1.8f, 0.8f), 1.4f);
            g.setColour (juce::Colour (0xff9efaff));
        }
        else
        {
            g.setColour (juce::Colour (0xff1b2b3d));
        }
        g.fillRoundedRectangle (ledBar, 1.0f);
        return;
    }

    const bool isFlipBtn = (button.getButtonText() == "F");
    const juce::Colour activeCol = isFlipBtn ? juce::Colour (0xffff3bd4) : juce::Colour (0xff2cf5ff);

    g.setColour (isDown || toggled ? activeCol
                                   : (isHighlighted ? juce::Colour (0xff1d2b3e) : juce::Colour (0xff101824)));
    g.fillRoundedRectangle (area, 4.0f);
    g.setColour (isFlipBtn ? juce::Colour (0xffff3bd4).withAlpha (0.85f) : juce::Colour (0xff2cf5ff).withAlpha (0.72f));
    g.drawRoundedRectangle (area, 4.0f, 1.1f);
}

void Cyber2077LookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                             bool isHighlighted, bool)
{
    auto area = button.getLocalBounds().toFloat().reduced (0.5f);
    const bool isOn = button.getToggleState();
    const bool isFreeze = button.getButtonText().containsIgnoreCase ("FREEZE");
    const juce::Colour neon = isFreeze ? juce::Colour (0xffff3bd4) : juce::Colour (0xff2cf5ff);

    g.setColour (isOn ? neon.withAlpha (0.18f) : (isHighlighted ? juce::Colour (0xff172233) : juce::Colour (0xff0b1019)));
    g.fillRoundedRectangle (area, 4.0f);
    g.setColour (isOn ? neon : juce::Colour (0xff2a3d55));
    g.drawRoundedRectangle (area, 4.0f, isOn ? 1.4f : 1.0f);

    const float ledR = 3.6f;
    const float ledX = area.getX() + 9.0f;
    const float ledY = area.getCentreY();

    if (isOn)
    {
        g.setColour (neon.withAlpha (0.38f));
        g.fillEllipse (ledX - ledR * 1.8f, ledY - ledR * 1.8f, ledR * 3.6f, ledR * 3.6f);
        g.setColour (neon);
    }
    else
    {
        g.setColour (juce::Colour (0xff263445));
    }
    g.fillEllipse (ledX - ledR, ledY - ledR, ledR * 2.0f, ledR * 2.0f);

    g.setColour (isOn ? juce::Colour (0xfff2fbff) : juce::Colour (0xff7e9bb0));
    g.setFont (juce::Font (juce::FontOptions (8.9f).withStyle ("Bold")));
    g.drawText (button.getButtonText(), area.withTrimmedLeft (16.0f).reduced (2.0f, 0.0f), juce::Justification::centredLeft);
}

//==============================================================================
// CyberMiniIconButton (< y >)
//==============================================================================
void CyberMiniIconButton::paintButton (juce::Graphics& g, bool isOver, bool isDown)
{
    auto area = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (isDown ? juce::Colour (0xff2cf5ff)
                        : (isOver ? juce::Colour (0xff1a2b3f) : juce::Colour (0xff0d1522)));
    g.fillRoundedRectangle (area, 4.0f);
    g.setColour (juce::Colour (0xff2cf5ff).withAlpha (0.70f));
    g.drawRoundedRectangle (area, 4.0f, 1.0f);

    const float cx = area.getCentreX();
    const float cy = area.getCentreY();
    const float dir = (iconType == IconType::Next) ? 1.0f : -1.0f;
    juce::Path tri;
    tri.addTriangle (cx - dir * 3.0f, cy - 4.0f,
                     cx - dir * 3.0f, cy + 4.0f,
                     cx + dir * 3.8f, cy);
    g.setColour (isDown ? juce::Colour (0xff070a10) : juce::Colour (0xffe8f8ff));
    g.fillPath (tri);
}

void CyberSlotTabButton::paintButton (juce::Graphics& g, bool isOver, bool isDown)
{
    auto area = getLocalBounds().toFloat().reduced (0.5f);
    const juce::Colour neonCyan (0xff2cf5ff);
    const juce::Colour neonMag  (0xffff3bd4);

    g.setColour (selected ? neonCyan.withAlpha (0.18f)
                          : (isDown ? juce::Colour (0xff1a2b3f)
                                    : (isOver ? juce::Colour (0xff142030) : juce::Colour (0xff0a0f18))));
    g.fillRoundedRectangle (area, 3.5f);
    g.setColour (selected ? neonCyan : (isOver ? juce::Colour (0xff3c5f7d) : juce::Colour (0xff24354a)));
    g.drawRoundedRectangle (area, 3.5f, selected ? 1.3f : 0.9f);

    const float ledR = 3.0f;
    const float ledX = area.getX() + 7.5f;
    const float ledY = area.getCentreY();
    if (moduleActive)
    {
        const auto ledCol = selected ? neonCyan : neonMag;
        g.setColour (ledCol.withAlpha (0.40f));
        g.fillEllipse (ledX - ledR * 1.7f, ledY - ledR * 1.7f, ledR * 3.4f, ledR * 3.4f);
        g.setColour (ledCol);
    }
    else
    {
        g.setColour (juce::Colour (0xff263445));
    }
    g.fillEllipse (ledX - ledR, ledY - ledR, ledR * 2.0f, ledR * 2.0f);

    g.setColour (selected ? juce::Colour (0xfff2fbff) : juce::Colour (0xff8ab4c9));
    g.setFont (juce::Font (juce::FontOptions (8.3f).withStyle ("Bold")));
    g.drawText (getButtonText(), area.withTrimmedLeft (13.0f).reduced (1.5f, 0.0f), juce::Justification::centred);
}

//==============================================================================
// CyberVuMeter
//==============================================================================
CyberVuMeter::CyberVuMeter (ShangriLab2077Processor& proc) : processor (proc)
{
    setOpaque (true);
    startTimerHz (24);
}

void CyberVuMeter::timerCallback()
{
    if (! isShowing()) return;

    float target = 0.0f;
    if (showGR)
        target = 1.0f - (std::clamp (processor.getCompGrDb(), 0.0f, 20.0f) / 20.0f);
    else
        target = juce::jmap (std::clamp (processor.getOutputVuDb(), -36.0f, 3.0f), -36.0f, 3.0f, 0.0f, 1.0f);

    const float next = smoothedNeedle * 0.70f + target * 0.30f;
    smoothedNeedle = (std::abs (next - target) < 0.0005f) ? target : next;

    if (std::abs (smoothedNeedle - lastPaintedNeedle) > 0.0014f)
    {
        lastPaintedNeedle = smoothedNeedle;
        repaint (getLocalBounds().reduced (4));
    }
}

void CyberVuMeter::paint (juce::Graphics& g)
{
    const auto& face = assets->getOrCreateVuFaceplate (getWidth(), getHeight(), showGR);
    g.drawImage (face, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

    auto glass = getLocalBounds().toFloat().reduced (4.5f);
    const float pivotX = glass.getCentreX();
    const float pivotY = glass.getBottom() + 14.0f;
    const float rad = glass.getHeight() + 5.0f;
    const float needleAngle = juce::jmap (smoothedNeedle, 0.0f, 1.0f, -0.75f, 0.75f);
    const float tipX = pivotX + std::sin (needleAngle) * (rad * 0.92f);
    const float tipY = pivotY - std::cos (needleAngle) * (rad * 0.92f);

    g.saveState();
    g.reduceClipRegion (glass.toNearestInt());
    const juce::Colour needleCol = showGR ? juce::Colour (0xffff3bd4) : juce::Colour (0xff2cf5ff);
    g.setColour (needleCol.withAlpha (0.35f));
    g.drawLine (pivotX, pivotY, tipX, tipY, 4.0f);
    g.setColour (juce::Colour (0xfff4fcff));
    g.drawLine (pivotX, pivotY, tipX, tipY, 1.6f);
    g.restoreState();
}

//==============================================================================
// Cyber4MicStagePad v2.0 (60Hz Direct Drag + Zero-Realloc 2x Cache + Anti-Collision)
//==============================================================================
Cyber4MicStagePad::Cyber4MicStagePad (ShangriLab2077Processor& proc)
    : processor (proc), apvts (proc.apvts)
{
    setOpaque (true);

    pRoomOn       = apvts.getRawParameterValue ("roomOn");
    pFreezeOn     = apvts.getRawParameterValue ("freezeOn");
    pPhaseAlign   = apvts.getRawParameterValue ("phaseAlign");
    pMainStereo   = apvts.getRawParameterValue ("mainStereo");
    pMode         = apvts.getRawParameterValue ("mode");
    pRoom         = apvts.getRawParameterValue ("room");
    pSource       = apvts.getRawParameterValue ("source");
    pMic2HarmMode = apvts.getRawParameterValue ("mic2HarmMode");
    pMic2Flipped  = apvts.getRawParameterValue ("mic2Flipped");
    pFarFlipped   = apvts.getRawParameterValue ("farFlipped");
    pPairSpread   = apvts.getRawParameterValue ("pairSpread");

    for (size_t i = 0; i < 4; ++i)
    {
        const juce::String pfx = "mic" + juce::String (static_cast<int> (i) + 1);
        pMicX[i]    = apvts.getRawParameterValue (pfx + "X");
        pMicY[i]    = apvts.getRawParameterValue (pfx + "Y");
        pMicGain[i] = apvts.getRawParameterValue (pfx + "Gain");
    }

    startTimerHz (15);
}

Cyber4MicStagePad::~Cyber4MicStagePad() { endDragGesture(); }

bool Cyber4MicStagePad::isStandFlipped (int idx) const noexcept
{
    if (idx == 1) return loadP (pMic2Flipped) >= 0.5f;
    if (idx == 2 || idx == 3) return loadP (pFarFlipped) >= 0.5f;
    return false;
}

bool Cyber4MicStagePad::isStandOnCeiling (int idx) const noexcept
{
    const bool underworld = (static_cast<int> (loadP (pRoom)) != 0);
    return underworld || isStandFlipped (idx);
}

void Cyber4MicStagePad::beginDragGesture (int standIdx)
{
    endDragGesture();
    dragGestureStand  = std::clamp (standIdx, 0, 3);
    dragGestureLinked = linkFar && (dragGestureStand == 2 || dragGestureStand == 3);
    dragGestureActive = true;

    const juce::String pfx = "mic" + juce::String (dragGestureStand + 1);
    if (auto* pX = apvts.getParameter (pfx + "X")) pX->beginChangeGesture();
    if (auto* pY = apvts.getParameter (pfx + "Y")) pY->beginChangeGesture();

    if (dragGestureLinked)
    {
        const int partner = (dragGestureStand == 2) ? 3 : 2;
        const juce::String partnerPfx = "mic" + juce::String (partner + 1);
        if (auto* ppX = apvts.getParameter (partnerPfx + "X")) ppX->beginChangeGesture();
        if (auto* ppY = apvts.getParameter (partnerPfx + "Y")) ppY->beginChangeGesture();
    }
}

void Cyber4MicStagePad::endDragGesture()
{
    if (! dragGestureActive) return;

    const juce::String pfx = "mic" + juce::String (dragGestureStand + 1);
    if (auto* pX = apvts.getParameter (pfx + "X")) pX->endChangeGesture();
    if (auto* pY = apvts.getParameter (pfx + "Y")) pY->endChangeGesture();

    if (dragGestureLinked)
    {
        const int partner = (dragGestureStand == 2) ? 3 : 2;
        const juce::String partnerPfx = "mic" + juce::String (partner + 1);
        if (auto* ppX = apvts.getParameter (partnerPfx + "X")) ppX->endChangeGesture();
        if (auto* ppY = apvts.getParameter (partnerPfx + "Y")) ppY->endChangeGesture();
    }

    dragGestureActive = false;
    dragGestureStand  = -1;
    dragGestureLinked = false;
}

Cyber4MicStagePad::VisualSnapshot Cyber4MicStagePad::captureSnapshot() const
{
    VisualSnapshot s;
    s.roomOn      = loadP (pRoomOn) >= 0.5f;
    s.freezeOn    = loadP (pFreezeOn) >= 0.5f;
    s.phaseSafe   = loadP (pPhaseAlign) >= 0.5f;
    s.mainStereo  = loadP (pMainStereo) >= 0.5f;
    s.mic2Flipped = loadP (pMic2Flipped) >= 0.5f;
    s.farFlipped  = loadP (pFarFlipped) >= 0.5f;
    s.modeIdx     = static_cast<int> (loadP (pMode));
    s.roomIdx     = static_cast<int> (loadP (pRoom));
    s.sourceIdx   = static_cast<int> (loadP (pSource));
    s.harmMode    = static_cast<int> (loadP (pMic2HarmMode));
    s.soloMask    = processor.getSoloMask();
    s.pairSpread  = loadP (pPairSpread);

    for (size_t i = 0; i < 4; ++i)
    {
        s.x[i] = loadP (pMicX[i]);
        s.y[i] = loadP (pMicY[i]);
        s.g[i] = loadP (pMicGain[i]);
    }
    return s;
}

void Cyber4MicStagePad::timerCallback()
{
    if (! isShowing() || isDragging) return;

    const auto cur = captureSnapshot();
    if (cur.modeIdx == 0 && selectedStand == 0)
        setSelectedStand (1);

    if (! snapshotInitialized || cur.differsFrom (lastSnapshot))
    {
        lastSnapshot = cur;
        snapshotInitialized = true;
        stageStaticDirty = true;
        repaint();
    }
}

void Cyber4MicStagePad::setSelectedStand (int idx)
{
    const int modeIdx = static_cast<int> (loadP (pMode));
    int clamped = std::clamp (idx, 0, 3);
    if (modeIdx == 0 && clamped == 0) clamped = 1;

    if (selectedStand != clamped)
    {
        selectedStand = clamped;
        stageStaticDirty = true;
        if (onSelectedStandChanged) onSelectedStandChanged (selectedStand);
        repaint();
    }
}

void Cyber4MicStagePad::centerStand (int idx)
{
    const juce::String pfx = "mic" + juce::String (std::clamp (idx, 0, 3) + 1);
    if (auto* pX = apvts.getParameter (pfx + "X"))
    {
        pX->beginChangeGesture();
        pX->setValueNotifyingHost (0.5f);
        pX->endChangeGesture();
    }
    stageStaticDirty = true;
    repaint();
}

juce::Point<float> Cyber4MicStagePad::getStandAnchorPos (int idx, juce::Rectangle<float> area) const
{
    const auto i = static_cast<size_t> (std::clamp (idx, 0, 3));
    const float mx = loadP (pMicX[i]);
    const float my = loadP (pMicY[i]);
    const bool underworld = (static_cast<int> (loadP (pRoom)) != 0);

    if (isStandOnCeiling (idx))
    {
        const float yBack  = area.getY() + area.getHeight() * (underworld ? 0.38f : 0.36f);
        const float yFront = area.getY() + (underworld ? 42.0f : 26.0f);
        const float sy     = juce::jmap (my, 0.0f, 1.0f, yBack, yFront);
        const float halfW  = juce::jmap (my, 0.0f, 1.0f, area.getWidth() * 0.22f, area.getWidth() * 0.44f);
        return { area.getCentreX() + mx * halfW, sy };
    }

    const float yTop  = area.getY() + area.getHeight() * 0.65f;
    const float yBot  = area.getBottom() - 12.0f;
    const float sy    = juce::jmap (my, 0.0f, 1.0f, yTop, yBot);
    const float halfW = juce::jmap (my, 0.0f, 1.0f, area.getWidth() * 0.22f, area.getWidth() * 0.44f);
    return { area.getCentreX() + mx * halfW, sy };
}

float Cyber4MicStagePad::getStandScale (int idx) const
{
    const float my = loadP (pMicY[static_cast<size_t> (std::clamp (idx, 0, 3))]);
    return juce::jmap (my, 0.0f, 1.0f, 0.68f, 1.18f);
}

float Cyber4MicStagePad::getStandVisualHeight (int idx, float scale) const
{
    const bool underworld = (static_cast<int> (loadP (pRoom)) != 0);
    static constexpr std::array<float, 4> alleyBaseH  { 112.0f, 134.0f, 140.0f, 140.0f };
    static constexpr std::array<float, 4> subwayBaseH {  90.0f, 106.0f, 102.0f, 102.0f };
    const auto uIdx = static_cast<size_t> (std::clamp (idx, 0, 3));
    const float baseH = underworld ? subwayBaseH[uIdx] : alleyBaseH[uIdx];
    const float padFactor = std::clamp (static_cast<float> (getHeight()) / 350.0f, 0.86f, 1.46f);
    return baseH * scale * padFactor;
}

juce::Rectangle<float> Cyber4MicStagePad::getStandTagRect (int idx, juce::Rectangle<float> area) const
{
    const bool underworld = (static_cast<int> (loadP (pRoom)) != 0);
    const auto anchor = getStandAnchorPos (idx, area);
    const float sc    = getStandScale (idx);
    const float vh    = getStandVisualHeight (idx, sc);
    const float tagW  = 88.0f;
    const float tagX  = std::clamp (anchor.x - tagW * 0.5f, area.getX() + 4.0f, area.getRight() - tagW - 4.0f);

    if (underworld)
    {
        const float tagY = std::max (area.getY() + 25.0f, anchor.y - 16.5f);
        return { tagX, tagY, tagW, 15.0f };
    }

    if (isStandOnCeiling (idx))
    {
        const float tagY = std::min (area.getBottom() - 22.0f, anchor.y + vh + 4.0f);
        return { tagX, tagY, tagW, 15.0f };
    }

    const float tagY = std::max (area.getY() + 26.0f, anchor.y - vh - 14.0f);
    return { tagX, tagY, tagW, 15.0f };
}

int Cyber4MicStagePad::findTargetStand (juce::Point<float> pt, juce::Rectangle<float> area, float& outMinDist, bool preferSelected) const
{
    const int modeIdx = static_cast<int> (loadP (pMode));
    std::uint8_t effectiveMask = processor.getSoloMask();
    if (modeIdx == 0) effectiveMask &= static_cast<std::uint8_t> (~0x01u);
    const bool anySolo = (effectiveMask != 0);

    auto isStandVisible = [&] (int i)
    {
        if (modeIdx == 0 && i == 0) return false;
        if (anySolo && (((effectiveMask >> i) & 0x01u) == 0)) return false;
        return loadP (pMicGain[static_cast<size_t> (i)]) > 0.005f;
    };

    for (int i = 3; i >= 0; --i)
    {
        if (! isStandVisible (i)) continue;
        if (getStandTagRect (i, area).expanded (3.0f).contains (pt))
        {
            outMinDist = 0.0f;
            return i;
        }
    }

    auto distToStand = [&] (int i)
    {
        const auto anchor = getStandAnchorPos (i, area);
        const float sc    = getStandScale (i);
        const float vh    = getStandVisualHeight (i, sc);
        const float dir   = isStandOnCeiling (i) ? 1.0f : -1.0f;
        const juce::Point<float> midPt (anchor.x, anchor.y + dir * vh * 0.45f);
        const juce::Point<float> endPt (anchor.x, anchor.y + dir * vh * 0.85f);
        return std::min ({ pt.getDistanceFrom (anchor), pt.getDistanceFrom (midPt), pt.getDistanceFrom (endPt) });
    };

    if (preferSelected && isStandVisible (selectedStand))
    {
        const float selDist = distToStand (selectedStand);
        if (selDist < 38.0f) { outMinDist = selDist; return selectedStand; }
    }

    outMinDist = 1e9f;
    int best = (modeIdx == 0 && selectedStand == 0) ? 1 : selectedStand;
    for (int i = 0; i < 4; ++i)
    {
        if (! isStandVisible (i)) continue;
        const float d = distToStand (i);
        if (d < outMinDist) { outMinDist = d; best = i; }
    }
    return best;
}

void Cyber4MicStagePad::drawHangingMicFallback (juce::Graphics& g, juce::Point<float> anchor, float vh, int idx, juce::Colour col, float alpha) const
{
    const float w = vh * 0.28f;
    g.setColour (juce::Colour (0xff2b3544).withAlpha (alpha));
    g.fillRoundedRectangle (anchor.x - 8.0f, anchor.y - 4.0f, 16.0f, 10.0f, 2.0f);
    g.setColour (col.withAlpha (0.85f * alpha));
    g.drawLine (anchor.x, anchor.y + 6.0f, anchor.x, anchor.y + vh * 0.42f, 1.8f);

    const float angle = (idx == 2) ? -0.35f : ((idx == 3) ? 0.35f : 0.0f);
    g.saveState();
    g.addTransform (juce::AffineTransform::rotation (angle, anchor.x, anchor.y + vh * 0.42f));
    juce::Rectangle<float> body (anchor.x - w * 0.5f, anchor.y + vh * 0.42f, w, vh * 0.54f);
    g.setColour (juce::Colour (0xff1a2230).withAlpha (alpha));
    g.fillRoundedRectangle (body, 4.0f);
    g.setColour (col.withAlpha (0.95f * alpha));
    g.drawRoundedRectangle (body, 4.0f, 1.4f);
    g.fillRect (body.reduced (3.0f, body.getHeight() * 0.42f));
    g.restoreState();
}

void Cyber4MicStagePad::drawTipsOverlay (juce::Graphics& g, juce::Rectangle<float> area, int roomIdx) const
{
    const float w = std::min (298.0f, area.getWidth() * 0.48f);
    const float h = 156.0f;
    juce::Rectangle<float> card (area.getRight() - w - 10.0f, area.getY() + 30.0f, w, h);

    g.setColour (juce::Colour (0xff0a0f18).withAlpha (0.94f));
    g.fillRoundedRectangle (card, 6.0f);
    g.setColour (juce::Colour (0xff2cf5ff));
    g.drawRoundedRectangle (card, 6.0f, 1.3f);

    auto inner = card.reduced (10.0f, 8.0f);
    g.setColour (juce::Colour (0xff2cf5ff));
    g.setFont (juce::Font (juce::FontOptions (9.4f).withStyle ("Bold")));
    g.drawText (roomIdx == 0 ? "SURFACE: NEON ALLEY TIPS" : "HYPER: UNDERWORLD SUBWAY TIPS",
                inner.removeFromTop (15.0f), juce::Justification::centredLeft);

    const juce::String body =
        "1. Stand 2: DETUNE / CYBER CHORUS / CYBER SLAP — press [F] to FLIP into Mono-Safe -1 OCT SUB.\n"
        "2. FAR L/R: Phase-Locked MicroShift widens mono tracks cleanly; turn off LINK 3+4 for Haas!\n"
        "3. FLIP [F] on Stands 3+4: Live REVERSE grains (Y = grain size, X = pan, stereo asymmetric).\n"
        "4. Rack Right: 'Cyber Phase-Flange' = Optical Phaser (Alley) / Thru-Zero Tape Flanger (Underworld)!";

    g.setColour (juce::Colour (0xffd5eaf5));
    g.setFont (juce::Font (juce::FontOptions (8.6f)));
    g.drawFittedText (body, inner.toNearestInt(), juce::Justification::topLeft, 10);
}

void Cyber4MicStagePad::renderStageScene (juce::Graphics& g, int cw, int ch)
{
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
    g.fillAll (juce::Colour (0xff080c14));

    auto area = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (cw), static_cast<float> (ch)).reduced (2.0f);
    const bool roomIsOn    = loadP (pRoomOn) >= 0.5f;
    const bool freezeOn    = loadP (pFreezeOn) >= 0.5f;
    const int modeIdx      = static_cast<int> (loadP (pMode));
    const int roomIdx      = std::clamp (static_cast<int> (loadP (pRoom)), 0, 1);
    const bool underworld  = (roomIdx != 0);
    const int sourceIdx    = std::clamp (static_cast<int> (loadP (pSource)), 0, 13);
    const int harmMode     = static_cast<int> (loadP (pMic2HarmMode));
    const bool phaseOk     = loadP (pPhaseAlign) >= 0.5f;
    const bool mainStereo  = loadP (pMainStereo) >= 0.5f;
    const float pairW      = loadP (pPairSpread);

    juce::Path clip;
    clip.addRoundedRectangle (area, 6.0f);
    g.saveState();
    g.reduceClipRegion (clip);

    const int targetW = std::max (1, static_cast<int> (std::round (area.getWidth())));
    const int targetH = std::max (1, static_cast<int> (std::round (area.getHeight())));
    const auto& roomBgImg = assets->getOrCreateStageRoomBg (roomIdx, targetW, targetH);

    if (roomBgImg.isValid())
    {
        g.drawImage (roomBgImg, area, juce::RectanglePlacement::stretchToFit);
        const float dimAlpha = ! roomIsOn ? 0.72f : (freezeOn ? 0.14f : 0.18f);
        g.setColour ((freezeOn ? juce::Colour (0xff061d29) : juce::Colour (0xff060a12)).withAlpha (dimAlpha));
        g.fillRect (area);
    }
    else
    {
        juce::ColourGradient bg (underworld ? juce::Colour (0xff1a0d24) : juce::Colour (0xff0b1c26),
                                 area.getTopLeft(), juce::Colour (0xff06080e), area.getBottomRight(), false);
        g.setGradientFill (bg);
        g.fillRect (area);
    }

    const float stageAlpha = roomIsOn ? 1.0f : 0.35f;

    const float srcFloorX = area.getCentreX();
    const bool isCabinetSource = (sourceIdx >= 4);
    const float floorRatio = underworld
        ? (isCabinetSource ? 0.675f : 0.680f)
        : (isCabinetSource ? 0.665f : 0.660f);
    const float srcFloorY = area.getY() + area.getHeight() * floorRatio;
    const float roomScale = underworld ? 0.88f : 0.96f;

    const size_t sIdx = static_cast<size_t> (sourceIdx);
    const auto& srcImg = assets->getSourceImage (sourceIdx);
    if (srcImg.isValid())
    {
        static constexpr std::array<float, 14> srcHeightRatios {
            0.27f, 0.28f, 0.28f, 0.24f, 0.145f, 0.195f, 0.225f, // 0..6
            0.21f, 0.195f, 0.180f,                              // 7: Line/Direct, 8: FRFR Mono, 9: FRFR Stereo
            0.235f, 0.305f, 0.225f, 0.245f                      // 10: Subway PA, 11: Arcade, 12: Walkie, 13: Boombox
        };
        const float drawH  = area.getHeight() * srcHeightRatios[sIdx] * roomScale;
        const float aspect = static_cast<float> (srcImg.getWidth()) / std::max (1.0f, static_cast<float> (srcImg.getHeight()));
        const float drawW  = drawH * aspect;

        if (sourceIdx == 9) // Dual FRFR Stereo side-by-side!
        {
            const float gapX = drawW * 0.54f;
            auto drawOneCab = [&] (float cxPos)
            {
                const float shW = std::clamp (drawW * 0.92f, 44.0f, 112.0f);
                g.setColour (juce::Colours::black.withAlpha (0.48f * stageAlpha));
                g.fillEllipse (cxPos - shW * 0.5f, srcFloorY - 4.5f, shW, 10.0f);
                g.setOpacity (stageAlpha * 0.92f);
                g.drawImage (srcImg, juce::Rectangle<float> (cxPos - drawW * 0.5f, srcFloorY - drawH + 5.0f, drawW, drawH),
                             juce::RectanglePlacement::stretchToFit);
                g.setOpacity (1.0f);
            };
            drawOneCab (srcFloorX - gapX);
            drawOneCab (srcFloorX + gapX);
        }
        else
        {
            const float shadowW = std::clamp (drawW * (sourceIdx == 12 ? 0.68f : 0.92f), 46.0f, 142.0f);
            const float shadowAlpha = (sourceIdx == 10) ? 0.34f : 0.50f;
            g.setColour (juce::Colours::black.withAlpha (shadowAlpha * stageAlpha));
            g.fillEllipse (srcFloorX - shadowW * 0.5f, srcFloorY - 4.5f, shadowW, 11.0f);

            float yNudge = isCabinetSource ? 5.0f : 7.0f;
            if (sourceIdx == 5)       yNudge += drawH * 0.165f;
            else if (sourceIdx == 10) yNudge -= drawH * 0.08f; // Subway PA con soporte superior ligeramente elevado
            else if (sourceIdx == 13) yNudge += drawH * 0.12f; // Boombox apoyado firme sobre el suelo

            g.setOpacity (stageAlpha * (sourceIdx >= 10 ? 0.95f : 0.90f));
            g.drawImage (srcImg, juce::Rectangle<float> (srcFloorX - drawW * 0.5f, srcFloorY - drawH + yNudge, drawW, drawH),
                         juce::RectanglePlacement::stretchToFit);
            g.setOpacity (1.0f);
        }
    }

    if (linkFar && roomIsOn && loadP (pMicGain[2]) > 0.005f && loadP (pMicGain[3]) > 0.005f)
    {
        const auto p3 = getStandAnchorPos (2, area);
        const auto p4 = getStandAnchorPos (3, area);
        g.setColour ((isStandFlipped (2) ? juce::Colour (0xffff3bd4) : juce::Colour (0xff2cf5ff)).withAlpha (0.55f));
        float dash[2] = { 4.0f, 4.0f };
        g.drawDashedLine (juce::Line<float> (p3, p4), dash, 2, 1.3f);
    }

    std::array<int, 4> order { 0, 1, 2, 3 };
    std::sort (order.begin(), order.end(), [this] (int a, int b)
    {
        return loadP (pMicY[static_cast<size_t> (a)]) < loadP (pMicY[static_cast<size_t> (b)]);
    });

    std::uint8_t effectiveMask = processor.getSoloMask();
    if (modeIdx == 0) effectiveMask &= static_cast<std::uint8_t> (~0x01u);
    const bool anySolo = (effectiveMask != 0);

    std::array<juce::Rectangle<float>, 4> placedTagRects {};
    int placedTagCount = 0;

    for (int idx : order)
    {
        const auto uIdx  = static_cast<size_t> (idx);
        const float gain = loadP (pMicGain[uIdx]);
        const bool mutedBySolo   = anySolo && (((effectiveMask >> idx) & 0x01u) == 0);
        const bool mutedByReverb = (modeIdx == 0 && idx == 0);
        if (gain <= 0.005f || mutedBySolo || mutedByReverb) continue;

        const bool flipped   = isStandFlipped (idx);
        const bool onCeiling = isStandOnCeiling (idx);
        const auto anchor    = getStandAnchorPos (idx, area);
        const float sc       = getStandScale (idx);
        const float vh       = getStandVisualHeight (idx, sc);
        const float my       = loadP (pMicY[uIdx]);
        const bool active    = (idx == selectedStand || idx == hoveredStand) && roomIsOn;

        const juce::Colour col = flipped
            ? juce::Colour (0xffff3bd4)
            : (idx == 0 ? juce::Colour (0xff2cf5ff)
                        : (idx == 1 ? juce::Colour (0xffa875ff) : juce::Colour (0xff48e5ff)));

        if (underworld)
        {
            const float railHalfW = juce::jmap (my, 0.0f, 1.0f, area.getWidth() * 0.28f, area.getWidth() * 0.50f);
            const float railX0 = area.getCentreX() - railHalfW;
            const float railX1 = area.getCentreX() + railHalfW;
            const float railY  = anchor.y + 3.0f;

            g.setColour (juce::Colour (0xff19202b).withAlpha (0.85f * stageAlpha));
            g.drawLine (railX0, railY, railX1, railY, 3.6f * sc);
            g.setColour (col.withAlpha ((flipped ? 0.72f : 0.34f) * stageAlpha));
            g.drawLine (railX0, railY + 1.5f * sc, railX1, railY + 1.5f * sc, 1.3f);

            const float dropY = flipped ? (12.0f * sc) : 0.0f;
            if (flipped)
            {
                g.setColour (juce::Colour (0xffff3bd4).withAlpha (0.14f * stageAlpha));
                g.fillRect (anchor.x - 10.0f * sc, anchor.y + vh + dropY, 20.0f * sc, area.getBottom() - (anchor.y + vh + dropY));
                g.setColour (juce::Colour (0xff8a9db5).withAlpha (0.85f * stageAlpha));
                g.drawLine (anchor.x, railY, anchor.x, anchor.y + dropY + 4.0f, 1.8f);
            }

            const float haloRx = (active ? 22.0f : 16.0f) * sc;
            const float haloRy = (active ? 6.0f  : 4.5f)  * sc;
            g.setColour (col.withAlpha ((active ? 0.36f : 0.18f) * stageAlpha));
            g.fillEllipse (anchor.x - haloRx, railY - haloRy, haloRx * 2.0f, haloRy * 2.0f);

            const auto& mImg = assets->subMicImgs[uIdx];
            if (mImg.isValid())
            {
                const float aspect = static_cast<float> (mImg.getWidth()) / std::max (1.0f, static_cast<float> (mImg.getHeight()));
                const float drawW  = vh * aspect;
                juce::Rectangle<float> dest (anchor.x - drawW * 0.5f, anchor.y + dropY, drawW, vh);
                g.setOpacity (stageAlpha);
                g.drawImage (mImg, dest, juce::RectanglePlacement::stretchToFit);
                g.setOpacity (1.0f);
            }
            else
            {
                drawHangingMicFallback (g, { anchor.x, anchor.y + dropY }, vh, idx, col, stageAlpha);
            }
        }
        else
        {
            const float haloRx = (active ? 24.0f : 18.0f) * sc;
            const float haloRy = (active ? 7.5f  : 5.2f)  * sc;

            g.setColour (col.withAlpha ((active ? 0.34f : 0.16f) * stageAlpha));
            g.fillEllipse (anchor.x - haloRx, anchor.y - haloRy, haloRx * 2.0f, haloRy * 2.0f);
            g.setColour (col.withAlpha ((active ? 0.95f : 0.58f) * stageAlpha));
            g.drawEllipse (anchor.x - haloRx, anchor.y - haloRy, haloRx * 2.0f, haloRy * 2.0f, active ? 1.7f : 1.0f);

            juce::Image mImg;
            float widthStretch = 1.0f;
            if (idx == 0)
                mImg = assets->alleyMicImgs[static_cast<size_t> (mainStereo ? 1 : 0)];
            else if (idx == 1)
            {
                mImg = assets->alleyMicImgs[pairW < 0.08f ? 0 : 2];
                widthStretch = (pairW < 0.08f) ? 0.92f : juce::jmap (pairW, 0.08f, 1.5f, 0.68f, 1.25f);
            }
            else if (idx == 2)
                mImg = assets->alleyFarImgs[0].isValid() ? assets->alleyFarImgs[0] : assets->alleyMicImgs[0];
            else
                mImg = assets->alleyFarImgs[1].isValid() ? assets->alleyFarImgs[1] : assets->alleyMicImgs[0];

            if (mImg.isValid())
            {
                const float aspect = static_cast<float> (mImg.getWidth()) / std::max (1.0f, static_cast<float> (mImg.getHeight()));
                const float drawW  = vh * aspect * widthStretch;

                if (onCeiling)
                {
                    juce::Rectangle<float> dest (anchor.x - drawW * 0.5f, anchor.y - 3.0f * sc, drawW, vh);
                    g.saveState();
                    g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::pi, dest.getCentreX(), dest.getCentreY()));
                    g.setOpacity (stageAlpha);
                    g.drawImage (mImg, dest, juce::RectanglePlacement::stretchToFit);
                    g.setOpacity (1.0f);
                    g.restoreState();
                }
                else
                {
                    juce::Rectangle<float> dest (anchor.x - drawW * 0.5f, anchor.y - vh + 4.0f * sc, drawW, vh);
                    g.setOpacity (stageAlpha);
                    g.drawImage (mImg, dest, juce::RectanglePlacement::stretchToFit);
                    g.setOpacity (1.0f);
                }
            }
            else
            {
                drawHangingMicFallback (g, onCeiling ? anchor : juce::Point<float> (anchor.x, anchor.y - vh), vh, idx, col, stageAlpha);
            }
        }

        juce::String tag;
        if (idx == 0)
            tag = mainStereo ? "1:CORE XY" : "1:CORE";
        else if (idx == 1)
            tag = flipped ? "2:-1 OCT" : (harmMode == 0 ? "2:DETUNE" : (harmMode == 1 ? "2:CHORUS" : "2:SLAP"));
        else if (idx == 2)
            tag = flipped ? "3:REV L" : "3:FAR L";
        else
            tag = flipped ? "4:REV R" : "4:FAR R";

        auto tagRect = getStandTagRect (idx, area);
        const float nudgeStep = onCeiling ? 16.5f : -16.5f;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            bool hit = false;
            for (int p = 0; p < placedTagCount; ++p)
            {
                if (tagRect.expanded (2.0f, 1.0f).intersects (placedTagRects[static_cast<size_t> (p)]))
                {
                    hit = true;
                    break;
                }
            }
            if (! hit) break;
            const float nextY = tagRect.getY() + nudgeStep;
            if (nextY >= area.getY() + 25.0f && nextY + tagRect.getHeight() <= area.getBottom() - 6.0f)
                tagRect.setY (nextY);
            else
                tagRect.setY (std::clamp (tagRect.getY() - nudgeStep, area.getY() + 25.0f, area.getBottom() - tagRect.getHeight() - 6.0f));
        }
        if (placedTagCount < 4)
            placedTagRects[static_cast<size_t> (placedTagCount++)] = tagRect;

        g.setColour (juce::Colour (0xff090d16).withAlpha (0.92f * stageAlpha));
        g.fillRoundedRectangle (tagRect, 3.0f);
        g.setColour (col.withAlpha (active ? 1.0f : 0.85f * stageAlpha));
        g.drawRoundedRectangle (tagRect, 3.0f, active ? 1.4f : 0.9f);
        g.setFont (juce::Font (juce::FontOptions (8.5f).withStyle ("Bold")));
        g.drawText (tag, tagRect.toNearestInt(), juce::Justification::centred);
    }

    if (freezeOn && roomIsOn)
    {
        juce::Rectangle<float> frzBadge (area.getCentreX() - 78.0f, area.getBottom() - 28.0f, 156.0f, 18.0f);
        g.setColour (juce::Colour (0xffff3bd4).withAlpha (0.26f));
        g.fillRoundedRectangle (frzBadge, 4.0f);
        g.setColour (juce::Colour (0xffff3bd4));
        g.drawRoundedRectangle (frzBadge, 4.0f, 1.3f);
        g.setColour (juce::Colour (0xfffef0ff));
        g.setFont (juce::Font (juce::FontOptions (9.4f).withStyle ("Bold")));
        g.drawText ("* INFINITE FREEZE *", frzBadge.toNearestInt(), juce::Justification::centred);
    }

    g.restoreState();

    g.setColour ((roomIsOn && freezeOn) ? juce::Colour (0xffff3bd4)
                                        : (roomIsOn ? juce::Colour (0xff2cf5ff).withAlpha (0.72f) : juce::Colour (0xff2d3c4f)));
    g.drawRoundedRectangle (area, 6.0f, (roomIsOn && freezeOn) ? 2.0f : 1.4f);

    auto topBar = area.reduced (8.0f).removeFromTop (16.0f);
    g.setColour (juce::Colour (0xff070b13).withAlpha (0.86f));
    g.fillRoundedRectangle (topBar.expanded (4.0f, 2.0f), 3.0f);

    g.setColour (juce::Colour (0xff2cf5ff).withAlpha (roomIsOn ? 1.0f : 0.50f));
    g.setFont (juce::Font (juce::FontOptions (9.4f).withStyle ("Bold")));
    juce::String roomTitle = underworld ? "HYPER  |  UNDERWORLD SUBWAY" : "SURFACE  |  NEON ALLEY";
    if (modeIdx == 0) roomTitle += "  |  100% WET";
    g.drawText (roomTitle, topBar, juce::Justification::centredLeft);

    if (! roomIsOn)
    {
        g.setColour (juce::Colour (0xff7e9bb0));
        g.drawText ("STAGE BYPASSED", topBar, juce::Justification::centredRight);
    }
    else
    {
        g.setColour (phaseOk ? juce::Colour (0xff2cf5ff) : juce::Colour (0xffff3bd4));
        g.drawText (phaseOk ? "[OK] PHASE LOCKED" : "[!] FREE DELAY (ANTI-COMB)", topBar, juce::Justification::centredRight);
    }
}

void Cyber4MicStagePad::rebuildStageStaticCache (int w, int h)
{
    const int cw = std::max (1, w);
    const int ch = std::max (1, h);
    constexpr int retinaScale = 2;

    if (! stageStaticCache.isValid() || stageStaticW != cw || stageStaticH != ch)
        stageStaticCache = juce::Image (juce::Image::RGB, cw * retinaScale, ch * retinaScale, false);

    juce::Graphics g (stageStaticCache);
    g.addTransform (juce::AffineTransform::scale (static_cast<float> (retinaScale)));
    renderStageScene (g, cw, ch);

    stageStaticW = cw;
    stageStaticH = ch;
    stageStaticDirty = false;
}

void Cyber4MicStagePad::paint (juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0) return;

    if (isDragging)
    {
        renderStageScene (g, w, h);
    }
    else
    {
        if (stageStaticDirty || ! stageStaticCache.isValid() || stageStaticW != w || stageStaticH != h)
            rebuildStageStaticCache (w, h);
        g.drawImage (stageStaticCache, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
    }

    if (showTipsOverlay)
    {
        auto area = getLocalBounds().toFloat().reduced (2.0f);
        const int roomIdx = std::clamp (static_cast<int> (loadP (pRoom)), 0, 1);
        drawTipsOverlay (g, area, roomIdx);
    }
}

void Cyber4MicStagePad::mouseMove (const juce::MouseEvent& e)
{
    auto area = getLocalBounds().toFloat().reduced (2.0f);
    float dist = 0.0f;
    const int nearest = findTargetStand (e.position, area, dist, true);
    const int newHover = (dist < 42.0f) ? nearest : -1;

    if (newHover != hoveredStand)
    {
        hoveredStand = newHover;
        stageStaticDirty = true;
        setMouseCursor (hoveredStand >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void Cyber4MicStagePad::mouseExit (const juce::MouseEvent&)
{
    if (hoveredStand != -1) { hoveredStand = -1; stageStaticDirty = true; repaint(); }
    if (! isDragging) setMouseCursor (juce::MouseCursor::NormalCursor);
}

void Cyber4MicStagePad::mouseDown (const juce::MouseEvent& e)
{
    auto area = getLocalBounds().toFloat().reduced (2.0f);
    float dist = 0.0f;
    const int target = findTargetStand (e.position, area, dist, true);
    if (dist >= 1e8f) return;

    setSelectedStand (target);
    isDragging = true;
    beginDragGesture (selectedStand);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);

    const auto currentAnchor = getStandAnchorPos (selectedStand, area);
    dragStartAnchor = currentAnchor;
    dragAxisLock = 0;

    if (dist < 50.0f)
        dragOffset = currentAnchor - e.position;
    else
    {
        dragOffset = { 0.0f, 0.0f };
        dragStartAnchor = e.position;
        updateStandFromAnchorPoint (selectedStand, e.position, area);
    }
    repaint();
}

void Cyber4MicStagePad::mouseDoubleClick (const juce::MouseEvent& e)
{
    auto area = getLocalBounds().toFloat().reduced (2.0f);
    float dist = 0.0f;
    const int nearest = findTargetStand (e.position, area, dist, true);
    if (dist < 50.0f)
    {
        setSelectedStand (nearest);
        centerStand (nearest);
    }
}

void Cyber4MicStagePad::mouseDrag (const juce::MouseEvent& e)
{
    if (! isDragging) return;
    auto area = getLocalBounds().toFloat().reduced (2.0f);
    auto targetAnchor = e.position + dragOffset;

    if (e.mods.isShiftDown())
    {
        const float dx = std::abs (targetAnchor.x - dragStartAnchor.x);
        const float dy = std::abs (targetAnchor.y - dragStartAnchor.y);
        if (dragAxisLock == 0 && (dx > 4.0f || dy > 4.0f))
            dragAxisLock = (dx >= dy) ? 1 : 2;
        if (dragAxisLock == 1)      targetAnchor.y = dragStartAnchor.y;
        else if (dragAxisLock == 2) targetAnchor.x = dragStartAnchor.x;
    }
    else
    {
        dragAxisLock = 0;
    }

    updateStandFromAnchorPoint (selectedStand, targetAnchor, area);
}

void Cyber4MicStagePad::mouseUp (const juce::MouseEvent& e)
{
    isDragging = false;
    dragAxisLock = 0;
    endDragGesture();
    lastSnapshot = captureSnapshot();
    snapshotInitialized = true;
    stageStaticDirty = true;
    repaint();
    mouseMove (e);
}

void Cyber4MicStagePad::updateStandFromAnchorPoint (int idx, juce::Point<float> targetAnchor, juce::Rectangle<float> area)
{
    const bool underworld = (static_cast<int> (loadP (pRoom)) != 0);
    float normY = 0.5f;
    if (isStandOnCeiling (idx))
    {
        const float yBack  = area.getY() + area.getHeight() * (underworld ? 0.38f : 0.36f);
        const float yFront = area.getY() + (underworld ? 42.0f : 26.0f);
        normY = juce::jlimit (0.0f, 1.0f, (yBack - targetAnchor.y) / std::max (1.0f, yBack - yFront));
    }
    else
    {
        const float yTop = area.getY() + area.getHeight() * 0.65f;
        const float yBot = area.getBottom() - 12.0f;
        normY = juce::jlimit (0.0f, 1.0f, (targetAnchor.y - yTop) / std::max (1.0f, yBot - yTop));
    }

    const float halfW = juce::jmap (normY, 0.0f, 1.0f, area.getWidth() * 0.22f, area.getWidth() * 0.44f);
    float normX = juce::jlimit (0.0f, 1.0f, 0.5f + 0.5f * ((targetAnchor.x - area.getCentreX()) / std::max (1.0f, halfW)));

    if (snapToCenter && std::abs (normX - 0.5f) < 0.032f)
        normX = 0.5f;

    const juce::String pfx = "mic" + juce::String (idx + 1);
    if (auto* pX = apvts.getParameter (pfx + "X")) pX->setValueNotifyingHost (normX);
    if (auto* pY = apvts.getParameter (pfx + "Y")) pY->setValueNotifyingHost (normY);

    if (linkFar && (idx == 2 || idx == 3))
    {
        const int partner = (idx == 2) ? 3 : 2;
        const juce::String partnerPfx = "mic" + juce::String (partner + 1);
        if (auto* ppX = apvts.getParameter (partnerPfx + "X")) ppX->setValueNotifyingHost (1.0f - normX);
        if (auto* ppY = apvts.getParameter (partnerPfx + "Y")) ppY->setValueNotifyingHost (normY);
    }

    lastSnapshot = captureSnapshot();
    snapshotInitialized = true;
    if (! isDragging)
        stageStaticDirty = true;
    repaint();
}

//==============================================================================
// ShangriLab2077Editor v2.0.0 (3 Vistas + Rack 1260x470 + 35 Presets + A/B + PACK)
//==============================================================================
ShangriLab2077Editor::ShangriLab2077Editor (ShangriLab2077Processor& p)
    : AudioProcessorEditor (&p), audioProcessor (p), vuMeter (p), roomPad (p)
{
    setOpaque (true);
    setLookAndFeel (&cyberLAF);

    canvasRoot.onPaint = [this] (juce::Graphics& g)
    {
        const int logH = (viewMode == CyberViewMode::Rack) ? 470 : 790;
        const auto& bgImg = assets->getOrCreateEditorBg (1260, logH, viewMode);
        g.drawImage (bgImg, juce::Rectangle<float> (0.0f, 0.0f, 1260.0f, static_cast<float> (logH)), juce::RectanglePlacement::stretchToFit);
    };
    canvasRoot.setBounds (0, 0, 1260, 790);
    addAndMakeVisible (canvasRoot);

    pMode        = audioProcessor.apvts.getRawParameterValue ("mode");
    pSource      = audioProcessor.apvts.getRawParameterValue ("source");
    pRoom        = audioProcessor.apvts.getRawParameterValue ("room");
    pRoomOn      = audioProcessor.apvts.getRawParameterValue ("roomOn");
    pMic2Flipped = audioProcessor.apvts.getRawParameterValue ("mic2Flipped");
    pFarFlipped  = audioProcessor.apvts.getRawParameterValue ("farFlipped");
    pDelaySync   = audioProcessor.apvts.getRawParameterValue ("delaySync");
    pChamberType = audioProcessor.apvts.getRawParameterValue ("chamberType");
    pEqOn        = audioProcessor.apvts.getRawParameterValue ("eqOn");
    pMicEqOn[0]  = audioProcessor.apvts.getRawParameterValue ("eqMic2On");
    pMicEqOn[1]  = audioProcessor.apvts.getRawParameterValue ("eqMic3On");
    pMicEqOn[2]  = audioProcessor.apvts.getRawParameterValue ("eqMic4On");

    canvasRoot.addAndMakeVisible (vuMeter);
    canvasRoot.addAndMakeVisible (roomPad);
    roomPad.onSelectedStandChanged = [this] (int selIdx) { updateSelectedStandButtonsUI (selIdx); };

    presetLbl.setText ("PRESET", juce::dontSendNotification);
    presetLbl.setColour (juce::Label::textColourId, juce::Colour (0xff2cf5ff));
    presetLbl.setFont (juce::Font (juce::FontOptions (9.4f).withStyle ("Bold")));
    canvasRoot.addAndMakeVisible (presetLbl);

    prevPresetBtn.onClick = [this] { stepPreset (-1); };
    nextPresetBtn.onClick = [this] { stepPreset (1); };
    presetMenuBtn.onClick = [this] { showPresetPackMenu(); };
    canvasRoot.addAndMakeVisible (prevPresetBtn);
    canvasRoot.addAndMakeVisible (presetBox);
    canvasRoot.addAndMakeVisible (nextPresetBtn);
    canvasRoot.addAndMakeVisible (presetMenuBtn);

    presetBox.onChange = [this]
    {
        const int id = presetBox.getSelectedId();
        if (id > 0)
            selectPresetByMenuId (id);
    };

    const juce::String savedPresetPath = audioProcessor.apvts.state.getProperty ("currentPresetPath").toString();
    const int savedPresetIdx = static_cast<int> (audioProcessor.apvts.state.getProperty ("currentPreset", 0));
    rebuildPresetMenu (savedPresetPath, savedPresetIdx);

    abABtn.setClickingTogglesState (false);
    abBBtn.setClickingTogglesState (false);
    abABtn.onClick    = [this] { audioProcessor.selectAbSlot (0); updateAbButtonsUI(); };
    abBBtn.onClick    = [this] { audioProcessor.selectAbSlot (1); updateAbButtonsUI(); };
    abCopyBtn.onClick = [this] { audioProcessor.copyActiveAbToOther(); updateAbButtonsUI(); };
    canvasRoot.addAndMakeVisible (abABtn);
    canvasRoot.addAndMakeVisible (abBBtn);
    canvasRoot.addAndMakeVisible (abCopyBtn);

    const bool savedMono = static_cast<bool> (audioProcessor.apvts.state.getProperty ("monoCheck", false));
    monoCheckBtn.setToggleState (savedMono, juce::dontSendNotification);
    audioProcessor.setMonoCheck (savedMono);
    monoCheckBtn.onClick = [this]
    {
        const bool m = monoCheckBtn.getToggleState();
        audioProcessor.setMonoCheck (m);
        audioProcessor.apvts.state.setProperty ("monoCheck", m, nullptr);
    };
    canvasRoot.addAndMakeVisible (monoCheckBtn);

    const bool savedIoLock = static_cast<bool> (audioProcessor.apvts.state.getProperty ("ioLock", false));
    ioLockBtn.setToggleState (savedIoLock, juce::dontSendNotification);
    ioLockBtn.onClick = [this]
    {
        audioProcessor.apvts.state.setProperty ("ioLock", ioLockBtn.getToggleState(), nullptr);
    };
    canvasRoot.addAndMakeVisible (ioLockBtn);

    const bool savedSnap = static_cast<bool> (audioProcessor.apvts.state.getProperty ("snapCenter", true));
    snapCenterBtn.setToggleState (savedSnap, juce::dontSendNotification);
    roomPad.setSnapToCenter (savedSnap);
    snapCenterBtn.onClick = [this]
    {
        const bool st = snapCenterBtn.getToggleState();
        roomPad.setSnapToCenter (st);
        audioProcessor.apvts.state.setProperty ("snapCenter", st, nullptr);
    };
    canvasRoot.addAndMakeVisible (snapCenterBtn);

    const bool savedLink = static_cast<bool> (audioProcessor.apvts.state.getProperty ("link34", true));
    link34Btn.setToggleState (savedLink, juce::dontSendNotification);
    roomPad.setLinkFar (savedLink);
    link34Btn.onClick = [this]
    {
        const bool st = link34Btn.getToggleState();
        roomPad.setLinkFar (st);
        audioProcessor.apvts.state.setProperty ("link34", st, nullptr);
    };
    canvasRoot.addAndMakeVisible (link34Btn);

    centerSelBtn.onClick = [this] { roomPad.centerStand (roomPad.getSelectedStand()); };
    canvasRoot.addAndMakeVisible (centerSelBtn);

    hqModeBtn.onClick = [this] { updateHqModeButtonText(); };
    canvasRoot.addAndMakeVisible (hqModeBtn);

    tipsBtn.setClickingTogglesState (true);
    tipsBtn.onClick = [this] { roomPad.setShowTipsOverlay (tipsBtn.getToggleState()); };
    canvasRoot.addAndMakeVisible (tipsBtn);

    for (auto* vb : { &viewRackBtn, &viewStudioBtn, &viewStageBtn })
    {
        vb->getProperties().set ("consoleKeycap", true);
        vb->setColour (juce::TextButton::textColourOffId, juce::Colour (0xff9ec7d6));
        vb->setColour (juce::TextButton::textColourOnId,  juce::Colour (0xffeefaff));
    }
    viewRackBtn.onClick   = [this] { setViewMode (CyberViewMode::Rack); };
    viewStudioBtn.onClick = [this] { setViewMode (CyberViewMode::Studio); };
    viewStageBtn.onClick  = [this] { setViewMode (CyberViewMode::Stage); };
    canvasRoot.addAndMakeVisible (viewRackBtn);
    canvasRoot.addAndMakeVisible (viewStudioBtn);
    canvasRoot.addAndMakeVisible (viewStageBtn);

    rackStageBtn.onClick = [this]
    {
        if (auto* pr = audioProcessor.apvts.getParameter ("roomOn"))
        {
            pr->beginChangeGesture();
            pr->setValueNotifyingHost (rackStageBtn.getToggleState() ? 1.0f : 0.0f);
            pr->endChangeGesture();
        }
        updateRackStageStatusUI();
    };
    canvasRoot.addAndMakeVisible (rackStageBtn);

    auto setupSolo = [this] (juce::TextButton& b, int idx)
    {
        b.setClickingTogglesState (true);
        b.setTooltip ("Solo Stand " + juce::String (idx + 1));
        b.onClick = [this, idx]
        {
            std::uint8_t mask = audioProcessor.getSoloMask();
            if (link34Btn.getToggleState() && (idx == 2 || idx == 3))
            {
                const bool bothOn = ((mask & 0x0Cu) == 0x0Cu);
                if (bothOn) mask = static_cast<std::uint8_t> (mask & ~0x0Cu);
                else        mask = static_cast<std::uint8_t> (mask | 0x0Cu);
            }
            else
            {
                mask = static_cast<std::uint8_t> (mask ^ (1u << idx));
            }
            audioProcessor.setSoloMask (mask);
            updateSoloButtonsUI();
            roomPad.invalidateStage();
        };
        canvasRoot.addAndMakeVisible (b);
    };
    setupSolo (solo1Btn, 0);
    setupSolo (solo2Btn, 1);
    setupSolo (solo3Btn, 2);
    setupSolo (solo4Btn, 3);

    mic2FlipBtn.setClickingTogglesState (true);
    mic2FlipBtn.setTooltip ("FLIP Stand 2 upside down -> Mono-Safe -1 OCT Sub Octaver");
    canvasRoot.addAndMakeVisible (mic2FlipBtn);

    farFlipBtn.setClickingTogglesState (true);
    farFlipBtn.setTooltip ("FLIP Stands 3+4 upside down -> Stereo Asymmetric REVERSE Grains");
    canvasRoot.addAndMakeVisible (farFlipBtn);

    canvasRoot.addAndMakeVisible (phaseAlignBtn);
    canvasRoot.addAndMakeVisible (phaseInvBtn);
    canvasRoot.addAndMakeVisible (cyberFxOnBtn);
    canvasRoot.addAndMakeVisible (freezeBtn);
    canvasRoot.addAndMakeVisible (roomDeMudBtn);
    canvasRoot.addAndMakeVisible (mainStereoBtn);
    canvasRoot.addAndMakeVisible (roomOnBtn);
    canvasRoot.addAndMakeVisible (delaySyncBtn);
    canvasRoot.addAndMakeVisible (chamberOnBtn);
    eqSlotMainBtn.onClick = [this] { setActiveEqSlot (0); };
    eqSlotMic2Btn.onClick = [this] { setActiveEqSlot (1); };
    eqSlotMic3Btn.onClick = [this] { setActiveEqSlot (2); };
    eqSlotMic4Btn.onClick = [this] { setActiveEqSlot (3); };
    canvasRoot.addAndMakeVisible (eqSlotMainBtn);
    canvasRoot.addAndMakeVisible (eqSlotMic2Btn);
    canvasRoot.addAndMakeVisible (eqSlotMic3Btn);
    canvasRoot.addAndMakeVisible (eqSlotMic4Btn);

    eqSlotInfoLbl.setJustificationType (juce::Justification::centredRight);
    eqSlotInfoLbl.setColour (juce::Label::textColourId, juce::Colour (0xff7da7bd));
    eqSlotInfoLbl.setFont (juce::Font (juce::FontOptions (8.2f).withStyle ("Bold")));
    canvasRoot.addAndMakeVisible (eqSlotInfoLbl);

    canvasRoot.addAndMakeVisible (eqOnBtn);
    canvasRoot.addAndMakeVisible (compOnBtn);
    canvasRoot.addAndMakeVisible (compScLinkBtn);
    canvasRoot.addAndMakeVisible (compScFiltBtn);
    canvasRoot.addAndMakeVisible (parCompOnBtn);

    vuModeBtn.onClick = [this]
    {
        const bool next = ! vuMeter.isShowingGainReduction();
        vuMeter.setShowGainReduction (next);
        vuModeBtn.setButtonText (next ? "VU: GR" : "VU: OUT");
    };
    canvasRoot.addAndMakeVisible (vuModeBtn);

    loadIRBtn.onClick = [this] { openIRFileChooser(); };
    canvasRoot.addAndMakeVisible (loadIRBtn);

    lastIrName = audioProcessor.getLoadedIRName();
    irNameLbl.setText (lastIrName, juce::dontSendNotification);
    irNameLbl.setJustificationType (juce::Justification::centredLeft);
    irNameLbl.setColour (juce::Label::textColourId, juce::Colour (0xff9ec7d6));
    irNameLbl.setFont (juce::Font (juce::FontOptions (9.2f)));
    canvasRoot.addAndMakeVisible (irNameLbl);

    setupCombo (modeBox,      { "Reverb (100% Wet)", "Cyber Stage" }, modeLbl, "MODE");
    setupCombo (chainBox,     { "EQ-Comp -> Stage / FX", "Comp-EQ -> Stage / FX", "Stage -> EQ-Comp -> FX", "Stage -> Comp-EQ -> FX", "Stage / FX -> Comp-EQ" }, chainLbl, "ROUTING");
    setupCombo (fxRouteBox,   { "Pre-Stage", "Post-Stage", "Wet Only" }, fxRouteLbl, "FX ROUTE");
    setupCombo (sourceBox,    {
        "Vocals", "Drums", "Synth / Keys", "Cyber Monitors",
        "Guitar Cab (Mono)", "Guitar Cab (Stereo)", "Bass / 808 Sub",
        "Line / Direct", "FRFR Cab (Mono)", "FRFR Cab (Stereo)",
        "Subway PA", "Arcade Cabinet", "Walkie-Talkie", "Cassette Boombox"
    }, sourceLbl, "STAGE SOURCE");
    setupCombo (roomBox,      { "SURFACE (Neon Alley)", "HYPER (Underworld)" }, roomLbl, "DIMENSION");
    setupCombo (harmModeBox,  { "DETUNE (Discord)", "CYBER CHORUS", "CYBER SLAP" }, harmModeLbl, "STAND 2 MODE");
    setupCombo (driveModeBox, { "Neon Fold (Synth)", "Cyber Fuzz (Grit)", "VHS Chrome (Dark)" }, driveModeLbl, "DRIVE CIRCUIT");
    setupCombo (chamberBox,   { "Reverse Sync Delay", "Cyber Phase-Flange", "Dark Shimmer Hall", "Metallic Slap / Tunnel", "Custom WAV IR" }, chamberLbl, "GLITCH / SHIMMER");
    setupCombo (eqModeBox,    { "Clean 2077 (Flat)", "Cassette (Warm)", "12-Bit DAC (Crunch)", "Broken Radio (Mid)" }, eqModeLbl, "LO-FI FLAVOR");
    setupCombo (compBox,      { "OTT Dark (3-Band)", "VCA Smash (Bus)", "Gate / Slicer (Chop)" }, compLbl, "DYN ENGINE");
    setupCombo (parRouteBox,  { "All Bus", "Stage Mics", "Glitch / Ch", "1:CORE Mic" }, parRouteLbl, "PAR ROUTE");

    setupKnob (bitcrushSlider, bitcrushLbl, "BITCRUSH",    360);
    setupKnob (warbleSlider,   warbleLbl,   "VHS WARBLE",  360);
    setupKnob (inGainSlider,   inGainLbl,   "INPUT",       360);
    setupKnob (driveSlider,    driveLbl,    "CYBER DRIVE", 360);

    setupStandKnob (mic1GainSlider, mic1SelBtn, "1: CORE",   0);
    setupStandKnob (mic2GainSlider, mic2SelBtn, "2: HARM",   1);
    setupStandKnob (mic3GainSlider, mic3SelBtn, "3: FAR L",  2);
    setupStandKnob (mic4GainSlider, mic4SelBtn, "4: FAR R",  3);
    updateSelectedStandButtonsUI (0);

    auto beginFarLink = [this] (int standIdx, int partnerIdx)
    {
        roomPad.setSelectedStand (standIdx);
        endLinkedFarGesture();
        if (link34Btn.getToggleState())
        {
            const juce::String dstId = "mic" + juce::String (partnerIdx + 1) + "Gain";
            if (auto* pDst = audioProcessor.apvts.getParameter (dstId))
            {
                pDst->beginChangeGesture();
                linkedFarPartnerIdx = partnerIdx;
            }
        }
    };

    mic3GainSlider.onDragStart = [beginFarLink] { beginFarLink (2, 3); };
    mic4GainSlider.onDragStart = [beginFarLink] { beginFarLink (3, 2); };
    mic3GainSlider.onDragEnd   = [this] { endLinkedFarGesture(); };
    mic4GainSlider.onDragEnd   = [this] { endLinkedFarGesture(); };

    auto syncFarGain = [this] (int srcStand, int dstStand, juce::Slider& srcSlider, juce::Slider& dstSlider)
    {
        if (syncingFarGains || isApplyingPreset || ! link34Btn.getToggleState() || ! srcSlider.isMouseButtonDown())
            return;

        syncingFarGains = true;
        const juce::String srcId = "mic" + juce::String (srcStand + 1) + "Gain";
        const juce::String dstId = "mic" + juce::String (dstStand + 1) + "Gain";
        if (auto* pSrc = audioProcessor.apvts.getParameter (srcId))
        {
            if (auto* pDst = audioProcessor.apvts.getParameter (dstId))
            {
                const float normVal = pSrc->getValue();
                pDst->setValueNotifyingHost (normVal);
                dstSlider.setValue (pDst->convertFrom0to1 (normVal), juce::dontSendNotification);
            }
        }
        syncingFarGains = false;
    };

    mic3GainSlider.onValueChange = [this, syncFarGain] { syncFarGain (2, 3, mic3GainSlider, mic4GainSlider); };
    mic4GainSlider.onValueChange = [this, syncFarGain] { syncFarGain (3, 2, mic4GainSlider, mic3GainSlider); };

    setupKnob (pairWidthSlider, pairWidthLbl, "HARM WIDE",    350);
    setupKnob (roomAtkSlider,   roomAtkLbl,   "STAGE ATTACK", 350);
    setupKnob (airTailSlider,   airTailLbl,   "AIR / TAIL",   350);
    setupKnob (chMixSlider,     chMixLbl,     "SEND",        360);
    setupKnob (chDecaySlider,   chDecayLbl,   "FEEDBACK",    360);
    setupKnob (chPreSlider,     chPreLbl,     "TIME / NOTE", 360);
    setupKnob (chWidthSlider,   chWidthLbl,   "WIDTH",       360);

    setupKnob (eqHpfSlider, eqHpfLbl, "HPF", 380);
    setupKnob (eqLpfSlider, eqLpfLbl, "LPF", 380);
    static constexpr std::array<const char*, 6> bandLblTxt { "60", "220", "750", "2k", "5k", "12k" };
    for (size_t b = 0; b < 6; ++b)
        setupEqFader (eqBandSliders[b], eqBandLbls[b], bandLblTxt[b]);

    setupKnob (compThreshSlider, compThreshLbl, "THRESHOLD", 400);
    setupKnob (compMixSlider,    compMixLbl,    "MIX",       400);
    setupKnob (parAmtSlider,     parAmtLbl,     "PAR BLEND", 380);
    setupKnob (outGainSlider,    outGainLbl,    "OUTPUT",    360);

    auto& v = audioProcessor.apvts;
    phaseAlignAtt = std::make_unique<ButtonAtt> (v, "phaseAlign",  phaseAlignBtn);
    phaseInvAtt   = std::make_unique<ButtonAtt> (v, "phaseInvert", phaseInvBtn);
    hqModeAtt     = std::make_unique<ButtonAtt> (v, "hqMode",      hqModeBtn);
    cyberFxOnAtt  = std::make_unique<ButtonAtt> (v, "cyberFxOn",   cyberFxOnBtn);
    freezeAtt     = std::make_unique<ButtonAtt> (v, "freezeOn",    freezeBtn);
    roomDeMudAtt  = std::make_unique<ButtonAtt> (v, "roomDeMud",   roomDeMudBtn);
    mainStereoAtt = std::make_unique<ButtonAtt> (v, "mainStereo",  mainStereoBtn);
    roomOnAtt     = std::make_unique<ButtonAtt> (v, "roomOn",      roomOnBtn);
    mic2FlipAtt   = std::make_unique<ButtonAtt> (v, "mic2Flipped", mic2FlipBtn);
    farFlipAtt    = std::make_unique<ButtonAtt> (v, "farFlipped",  farFlipBtn);
    delaySyncAtt  = std::make_unique<ButtonAtt> (v, "delaySync",   delaySyncBtn);
    chamberOnAtt  = std::make_unique<ButtonAtt> (v, "chamberOn",   chamberOnBtn);
    eqOnAtt       = std::make_unique<ButtonAtt> (v, "eqOn",        eqOnBtn);
    compOnAtt     = std::make_unique<ButtonAtt> (v, "compOn",      compOnBtn);
    compScLinkAtt = std::make_unique<ButtonAtt> (v, "compScLink",  compScLinkBtn);
    compScFiltAtt = std::make_unique<ButtonAtt> (v, "compScFilter",compScFiltBtn);
    parCompOnAtt  = std::make_unique<ButtonAtt> (v, "parCompOn",   parCompOnBtn);
    updateHqModeButtonText();

    modeAtt      = std::make_unique<ComboAtt> (v, "mode",         modeBox);
    chainAtt     = std::make_unique<ComboAtt> (v, "chainOrder",   chainBox);
    fxRouteAtt   = std::make_unique<ComboAtt> (v, "cyberFxRoute", fxRouteBox);
    sourceAtt    = std::make_unique<ComboAtt> (v, "source",       sourceBox);
    roomAtt      = std::make_unique<ComboAtt> (v, "room",         roomBox);
    harmModeAtt  = std::make_unique<ComboAtt> (v, "mic2HarmMode", harmModeBox);
    driveModeAtt = std::make_unique<ComboAtt> (v, "driveMode",    driveModeBox);
    chamberAtt   = std::make_unique<ComboAtt> (v, "chamberType",  chamberBox);
    eqModeAtt    = std::make_unique<ComboAtt> (v, "eqMode",       eqModeBox);
    compAtt      = std::make_unique<ComboAtt> (v, "compType",     compBox);
    parRouteAtt  = std::make_unique<ComboAtt> (v, "parCompRoute", parRouteBox);

    sourceBox.onUserPopupOpened = [this]
    {
        sourcePopupWasActive = true;
        sourceGraceTicks = 4;
    };

    sourceBox.onChange = [this]
    {
        if (! isApplyingPreset && (sourceBox.isPopupActive() || sourcePopupWasActive))
        {
            sourcePopupWasActive = false;
            sourceGraceTicks = 0;
            const int srcIdx = sourceBox.getSelectedItemIndex();
            // En Line / Direct (7) el usuario elige libremente CORE XY (Mono o Estereo)
            if (srcIdx != 7)
            {
                const bool isMonoSource = (srcIdx == 0 || srcIdx == 4 || srcIdx == 6 || srcIdx == 8
                                           || srcIdx == 10 || srcIdx == 11 || srcIdx == 12);
                if (auto* pMainSt = audioProcessor.apvts.getParameter ("mainStereo"))
                {
                    pMainSt->beginChangeGesture();
                    pMainSt->setValueNotifyingHost (isMonoSource ? 0.0f : 1.0f);
                    pMainSt->endChangeGesture();
                }
            }
        }
        roomPad.invalidateStage();
    };

    bitcrushAtt   = std::make_unique<SliderAtt> (v, "bitcrushAmt",     bitcrushSlider);
    warbleAtt     = std::make_unique<SliderAtt> (v, "warbleAmt",       warbleSlider);
    inGainAtt     = std::make_unique<SliderAtt> (v, "inputGain",       inGainSlider);
    driveAtt      = std::make_unique<SliderAtt> (v, "driveAmount",     driveSlider);
    mic1GainAtt   = std::make_unique<SliderAtt> (v, "mic1Gain",        mic1GainSlider);
    mic2GainAtt   = std::make_unique<SliderAtt> (v, "mic2Gain",        mic2GainSlider);
    mic3GainAtt   = std::make_unique<SliderAtt> (v, "mic3Gain",        mic3GainSlider);
    mic4GainAtt   = std::make_unique<SliderAtt> (v, "mic4Gain",        mic4GainSlider);
    pairWidthAtt  = std::make_unique<SliderAtt> (v, "pairSpread",      pairWidthSlider);
    roomAtkAtt    = std::make_unique<SliderAtt> (v, "roomAttack",      roomAtkSlider);
    airTailAtt    = std::make_unique<SliderAtt> (v, "roomAirTail",     airTailSlider);
    chMixAtt      = std::make_unique<SliderAtt> (v, "chamberMix",      chMixSlider);
    chDecayAtt    = std::make_unique<SliderAtt> (v, "chamberDecay",    chDecaySlider);
    chPreAtt      = std::make_unique<SliderAtt> (v, "chamberPreDelay", chPreSlider);
    chWidthAtt    = std::make_unique<SliderAtt> (v, "chamberWidth",    chWidthSlider);
    eqHpfAtt      = std::make_unique<SliderAtt> (v, "eqHpf",           eqHpfSlider);
    eqLpfAtt      = std::make_unique<SliderAtt> (v, "eqLpf",           eqLpfSlider);
    for (size_t b = 0; b < 6; ++b)
        eqBandAtts[b] = std::make_unique<SliderAtt> (v, "eqBand" + juce::String (static_cast<int> (b) + 1), eqBandSliders[b]);
    compThreshAtt = std::make_unique<SliderAtt> (v, "compThresh",      compThreshSlider);
    compMixAtt    = std::make_unique<SliderAtt> (v, "compMix",         compMixSlider);
    parAmtAtt     = std::make_unique<SliderAtt> (v, "parCompAmt",      parAmtSlider);
    outGainAtt    = std::make_unique<SliderAtt> (v, "outputGain",      outGainSlider);

    eqOnBtn.onClick = [this]
    {
        if (! isSwitchingEqSlot && ! isApplyingPreset)
            mirrorEqParamIfLinked ("On", eqOnBtn.getToggleState() ? 1.0f : 0.0f);
        updateEqSlotButtonsUI();
    };
    eqModeBox.onChange = [this]
    {
        if (! isSwitchingEqSlot && ! isApplyingPreset)
            mirrorEqParamIfLinked ("Mode", static_cast<float> (std::max (0, eqModeBox.getSelectedItemIndex())));
    };
    eqHpfSlider.onValueChange = [this]
    {
        if (! isSwitchingEqSlot && ! isApplyingPreset && eqHpfSlider.isMouseButtonDown())
            mirrorEqParamIfLinked ("Hpf", static_cast<float> (eqHpfSlider.getValue()));
    };
    eqLpfSlider.onValueChange = [this]
    {
        if (! isSwitchingEqSlot && ! isApplyingPreset && eqLpfSlider.isMouseButtonDown())
            mirrorEqParamIfLinked ("Lpf", static_cast<float> (eqLpfSlider.getValue()));
    };
    for (size_t b = 0; b < 6; ++b)
    {
        eqBandSliders[b].onValueChange = [this, b]
        {
            if (! isSwitchingEqSlot && ! isApplyingPreset && eqBandSliders[b].isMouseButtonDown())
                mirrorEqParamIfLinked ("Band" + juce::String (static_cast<int> (b) + 1),
                                       static_cast<float> (eqBandSliders[b].getValue()));
        };
    }

    updateSoloButtonsUI();
    updateFlipButtonsUI();
    updateDelayTimeFormatting();
    updateModeVisuals (pMode != nullptr ? static_cast<int> (pMode->load (std::memory_order_relaxed)) : 1);
    updateAbButtonsUI();
    updateEqSlotButtonsUI();
    const int savedViewInt = std::clamp (static_cast<int> (audioProcessor.apvts.state.getProperty ("viewMode", 1)), 0, 2);
    viewMode = static_cast<CyberViewMode> (savedViewInt);
    if (viewMode == CyberViewMode::Rack && activeEqSlot != 0)
        setActiveEqSlot (0);
    updateViewModeButtonsUI();
    updateRackStageStatusUI();
    lastStateRevision = audioProcessor.getStateRevision();

    const int initLogH = (viewMode == CyberViewMode::Rack) ? 470 : 790;
    const double initAspect = 1260.0 / static_cast<double> (initLogH);
    const int initMinH = static_cast<int> (std::floor (945.0 / initAspect));
    const int initMaxH = static_cast<int> (std::ceil  (1701.0 / initAspect));
    canvasRoot.setBounds (0, 0, 1260, initLogH);
    layoutControls();

    const float savedScale = std::clamp (static_cast<float> (audioProcessor.apvts.state.getProperty ("uiScale", 1.0)), 0.75f, 1.35f);
    lastSavedUiScale = savedScale;
    pendingUiScale   = savedScale;
    setResizable (true, true);
    setResizeLimits (945, initMinH, 1701, initMaxH);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio (initAspect);
    setSize (static_cast<int> (std::round (1260.0f * savedScale)),
             static_cast<int> (std::round (static_cast<float> (initLogH) * savedScale)));

    startTimerHz (12);
}

ShangriLab2077Editor::~ShangriLab2077Editor()
{
    endLinkedFarGesture();
    canvasRoot.removeAllChildren();
    setLookAndFeel (nullptr);
}

void ShangriLab2077Editor::endLinkedFarGesture()
{
    if (linkedFarPartnerIdx < 0) return;
    const juce::String dstId = "mic" + juce::String (linkedFarPartnerIdx + 1) + "Gain";
    if (auto* pDst = audioProcessor.apvts.getParameter (dstId))
        pDst->endChangeGesture();
    linkedFarPartnerIdx = -1;
}

void ShangriLab2077Editor::syncUiPrefsFromState()
{
    const auto rev = audioProcessor.getStateRevision();
    if (rev == lastStateRevision)
        return;
    lastStateRevision = rev;

    const bool savedSnap = static_cast<bool> (audioProcessor.apvts.state.getProperty ("snapCenter", true));
    snapCenterBtn.setToggleState (savedSnap, juce::dontSendNotification);
    roomPad.setSnapToCenter (savedSnap);

    const bool savedLink = static_cast<bool> (audioProcessor.apvts.state.getProperty ("link34", true));
    link34Btn.setToggleState (savedLink, juce::dontSendNotification);
    roomPad.setLinkFar (savedLink);

    const bool savedMono = static_cast<bool> (audioProcessor.apvts.state.getProperty ("monoCheck", false));
    monoCheckBtn.setToggleState (savedMono, juce::dontSendNotification);
    audioProcessor.setMonoCheck (savedMono);

    const bool savedIoLock = static_cast<bool> (audioProcessor.apvts.state.getProperty ("ioLock", false));
    ioLockBtn.setToggleState (savedIoLock, juce::dontSendNotification);

    const juce::String savedPresetPath = audioProcessor.apvts.state.getProperty ("currentPresetPath").toString();
    const int savedPreset = static_cast<int> (audioProcessor.apvts.state.getProperty ("currentPreset", 0));
    syncPresetBoxSelectionOnly (savedPresetPath, savedPreset);
    updateAbButtonsUI();
    updateFlipButtonsUI();
    updateDelayTimeFormatting();
    updateRackStageStatusUI();
    roomPad.invalidateStage();
}

void ShangriLab2077Editor::timerCallback()
{
    if (! isShowing()) return;

    if (viewSwitchGraceTicks > 0)
    {
        if (--viewSwitchGraceTicks == 0)
            resized();
    }

    if (uiScaleDirty && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
    {
        uiScaleDirty = false;
        if (std::abs (pendingUiScale - lastSavedUiScale) > 0.005f)
        {
            lastSavedUiScale = pendingUiScale;
            audioProcessor.apvts.state.setProperty ("uiScale", static_cast<double> (pendingUiScale), nullptr);
        }
    }

    syncUiPrefsFromState();

    if (sourceBox.isPopupActive())
    {
        sourcePopupWasActive = true;
        sourceGraceTicks = 4;
    }
    else if (sourceGraceTicks > 0)
    {
        if (--sourceGraceTicks == 0)
            sourcePopupWasActive = false;
    }

    if (hqModeBtn.getToggleState() != lastHqBtnState)
        updateHqModeButtonText();

    const int modeIdx = pMode != nullptr ? static_cast<int> (pMode->load (std::memory_order_relaxed)) : 1;
    if (modeIdx != lastModeIdx)
        updateModeVisuals (modeIdx);

    const bool rmOnNow  = (pRoomOn == nullptr) || (pRoomOn->load (std::memory_order_relaxed) >= 0.5f);
    const int  rmIdxNow = pRoom != nullptr ? static_cast<int> (pRoom->load (std::memory_order_relaxed)) : 0;
    if (rmOnNow != lastRoomOnUi || rmIdxNow != lastRoomIdxUi)
        updateRackStageStatusUI();

    const bool m2Flip = pMic2Flipped != nullptr && pMic2Flipped->load (std::memory_order_relaxed) >= 0.5f;
    const bool fFlip  = pFarFlipped  != nullptr && pFarFlipped->load  (std::memory_order_relaxed) >= 0.5f;
    if (m2Flip != lastMic2Flip || fFlip != lastFarFlip)
        updateFlipButtonsUI();

    const bool syncOn = pDelaySync != nullptr && pDelaySync->load (std::memory_order_relaxed) >= 0.5f;
    const int chType  = pChamberType != nullptr ? static_cast<int> (pChamberType->load (std::memory_order_relaxed)) : 1;
    if (syncOn != lastDelaySync || chType != lastChamberType)
        updateDelayTimeFormatting();

    if (audioProcessor.getActiveAbSlot() != lastAbSlotUi)
        updateAbButtonsUI();

    const std::array<bool, 4> curEqOn {
        pEqOn       != nullptr && pEqOn->load       (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[0] != nullptr && pMicEqOn[0]->load (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[1] != nullptr && pMicEqOn[1]->load (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[2] != nullptr && pMicEqOn[2]->load (std::memory_order_relaxed) >= 0.5f
    };
    if (curEqOn != lastEqOnUi)
        updateEqSlotButtonsUI();

    const auto curIrName = audioProcessor.getLoadedIRName();
    if (curIrName != lastIrName)
    {
        lastIrName = curIrName;
        irNameLbl.setText (lastIrName, juce::dontSendNotification);
    }
}

void ShangriLab2077Editor::updateHqModeButtonText()
{
    lastHqBtnState = hqModeBtn.getToggleState();
    hqModeBtn.setButtonText (lastHqBtnState ? "MIXING 2x HQ" : "TRACKING 0ms");
}

void ShangriLab2077Editor::updateFlipButtonsUI()
{
    lastMic2Flip = pMic2Flipped != nullptr && pMic2Flipped->load (std::memory_order_relaxed) >= 0.5f;
    lastFarFlip  = pFarFlipped  != nullptr && pFarFlipped->load  (std::memory_order_relaxed) >= 0.5f;

    mic2SelBtn.setButtonText (lastMic2Flip ? "2: -1 OCT" : "2: HARM");
    mic3SelBtn.setButtonText (lastFarFlip  ? "3: REV L"  : "3: FAR L");
    mic4SelBtn.setButtonText (lastFarFlip  ? "4: REV R"  : "4: FAR R");

    eqSlotMic2Btn.setButtonText (lastMic2Flip ? "2:-1 OCT" : "2:HARM");
    eqSlotMic3Btn.setButtonText (lastFarFlip  ? "3:REV L"  : "3:FAR L");
    eqSlotMic4Btn.setButtonText (lastFarFlip  ? "4:REV R"  : "4:FAR R");
    updateEqSlotButtonsUI();
}

void ShangriLab2077Editor::setActiveEqSlot (int slotIdx)
{
    const int next = std::clamp (slotIdx, 0, 3);
    if (activeEqSlot == next)
    {
        updateEqSlotButtonsUI();
        return;
    }

    const juce::ScopedValueSetter<bool> switchGuard (isSwitchingEqSlot, true);
    activeEqSlot = next;

    const juce::String pfx = (activeEqSlot == 0)
        ? juce::String ("eq")
        : ("eqMic" + juce::String (activeEqSlot + 1));

    eqOnAtt.reset();
    eqModeAtt.reset();
    eqHpfAtt.reset();
    eqLpfAtt.reset();
    for (auto& a : eqBandAtts) a.reset();

    auto& v = audioProcessor.apvts;
    eqOnAtt   = std::make_unique<ButtonAtt> (v, pfx + "On",   eqOnBtn);
    eqModeAtt = std::make_unique<ComboAtt>  (v, pfx + "Mode", eqModeBox);
    eqHpfAtt  = std::make_unique<SliderAtt> (v, pfx + "Hpf",  eqHpfSlider);
    eqLpfAtt  = std::make_unique<SliderAtt> (v, pfx + "Lpf",  eqLpfSlider);
    for (size_t b = 0; b < 6; ++b)
        eqBandAtts[b] = std::make_unique<SliderAtt> (v, pfx + "Band" + juce::String (static_cast<int> (b) + 1), eqBandSliders[b]);

    updateEqSlotButtonsUI();
}

void ShangriLab2077Editor::updateEqSlotButtonsUI()
{
    lastEqOnUi = {
        pEqOn       != nullptr && pEqOn->load       (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[0] != nullptr && pMicEqOn[0]->load (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[1] != nullptr && pMicEqOn[1]->load (std::memory_order_relaxed) >= 0.5f,
        pMicEqOn[2] != nullptr && pMicEqOn[2]->load (std::memory_order_relaxed) >= 0.5f
    };

    eqSlotMainBtn.setSelected     (activeEqSlot == 0);
    eqSlotMic2Btn.setSelected     (activeEqSlot == 1);
    eqSlotMic3Btn.setSelected     (activeEqSlot == 2);
    eqSlotMic4Btn.setSelected     (activeEqSlot == 3);

    eqSlotMainBtn.setModuleActive (lastEqOnUi[0]);
    eqSlotMic2Btn.setModuleActive (lastEqOnUi[1]);
    eqSlotMic3Btn.setModuleActive (lastEqOnUi[2]);
    eqSlotMic4Btn.setModuleActive (lastEqOnUi[3]);

    juce::String info;
    if (activeEqSlot == 0)
        info = hqModeBtn.getToggleState() ? "MAIN | 2x HQ" : "MAIN | 1x 0ms";
    else if (activeEqSlot == 1)
        info = lastMic2Flip ? "2:-1 OCT EQ" : "2:HARM EQ";
    else if (link34Btn.getToggleState())
        info = lastFarFlip ? "REV L+R LINK" : "FAR L+R LINK";
    else
        info = (activeEqSlot == 2) ? (lastFarFlip ? "3:REV L EQ" : "3:FAR L EQ")
                                   : (lastFarFlip ? "4:REV R EQ" : "4:FAR R EQ");

    eqSlotInfoLbl.setText (info, juce::dontSendNotification);
}

void ShangriLab2077Editor::mirrorEqParamIfLinked (const juce::String& suffix, float plainVal)
{
    if (syncingLinkedEq || ! link34Btn.getToggleState()) return;
    if (activeEqSlot != 2 && activeEqSlot != 3) return;

    const juce::ScopedValueSetter<bool> mirrorGuard (syncingLinkedEq, true);
    const int partnerMicNum = (activeEqSlot == 2) ? 4 : 3;
    const juce::String dstId = "eqMic" + juce::String (partnerMicNum) + suffix;
    if (auto* pDst = audioProcessor.apvts.getParameter (dstId))
        pDst->setValueNotifyingHost (pDst->convertTo0to1 (plainVal));
}

void ShangriLab2077Editor::updateDelayTimeFormatting()
{
    lastDelaySync   = pDelaySync != nullptr && pDelaySync->load (std::memory_order_relaxed) >= 0.5f;
    lastChamberType = pChamberType != nullptr ? static_cast<int> (pChamberType->load (std::memory_order_relaxed)) : 1;

    const bool isPhaseFlange  = (lastChamberType == 1);
    const bool syncedNoteMode = lastDelaySync && (lastChamberType == 0 || lastChamberType == 3);

    chDecayLbl.setText (isPhaseFlange ? "RESONANCE" : (lastChamberType == 2 ? "DECAY" : "FEEDBACK"),
                        juce::dontSendNotification);

    if (isPhaseFlange)
        chPreLbl.setText (lastDelaySync ? "RATE (SYNC)" : "RATE (Hz)", juce::dontSendNotification);
    else
        chPreLbl.setText (syncedNoteMode ? "SYNC NOTE" : (lastChamberType == 2 ? "PRE-DELAY" : "TIME (ms)"),
                          juce::dontSendNotification);

    const bool syncCopy = lastDelaySync;
    chPreSlider.textFromValueFunction = [isPhaseFlange, syncedNoteMode, syncCopy] (double val) -> juce::String
    {
        if (isPhaseFlange)
        {
            if (syncCopy)
                return CyberGlitchDelayAndShimmer::getModSyncDivisionName (
                    CyberGlitchDelayAndShimmer::getModSyncDivisionIndex (static_cast<float> (val)));
            const float hz = CyberGlitchDelayAndShimmer::getModRateHzFromKnob (static_cast<float> (val), false, 120.0);
            return juce::String (hz, 2) + " Hz";
        }
        if (syncedNoteMode)
            return CyberGlitchDelayAndShimmer::getSyncDivisionName (
                CyberGlitchDelayAndShimmer::getSyncDivisionIndex (static_cast<float> (val)));
        return juce::String (static_cast<int> (std::round (val))) + " ms";
    };
    chPreSlider.updateText();
}

void ShangriLab2077Editor::updateModeVisuals (int modeIdx)
{
    lastModeIdx = modeIdx;
    const bool isReverb = (modeIdx == 0);
    const float mainAlpha = isReverb ? 0.35f : 1.0f;

    mic1SelBtn.setAlpha (mainAlpha);
    mic1GainSlider.setAlpha (mainAlpha);
    solo1Btn.setAlpha (mainAlpha);
    mainStereoBtn.setAlpha (mainAlpha);

    mic1SelBtn.setEnabled (! isReverb);
    mic1GainSlider.setEnabled (! isReverb);
    solo1Btn.setEnabled (! isReverb);
    mainStereoBtn.setEnabled (! isReverb);

    if (isReverb)
    {
        const auto m = audioProcessor.getSoloMask();
        if ((m & 0x01u) != 0)
        {
            audioProcessor.setSoloMask (static_cast<std::uint8_t> (m & ~0x01u));
            updateSoloButtonsUI();
        }
        if (roomPad.getSelectedStand() == 0)
            roomPad.setSelectedStand (1);
    }
}

void ShangriLab2077Editor::updateSoloButtonsUI()
{
    const auto mask = audioProcessor.getSoloMask();
    solo1Btn.setToggleState ((mask & 0x01u) != 0, juce::dontSendNotification);
    solo2Btn.setToggleState ((mask & 0x02u) != 0, juce::dontSendNotification);
    solo3Btn.setToggleState ((mask & 0x04u) != 0, juce::dontSendNotification);
    solo4Btn.setToggleState ((mask & 0x08u) != 0, juce::dontSendNotification);
}

void ShangriLab2077Editor::updateSelectedStandButtonsUI (int selIdx)
{
    mic1SelBtn.setToggleState (selIdx == 0, juce::dontSendNotification);
    mic2SelBtn.setToggleState (selIdx == 1, juce::dontSendNotification);
    mic3SelBtn.setToggleState (selIdx == 2, juce::dontSendNotification);
    mic4SelBtn.setToggleState (selIdx == 3, juce::dontSendNotification);
}

void ShangriLab2077Editor::updateAbButtonsUI()
{
    lastAbSlotUi = audioProcessor.getActiveAbSlot();
    abABtn.setToggleState (lastAbSlotUi == 0, juce::dontSendNotification);
    abBBtn.setToggleState (lastAbSlotUi == 1, juce::dontSendNotification);
    abCopyBtn.setButtonText (lastAbSlotUi == 0 ? "A>B" : "B>A");
}

void ShangriLab2077Editor::applyFactoryPreset (int idx)
{
    const juce::ScopedValueSetter<bool> presetGuard (isApplyingPreset, true);
    sourcePopupWasActive = false;
    sourceGraceTicks = 0;

    const bool keepIo = ioLockBtn.getToggleState();
    const float keptIn  = audioProcessor.apvts.getRawParameterValue ("inputGain")  != nullptr ? audioProcessor.apvts.getRawParameterValue ("inputGain")->load (std::memory_order_relaxed)  : 0.0f;
    const float keptOut = audioProcessor.apvts.getRawParameterValue ("outputGain") != nullptr ? audioProcessor.apvts.getRawParameterValue ("outputGain")->load (std::memory_order_relaxed) : 0.0f;

    auto setParam = [this] (const juce::String& id, float plainVal)
    {
        if (auto* param = audioProcessor.apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (plainVal));
    };

    auto setMics = [&] (float x1, float y1, float g1, float x2, float y2, float g2,
                        float x3, float y3, float g3, float x4, float y4, float g4)
    {
        setParam ("mic1X", x1); setParam ("mic1Y", y1); setParam ("mic1Gain", g1);
        setParam ("mic2X", x2); setParam ("mic2Y", y2); setParam ("mic2Gain", g2);
        setParam ("mic3X", x3); setParam ("mic3Y", y3); setParam ("mic3Gain", g3);
        setParam ("mic4X", x4); setParam ("mic4Y", y4); setParam ("mic4Gain", g4);
    };

    auto setEq6 = [&] (float b1, float b2, float b3, float b4, float b5, float b6)
    {
        setParam ("eqBand1", b1); setParam ("eqBand2", b2); setParam ("eqBand3", b3);
        setParam ("eqBand4", b4); setParam ("eqBand5", b5); setParam ("eqBand6", b6);
    };

    audioProcessor.setSoloMask (0);
    updateSoloButtonsUI();

    const bool keepLinked = (idx != 5); // Preset 05 desactiva LINK 3+4 para balance asimetrico L/R
    link34Btn.setToggleState (keepLinked, juce::dontSendNotification);
    roomPad.setLinkFar (keepLinked);

    // Baseline defaults
    setParam ("mode", 1.0f);         setParam ("chainOrder", 0.0f);
    setParam ("phaseAlign", 1.0f);   setParam ("phaseInvert", 0.0f);
    setParam ("cyberFxOn", 1.0f);    setParam ("cyberFxRoute", 1.0f);
    setParam ("bitcrushAmt", 0.00f); setParam ("warbleAmt", 0.00f);
    setParam ("source", 0.0f);       setParam ("room", 0.0f);
    setParam ("mic2HarmMode", 0.0f); setParam ("driveMode", 2.0f);
    setParam ("driveAmount", 0.22f);
    setParam ("roomOn", 1.0f);       setParam ("freezeOn", 0.0f);
    setParam ("roomDeMud", 1.0f);    setParam ("mainStereo", 0.0f);
    setParam ("mic2Flipped", 0.0f);  setParam ("farFlipped", 0.0f);
    setParam ("pairSpread", 1.0f);   setParam ("roomAttack", 0.0f);   setParam ("roomAirTail", 0.48f);
    setParam ("chamberOn", 1.0f);    setParam ("delaySync", 1.0f);
    setParam ("chamberType", 1.0f);  setParam ("chamberMix", 0.22f);
    setParam ("chamberDecay", 0.56f);setParam ("chamberPreDelay", 250.0f);
    setParam ("chamberWidth", 1.15f);
    setParam ("eqOn", 1.0f);         setParam ("eqMode", 1.0f);
    setParam ("eqHpf", 80.0f);       setParam ("eqLpf", 20000.0f);
    setEq6   (0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);

    for (int m = 2; m <= 4; ++m)
    {
        const juce::String pfx = "eqMic" + juce::String (m);
        setParam (pfx + "On",   0.0f);
        setParam (pfx + "Mode", 0.0f);
        setParam (pfx + "Hpf",  20.0f);
        setParam (pfx + "Lpf",  20000.0f);
        for (int b = 1; b <= 6; ++b)
            setParam (pfx + "Band" + juce::String (b), 0.0f);
    }
    setParam ("compOn", 1.0f);       setParam ("compType", 0.0f);
    setParam ("compThresh", -18.0f); setParam ("compMix", 0.45f);
    setParam ("compScLink", 1.0f);   setParam ("compScFilter", 0.0f);
    setParam ("parCompOn", 0.0f);    setParam ("parCompAmt", 0.35f);
    setParam ("parCompRoute", 1.0f);
    setParam ("inputGain",  keepIo ? keptIn  : 0.0f);
    setParam ("outputGain", keepIo ? keptOut : 0.0f);

    switch (idx)
    {
        // =====================================================================
        // 00. DEFAULT — BLANK CANVAS
        // =====================================================================
        case 0: // 00. Default - Blank Canvas
            setParam ("source", 0.0f); setParam ("room", 0.0f); setParam ("roomDeMud", 0.0f);
            setParam ("driveAmount", 0.0f); setParam ("chamberOn", 0.0f);
            setMics (0.0f, 0.16f, 1.00f, 0.0f, 0.45f, 0.00f, -0.58f, 0.65f, 0.18f, 0.58f, 0.65f, 0.18f);
            setParam ("eqOn", 1.0f); setParam ("eqMode", 0.0f); setParam ("eqHpf", 20.0f); setParam ("eqLpf", 20000.0f);
            setParam ("compOn", 1.0f); setParam ("compType", 0.0f); setParam ("compThresh", 0.0f); setParam ("compMix", 0.50f);
            break;

        // =====================================================================
        // VOCALS (01..06)
        // =====================================================================
        case 1: // 01. Vocal - Neon Alley Lead
            setMics (0.0f, 0.14f, 1.0f, 0.0f, 0.42f, 0.26f, -0.62f, 0.65f, 0.28f, 0.62f, 0.65f, 0.28f);
            setParam ("cyberFxRoute", 2.0f); setParam ("bitcrushAmt", 0.06f); setParam ("warbleAmt", 0.16f);
            setParam ("roomAirTail", 0.42f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.48f); setParam ("chamberPreDelay", 26.0f);
            setEq6 (0.0f, -1.6f, 0.3f, 1.5f, 1.2f, 1.8f);
            setParam ("compScFilter", 1.0f);
            break;

        case 2: // 02. Vocal - Dark Trap (-1 OCT FLIP)
            setParam ("room", 1.0f); setParam ("mic2Flipped", 1.0f); setParam ("roomAirTail", 0.40f);
            setMics (0.0f, 0.12f, 1.0f, 0.0f, 0.35f, 0.46f, -0.65f, 0.72f, 0.26f, 0.65f, 0.72f, 0.26f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.24f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.24f); setParam ("chamberDecay", 0.64f);
            setEq6 (1.2f, -1.8f, 0.0f, 1.8f, 1.0f, 0.8f);
            setParam ("compScFilter", 1.0f);
            break;

        case 3: // 03. Vocal - Reverse Swells (FAR FLIP)
            setParam ("farFlipped", 1.0f); setParam ("delaySync", 1.0f); setParam ("roomAirTail", 0.44f);
            setMics (0.0f, 0.15f, 1.0f, 0.0f, 0.50f, 0.20f, -0.78f, 0.78f, 0.46f, 0.78f, 0.52f, 0.46f);
            setParam ("chamberType", 0.0f); setParam ("chamberMix", 0.26f); setParam ("chamberDecay", 0.60f); setParam ("chamberPreDelay", 260.0f);
            setEq6 (0.0f, -1.5f, 0.0f, 1.4f, 1.4f, 2.0f);
            setParam ("compScFilter", 1.0f);
            break;

        case 4: // 04. Vocal - Cyber Slap & Chorus
            setParam ("mic2HarmMode", 2.0f); setParam ("pairSpread", 1.22f); setParam ("roomAirTail", 0.40f);
            setMics (0.0f, 0.14f, 0.96f, 0.0f, 0.46f, 0.48f, -0.78f, 0.60f, 0.28f, 0.78f, 0.60f, 0.28f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.30f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.16f); setParam ("chamberDecay", 0.40f);
            setEq6 (0.0f, -1.6f, 0.4f, 1.2f, 1.0f, 1.4f);
            setParam ("compScFilter", 1.0f);
            break;

        case 5: // 05. Vocal - Asymmetric MicroShift Wide
            setParam ("phaseAlign", 0.0f);
            setParam ("mic2HarmMode", 1.0f); setParam ("pairSpread", 1.15f); setParam ("roomAirTail", 0.46f);
            setMics (0.0f, 0.14f, 0.96f, 0.0f, 0.42f, 0.18f, -0.68f, 0.28f, 0.46f, 0.76f, 0.64f, 0.70f);
            setParam ("chamberType", 1.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.48f);
            setEq6 (0.0f, -1.4f, 0.3f, 1.3f, 1.4f, 1.6f);
            setParam ("compScFilter", 1.0f);
            break;

        case 6: // 06. Vocal - Broken Radio Megaphone
            setParam ("cyberFxRoute", 0.0f); setParam ("bitcrushAmt", 0.18f); setParam ("warbleAmt", 0.12f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.42f);
            setMics (0.0f, 0.14f, 1.00f, 0.0f, 0.44f, 0.0f, -0.60f, 0.65f, 0.24f, 0.60f, 0.65f, 0.24f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.42f);
            setParam ("eqMode", 3.0f); setParam ("eqHpf", 420.0f); setParam ("eqLpf", 3600.0f);
            setEq6 (-5.0f, -2.5f, 3.8f, 4.8f, -2.0f, -5.5f);
            setParam ("compType", 1.0f); setParam ("compThresh", -22.0f); setParam ("compMix", 0.85f);
            break;

        // =====================================================================
        // DRUMS & 808 (07..12)
        // =====================================================================
        case 7: // 07. Drums - Industrial Subway (VCA Smash)
            setParam ("chainOrder", 2.0f); setParam ("source", 1.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("roomDeMud", 0.0f);
            setMics (0.0f, 0.20f, 0.95f, 0.0f, 0.38f, 0.0f, -0.78f, 0.80f, 0.56f, 0.78f, 0.80f, 0.56f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.32f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.46f);
            setParam ("compType", 1.0f); setParam ("compThresh", -22.0f); setParam ("compMix", 0.78f); setParam ("compScFilter", 1.0f);
            setParam ("parCompOn", 1.0f); setParam ("parCompAmt", 0.46f);
            setParam ("eqHpf", 30.0f); setEq6 (2.4f, -1.4f, 1.0f, 1.8f, 1.2f, 0.8f);
            break;

        case 8: // 08. Drums - Gated Subway (Gate / Slicer)
            setParam ("chainOrder", 4.0f); setParam ("source", 1.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("roomDeMud", 0.0f); setParam ("roomAirTail", 0.70f);
            setMics (0.0f, 0.18f, 0.90f, 0.0f, 0.40f, 0.0f, -0.82f, 0.85f, 0.72f, 0.82f, 0.85f, 0.72f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.32f); setParam ("chamberDecay", 0.76f);
            setParam ("compType", 2.0f); setParam ("compThresh", -24.0f); setParam ("compMix", 0.95f);
            setParam ("eqHpf", 32.0f); setEq6 (2.0f, -1.4f, 0.8f, 2.0f, 1.4f, 1.0f);
            break;

        case 9: // 09. Drums - 12-Bit SP Sampler Grit
            setParam ("source", 1.0f); setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 0.0f); setParam ("bitcrushAmt", 0.36f); setParam ("warbleAmt", 0.14f);
            setMics (0.0f, 0.16f, 1.0f, 0.0f, 0.40f, 0.0f, -0.60f, 0.58f, 0.28f, 0.60f, 0.58f, 0.28f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 28.0f); setParam ("eqLpf", 11500.0f);
            setEq6 (2.2f, 0.8f, 0.0f, 2.0f, 2.4f, -1.5f);
            setParam ("compType", 1.0f); setParam ("compThresh", -20.0f); setParam ("compMix", 0.68f); setParam ("compScFilter", 1.0f);
            break;

        case 10: // 10. Drums - Neon Alley Cyber Punch
            setParam ("chainOrder", 2.0f); setParam ("source", 1.0f); setParam ("room", 0.0f);
            setParam ("mainStereo", 1.0f); setParam ("roomDeMud", 0.0f);
            setMics (0.0f, 0.16f, 0.98f, 0.0f, 0.42f, 0.22f, -0.72f, 0.70f, 0.38f, 0.72f, 0.70f, 0.38f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.28f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 28.0f); setEq6 (2.0f, -1.6f, 0.4f, 1.8f, 1.6f, 1.2f);
            setParam ("compType", 0.0f); setParam ("compThresh", -19.0f); setParam ("compMix", 0.38f); setParam ("compScFilter", 1.0f);
            setParam ("parCompOn", 1.0f); setParam ("parCompAmt", 0.36f);
            break;

        case 11: // 11. Drums - VHS Lo-Fi Breakbeat
            setParam ("source", 1.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.22f); setParam ("warbleAmt", 0.26f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.54f);
            setMics (0.0f, 0.18f, 0.96f, 0.0f, 0.46f, 0.18f, -0.64f, 0.64f, 0.30f, 0.64f, 0.64f, 0.30f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 42.0f); setParam ("eqLpf", 9200.0f);
            setEq6 (1.8f, -0.8f, 1.2f, 1.5f, -1.0f, -2.5f);
            setParam ("compType", 1.0f); setParam ("compThresh", -21.0f); setParam ("compMix", 0.75f);
            break;

        case 12: // 12. 808 / Bass - Cyber Fuzz Sub Punch
            setParam ("source", 6.0f); setParam ("room", 1.0f); setParam ("roomDeMud", 1.0f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.42f);
            setMics (0.0f, 0.12f, 1.04f, 0.0f, 0.42f, 0.20f, -0.64f, 0.66f, 0.18f, 0.64f, 0.66f, 0.18f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 28.0f); setEq6 (2.8f, -1.2f, 1.8f, 1.4f, 0.0f, -1.0f);
            setParam ("compType", 1.0f); setParam ("compThresh", -19.0f); setParam ("compMix", 0.70f); setParam ("compScFilter", 1.0f);
            break;

        // =====================================================================
        // SYNTHS & PADS (13..18)
        // =====================================================================
        case 13: // 13. Synth Pad - Underworld Infinite
            setParam ("source", 2.0f); setParam ("room", 1.0f); setParam ("mainStereo", 1.0f);
            setParam ("mic2HarmMode", 1.0f); setParam ("farFlipped", 1.0f); setParam ("roomAirTail", 0.72f);
            setMics (0.0f, 0.30f, 0.82f, 0.0f, 0.60f, 0.44f, -0.82f, 0.85f, 0.48f, 0.82f, 0.85f, 0.48f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.42f); setParam ("chamberDecay", 0.86f);
            setParam ("eqHpf", 40.0f); setEq6 (1.8f, -0.8f, -1.0f, 1.0f, 1.5f, 2.4f);
            break;

        case 14: // 14. Synth Lead - Optical Phase-Flange
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f); setParam ("mic2HarmMode", 1.0f);
            setMics (0.0f, 0.18f, 0.95f, 0.0f, 0.48f, 0.32f, -0.70f, 0.70f, 0.26f, 0.70f, 0.70f, 0.26f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.24f);
            setParam ("delaySync", 1.0f); setParam ("chamberType", 1.0f); setParam ("chamberMix", 0.36f); setParam ("chamberDecay", 0.56f); setParam ("chamberPreDelay", 340.0f); setParam ("chamberWidth", 1.05f);
            setParam ("eqHpf", 55.0f); setEq6 (0.0f, -0.6f, 0.6f, 1.6f, 1.6f, 1.8f);
            break;

        case 15: // 15. Synth - Neon Fold Acid Grit
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("driveMode", 0.0f); setParam ("driveAmount", 0.52f);
            setParam ("mic2HarmMode", 0.0f); setParam ("pairSpread", 1.24f);
            setMics (0.0f, 0.16f, 0.96f, 0.0f, 0.46f, 0.30f, -0.72f, 0.66f, 0.32f, 0.72f, 0.66f, 0.32f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.24f); setParam ("chamberDecay", 0.52f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 60.0f); setEq6 (1.2f, -0.8f, 1.4f, 2.2f, 1.8f, 0.5f);
            break;

        case 16: // 16. Synth Pad - Dark Shimmer Cathedral
            setParam ("source", 2.0f); setParam ("room", 1.0f); setParam ("mainStereo", 1.0f);
            setParam ("mic2HarmMode", 1.0f); setParam ("roomAirTail", 0.82f); setParam ("pairSpread", 1.38f);
            setMics (0.0f, 0.34f, 0.78f, 0.0f, 0.64f, 0.46f, -0.86f, 0.88f, 0.50f, 0.86f, 0.88f, 0.50f);
            setParam ("cyberFxRoute", 2.0f); setParam ("warbleAmt", 0.22f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.52f); setParam ("chamberDecay", 0.90f); setParam ("chamberWidth", 1.35f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 55.0f); setEq6 (1.0f, -1.2f, -0.6f, 0.8f, 1.8f, 2.6f);
            break;

        case 17: // 17. Keys - Cassette Warble Nostalgia
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.08f); setParam ("warbleAmt", 0.32f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.42f);
            setMics (0.0f, 0.22f, 0.94f, 0.0f, 0.50f, 0.30f, -0.68f, 0.72f, 0.28f, 0.68f, 0.72f, 0.28f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.24f); setParam ("chamberDecay", 0.62f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 50.0f); setParam ("eqLpf", 11200.0f);
            setEq6 (1.2f, 0.6f, -0.8f, 0.4f, -1.2f, -2.0f);
            break;

        case 18: // 18. Synth Arp - Reverse 1/8D Sync
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("farFlipped", 1.0f); setParam ("delaySync", 1.0f);
            setMics (0.0f, 0.16f, 0.96f, 0.0f, 0.44f, 0.22f, -0.78f, 0.68f, 0.44f, 0.78f, 0.56f, 0.44f);
            setParam ("chamberType", 0.0f); setParam ("chamberMix", 0.34f); setParam ("chamberDecay", 0.60f); setParam ("chamberPreDelay", 260.0f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 75.0f); setEq6 (0.0f, -1.0f, 0.6f, 1.4f, 1.6f, 1.8f);
            break;

        // =====================================================================
        // GUITARS & BASS (19..24)
        // =====================================================================
        case 19: // 19. Guitar - Cyberpunk Shoegaze Flanger
            setParam ("chainOrder", 2.0f); setParam ("source", 5.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("mic2HarmMode", 1.0f); setParam ("farFlipped", 1.0f);
            setMics (0.0f, 0.22f, 0.92f, 0.0f, 0.50f, 0.34f, -0.82f, 0.80f, 0.42f, 0.82f, 0.80f, 0.42f);
            setParam ("driveMode", 0.0f); setParam ("driveAmount", 0.26f);
            setParam ("delaySync", 1.0f); setParam ("chamberType", 1.0f); setParam ("chamberMix", 0.42f); setParam ("chamberDecay", 0.62f); setParam ("chamberPreDelay", 415.0f); setParam ("chamberWidth", 1.15f);
            setParam ("eqHpf", 95.0f); setEq6 (0.0f, -1.8f, 1.2f, 1.8f, 1.4f, 1.2f);
            break;

        case 20: // 20. Guitar - Neon Alley Mono Crunch
            setParam ("chainOrder", 2.0f); setParam ("source", 4.0f); setParam ("room", 0.0f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.38f);
            setParam ("mic2HarmMode", 2.0f);
            setMics (0.06f, 0.14f, 1.02f, 0.0f, 0.46f, 0.30f, -0.66f, 0.62f, 0.24f, 0.66f, 0.62f, 0.24f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 85.0f); setEq6 (0.0f, -1.2f, 1.6f, 2.0f, 0.8f, -0.8f);
            setParam ("compType", 1.0f); setParam ("compThresh", -18.0f); setParam ("compMix", 0.65f);
            break;

        case 21: // 21. Guitar - Wide Stereo MicroShift Wall
            setParam ("chainOrder", 2.0f); setParam ("source", 5.0f); setParam ("room", 0.0f);
            setParam ("mainStereo", 1.0f); setParam ("mic2HarmMode", 1.0f); setParam ("pairSpread", 1.32f);
            setMics (0.0f, 0.16f, 0.96f, 0.0f, 0.48f, 0.34f, -0.84f, 0.66f, 0.44f, 0.84f, 0.66f, 0.44f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.30f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.42f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 82.0f); setEq6 (0.0f, -1.6f, 0.8f, 1.6f, 1.2f, 0.8f);
            break;

        case 22: // 22. Guitar - Reverse Ambient Swells
            setParam ("chainOrder", 2.0f); setParam ("source", 5.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("farFlipped", 1.0f); setParam ("mic2HarmMode", 1.0f);
            setMics (0.0f, 0.24f, 0.88f, 0.0f, 0.56f, 0.38f, -0.84f, 0.84f, 0.56f, 0.84f, 0.64f, 0.56f);
            setParam ("chamberType", 0.0f); setParam ("delaySync", 1.0f); setParam ("chamberMix", 0.36f); setParam ("chamberDecay", 0.64f); setParam ("chamberPreDelay", 340.0f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 90.0f); setEq6 (0.0f, -1.4f, 0.0f, 1.2f, 1.6f, 2.0f);
            break;

        case 23: // 23. Bass - Subway Octaver (-1 OCT)
            setParam ("chainOrder", 2.0f); setParam ("source", 6.0f); setParam ("room", 1.0f);
            setParam ("mic2Flipped", 1.0f); setParam ("roomDeMud", 1.0f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.34f);
            setMics (0.0f, 0.14f, 1.02f, 0.0f, 0.36f, 0.44f, -0.58f, 0.68f, 0.16f, 0.58f, 0.68f, 0.16f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 28.0f); setEq6 (2.4f, -1.6f, 1.4f, 1.0f, 0.0f, -1.0f);
            setParam ("compType", 1.0f); setParam ("compThresh", -18.5f); setParam ("compMix", 0.72f); setParam ("compScFilter", 1.0f);
            break;

        case 24: // 24. Bass - Cyber Fuzz Industrial Rig
            setParam ("chainOrder", 2.0f); setParam ("source", 6.0f); setParam ("room", 0.0f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.58f); setParam ("roomDeMud", 1.0f);
            setMics (0.0f, 0.12f, 1.02f, 0.0f, 0.44f, 0.24f, -0.66f, 0.66f, 0.22f, 0.66f, 0.66f, 0.22f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 32.0f); setEq6 (2.2f, -1.0f, 2.2f, 2.4f, 0.8f, -1.5f);
            setParam ("compType", 0.0f); setParam ("compThresh", -19.0f); setParam ("compMix", 0.40f); setParam ("compScFilter", 1.0f);
            break;

        // =====================================================================
        // CREATIVE FX (25..31)
        // =====================================================================
        case 25: // 25. Creative - VHS Warble & Broken Radio
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.24f); setParam ("warbleAmt", 0.42f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.56f);
            setMics (0.0f, 0.20f, 1.0f, 0.0f, 0.45f, 0.0f, -0.55f, 0.68f, 0.26f, 0.55f, 0.68f, 0.26f);
            setParam ("eqMode", 3.0f); setParam ("eqHpf", 360.0f); setParam ("eqLpf", 3800.0f);
            setEq6 (-4.0f, -2.0f, 3.5f, 4.2f, -2.5f, -5.0f);
            break;

        case 26: // 26. Creative - Extreme 4-Bit Bitcrusher
            setParam ("source", 2.0f); setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 0.0f); setParam ("bitcrushAmt", 0.72f); setParam ("warbleAmt", 0.16f);
            setParam ("driveMode", 0.0f); setParam ("driveAmount", 0.44f);
            setMics (0.0f, 0.16f, 1.00f, 0.0f, 0.46f, 0.26f, -0.72f, 0.68f, 0.30f, 0.72f, 0.68f, 0.30f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.24f); setParam ("chamberDecay", 0.52f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 70.0f); setParam ("eqLpf", 8600.0f);
            setEq6 (0.0f, -1.0f, 1.8f, 2.6f, 1.8f, -2.5f);
            break;

        case 27: // 27. Creative - Thru-Zero Subway Flanger
            setParam ("source", 2.0f); setParam ("room", 1.0f); setParam ("mainStereo", 1.0f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.30f);
            setMics (0.0f, 0.20f, 0.94f, 0.0f, 0.48f, 0.24f, -0.74f, 0.72f, 0.32f, 0.74f, 0.72f, 0.32f);
            setParam ("delaySync", 1.0f); setParam ("chamberType", 1.0f); setParam ("chamberMix", 0.56f); setParam ("chamberDecay", 0.76f); setParam ("chamberPreDelay", 410.0f); setParam ("chamberWidth", 1.25f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 60.0f); setEq6 (0.6f, -1.0f, 1.2f, 1.8f, 1.4f, 1.0f);
            break;

        case 28: // 28. Creative - Metallic Tunnel Echo
            setParam ("source", 2.0f); setParam ("room", 1.0f); setParam ("mainStereo", 1.0f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.32f);
            setMics (0.0f, 0.18f, 0.92f, 0.0f, 0.48f, 0.28f, -0.78f, 0.76f, 0.38f, 0.78f, 0.76f, 0.38f);
            setParam ("delaySync", 0.0f); setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.46f); setParam ("chamberDecay", 0.78f); setParam ("chamberPreDelay", 95.0f); setParam ("chamberWidth", 1.32f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 95.0f); setEq6 (0.0f, -1.5f, 1.4f, 2.2f, 1.8f, 1.2f);
            break;

        case 29: // 29. Creative - Wet-Only Bitcrush & Warble
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 2.0f); setParam ("bitcrushAmt", 0.48f); setParam ("warbleAmt", 0.46f);
            setParam ("mic2HarmMode", 1.0f); setParam ("pairSpread", 1.30f);
            setMics (0.0f, 0.14f, 0.98f, 0.0f, 0.50f, 0.38f, -0.80f, 0.74f, 0.40f, 0.80f, 0.74f, 0.40f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.32f); setParam ("chamberDecay", 0.72f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 55.0f);
            break;

        case 30: // 30. Creative - Neon Fold Overdrive Synth
            setParam ("source", 2.0f); setParam ("room", 0.0f); setParam ("mainStereo", 1.0f);
            setParam ("driveMode", 0.0f); setParam ("driveAmount", 0.76f);
            setParam ("mic2Flipped", 1.0f);
            setMics (0.0f, 0.14f, 0.96f, 0.0f, 0.40f, 0.34f, -0.74f, 0.66f, 0.30f, 0.74f, 0.66f, 0.30f);
            setParam ("chamberType", 1.0f); setParam ("chamberMix", 0.26f); setParam ("chamberDecay", 0.58f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 45.0f); setEq6 (1.6f, -1.0f, 1.8f, 2.4f, 1.4f, 0.6f);
            setParam ("compType", 0.0f); setParam ("compThresh", -20.0f); setParam ("compMix", 0.42f);
            break;

        case 31: // 31. Creative - Reverse Glitch Chop (Gate)
            setParam ("chainOrder", 4.0f); setParam ("source", 2.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("farFlipped", 1.0f);
            setMics (0.0f, 0.16f, 0.86f, 0.0f, 0.50f, 0.32f, -0.82f, 0.78f, 0.58f, 0.82f, 0.58f, 0.58f);
            setParam ("chamberType", 0.0f); setParam ("delaySync", 1.0f); setParam ("chamberMix", 0.42f); setParam ("chamberDecay", 0.66f); setParam ("chamberPreDelay", 180.0f);
            setParam ("compType", 2.0f); setParam ("compThresh", -22.0f); setParam ("compMix", 0.92f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 75.0f);
            break;

        // =====================================================================
        // MIX BUS & AUX (32..34)
        // =====================================================================
        case 32: // 32. Mix Bus - VHS Chrome Glue & Cassette
            setParam ("roomOn", 0.0f); setParam ("chamberOn", 0.0f);
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.0f); setParam ("warbleAmt", 0.06f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.20f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 24.0f); setParam ("eqLpf", 17500.0f);
            setEq6 (0.8f, -0.4f, 0.0f, 0.4f, 0.6f, 0.8f);
            setParam ("compType", 1.0f); setParam ("compThresh", -14.0f); setParam ("compMix", 0.65f); setParam ("compScFilter", 1.0f);
            break;

        case 33: // 33. Mix Bus - Cyber Monitors Space Check
            setParam ("chainOrder", 2.0f); setParam ("source", 3.0f); setParam ("room", 0.0f);
            setParam ("mainStereo", 1.0f); setParam ("driveAmount", 0.12f); setParam ("chamberOn", 0.0f);
            setMics (0.0f, 0.22f, 0.96f, 0.0f, 0.48f, 0.20f, -0.66f, 0.74f, 0.18f, 0.66f, 0.74f, 0.18f);
            setParam ("eqOn", 0.0f); setParam ("compOn", 0.0f);
            break;

        case 34: // 34. Aux 100% Wet - Dark Shimmer Hall
            setParam ("mode", 0.0f); setParam ("room", 1.0f); setParam ("farFlipped", 1.0f); setParam ("mic2HarmMode", 1.0f);
            setMics (0.0f, 0.16f, 0.0f, 0.0f, 0.55f, 0.42f, -0.85f, 0.82f, 0.62f, 0.85f, 0.64f, 0.62f);
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.12f); setParam ("warbleAmt", 0.26f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.62f); setParam ("chamberDecay", 0.82f); setParam ("chamberPreDelay", 28.0f);
            setParam ("eqHpf", 145.0f); setParam ("compOn", 0.0f);
            break;

        // =====================================================================
        // NUEVAS FUENTES: FRFR + EXPERIMENTALES 2077 (35..40)
        // =====================================================================
        case 35: // 35. Guitar - NAM / FRFR Mono Neon Alley
            setParam ("chainOrder", 2.0f); setParam ("source", 8.0f); setParam ("room", 0.0f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.24f);
            setParam ("mic2HarmMode", 2.0f);
            setMics (0.0f, 0.14f, 1.00f, 0.0f, 0.46f, 0.24f, -0.68f, 0.64f, 0.26f, 0.68f, 0.64f, 0.26f);
            setParam ("chamberOn", 0.0f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 80.0f); setEq6 (0.0f, -1.2f, 0.8f, 1.4f, 1.0f, 0.6f);
            setParam ("compType", 1.0f); setParam ("compThresh", -17.0f); setParam ("compMix", 0.55f);
            break;

        case 36: // 36. Guitar - Dual FRFR Stereo Subway Wall
            setParam ("chainOrder", 2.0f); setParam ("source", 9.0f); setParam ("room", 1.0f);
            setParam ("mainStereo", 1.0f); setParam ("mic2HarmMode", 1.0f); setParam ("pairSpread", 1.32f);
            setParam ("roomAttack", 0.28f);
            setMics (0.0f, 0.16f, 0.96f, 0.0f, 0.48f, 0.30f, -0.82f, 0.72f, 0.42f, 0.82f, 0.72f, 0.42f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.26f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.22f); setParam ("chamberDecay", 0.56f);
            setParam ("eqMode", 0.0f); setParam ("eqHpf", 85.0f); setEq6 (0.0f, -1.5f, 0.6f, 1.5f, 1.2f, 1.0f);
            break;

        case 37: // 37. Creative - Subway PA Station Echo
            setParam ("chainOrder", 2.0f); setParam ("source", 10.0f); setParam ("room", 1.0f);
            setParam ("roomDeMud", 1.0f); setParam ("roomAirTail", 0.64f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.28f);
            setMics (0.0f, 0.20f, 0.94f, 0.0f, 0.48f, 0.22f, -0.78f, 0.82f, 0.56f, 0.78f, 0.82f, 0.56f);
            setParam ("chamberType", 3.0f); setParam ("delaySync", 0.0f); setParam ("chamberMix", 0.34f); setParam ("chamberDecay", 0.66f); setParam ("chamberPreDelay", 78.0f);
            setParam ("eqMode", 3.0f); setParam ("eqHpf", 240.0f); setParam ("eqLpf", 5200.0f);
            setEq6 (-2.5f, -1.5f, 2.2f, 2.8f, -1.0f, -3.5f);
            setParam ("parCompOn", 1.0f); setParam ("parCompRoute", 1.0f); setParam ("parCompAmt", 0.42f);
            break;

        case 38: // 38. Creative - 8-Bit Arcade Cabinet
            setParam ("chainOrder", 2.0f); setParam ("source", 11.0f); setParam ("room", 0.0f);
            setParam ("cyberFxRoute", 0.0f); setParam ("bitcrushAmt", 0.34f); setParam ("warbleAmt", 0.08f);
            setParam ("driveMode", 0.0f); setParam ("driveAmount", 0.28f);
            setMics (0.0f, 0.16f, 0.98f, 0.0f, 0.44f, 0.22f, -0.64f, 0.66f, 0.32f, 0.64f, 0.66f, 0.32f);
            setParam ("chamberType", 3.0f); setParam ("chamberMix", 0.20f); setParam ("chamberDecay", 0.44f);
            setParam ("eqMode", 2.0f); setParam ("eqHpf", 140.0f); setParam ("eqLpf", 7200.0f);
            setEq6 (-1.5f, 1.0f, 1.8f, 2.4f, 0.8f, -2.0f);
            break;

        case 39: // 39. Creative - Walkie-Talkie Comm Radio
            setParam ("chainOrder", 2.0f); setParam ("source", 12.0f); setParam ("room", 0.0f);
            setParam ("cyberFxRoute", 0.0f); setParam ("bitcrushAmt", 0.22f); setParam ("warbleAmt", 0.10f);
            setParam ("driveMode", 1.0f); setParam ("driveAmount", 0.36f);
            setMics (0.0f, 0.14f, 1.00f, 0.0f, 0.42f, 0.0f, -0.58f, 0.64f, 0.24f, 0.58f, 0.64f, 0.24f);
            setParam ("chamberType", 0.0f); setParam ("delaySync", 1.0f); setParam ("chamberMix", 0.18f); setParam ("chamberDecay", 0.46f); setParam ("chamberPreDelay", 220.0f);
            setParam ("eqMode", 3.0f); setParam ("eqHpf", 420.0f); setParam ("eqLpf", 3400.0f);
            setEq6 (-4.0f, -2.0f, 3.0f, 3.8f, -2.5f, -5.0f);
            setParam ("compType", 1.0f); setParam ("compThresh", -22.0f); setParam ("compMix", 0.82f);
            setParam ("parCompOn", 1.0f); setParam ("parCompRoute", 3.0f); setParam ("parCompAmt", 0.36f);
            break;

        case 40: // 40. Creative - Alley Cassette Boombox
            setParam ("chainOrder", 2.0f); setParam ("source", 13.0f); setParam ("room", 0.0f);
            setParam ("mainStereo", 1.0f);
            setParam ("cyberFxRoute", 1.0f); setParam ("bitcrushAmt", 0.08f); setParam ("warbleAmt", 0.28f);
            setParam ("driveMode", 2.0f); setParam ("driveAmount", 0.46f);
            setMics (0.0f, 0.20f, 0.96f, 0.0f, 0.48f, 0.24f, -0.70f, 0.68f, 0.34f, 0.70f, 0.68f, 0.34f);
            setParam ("chamberType", 2.0f); setParam ("chamberMix", 0.20f); setParam ("chamberDecay", 0.50f);
            setParam ("eqMode", 1.0f); setParam ("eqHpf", 75.0f); setParam ("eqLpf", 10200.0f);
            setEq6 (2.2f, 0.6f, -0.8f, 1.4f, 0.6f, -1.8f);
            break;

        default: break;
    }

    const int finalSrc = pSource != nullptr ? static_cast<int> (pSource->load (std::memory_order_relaxed)) : 0;
    sourceBox.setSelectedItemIndex (finalSrc, juce::dontSendNotification);
    updateFlipButtonsUI();
    updateDelayTimeFormatting();
    updateRackStageStatusUI();
    roomPad.invalidateStage();
}

void ShangriLab2077Editor::rebuildPresetMenu (const juce::String& selectPathOrEmpty, int selectFactoryIdx)
{
    struct FactoryDef
    {
        const char* category;
        const char* name;
    };

    static constexpr std::array<FactoryDef, 41> factoryDefs {{
        { "",              "00. Default - Blank Canvas" },
        { "Vocals",        "01. Vocal - Neon Alley Lead" },
        { "Vocals",        "02. Vocal - Dark Trap (-1 OCT FLIP)" },
        { "Vocals",        "03. Vocal - Reverse Swells (FAR FLIP)" },
        { "Vocals",        "04. Vocal - Cyber Slap & Chorus" },
        { "Vocals",        "05. Vocal - Asymmetric MicroShift Wide" },
        { "Vocals",        "06. Vocal - Broken Radio Megaphone" },
        { "Drums & 808",   "07. Drums - Industrial Subway (VCA Smash)" },
        { "Drums & 808",   "08. Drums - Gated Subway (Gate / Slicer)" },
        { "Drums & 808",   "09. Drums - 12-Bit SP Sampler Grit" },
        { "Drums & 808",   "10. Drums - Neon Alley Cyber Punch" },
        { "Drums & 808",   "11. Drums - VHS Lo-Fi Breakbeat" },
        { "Drums & 808",   "12. 808 / Bass - Cyber Fuzz Sub Punch" },
        { "Synths & Pads", "13. Synth Pad - Underworld Infinite" },
        { "Synths & Pads", "14. Synth Lead - Optical Phase-Flange" },
        { "Synths & Pads", "15. Synth - Neon Fold Acid Grit" },
        { "Synths & Pads", "16. Synth Pad - Dark Shimmer Cathedral" },
        { "Synths & Pads", "17. Keys - Cassette Warble Nostalgia" },
        { "Synths & Pads", "18. Synth Arp - Reverse 1/8D Sync" },
        { "Guitars & Bass","19. Guitar - Cyberpunk Shoegaze Flanger" },
        { "Guitars & Bass","20. Guitar - Neon Alley Mono Crunch" },
        { "Guitars & Bass","21. Guitar - Wide Stereo MicroShift Wall" },
        { "Guitars & Bass","22. Guitar - Reverse Ambient Swells" },
        { "Guitars & Bass","23. Bass - Subway Octaver (-1 OCT)" },
        { "Guitars & Bass","24. Bass - Cyber Fuzz Industrial Rig" },
        { "Creative FX",   "25. Creative - VHS Warble & Broken Radio" },
        { "Creative FX",   "26. Creative - Extreme 4-Bit Bitcrusher" },
        { "Creative FX",   "27. Creative - Thru-Zero Subway Flanger" },
        { "Creative FX",   "28. Creative - Metallic Tunnel Echo" },
        { "Creative FX",   "29. Creative - Wet-Only Bitcrush & Warble" },
        { "Creative FX",   "30. Creative - Neon Fold Overdrive Synth" },
        { "Creative FX",   "31. Creative - Reverse Glitch Chop (Gate)" },
        { "Mix Bus & Aux", "32. Mix Bus - VHS Chrome Glue & Cassette" },
        { "Mix Bus & Aux", "33. Mix Bus - Cyber Monitors Space Check" },
        { "Mix Bus & Aux", "34. Aux 100% Wet - Dark Shimmer Hall" },
        { "Guitars & Bass","35. Guitar - NAM / FRFR Mono Neon Alley" },
        { "Guitars & Bass","36. Guitar - Dual FRFR Stereo Subway Wall" },
        { "Creative FX",   "37. Creative - Subway PA Station Echo" },
        { "Creative FX",   "38. Creative - 8-Bit Arcade Cabinet" },
        { "Creative FX",   "39. Creative - Walkie-Talkie Comm Radio" },
        { "Creative FX",   "40. Creative - Alley Cassette Boombox" }
    }};

    presetEntries.clear();
    presetBox.clear (juce::dontSendNotification);

    auto* rootMenu = presetBox.getRootMenu();
    if (rootMenu != nullptr)
    {
        rootMenu->addItem (1, factoryDefs[0].name);
        {
            PresetEntry e;
            e.menuId      = 1;
            e.isFactory   = true;
            e.factoryIdx  = 0;
            e.bankName    = "Factory";
            e.displayName = factoryDefs[0].name;
            presetEntries.push_back (e);
        }

        rootMenu->addSeparator();
        rootMenu->addSectionHeader ("FACTORY");

        static constexpr std::array<const char*, 6> categories {
            "Vocals", "Drums & 808", "Synths & Pads", "Guitars & Bass", "Creative FX", "Mix Bus & Aux"
        };

        for (const char* cat : categories)
        {
            juce::PopupMenu sub;
            for (int i = 1; i < static_cast<int> (factoryDefs.size()); ++i)
            {
                const auto& def = factoryDefs[static_cast<size_t> (i)];
                if (juce::String (def.category) != cat) continue;
                const int id = i + 1;
                sub.addItem (id, def.name);

                PresetEntry e;
                e.menuId      = id;
                e.isFactory   = true;
                e.factoryIdx  = i;
                e.bankName    = cat;
                e.displayName = def.name;
                presetEntries.push_back (e);
            }
            rootMenu->addSubMenu (cat, sub);
        }
    }

    int nextId = 100;
    const auto rootDir = ShangriLab2077Processor::getPresetsRootFolder();
    if (rootDir.isDirectory() && rootMenu != nullptr)
    {
        juce::Array<juce::File> rootFiles;
        rootDir.findChildFiles (rootFiles, juce::File::findFiles, false, "*.shpreset;*.xml");
        rootFiles.sort();

        juce::Array<juce::File> bankDirs;
        rootDir.findChildFiles (bankDirs, juce::File::findDirectories, false);
        bankDirs.sort();

        std::vector<juce::File> orderedDirs;
        for (const auto& d : bankDirs)
            if (d.getFileName().equalsIgnoreCase ("User"))
                orderedDirs.push_back (d);
        for (const auto& d : bankDirs)
            if (! d.getFileName().equalsIgnoreCase ("User"))
                orderedDirs.push_back (d);

        bool addedUserHeader = false;
        auto ensureUserHeader = [&]
        {
            if (! addedUserHeader)
            {
                rootMenu->addSeparator();
                rootMenu->addSectionHeader ("USER / PACKS");
                addedUserHeader = true;
            }
        };

        if (! rootFiles.isEmpty())
        {
            ensureUserHeader();
            juce::PopupMenu customSub;
            for (const auto& f : rootFiles)
            {
                const int id = nextId++;
                const auto name = f.getFileNameWithoutExtension();
                customSub.addItem (id, name);
                PresetEntry e;
                e.menuId      = id;
                e.isFactory   = false;
                e.bankName    = "Custom";
                e.displayName = name;
                e.file        = f;
                presetEntries.push_back (e);
            }
            rootMenu->addSubMenu ("Custom", customSub);
        }

        for (const auto& dir : orderedDirs)
        {
            juce::Array<juce::File> files;
            dir.findChildFiles (files, juce::File::findFiles, false, "*.shpreset;*.xml");
            files.sort();
            if (files.isEmpty()) continue;

            ensureUserHeader();
            juce::PopupMenu bankSub;
            for (const auto& f : files)
            {
                const int id = nextId++;
                const auto name = f.getFileNameWithoutExtension();
                bankSub.addItem (id, name);
                PresetEntry e;
                e.menuId      = id;
                e.isFactory   = false;
                e.bankName    = dir.getFileName();
                e.displayName = name;
                e.file        = f;
                presetEntries.push_back (e);
            }
            rootMenu->addSubMenu (dir.getFileName(), bankSub);
        }
    }

    int targetMenuId = 1;
    bool matched = false;
    if (selectPathOrEmpty.isNotEmpty())
    {
        for (const auto& e : presetEntries)
        {
            if (! e.isFactory && e.file.getFullPathName() == selectPathOrEmpty)
            {
                targetMenuId = e.menuId;
                matched = true;
                break;
            }
        }
    }
    if (! matched && selectFactoryIdx >= 0 && selectFactoryIdx < static_cast<int> (factoryDefs.size()))
        targetMenuId = selectFactoryIdx + 1;

    activePresetMenuId = targetMenuId;
    presetBox.setSelectedId (targetMenuId, juce::dontSendNotification);
}

void ShangriLab2077Editor::syncPresetBoxSelectionOnly (const juce::String& selectPathOrEmpty, int selectFactoryIdx)
{
    if (presetEntries.empty())
    {
        rebuildPresetMenu (selectPathOrEmpty, selectFactoryIdx);
        return;
    }

    int targetMenuId = 1;
    bool matched = false;
    if (selectPathOrEmpty.isNotEmpty())
    {
        for (const auto& e : presetEntries)
        {
            if (! e.isFactory && e.file.getFullPathName() == selectPathOrEmpty)
            {
                targetMenuId = e.menuId;
                matched = true;
                break;
            }
        }
    }
    if (! matched && selectFactoryIdx >= 0 && selectFactoryIdx < 41)
        targetMenuId = selectFactoryIdx + 1;

    activePresetMenuId = targetMenuId;
    presetBox.setSelectedId (targetMenuId, juce::dontSendNotification);
}

void ShangriLab2077Editor::selectPresetByMenuId (int menuId)
{
    for (const auto& e : presetEntries)
    {
        if (e.menuId != menuId) continue;

        activePresetMenuId = menuId;
        if (e.isFactory)
        {
            audioProcessor.apvts.state.setProperty ("currentPreset", e.factoryIdx, nullptr);
            audioProcessor.apvts.state.removeProperty ("currentPresetPath", nullptr);
            applyFactoryPreset (e.factoryIdx);
        }
        else if (e.file.existsAsFile())
        {
            if (audioProcessor.loadPresetFromFile (e.file, ioLockBtn.getToggleState()))
            {
                lastStateRevision = audioProcessor.getStateRevision();
                updateFlipButtonsUI();
                updateDelayTimeFormatting();
                updateRackStageStatusUI();
                roomPad.invalidateStage();
            }
        }
        return;
    }
}

void ShangriLab2077Editor::stepPreset (int delta)
{
    if (presetEntries.empty()) return;
    int curPos = 0;
    for (size_t i = 0; i < presetEntries.size(); ++i)
    {
        if (presetEntries[i].menuId == activePresetMenuId)
        {
            curPos = static_cast<int> (i);
            break;
        }
    }
    const int n = static_cast<int> (presetEntries.size());
    const int nextPos = (curPos + delta + n) % n;
    const int nextId = presetEntries[static_cast<size_t> (nextPos)].menuId;
    presetBox.setSelectedId (nextId, juce::sendNotificationSync);
}

void ShangriLab2077Editor::showPresetPackMenu()
{
    bool canDeleteCurrent = false;
    juce::File currentUserFile;
    for (const auto& e : presetEntries)
    {
        if (e.menuId == activePresetMenuId && ! e.isFactory && e.file.existsAsFile())
        {
            canDeleteCurrent = true;
            currentUserFile = e.file;
            break;
        }
    }

    juce::PopupMenu menu;
    menu.addItem (1, "Save Preset As (.shpreset)...");
    menu.addItem (2, "Import Preset Pack (.zip / .shpreset)...");
    menu.addSeparator();
    menu.addItem (3, "Delete Current User Preset", canDeleteCurrent);
    menu.addItem (4, "Refresh Banks");
    menu.addItem (5, "Open Presets Folder in Finder");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetMenuBtn),
                        [this, currentUserFile] (int result)
    {
        if (result == 1)      openSavePresetDialog();
        else if (result == 2) openImportPackDialog();
        else if (result == 3 && currentUserFile.existsAsFile())
        {
            currentUserFile.moveToTrash();
            audioProcessor.apvts.state.removeProperty ("currentPresetPath", nullptr);
            rebuildPresetMenu ({}, static_cast<int> (audioProcessor.apvts.state.getProperty ("currentPreset", 0)));
        }
        else if (result == 4)
        {
            rebuildPresetMenu (audioProcessor.apvts.state.getProperty ("currentPresetPath").toString(),
                               static_cast<int> (audioProcessor.apvts.state.getProperty ("currentPreset", 0)));
        }
        else if (result == 5)
        {
            auto dir = ShangriLab2077Processor::getPresetsRootFolder().getChildFile ("User");
            dir.createDirectory();
            dir.getParentDirectory().revealToUser();
        }
    });
}

void ShangriLab2077Editor::openSavePresetDialog()
{
    auto userDir = ShangriLab2077Processor::getPresetsRootFolder().getChildFile ("User");
    userDir.createDirectory();
    auto defaultFile = userDir.getChildFile ("My 2077 Preset.shpreset");

    fileChooser = std::make_unique<juce::FileChooser> ("Save Shangri-Lab 2077 Preset (.shpreset)", defaultFile, "*.shpreset");
    auto flags = juce::FileBrowserComponent::saveMode
               | juce::FileBrowserComponent::canSelectFiles
               | juce::FileBrowserComponent::warnAboutOverwriting;

    fileChooser->launchAsync (flags, [this] (const juce::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == juce::File()) return;
        if (! target.hasFileExtension (".shpreset"))
            target = target.withFileExtension (".shpreset");

        if (audioProcessor.savePresetToFile (target))
        {
            audioProcessor.apvts.state.setProperty ("currentPresetPath", target.getFullPathName(), nullptr);
            rebuildPresetMenu (target.getFullPathName(), -1);
        }
    });
}

void ShangriLab2077Editor::openImportPackDialog()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Import Preset Pack (.zip or .shpreset)", juce::File{}, "*.zip;*.shpreset");
    auto flags = juce::FileBrowserComponent::openMode
               | juce::FileBrowserComponent::canSelectFiles
               | juce::FileBrowserComponent::canSelectMultipleItems;

    fileChooser->launchAsync (flags, [this] (const juce::FileChooser& fc)
    {
        const auto results = fc.getResults();
        if (results.isEmpty()) return;

        auto rootDir = ShangriLab2077Processor::getPresetsRootFolder();
        rootDir.createDirectory();
        juce::String firstImportedPath;

        for (const auto& f : results)
        {
            if (! f.existsAsFile()) continue;

            if (f.hasFileExtension (".zip"))
            {
                juce::ZipFile zip (f);
                auto bankDir = rootDir.getChildFile (f.getFileNameWithoutExtension());
                bankDir.createDirectory();

                for (int i = 0; i < zip.getNumEntries(); ++i)
                {
                    if (const auto* entry = zip.getEntry (i))
                    {
                        if (entry->isSymbolicLink || entry->filename.endsWithChar ('/')) continue;
                        if (entry->filename.contains ("__MACOSX") || entry->filename.startsWithChar ('.')) continue;

                        const juce::String rawName  = entry->filename.replaceCharacter ('\\', '/');
                        const juce::String safeName = rawName.fromLastOccurrenceOf ("/", false, false);
                        if (safeName.isEmpty() || safeName.startsWithChar ('.')) continue;
                        if (! safeName.endsWithIgnoreCase (".shpreset") && ! safeName.endsWithIgnoreCase (".xml"))
                            continue;

                        auto destFile = bankDir.getChildFile (safeName);
                        if (auto stream = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (i)))
                        {
                            destFile.deleteFile();
                            if (auto out = destFile.createOutputStream())
                            {
                                out->writeFromInputStream (*stream, -1);
                                out->flush();
                                if (firstImportedPath.isEmpty())
                                    firstImportedPath = destFile.getFullPathName();
                            }
                        }
                    }
                }
            }
            else if (f.hasFileExtension (".shpreset") || f.hasFileExtension (".xml"))
            {
                auto userDir = rootDir.getChildFile ("User");
                userDir.createDirectory();
                auto destFile = userDir.getChildFile (f.getFileName());
                if (f.copyFileTo (destFile) && firstImportedPath.isEmpty())
                    firstImportedPath = destFile.getFullPathName();
            }
        }

        rebuildPresetMenu (firstImportedPath.isNotEmpty()
                               ? firstImportedPath
                               : audioProcessor.apvts.state.getProperty ("currentPresetPath").toString(),
                           static_cast<int> (audioProcessor.apvts.state.getProperty ("currentPreset", 0)));
    });
}

void ShangriLab2077Editor::openIRFileChooser()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Select Cyber Space IR (.wav)", juce::File{}, "*.wav;*.aiff;*.aif");
    auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;

    fileChooser->launchAsync (flags, [this] (const juce::FileChooser& fc)
    {
        auto file = fc.getResult();
        if (file.existsAsFile())
        {
            audioProcessor.loadCustomIR (file);
            lastIrName = audioProcessor.getLoadedIRName();
            irNameLbl.setText (lastIrName, juce::dontSendNotification);
            chamberBox.setSelectedItemIndex (4, juce::sendNotification);
        }
    });
}

void ShangriLab2077Editor::setupKnob (juce::Slider& slider, juce::Label& label, const juce::String& text, int dragSensitivityPx)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 56, 14);
    slider.setNumDecimalPlacesToDisplay (2);
    slider.setMouseDragSensitivity (std::max (160, dragSensitivityPx));
    slider.setVelocityBasedMode (false);
    slider.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffbfe7f7));
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    canvasRoot.addAndMakeVisible (slider);

    label.setText (text, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setColour (juce::Label::textColourId, juce::Colour (0xff2cf5ff));
    label.setFont (juce::Font (juce::FontOptions (8.8f).withStyle ("Bold")));
    canvasRoot.addAndMakeVisible (label);
}

void ShangriLab2077Editor::setupEqFader (juce::Slider& slider, juce::Label& label, const juce::String& text)
{
    slider.setSliderStyle (juce::Slider::LinearVertical);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 44, 13);
    slider.setNumDecimalPlacesToDisplay (1);
    slider.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffbfe7f7));
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    canvasRoot.addAndMakeVisible (slider);

    label.setText (text, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setColour (juce::Label::textColourId, juce::Colour (0xff2cf5ff));
    label.setFont (juce::Font (juce::FontOptions (8.8f).withStyle ("Bold")));
    canvasRoot.addAndMakeVisible (label);
}

void ShangriLab2077Editor::setupStandKnob (juce::Slider& slider, juce::TextButton& selectBtn, const juce::String& text, int standIdx)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 54, 14);
    slider.setNumDecimalPlacesToDisplay (2);
    slider.setMouseDragSensitivity (350);
    slider.setVelocityBasedMode (false);
    slider.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffbfe7f7));
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.onDragStart = [this, standIdx] { roomPad.setSelectedStand (standIdx); };
    canvasRoot.addAndMakeVisible (slider);

    selectBtn.setButtonText (text);
    selectBtn.setClickingTogglesState (false);
    selectBtn.onClick = [this, standIdx] { roomPad.setSelectedStand (standIdx); };
    canvasRoot.addAndMakeVisible (selectBtn);
}

void ShangriLab2077Editor::setupCombo (juce::ComboBox& box, const juce::StringArray& items, juce::Label& label, const juce::String& text)
{
    box.addItemList (items, 1);
    canvasRoot.addAndMakeVisible (box);

    label.setText (text, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centredLeft);
    label.setColour (juce::Label::textColourId, juce::Colour (0xff9ec7d6));
    label.setFont (juce::Font (juce::FontOptions (8.6f).withStyle ("Bold")));
    canvasRoot.addAndMakeVisible (label);
}

void ShangriLab2077Editor::setViewMode (CyberViewMode nextMode)
{
    if (viewMode == nextMode) return;
    const bool wasRack = (viewMode == CyberViewMode::Rack);
    viewMode = nextMode;
    audioProcessor.apvts.state.setProperty ("viewMode", static_cast<int> (viewMode), nullptr);
    const bool isRack = (viewMode == CyberViewMode::Rack);

    if (isRack && activeEqSlot != 0)
        setActiveEqSlot (0);

    updateViewModeButtonsUI();
    updateRackStageStatusUI();

    const int logH = isRack ? 470 : 790;

    (void) assets->getOrCreateEditorBg (1260, logH, viewMode);
    canvasRoot.setBounds (0, 0, 1260, logH);
    layoutControls();

    if (wasRack != isRack)
    {
        const juce::ScopedValueSetter<bool> switchGuard (isSwitchingViewMode, true);
        viewSwitchGraceTicks = 5;
        const float sc = std::clamp (uiScaleDirty ? pendingUiScale : lastSavedUiScale, 0.75f, 1.35f);
        const double aspect = 1260.0 / static_cast<double> (logH);
        const int targetW = static_cast<int> (std::round (1260.0f * sc));
        const int targetH = static_cast<int> (std::round (static_cast<double> (targetW) / aspect));
        const int minW = 945, maxW = 1701;
        const int minH = static_cast<int> (std::floor (static_cast<double> (minW) / aspect));
        const int maxH = static_cast<int> (std::ceil  (static_cast<double> (maxW) / aspect));

        canvasRoot.setTransform (juce::AffineTransform::scale (sc));

        if (auto* c = getConstrainer())
            c->setFixedAspectRatio (0.0);
        setResizeLimits (minW, minH, maxW, maxH);
        setSize (targetW, targetH);
        if (auto* c = getConstrainer())
            c->setFixedAspectRatio (aspect);
    }

    repaint();
    canvasRoot.repaint();
}

void ShangriLab2077Editor::updateViewModeButtonsUI()
{
    viewRackBtn.setToggleState   (viewMode == CyberViewMode::Rack,   juce::dontSendNotification);
    viewStudioBtn.setToggleState (viewMode == CyberViewMode::Studio, juce::dontSendNotification);
    viewStageBtn.setToggleState  (viewMode == CyberViewMode::Stage,  juce::dontSendNotification);
}

void ShangriLab2077Editor::updateRackStageStatusUI()
{
    lastRoomOnUi  = (pRoomOn == nullptr) || (pRoomOn->load (std::memory_order_relaxed) >= 0.5f);
    lastRoomIdxUi = pRoom != nullptr ? std::clamp (static_cast<int> (pRoom->load (std::memory_order_relaxed)), 0, 1) : 0;
    rackStageBtn.setToggleState (lastRoomOnUi, juce::dontSendNotification);
    rackStageBtn.setButtonText  (lastRoomOnUi ? (lastRoomIdxUi == 0 ? "STAGE ON: ALLEY" : "STAGE ON: SUBWAY")
                                              : "STAGE: BYPASSED");
}

void ShangriLab2077Editor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff07090f));
}

void ShangriLab2077Editor::resized()
{
    juce::AudioProcessorEditor::resized();

    const float logH   = (viewMode == CyberViewMode::Rack) ? 470.0f : 790.0f;
    const float scaleX = static_cast<float> (getWidth())  / 1260.0f;
    const float scaleY = static_cast<float> (getHeight()) / logH;

    const bool inSwitch  = isSwitchingViewMode || (viewSwitchGraceTicks > 0);
    const float rawScale = inSwitch ? scaleX : std::min (scaleX, scaleY);
    const float scale    = std::clamp (rawScale, 0.75f, 1.35f);
    const float offX     = std::max (0.0f, (static_cast<float> (getWidth())  - 1260.0f * scale) * 0.5f);
    const float offY     = inSwitch ? 0.0f : std::max (0.0f, (static_cast<float> (getHeight()) - logH * scale) * 0.5f);
    canvasRoot.setTransform (juce::AffineTransform::scale (scale).translated (offX, offY));

    if (! inSwitch && std::abs (scale - pendingUiScale) > 0.003f)
    {
        pendingUiScale = scale;
        uiScaleDirty   = true;
    }
}

void ShangriLab2077Editor::layoutControls()
{
    modeLbl.setBounds       (390, 10, 96, 13);  modeBox.setBounds       (390, 25, 100, 25);
    chainLbl.setBounds      (500, 10, 165, 13); chainBox.setBounds      (500, 25, 176, 25);
    phaseAlignBtn.setBounds (688, 9,  112, 23);
    phaseInvBtn.setBounds   (688, 36, 112, 23);
    vuMeter.setBounds       (812, 6,  312, 56);
    vuModeBtn.setBounds     (1134, 20, 94, 26);

    presetLbl.setBounds     (26,  73, 46,  22);
    prevPresetBtn.setBounds (74,  73, 22,  22);
    presetBox.setBounds     (98,  73, 216, 22);
    nextPresetBtn.setBounds (316, 73, 22,  22);
    presetMenuBtn.setBounds (342, 73, 44,  22);

    abABtn.setBounds        (402, 73, 24,  22);
    abBBtn.setBounds        (428, 73, 24,  22);
    abCopyBtn.setBounds     (454, 73, 36,  22);

    snapCenterBtn.setBounds (518, 73, 104, 22);
    link34Btn.setBounds     (628, 73, 82,  22);
    centerSelBtn.setBounds  (716, 73, 92,  22);
    rackStageBtn.setBounds  (518, 73, 174, 22);

    hqModeBtn.setBounds     (872,  73, 132, 22);
    tipsBtn.setBounds       (1012, 73, 66,  22);
    viewRackBtn.setBounds   (1086, 73, 44,  22);
    viewStudioBtn.setBounds (1132, 73, 50,  22);
    viewStageBtn.setBounds  (1184, 73, 48,  22);

    const bool isRack   = (viewMode == CyberViewMode::Rack);
    const bool isStage  = (viewMode == CyberViewMode::Stage);
    const bool isStudio = (viewMode == CyberViewMode::Studio);

    snapCenterBtn.setVisible (! isRack);
    link34Btn.setVisible     (! isRack);
    centerSelBtn.setVisible  (! isRack);
    rackStageBtn.setVisible  (isRack);
    freezeBtn.setVisible     (true); // Disponible en RACK (barra superior), STUDIO y STAGE!

    // Stage 3D + faders visibles en STUDIO y STAGE (ocultos en RACK -> 0% GPU!)
    for (auto* c : std::initializer_list<juce::Component*> {
        &roomPad, &roomDeMudBtn, &mainStereoBtn, &roomOnBtn,
        &mic1SelBtn, &mic1GainSlider, &solo1Btn,
        &mic2SelBtn, &mic2GainSlider, &solo2Btn, &mic2FlipBtn,
        &mic3SelBtn, &mic3GainSlider, &solo3Btn,
        &mic4SelBtn, &mic4GainSlider, &solo4Btn, &farFlipBtn,
        &pairWidthLbl, &pairWidthSlider, &roomAtkLbl, &roomAtkSlider, &airTailLbl, &airTailSlider
    })
    {
        c->setVisible (! isRack);
    }

    // Controles visibles en RACK y STUDIO (ocultos en STAGE)
    for (auto* c : std::initializer_list<juce::Component*> {
        &cyberFxOnBtn, &driveModeBox, &inGainLbl, &inGainSlider, &driveLbl, &driveSlider,
        &eqOnBtn, &eqModeBox, &eqHpfLbl, &eqHpfSlider, &eqLpfLbl, &eqLpfSlider,
        &compOnBtn, &parCompOnBtn, &compBox, &compThreshLbl, &compThreshSlider, &compMixLbl, &compMixSlider,
        &chamberOnBtn, &delaySyncBtn, &chamberBox, &chMixLbl, &chMixSlider, &chDecayLbl, &chDecaySlider,
        &outGainLbl, &outGainSlider, &monoCheckBtn, &ioLockBtn
    })
    {
        c->setVisible (! isStage);
    }
    for (size_t b = 0; b < 6; ++b)
    {
        eqBandSliders[b].setVisible (! isStage);
        eqBandLbls[b].setVisible    (! isStage);
    }

    // Controles exclusivos de STUDIO
    for (auto* c : std::initializer_list<juce::Component*> {
        &fxRouteLbl, &fxRouteBox, &bitcrushLbl, &bitcrushSlider, &warbleLbl, &warbleSlider,
        &sourceLbl, &roomLbl, &harmModeLbl, &driveModeLbl,
        &chamberLbl, &loadIRBtn, &irNameLbl, &chPreLbl, &chPreSlider, &chWidthLbl, &chWidthSlider,
        &eqSlotMainBtn, &eqSlotMic2Btn, &eqSlotMic3Btn, &eqSlotMic4Btn, &eqSlotInfoLbl,
        &eqModeLbl, &compLbl, &compScLinkBtn, &compScFiltBtn, &parAmtLbl, &parAmtSlider, &parRouteLbl, &parRouteBox
    })
    {
        c->setVisible (isStudio);
    }

    // Selectores de Stage visibles en STUDIO y STAGE (Expanded)!
    for (auto* c : std::initializer_list<juce::Component*> { &sourceBox, &roomBox, &harmModeBox })
        c->setVisible (! isRack);

    if (isRack)
    {
        freezeBtn.setBounds      (698, 73, 86,  22);

        // 1. CYBER FX & DRIVE (24..202, y=108..458)
        cyberFxOnBtn.setBounds   (36,  142, 154, 20);
        driveModeBox.setBounds   (36,  170, 154, 23);
        inGainLbl.setBounds      (65,  212, 96,  12); inGainSlider.setBounds    (75,  226, 76, 88);
        driveLbl.setBounds       (65,  328, 96,  12); driveSlider.setBounds     (75,  342, 76, 88);

        // 2. LO-FI GRAPHIC EQ (210..706, y=108..458) — HPF + 6 Faders Altos Neon + LPF!
        eqOnBtn.setBounds        (224, 142, 76,  20);
        eqModeBox.setBounds      (332, 166, 252, 24);
        eqHpfLbl.setBounds       (220, 242, 76,  13); eqHpfSlider.setBounds     (220, 256, 76, 98);
        for (int b = 0; b < 6; ++b)
        {
            const int fx = 304 + b * 52;
            eqBandLbls[static_cast<size_t> (b)].setBounds    (fx, 210, 44, 12);
            eqBandSliders[static_cast<size_t> (b)].setBounds (fx, 224, 44, 198);
        }
        eqLpfLbl.setBounds       (620, 242, 76,  13); eqLpfSlider.setBounds     (620, 256, 76, 98);

        // 3. CYBER DYNAMICS (714..906, y=108..458)
        compOnBtn.setBounds      (726, 142, 78,  20);
        parCompOnBtn.setBounds   (810, 142, 84,  20);
        compBox.setBounds        (726, 170, 168, 23);
        compThreshLbl.setBounds  (762, 212, 96,  12); compThreshSlider.setBounds (772, 226, 76, 88);
        compMixLbl.setBounds     (762, 328, 96,  12); compMixSlider.setBounds    (772, 342, 76, 88);

        // 4. GLITCH & SHIMMER (914..1104, y=108..458)
        chamberOnBtn.setBounds   (926,  142, 78,  20);
        delaySyncBtn.setBounds   (1010, 142, 82,  20);
        chamberBox.setBounds     (926,  170, 166, 23);
        chMixLbl.setBounds       (961,  212, 96,  12); chMixSlider.setBounds      (971, 226, 76, 88);
        chDecayLbl.setBounds     (951,  328, 116, 12); chDecaySlider.setBounds    (971, 342, 76, 88);

        // 5. MASTER (1112..1236, y=108..458)
        outGainLbl.setBounds     (1130, 206, 88,  12); outGainSlider.setBounds    (1131, 220, 86, 100);
        monoCheckBtn.setBounds   (1122, 370, 104, 22);
        ioLockBtn.setBounds      (1122, 400, 104, 22);
        return;
    }

    if (isStage)
    {
        // Selectores directos de Source, Dimension y Stand 2 Mode en barra superior de Expanded Stage!
        sourceBox.setBounds      (176, 113, 134, 20);
        roomBox.setBounds        (316, 113, 152, 20);
        harmModeBox.setBounds    (474, 113, 142, 20);

        freezeBtn.setBounds      (846,  113, 84,  20);
        roomDeMudBtn.setBounds   (936,  113, 78,  20);
        mainStereoBtn.setBounds  (1020, 113, 96,  20);
        roomOnBtn.setBounds      (1122, 113, 96,  20);
        roomPad.setBounds        (36,   138, 1188, 534);

        const int yBtn = 678, yKnb = 698;
        mic1SelBtn.setBounds (92,  yBtn, 74, 17); mic1GainSlider.setBounds (95,  yKnb, 68, 68); solo1Btn.setBounds (165, yKnb + 18, 22, 22);
        mic2SelBtn.setBounds (248, yBtn, 74, 17); mic2GainSlider.setBounds (251, yKnb, 68, 68); solo2Btn.setBounds (321, yKnb + 8,  22, 20); mic2FlipBtn.setBounds (321, yKnb + 32, 22, 20);
        mic3SelBtn.setBounds (404, yBtn, 74, 17); mic3GainSlider.setBounds (407, yKnb, 68, 68); solo3Btn.setBounds (477, yKnb + 18, 22, 22);
        mic4SelBtn.setBounds (560, yBtn, 74, 17); mic4GainSlider.setBounds (563, yKnb, 68, 68); solo4Btn.setBounds (633, yKnb + 8,  22, 20); farFlipBtn.setBounds  (633, yKnb + 32, 22, 20);
        pairWidthLbl.setBounds (716,  yBtn + 2, 96, 13); pairWidthSlider.setBounds (730,  yKnb, 68, 68);
        roomAtkLbl.setBounds   (876,  yBtn + 2, 102, 13); roomAtkSlider.setBounds   (893,  yKnb, 68, 68);
        airTailLbl.setBounds   (1042, yBtn + 2, 96, 13); airTailSlider.setBounds   (1056, yKnb, 68, 68);
        return;
    }

    // STUDIO (Vista completa 1260x790)
    cyberFxOnBtn.setBounds  (36,  132, 116, 22);
    fxRouteLbl.setBounds    (158, 124, 110, 11); fxRouteBox.setBounds    (158, 136, 110, 20);
    bitcrushLbl.setBounds   (46,  166, 92,  12); bitcrushSlider.setBounds(56,  180, 70,  86);
    warbleLbl.setBounds     (166, 166, 92,  12); warbleSlider.setBounds  (176, 180, 70,  86);

    sourceLbl.setBounds     (36,  288, 112, 12); sourceBox.setBounds     (36,  301, 112, 22);
    roomLbl.setBounds       (156, 288, 112, 12); roomBox.setBounds       (156, 301, 112, 22);
    harmModeLbl.setBounds   (36,  334, 232, 12); harmModeBox.setBounds   (36,  347, 232, 22);

    driveModeLbl.setBounds  (36,  408, 232, 12); driveModeBox.setBounds  (36,  421, 232, 22);
    inGainLbl.setBounds     (46,  450, 92,  12); inGainSlider.setBounds  (56,  464, 70,  82);
    driveLbl.setBounds      (166, 450, 92,  12); driveSlider.setBounds   (176, 464, 70,  82);

    freezeBtn.setBounds     (584, 113, 82, 20);
    roomDeMudBtn.setBounds  (672, 113, 76, 20);
    mainStereoBtn.setBounds (754, 113, 88, 20);
    roomOnBtn.setBounds     (848, 113, 88, 20);
    roomPad.setBounds       (304, 136, 632, 326);

    mic1SelBtn.setBounds (305, 467, 64, 16); mic1GainSlider.setBounds (307, 484, 60, 66); solo1Btn.setBounds (368, 501, 18, 18);
    mic2SelBtn.setBounds (396, 467, 66, 16); mic2GainSlider.setBounds (399, 484, 60, 66); solo2Btn.setBounds (460, 490, 18, 18); mic2FlipBtn.setBounds (460, 512, 18, 18);
    mic3SelBtn.setBounds (488, 467, 64, 16); mic3GainSlider.setBounds (490, 484, 60, 66); solo3Btn.setBounds (551, 501, 18, 18);
    mic4SelBtn.setBounds (578, 467, 64, 16); mic4GainSlider.setBounds (580, 484, 60, 66); solo4Btn.setBounds (641, 490, 18, 18); farFlipBtn.setBounds  (641, 512, 18, 18);
    pairWidthLbl.setBounds (668, 469, 76, 13); pairWidthSlider.setBounds (676, 484, 60, 66);
    roomAtkLbl.setBounds   (752, 469, 92, 13); roomAtkSlider.setBounds   (768, 484, 60, 66);
    airTailLbl.setBounds   (850, 469, 84, 13); airTailSlider.setBounds   (862, 484, 60, 66);

    delaySyncBtn.setBounds (1088, 113, 62, 20);
    chamberOnBtn.setBounds (1156, 113, 68, 20);
    chamberLbl.setBounds   (972, 140, 160, 13); chamberBox.setBounds (972, 154, 252, 24);
    loadIRBtn.setBounds    (972, 186, 114, 24); irNameLbl.setBounds  (1092, 186, 132, 24);

    chMixLbl.setBounds     (990,  238, 96, 13); chMixSlider.setBounds   (998,  253, 80, 88);
    chDecayLbl.setBounds   (1110, 238, 96, 13); chDecaySlider.setBounds (1118, 253, 80, 88);
    chPreLbl.setBounds     (990,  384, 96, 13); chPreSlider.setBounds   (998,  399, 80, 88);
    chWidthLbl.setBounds   (1110, 384, 96, 13); chWidthSlider.setBounds (1118, 399, 80, 88);

    eqSlotMainBtn.setBounds (166, 573, 52, 20);
    eqSlotMic2Btn.setBounds (222, 573, 62, 20);
    eqSlotMic3Btn.setBounds (288, 573, 60, 20);
    eqSlotMic4Btn.setBounds (352, 573, 60, 20);
    eqSlotInfoLbl.setBounds (416, 573, 94, 20);
    eqOnBtn.setBounds       (516, 573, 72, 21);
    eqModeLbl.setBounds     (38,  596, 84, 12); eqModeBox.setBounds (124, 594, 188, 21);

    eqHpfLbl.setBounds     (38,  634, 78, 13); eqHpfSlider.setBounds (40,  648, 74, 92);
    for (int b = 0; b < 6; ++b)
    {
        const int fx = 128 + b * 60;
        eqBandLbls[static_cast<size_t> (b)].setBounds    (fx, 624, 52, 12);
        eqBandSliders[static_cast<size_t> (b)].setBounds (fx + 4, 638, 44, 124);
    }
    eqLpfLbl.setBounds     (506, 634, 78, 13); eqLpfSlider.setBounds (508, 648, 74, 92);

    compOnBtn.setBounds     (998, 573, 78, 21);
    compLbl.setBounds       (626, 595, 140, 12); compBox.setBounds       (626, 608, 152, 21);
    compScLinkBtn.setBounds (786, 595, 114, 19);
    compScFiltBtn.setBounds (786, 617, 114, 19);

    compThreshLbl.setBounds (632, 648, 86, 13); compThreshSlider.setBounds (638, 662, 74, 84);
    compMixLbl.setBounds    (762, 648, 86, 13); compMixSlider.setBounds    (768, 662, 74, 84);

    parCompOnBtn.setBounds  (930, 598, 144, 20);
    parAmtLbl.setBounds     (958, 624, 88,  12); parAmtSlider.setBounds (966, 637, 72, 78);
    parRouteLbl.setBounds   (934, 722, 136, 12); parRouteBox.setBounds  (934, 735, 136, 21);

    outGainLbl.setBounds    (1124, 598, 88,  13); outGainSlider.setBounds (1130, 612, 76, 88);
    monoCheckBtn.setBounds  (1114, 710, 108, 22);
    ioLockBtn.setBounds     (1114, 738, 108, 22);
}
