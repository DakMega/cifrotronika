#include "TapeDbAudioProcessorEditor.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
using namespace juce;

const Colour ink { 0xff1c1e21 };
const Colour inkDim { 0xff5c616a };
const Colour aluminum { 0xffdcdfe2 };
const Colour hairline { 0x24181c22 };
const Colour hairlineStrong { 0x3d181c22 };
const Colour orange { 0xfff24e1e };
const Colour oledWhite { 0xffe8f4ff };
const Colour oledRed { 0xffff3326 };
const Colour oledTrack { 0xff10151c };
const Colour oledBlack { 0xff05070a };

// Embedded SIL OFL 1.1 Iosevka Aile fonts (cross-platform identical on macOS & Windows)
const Font monoFont { Cifrotronika::makeUiFont(13.5f, Cifrotronika::FontWeight::bold) };
const Font comboMonoFont { Cifrotronika::makeUiFont(14.0f, Cifrotronika::FontWeight::bold) };
const Font smallMonoFont { Cifrotronika::makeUiFont(12.0f, Cifrotronika::FontWeight::medium) };
const Font drawerDescFont { Cifrotronika::makeUiFont(11.4f, Cifrotronika::FontWeight::regular) };
const Font tinyMonoFont { Cifrotronika::makeUiFont(9.8f, Cifrotronika::FontWeight::bold) };
const Font textLinkFont { Cifrotronika::makeUiFont(13.0f, Cifrotronika::FontWeight::bold) };
const Font oledValueFont { Cifrotronika::makeUiFont(21.0f, Cifrotronika::FontWeight::bold) };

const String multiplySign { String::fromUTF8("\xc3\x97") };
const String ansiText { "ANSI C16.5" };
const String zeroText { "0" };
const String fiftyText { "50" };
const String hundredPercentText { "100%" };
const String zeroDbfsText { "0dBFS" };
const std::array<String, 5> dbfsScaleLabels
{
    String("0"), String("-6"), String("-12"), String("-24"), String("-48")
};
const std::array<float, 5> dbfsScaleValues { 0.0f, -6.0f, -12.0f, -24.0f, -48.0f };
const std::array<float, 7> whiteVuValues { -15.0f, -10.0f, -7.0f, -5.0f, -3.0f, -1.0f, 0.0f };
const std::array<String, 7> whiteVuLabels
{
    String("15"), String("10"), String("7"), String("5"),
    String("3"), String("1"), String("0")
};
const std::array<float, 3> redVuValues { 1.0f, 2.0f, 3.0f };
const std::array<String, 3> redVuLabels { String("1"), String("2"), String("+") };
const std::array<String, 5> thdScaleLabels
{
    String("0%"), String("1%"), String("3% MOL"), String("6%"), String("10%")
};
const std::array<float, 5> thdScaleValues { 0.0f, 1.0f, 3.0f, 6.0f, 10.0f };

struct CachedLabel
{
    std::unique_ptr<juce::Drawable> ru;
    std::unique_ptr<juce::Drawable> en;
    float ruViewAspect { 1.0f };
    float enViewAspect { 1.0f };
    float ruViewWidth { 10.0f };
    float enViewWidth { 10.0f };
    float ruViewHeight { 10.0f };
    float enViewHeight { 10.0f };
};

struct CachedAssets final : juce::DeletedAtShutdown
{
    std::array<juce::Image, 11> rasters;
    std::array<std::unique_ptr<juce::Drawable>, 9> icons;
    std::array<float, 9> iconAspects;
    std::array<CachedLabel, 25> labels;

    CachedAssets()
    {
        for (std::size_t i = 0; i < rasters.size(); ++i)
            rasters[i] = Cifrotronika::getImage(static_cast<Cifrotronika::ImageAsset>(i));

        for (std::size_t i = 0; i < icons.size(); ++i)
        {
            const auto asset = static_cast<Cifrotronika::ImageAsset>(static_cast<int>(Cifrotronika::ImageAsset::play) + static_cast<int>(i));
            icons[i] = Cifrotronika::createSvg(asset);
            if (icons[i] != nullptr)
            {
                const auto vb = icons[i]->getDrawableBoundsUntransformed();
                iconAspects[i] = (vb.getWidth() > 0.0f && vb.getHeight() > 0.0f)
                    ? vb.getWidth() / vb.getHeight()
                    : Cifrotronika::getAspectRatio(asset);
            }
            else
            {
                iconAspects[i] = Cifrotronika::getAspectRatio(asset);
            }
        }

        const auto initLabelView = [](juce::Drawable* drawable, float fallbackAspect,
                                      float& outAspect, float& outWidth, float& outHeight)
        {
            outAspect = fallbackAspect;
            outWidth = 10.0f * fallbackAspect;
            outHeight = 10.0f;
            if (drawable == nullptr)
                return;
            const auto vb = drawable->getDrawableBoundsUntransformed();
            if (vb.getWidth() > 0.0f && vb.getHeight() > 0.0f)
            {
                outAspect = vb.getWidth() / vb.getHeight();
                outWidth = vb.getWidth();
                outHeight = vb.getHeight();
            }
        };

        for (std::size_t i = 0; i < labels.size(); ++i)
        {
            const auto label = static_cast<Cifrotronika::Label>(i);
            labels[i].ru = Cifrotronika::createSvg(label, Cifrotronika::Language::ru);
            labels[i].en = Cifrotronika::createSvg(label, Cifrotronika::Language::en);
            initLabelView(labels[i].ru.get(),
                          Cifrotronika::getAspectRatio(label, Cifrotronika::Language::ru),
                          labels[i].ruViewAspect,
                          labels[i].ruViewWidth,
                          labels[i].ruViewHeight);
            initLabelView(labels[i].en.get(),
                          Cifrotronika::getAspectRatio(label, Cifrotronika::Language::en),
                          labels[i].enViewAspect,
                          labels[i].enViewWidth,
                          labels[i].enViewHeight);
        }
    }
};

CachedAssets& cachedAssets()
{
    static auto* instance = new CachedAssets;
    return *instance;
}

float labelAspect(Cifrotronika::Label label, Cifrotronika::Language language)
{
    const auto& entry = cachedAssets().labels[static_cast<std::size_t>(label)];
    return language == Cifrotronika::Language::ru ? entry.ruViewAspect : entry.enViewAspect;
}

float labelBoxHeight(Cifrotronika::Label label, Cifrotronika::Language language, float dataVecH)
{
    const auto& entry = cachedAssets().labels[static_cast<std::size_t>(label)];
    const bool isSourceFooterVec = (label == Cifrotronika::Label::madeInUssr)
        || ((language == Cifrotronika::Language::ru)
            && (label == Cifrotronika::Label::specsElectronicControl
                || label == Cifrotronika::Label::specsFourHeads
                || label == Cifrotronika::Label::specsReverse));
    if (isSourceFooterVec)
        return dataVecH * 0.8f;
    // Baked SVGs already encode exact target px width/height in their <svg> tag,
    // so Drawable::getDrawableBoundsUntransformed() gives the exact 1:1 ink height.
    return language == Cifrotronika::Language::ru ? entry.ruViewHeight : entry.enViewHeight;
}

float labelBoxWidth(Cifrotronika::Label label, Cifrotronika::Language language, float dataVecH)
{
    const auto& entry = cachedAssets().labels[static_cast<std::size_t>(label)];
    const bool isSourceFooterVec = (label == Cifrotronika::Label::madeInUssr)
        || ((language == Cifrotronika::Language::ru)
            && (label == Cifrotronika::Label::specsElectronicControl
                || label == Cifrotronika::Label::specsFourHeads
                || label == Cifrotronika::Label::specsReverse));
    if (isSourceFooterVec)
        return labelBoxHeight(label, language, dataVecH) * labelAspect(label, language);
    return language == Cifrotronika::Language::ru ? entry.ruViewWidth : entry.enViewWidth;
}

void recolourDrawable(juce::Drawable& drawable, juce::Colour colour)
{
    if (auto* shape = dynamic_cast<juce::DrawableShape*>(&drawable))
    {
        const auto& fill = shape->getFill();
        if (fill.isColour() && !fill.isInvisible())
            shape->setFill(juce::FillType(colour.withMultipliedAlpha(fill.getOpacity())));

        const auto& stroke = shape->getStrokeFill();
        if (stroke.isColour() && !stroke.isInvisible())
            shape->setStrokeFill(juce::FillType(colour.withMultipliedAlpha(stroke.getOpacity())));
    }

    if (auto* text = dynamic_cast<juce::DrawableText*>(&drawable))
    {
        text->setColour(colour);
        auto stroke = text->getStrokeOptions();
        if (stroke.getWidth() > 0.0f)
            text->setStrokeOptions(stroke.withColour(colour));
    }

    if (auto* composite = dynamic_cast<juce::DrawableComposite*>(&drawable))
    {
        for (int i = 0; i < composite->getNumChildren(); ++i)
            recolourDrawable(composite->getChild(i), colour);
    }
}

constexpr float kDegreesToRadians = 0.01745329251994329577f;

float finiteDb(float value)
{
    return std::isfinite(value) ? std::clamp(value, -120.0f, 24.0f) : -120.0f;
}

String formatDb(float value)
{
    value = finiteDb(value);
    if (value <= -59.5f)
        return String("-inf");
    return String::formatted("%+.1f", value);
}

String formatGain(float value)
{
    if (std::abs(value) < 0.05f)
        return String("0.0 dB");
    return String::formatted("%+.1f dB", value);
}

String formatPercent(float value, int decimals)
{
    return decimals == 0 ? String::formatted("%.0f %%", value)
                         : String::formatted("%.*f %%", decimals, value);
}

String formatWow(float value)
{
    return String::formatted("%.2f", value) + multiplySign;
}

String localized(const char* ru, const char* en, Cifrotronika::Language language)
{
    return String::fromUTF8(language == Cifrotronika::Language::ru ? ru : en);
}

Rectangle<float> fitAspect(float aspect, Rectangle<float> bounds, bool centred = true)
{
    if (!(aspect > 0.0f) || bounds.isEmpty())
        return {};

    float width = bounds.getWidth();
    float height = width / aspect;
    if (height > bounds.getHeight())
    {
        height = bounds.getHeight();
        width = height * aspect;
    }

    const float x = centred ? bounds.getCentreX() - width * 0.5f : bounds.getX();
    const float y = centred ? bounds.getCentreY() - height * 0.5f : bounds.getY();
    return { x, y, width, height };
}

void drawLabel(Graphics& g,
               Cifrotronika::Label label,
               Cifrotronika::Language language,
               Rectangle<float> bounds,
               Colour colour = ink,
               bool centred = true)
{
    const auto index = static_cast<std::size_t>(label);
    auto& entry = cachedAssets().labels[index];
    const bool russian = language == Cifrotronika::Language::ru;
    auto* drawable = russian ? entry.ru.get() : entry.en.get();
    const float aspect = russian ? entry.ruViewAspect : entry.enViewAspect;
    if (drawable == nullptr)
        return;

    recolourDrawable(*drawable, colour);
    drawable->setDrawableTransformToFit(fitAspect(aspect, bounds, centred), RectanglePlacement::centred);
    drawable->draw(g, 1.0f);
}

void drawLabelVec(Graphics& g,
                  Cifrotronika::Label label,
                  Cifrotronika::Language language,
                  float x,
                  float y,
                  float dataVecH,
                  Colour colour = ink,
                  float maxWidth = -1.0f)
{
    const float h = labelBoxHeight(label, language, dataVecH);
    float w = labelBoxWidth(label, language, dataVecH);
    if (maxWidth > 0.0f && w > maxWidth)
    {
        drawLabel(g, label, language, { x, y, maxWidth, h }, colour, false);
        return;
    }
    drawLabel(g, label, language, { x, y, w, h }, colour, false);
}

void drawAsset(Graphics& g,
               Cifrotronika::ImageAsset asset,
               Rectangle<float> bounds,
               Colour colour = ink)
{
    const auto index = static_cast<std::size_t>(asset);
    auto& assets = cachedAssets();
    if (index < assets.rasters.size())
    {
        const auto& image = assets.rasters[index];
        if (image.isValid())
            g.drawImage(image, fitAspect(static_cast<float>(image.getWidth()) / static_cast<float>(image.getHeight()), bounds));
        return;
    }

    const auto iconIndex = index - static_cast<std::size_t>(Cifrotronika::ImageAsset::play);
    if (iconIndex >= assets.icons.size() || assets.icons[iconIndex] == nullptr)
        return;

    auto* drawable = assets.icons[iconIndex].get();
    recolourDrawable(*drawable, colour);
    drawable->setDrawableTransformToFit(fitAspect(assets.iconAspects[iconIndex], bounds), RectanglePlacement::centred);
    drawable->draw(g, 1.0f);
}

void drawLed(Graphics& g, Cifrotronika::ImageAsset asset, Point<float> centre, float size)
{
    const float r = size >= 20.0f ? 4.35f : 3.55f;
    const auto pinhole = Rectangle<float>(centre.x - r, centre.y - r, r * 2.0f, r * 2.0f);

    if (asset == Cifrotronika::ImageAsset::ledOff)
    {
        // TE flush micro-LED dark pinhole with subtle bottom aluminum specular catch
        g.setColour(Colour(0xb8ffffff));
        g.fillEllipse(pinhole.translated(0.0f, 0.7f));

        ColourGradient grad(Colour(0xff4c5159), centre.x - r * 0.28f, centre.y - r * 0.30f,
                            Colour(0xff0b0d10), centre.x + r * 0.65f, centre.y + r * 0.75f, true);
        grad.addColour(0.72, Colour(0xff1b1e23));
        g.setGradientFill(grad);
        g.fillEllipse(pinhole);

        g.setColour(Colour(0xc807080a));
        g.drawEllipse(pinhole, 0.85f);
        return;
    }

    Colour coreHi, coreMid, coreEdge, haloCol;
    if (asset == Cifrotronika::ImageAsset::ledGreen)
    {
        coreHi = Colour(0xffe4ffed);
        coreMid = Colour(0xff2ee86d);
        coreEdge = Colour(0xff10943f);
        haloCol = Colour(0xff22d366);
    }
    else if (asset == Cifrotronika::ImageAsset::ledOrange)
    {
        coreHi = Colour(0xffffebe0);
        coreMid = Colour(0xffff6329);
        coreEdge = Colour(0xffcf3106);
        haloCol = Colour(0xfff24e1e);
    }
    else if (asset == Cifrotronika::ImageAsset::ledAmber)
    {
        coreHi = Colour(0xfffff8db);
        coreMid = Colour(0xffffc124);
        coreEdge = Colour(0xffc97a04);
        haloCol = Colour(0xfff59e0b);
    }
    else
    {
        coreHi = Colour(0xffffe4e4);
        coreMid = Colour(0xffff3326);
        coreEdge = Colour(0xffb50d05);
        haloCol = Colour(0xffff2d22);
    }

    const float outerRadius = r * (asset == Cifrotronika::ImageAsset::ledRed ? 3.2f : 2.85f);
    ColourGradient outerHalo(haloCol.withAlpha(0.62f), centre.x, centre.y,
                             haloCol.withAlpha(0.0f), centre.x + outerRadius, centre.y, true);
    outerHalo.addColour(0.45, haloCol.withAlpha(0.28f));
    g.setGradientFill(outerHalo);
    g.fillEllipse(centre.x - outerRadius, centre.y - outerRadius, outerRadius * 2.0f, outerRadius * 2.0f);

    const float innerRadius = r * 1.65f;
    ColourGradient innerHalo(haloCol.withAlpha(0.95f), centre.x, centre.y,
                             haloCol.withAlpha(0.0f), centre.x + innerRadius, centre.y, true);
    g.setGradientFill(innerHalo);
    g.fillEllipse(centre.x - innerRadius, centre.y - innerRadius, innerRadius * 2.0f, innerRadius * 2.0f);

    ColourGradient lensGrad(coreHi, centre.x - r * 0.22f, centre.y - r * 0.24f,
                            coreEdge, centre.x + r * 0.78f, centre.y + r * 0.78f, true);
    lensGrad.addColour(0.48, coreMid);
    g.setGradientFill(lensGrad);
    g.fillEllipse(pinhole);

    g.setColour(coreHi.withAlpha(0.75f));
    g.drawEllipse(pinhole.reduced(0.35f), 0.75f);
}

void drawKnobDropShadow(Graphics& g, Point<float> centre, float bodyRadius, float alphaScale)
{
    if (alphaScale <= 0.0f)
        return;

    Path knobCircle;
    knobCircle.addEllipse(centre.x - bodyRadius, centre.y - bodyRadius, bodyRadius * 2.0f, bodyRadius * 2.0f);

    DropShadow farShadow(Colour(0x4d000000).withMultipliedAlpha(alphaScale),
                         bodyRadius > 24.0f ? 13 : 11,
                         { 0, bodyRadius > 24.0f ? 8 : 7 });
    farShadow.drawForPath(g, knobCircle);

    DropShadow nearShadow(Colour(0x33000000).withMultipliedAlpha(alphaScale),
                          5,
                          { 0, 3 });
    nearShadow.drawForPath(g, knobCircle);
}

void drawModule(Graphics& g, Rectangle<float> bounds, float radius = 11.0f)
{
    g.setColour(Colour(0x47ffffff));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(hairline);
    g.drawRoundedRectangle(bounds, radius, 1.0f);
    g.setColour(Colour(0x66ffffff));
    g.drawLine(bounds.getX() + radius,
               bounds.getY() + 1.0f,
               bounds.getRight() - radius,
               bounds.getY() + 1.0f,
               1.0f);
}

void drawRecessedWell(Graphics& g, Rectangle<float> bounds, float radius = 5.0f)
{
    g.setColour(Colour(0x141c1e21));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(Colour(0x261c1e21));
    g.drawRoundedRectangle(bounds, radius, 1.0f);
    g.setColour(Colour(0x73ffffff));
    g.drawLine(bounds.getX() + radius,
               bounds.getBottom() - 1.0f,
               bounds.getRight() - radius,
               bounds.getBottom() - 1.0f,
               1.0f);
}

float dbfsToNorm(float db)
{
    return std::clamp((finiteDb(db) + 60.0f) / 60.0f, 0.0f, 1.0f);
}

float vuToNorm(float vu)
{
    // Piecewise perceptual VU scale ported from tape-gui IN13_DB_POINTS,
    // keeping 0 VU anchored at 0.685 and +3 VU at 1.0.
    static constexpr std::array<std::pair<float, float>, 11> kVuCurve {{
        { -20.0f, 0.000f },
        { -15.0f, 0.092f },
        { -10.0f, 0.176f },
        {  -7.0f, 0.270f },
        {  -5.0f, 0.369f },
        {  -3.0f, 0.473f },
        {  -1.0f, 0.597f },
        {   0.0f, 0.685f },
        {   1.0f, 0.816f },
        {   2.0f, 0.917f },
        {   3.0f, 1.000f }
    }};
    vu = std::clamp(vu, -20.0f, 3.0f);
    for (std::size_t i = 0; i + 1 < kVuCurve.size(); ++i)
    {
        const auto [db0, n0] = kVuCurve[i];
        const auto [db1, n1] = kVuCurve[i + 1];
        if (vu <= db1)
        {
            const float t = (vu - db0) / (db1 - db0);
            return n0 + t * (n1 - n0);
        }
    }
    return 1.0f;
}

float thdToNorm(float percent)
{
    percent = std::clamp(percent, 0.0f, 10.0f);
    return percent <= 3.0f ? (percent / 3.0f) * 0.62f
                           : 0.62f + ((percent - 3.0f) / 7.0f) * 0.38f;
}

void drawOledGrid(Graphics& g, float width, float height)
{
    g.setColour(Colour(0x08ffffff));
    g.fillRect(0.0f, 0.0f, width, height);
    g.setColour(Colour(0x6e000000));
    for (float y = 0.0f; y < height; y += 2.0f)
        g.fillRect(0.0f, y, width, 0.9f);
    g.setColour(Colour(0x4c000000));
    for (float x = 0.0f; x < width; x += 2.0f)
        g.fillRect(x, 0.0f, 0.8f, height);
}

void drawDbfsZone(Graphics& g,
                  float x,
                  float width,
                  float height,
                  const String& title,
                  float peakL,
                  float peakR,
                  float holdL,
                  float holdR,
                  const String& readoutL,
                  const String& readoutR)
{
    g.setFont(smallMonoFont);
    g.setColour(Colour(0xd9e1f0ff));
    g.drawText(title, Rectangle<float>(x, 2.0f, width, 12.0f), Justification::centred);

    const float top = 22.0f;
    const float bottom = height - 25.0f;
    const float barHeight = std::max(20.0f, bottom - top);
    const float barWidth = 8.0f;
    const float maxLabelW = GlyphArrangement::getStringWidth(tinyMonoFont, dbfsScaleLabels.back());
    const float groupWidth = barWidth * 2.0f + 3.0f + 6.0f + maxLabelW;
    const float leftX = x + std::round((width - groupWidth) * 0.5f);
    const float rightX = leftX + barWidth + 3.0f;
    const float redSplitY = bottom - dbfsToNorm(-1.0f) * barHeight;

    const auto drawBar = [&](float barX, float peak, float hold)
    {
        g.setColour(oledTrack);
        g.fillRect(barX, top, barWidth, barHeight);

        const float fillHeight = dbfsToNorm(peak) * barHeight;
        if (fillHeight > 0.25f)
        {
            const float fillTop = bottom - fillHeight;
            const float whiteTop = std::max(fillTop, redSplitY);
            if (bottom > whiteTop)
            {
                g.setColour(Colour(0x45d2ecff));
                g.fillRect(barX - 1.0f, whiteTop - 1.0f, barWidth + 2.0f, bottom - whiteTop + 2.0f);
                g.setColour(oledWhite);
                g.fillRect(barX, whiteTop, barWidth, bottom - whiteTop);
            }
            if (fillTop < redSplitY)
            {
                g.setColour(Colour(0x60ff3326));
                g.fillRect(barX - 1.0f, fillTop - 1.0f, barWidth + 2.0f, redSplitY - fillTop + 2.0f);
                g.setColour(oledRed);
                g.fillRect(barX, fillTop, barWidth, redSplitY - fillTop);
            }
        }

        const float holdY = bottom - dbfsToNorm(hold) * barHeight;
        if (dbfsToNorm(hold) > 0.015f)
        {
            g.setColour(hold >= -1.0f ? oledRed : oledWhite);
            g.fillRect(barX, std::clamp(holdY, top, bottom - 1.5f), barWidth, 1.5f);
        }
    };

    drawBar(leftX, peakL, holdL);
    drawBar(rightX, peakR, holdR);

    g.setFont(tinyMonoFont);
    const float tickX = rightX + barWidth + 1.0f;
    const float scaleX = rightX + barWidth + 6.0f;
    for (std::size_t i = 0; i < dbfsScaleValues.size(); ++i)
    {
        const float y = std::round(bottom - dbfsToNorm(dbfsScaleValues[i]) * barHeight);
        g.setColour(i == 0 ? oledRed : Colour(0x88cde4ff));
        g.fillRect(tickX, y, 3.0f, 1.0f);
        g.drawText(dbfsScaleLabels[i],
                   Rectangle<float>(scaleX, y - 5.0f, 24.0f, 10.0f),
                   Justification::centredLeft);
    }

    // Split Left and Right peak readouts cleanly below the bars.
    g.setFont(tinyMonoFont);
    g.setColour(finiteDb(peakL) >= -0.2f ? oledRed : oledWhite);
    g.drawText(readoutL, Rectangle<float>(x + 4.0f, height - 22.0f, width - 8.0f, 10.0f),
               Justification::centred);
    g.setColour(finiteDb(peakR) >= -0.2f ? oledRed : oledWhite);
    g.drawText(readoutR, Rectangle<float>(x + 4.0f, height - 11.5f, width - 8.0f, 10.0f),
               Justification::centred);
}

void drawCenterVu(Graphics& g,
                  float x,
                  float width,
                  float height,
                  float vuL,
                  float vuR,
                  bool isOff,
                  const String& channelL,
                  const String& channelR)
{
    const float tagWidth = 24.0f;
    const float barX = x + tagWidth;
    const float barWidth = width - tagWidth - 8.0f;
    const float barHeight = 14.0f;
    const float topL = 12.0f;
    const float topR = height - 12.0f - barHeight;
    const float zeroX = barX + barWidth * 0.685f;
    const float x50 = barX + vuToNorm(-6.0f) * barWidth;

    g.setFont(smallMonoFont);
    g.setColour(Colour(0xc7e1f0ff));
    g.drawText(channelL, Rectangle<float>(x + 2.0f, topL, tagWidth - 2.0f, barHeight),
               Justification::centredLeft);
    g.drawText(channelR, Rectangle<float>(x + 2.0f, topR, tagWidth - 2.0f, barHeight),
               Justification::centredLeft);

    const auto drawVuBar = [&](float y, float vu)
    {
        g.setColour(oledTrack);
        g.fillRect(barX, y, barWidth, barHeight);
        if (isOff)
            return;

        const float currentX = barX + vuToNorm(vu) * barWidth;
        if (currentX <= barX + 1.0f)
            return;

        const float whiteEnd = std::min(currentX, zeroX);
        if (whiteEnd > barX)
        {
            g.setColour(Colour(0x30d2ecff));
            g.fillRect(barX - 1.0f, y - 1.0f, whiteEnd - barX + 2.0f, barHeight + 2.0f);
            g.setColour(oledWhite);
            g.fillRect(barX, y + 1.0f, whiteEnd - barX, barHeight - 2.0f);
        }
        if (currentX > zeroX)
        {
            g.setColour(Colour(0x45ff3326));
            g.fillRect(zeroX, y - 1.0f, currentX - zeroX + 2.0f, barHeight + 2.0f);
            g.setColour(oledRed);
            g.fillRect(zeroX + 1.0f, y + 1.0f, currentX - zeroX - 1.0f, barHeight - 2.0f);
        }
    };

    drawVuBar(topL, vuL);
    drawVuBar(topR, vuR);

    const float middle = height * 0.5f;
    const float railTop = middle - 5.5f;
    const float railBottom = middle + 5.5f;
    g.setColour(oledWhite);
    g.drawLine(barX, railTop, zeroX, railTop, 1.1f);
    g.drawLine(barX, railBottom, zeroX, railBottom, 1.1f);
    g.drawLine(barX + 14.0f, middle, x50 - 12.0f, middle, 1.0f);
    g.drawLine(x50 + 12.0f, middle, zeroX - 30.0f, middle, 1.0f);

    g.setColour(oledRed);
    g.drawLine(zeroX + 5.0f, railTop, barX + barWidth, railTop, 1.4f);
    g.drawLine(zeroX + 5.0f, middle, barX + barWidth, middle, 1.4f);
    g.drawLine(zeroX + 5.0f, railBottom, barX + barWidth, railBottom, 1.4f);

    g.setFont(tinyMonoFont);
    for (std::size_t i = 0; i < whiteVuValues.size(); ++i)
    {
        const float tickX = barX + vuToNorm(whiteVuValues[i]) * barWidth;
        g.setColour(oledWhite);
        g.drawLine(tickX, railTop, tickX, railTop - 3.2f, 1.1f);
        g.drawLine(tickX, railBottom, tickX, railBottom + 3.2f, 1.1f);
        g.drawText(whiteVuLabels[i],
                   Rectangle<float>(tickX - 9.0f, railTop - 13.5f, 18.0f, 10.0f),
                   Justification::centred);
        g.drawText(whiteVuLabels[i],
                   Rectangle<float>(tickX - 9.0f, railBottom + 3.5f, 18.0f, 10.0f),
                   Justification::centred);
    }

    for (std::size_t i = 0; i < redVuValues.size(); ++i)
    {
        const float tickX = barX + vuToNorm(redVuValues[i]) * barWidth;
        g.setColour(oledRed);
        g.drawLine(tickX, railTop, tickX, railTop - 3.2f, 1.3f);
        g.drawLine(tickX, railBottom, tickX, railBottom + 3.2f, 1.3f);
        g.drawText(redVuLabels[i],
                   Rectangle<float>(tickX - 9.0f, railTop - 13.5f, 18.0f, 10.0f),
                   Justification::centred);
        g.drawText(redVuLabels[i],
                   Rectangle<float>(tickX - 9.0f, railBottom + 3.5f, 18.0f, 10.0f),
                   Justification::centred);
    }

    g.setFont(tinyMonoFont);
    g.setColour(oledWhite);
    g.drawText(zeroText, Rectangle<float>(barX - 1.0f, middle - 5.0f, 14.0f, 10.0f), Justification::centred);
    g.drawText(fiftyText, Rectangle<float>(x50 - 11.0f, middle - 5.0f, 22.0f, 10.0f),
               Justification::centred);
    g.drawText(hundredPercentText, Rectangle<float>(zeroX - 31.0f, middle - 5.0f, 29.0f, 10.0f),
               Justification::centredRight);
}

String readPresetDisplayName(const File& fileOrDir, const tapedb::LicenseManager& licenseManager)
{
    if (fileOrDir.existsAsFile() && fileOrDir.hasFileExtension("tpdb"))
    {
        const auto hdr = tapedb::LicenseManager::inspectTpdbHeader(fileOrDir);
        if (hdr.valid)
        {
            const bool unlocked = hdr.isFree || licenseManager.isProfileUnlocked(hdr.profileId);
            const String base = String::fromUTF8(hdr.displayName.c_str(), static_cast<int>(hdr.displayName.size()));
            return (unlocked ? "" : "[LOCKED] ") + base;
        }
    }

    const auto manifest = fileOrDir.getChildFile("manifest.json");
    if (manifest.existsAsFile())
    {
        const auto parsed = JSON::parse(manifest);
        if (parsed.isObject())
        {
            const auto device = parsed["device_profile"];
            if (device.isObject())
            {
                const auto machine = device["machine_name"].toString();
                const auto tape = device["tape_formulation"].toString();
                if (machine.isNotEmpty() && tape.isNotEmpty())
                    return machine + " \xe2\x80\x94 " + tape;
                if (machine.isNotEmpty())
                    return machine;
            }
        }
    }

    return fileOrDir.getFileNameWithoutExtension().replace("_", " ");
}
} // namespace

class TapeDbAudioProcessorEditor::RecessedComboLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    RecessedComboLookAndFeel()
    {
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xffe8ebee));
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, ink);
        setColour(juce::PopupMenu::highlightedTextColourId, juce::Colour(0xfff2f5f8));
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override
    {
        return comboMonoFont;
    }

    juce::Font getPopupMenuFont() override
    {
        return comboMonoFont;
    }

    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds(9, 1, box.getWidth() - 34, box.getHeight() - 2);
        label.setFont(getComboBoxFont(box));
    }

    void drawComboBox(juce::Graphics& g,
                      int width,
                      int height,
                      bool isButtonDown,
                      int arrowX,
                      int arrowY,
                      int arrowW,
                      int arrowH,
                      juce::ComboBox&) override
    {
        const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
        g.setColour(isButtonDown ? juce::Colour(0x18181c22) : juce::Colour(0x0e181c22));
        g.fillRoundedRectangle(bounds, 7.0f);
        g.setColour(juce::Colour(0x3814181e));
        g.drawRoundedRectangle(bounds, 7.0f, 1.0f);
        g.setColour(juce::Colour(0xa6ffffff));
        g.drawLine(8.0f, bounds.getBottom() - 1.0f, bounds.getRight() - 8.0f, bounds.getBottom() - 1.0f, 1.0f);

        const float cx = static_cast<float>(arrowX) + static_cast<float>(arrowW) * 0.5f;
        const float cy = static_cast<float>(arrowY) + static_cast<float>(arrowH) * 0.5f;
        g.setColour(ink);
        g.drawLine(cx - 3.5f, cy - 1.8f, cx, cy + 1.8f, 1.8f);
        g.drawLine(cx, cy + 1.8f, cx + 3.5f, cy - 1.8f, 1.8f);
    }
};

class TapeDbAudioProcessorEditor::MachinedButton final : public juce::TextButton
{
public:
    enum class Style { machined, gear, textLink, langPill };

    MachinedButton(const juce::String& text,
                   const juce::String& componentID,
                   bool isGear = false)
        : juce::TextButton(text), style_(isGear ? Style::gear : Style::machined)
    {
        setComponentID(componentID);
        setName(componentID);
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(true);
        setColour(juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
        setColour(juce::TextButton::textColourOffId, ink);
        setColour(juce::TextButton::textColourOnId, ink);
    }

    void setStyle(Style newStyle)
    {
        if (style_ != newStyle)
        {
            style_ = newStyle;
            repaint();
        }
    }

    void setActive(bool active)
    {
        if (active_ != active)
        {
            active_ = active;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        if (style_ == Style::textLink)
        {
            g.setFont(textLinkFont);
            g.setColour(isMouseOver() || getState() == juce::Button::buttonDown ? ink : inkDim);
            g.drawText(getButtonText(), bounds, juce::Justification::centredRight);
            if (hasKeyboardFocus(true))
            {
                g.setColour(orange.withAlpha(0.75f));
                g.drawRoundedRectangle(bounds.reduced(1.0f), 4.0f, 1.0f);
            }
            return;
        }

        const bool pressed = active_ || getState() == juce::Button::buttonDown;
        if (pressed)
            bounds.translate(0.0f, 1.0f);

        const float radius = style_ == Style::langPill ? 5.0f : 7.0f;
        g.setColour(juce::Colour(0x1f000000));
        g.fillRoundedRectangle(bounds.translated(0.0f, 1.2f), radius);

        if (style_ == Style::langPill && active_)
        {
            g.setColour(juce::Colour(0x30f24e1e));
            g.fillRoundedRectangle(bounds, radius);
            g.setColour(orange.withAlpha(0.65f));
            g.drawRoundedRectangle(bounds, radius, 1.0f);
        }
        else
        {
            juce::ColourGradient gradient(pressed ? juce::Colour(0xffcfd4da) : juce::Colour(0xffeceff2),
                                         0.0f, bounds.getY(),
                                         pressed ? juce::Colour(0xffdde1e6) : juce::Colour(0xffd5d9de),
                                         0.0f, bounds.getBottom(),
                                         false);
            g.setGradientFill(gradient);
            g.fillRoundedRectangle(bounds, radius);
            g.setColour(juce::Colour(0x3814181e));
            g.drawRoundedRectangle(bounds, radius, 1.0f);
            g.setColour(juce::Colour(0xb3ffffff));
            g.drawLine(bounds.getX() + radius,
                       bounds.getY() + 1.0f,
                       bounds.getRight() - radius,
                       bounds.getY() + 1.0f,
                       1.0f);
        }

        if (hasKeyboardFocus(true))
        {
            g.setColour(orange.withAlpha(0.75f));
            g.drawRoundedRectangle(bounds.reduced(1.5f), std::max(3.0f, radius - 1.0f), 1.5f);
        }

        if (style_ == Style::gear)
        {
            drawAsset(g,
                      Cifrotronika::ImageAsset::gear,
                      juce::Rectangle<float>(bounds.getCentreX() - 8.0f,
                                             bounds.getCentreY() - 8.0f,
                                             16.0f,
                                             16.0f));
        }
        else
        {
            g.setFont(style_ == Style::langPill ? tinyMonoFont : monoFont);
            g.setColour(style_ == Style::langPill && active_ ? orange : ink);
            g.drawText(getButtonText(), bounds.reduced(2.0f, 0.0f), juce::Justification::centred);
        }
    }

private:
    Style style_ { Style::machined };
    bool active_ { false };
};

class TapeDbAudioProcessorEditor::TapeKnobSlider final : public juce::Slider
{
public:
    TapeKnobSlider(juce::RangedAudioParameter& parameter,
                   const juce::String& parameterID,
                   Cifrotronika::ImageAsset,
                   bool isLarge)
        : juce::Slider(parameterID),
          large_(isLarge),
          defaultValue_(parameter.convertFrom0to1(parameter.getDefaultValue()))
    {
        setComponentID(parameterID);
        setName(parameterID);
        setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        setRotaryParameters(-135.0f * kDegreesToRadians, 135.0f * kDegreesToRadians, true);
        setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        setPopupDisplayEnabled(false, false, nullptr);
        setVelocityBasedMode(false);
        setMouseDragSensitivity(160);
        setChangeNotificationOnlyOnRelease(false);
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(true);
        setReadoutText(String::formatted("%.2f", defaultValue_));
    }

    void setReadoutText(juce::String text)
    {
        if (readoutText_ != text)
        {
            readoutText_ = std::move(text);
            repaint();
        }
    }

    void setDimmed(bool dimmed)
    {
        if (dimmed_ != dimmed)
        {
            dimmed_ = dimmed;
            repaint();
        }
    }

    void setShowReadout(bool show)
    {
        if (showReadout_ != show)
        {
            showReadout_ = show;
            repaint();
        }
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!isEnabled() || event.mods.isPopupMenu())
            return;

        dragStartY_ = event.position.y;
        dragStartNorm_ = valueToProportionOfLength(getValue());
        setMouseDragSensitivity(event.mods.isShiftDown() ? 480 : 160);
        grabKeyboardFocus();
        juce::Slider::mouseDown(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!isEnabled())
            return;

        const double sensitivity = event.mods.isShiftDown() ? 480.0 : 160.0;
        const double nextNorm = std::clamp(dragStartNorm_ + (dragStartY_ - event.position.y) / sensitivity,
                                           0.0,
                                           1.0);
        setValue(proportionOfLengthToValue(nextNorm), juce::sendNotificationSync);
    }

    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (!isEnabled())
            return;

        const double delta = wheel.deltaY != 0.0 ? wheel.deltaY : wheel.deltaX;
        if (delta == 0.0)
            return;

        const double step = event.mods.isShiftDown() ? 0.005 : 0.02;
        const double nextNorm = std::clamp(valueToProportionOfLength(getValue()) + (delta > 0.0 ? step : -step),
                                           0.0,
                                           1.0);
        if (onDragStart != nullptr)
            onDragStart();
        setValue(proportionOfLengthToValue(nextNorm), juce::sendNotificationSync);
        if (onDragEnd != nullptr)
            onDragEnd();
    }

    void mouseDoubleClick(const juce::MouseEvent&) override
    {
        if (isEnabled())
        {
            if (onDragStart != nullptr)
                onDragStart();
            setValue(defaultValue_, juce::sendNotificationSync);
            if (onDragEnd != nullptr)
                onDragEnd();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const float stageSize = large_ ? 78.0f : 60.0f;
        const float centreX = static_cast<float>(getWidth()) * 0.5f;
        const float centreY = stageSize * 0.5f;
        const float outerRadius = stageSize * 0.5f - 2.0f;
        const float innerRadius = outerRadius - (large_ ? 5.0f : 4.2f);
        const int tickCount = large_ ? 21 : 15;
        const float proportion = static_cast<float>(valueToProportionOfLength(getValue()));

        g.setColour(dimmed_ ? juce::Colour(0x142c3037) : juce::Colour(0x571c1e21));
        for (int i = 0; i < tickCount; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(tickCount - 1);
            const float angle = (-135.0f + t * 270.0f - 90.0f) * kDegreesToRadians;
            const bool major = i == 0 || i == tickCount - 1 || i == tickCount / 2;
            const float rIn = innerRadius - (major ? 1.5f : 0.0f);
            g.drawLine(centreX + rIn * std::cos(angle),
                       centreY + rIn * std::sin(angle),
                       centreX + outerRadius * std::cos(angle),
                       centreY + outerRadius * std::sin(angle),
                       major ? (large_ ? 1.5f : 1.2f) : 1.0f);
        }

        const float bodyRadius = large_ ? 27.0f : 21.0f;
        const auto bodyBounds = juce::Rectangle<float>(centreX - bodyRadius,
                                                       centreY - bodyRadius,
                                                       bodyRadius * 2.0f,
                                                       bodyRadius * 2.0f);

        juce::ColourGradient outerGrad(juce::Colour(0xfff4f6f8), 0.0f, bodyBounds.getY(),
                                       juce::Colour(0xffbfc5cc), 0.0f, bodyBounds.getBottom(),
                                       false);
        outerGrad.addColour(0.54, juce::Colour(0xffd9dde2));
        g.setGradientFill(outerGrad);
        g.fillEllipse(bodyBounds);

        // Top-lit bevel highlight and bottom shade inside machined knob cap
        g.setColour(juce::Colour(0xebffffff));
        g.drawEllipse(bodyBounds.reduced(1.0f), 1.2f);
        g.setColour(juce::Colour(0x4714181e));
        g.drawEllipse(bodyBounds.reduced(0.5f), 1.0f);

        const auto innerCap = bodyBounds.reduced(5.0f);
        juce::ColourGradient innerGrad(juce::Colour(0xffe5e8ec), 0.0f, innerCap.getY(),
                                       juce::Colour(0xfff1f3f5), 0.0f, innerCap.getBottom(),
                                       false);
        g.setGradientFill(innerGrad);
        g.fillEllipse(innerCap);
        g.setColour(juce::Colour(0x1f14181e));
        g.drawEllipse(innerCap.reduced(0.5f), 1.0f);

        if (dimmed_)
        {
            g.setColour(aluminum.withAlpha(0.56f));
            g.fillEllipse(bodyBounds.expanded(0.5f));
        }

        const float angle = (-135.0f + proportion * 270.0f) * kDegreesToRadians;
        const float ptrW = large_ ? 2.6f : 2.4f;
        const float ptrH = large_ ? 13.0f : 10.0f;
        const float ptrY = -bodyRadius + (large_ ? 5.0f : 4.0f);
        juce::Path pointer;
        pointer.addRoundedRectangle(-ptrW * 0.5f, ptrY, ptrW, ptrH, 1.2f);
        g.setColour(dimmed_ ? orange.withAlpha(0.38f) : orange);
        g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(centreX, centreY));

        if (showReadout_)
        {
            const float readoutWidth = std::min(74.0f, static_cast<float>(getWidth()) - 4.0f);
            const auto readout = juce::Rectangle<float>(centreX - readoutWidth * 0.5f,
                                                        static_cast<float>(getHeight()) - 22.0f,
                                                        readoutWidth,
                                                        22.0f);
            drawRecessedWell(g, readout);
            g.setFont(monoFont);
            g.setColour(dimmed_ ? inkDim : ink);
            g.drawText(readoutText_, readout, juce::Justification::centred);
        }
    }

private:
    bool large_ { false };
    bool dimmed_ { false };
    bool showReadout_ { true };
    double defaultValue_ { 0.0 };
    double dragStartY_ { 0.0 };
    double dragStartNorm_ { 0.0 };
    juce::String readoutText_;
};

class TapeDbAudioProcessorEditor::TapeToggleButton final : public juce::ToggleButton
{
public:
    TapeToggleButton(const juce::String& componentID, ToggleStyle toggleStyle)
        : juce::ToggleButton(componentID), style_(toggleStyle)
    {
        setComponentID(componentID);
        setName(componentID);
        setClickingTogglesState(true);
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(true);
    }

    void setLanguage(Cifrotronika::Language language)
    {
        language_ = language;
        repaint();
    }

    void attachButtonParameter(juce::AudioProcessorValueTreeState& state, const juce::String& parameterID)
    {
        attachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            state, parameterID, *this);
    }

    void paint(juce::Graphics& g) override
    {
        const bool pressed = getToggleState() || getState() == juce::Button::buttonDown;
        auto bounds = getLocalBounds().toFloat();
        if (getState() == juce::Button::buttonDown)
            bounds.translate(0.0f, 1.0f);

        g.setColour(juce::Colour(0x22000000));
        g.fillRoundedRectangle(bounds.translated(0.0f, 1.5f), 7.0f);
        juce::ColourGradient gradient(pressed ? juce::Colour(0xffcfd4da) : juce::Colour(0xffeceff2),
                                     0.0f, bounds.getY(),
                                     pressed ? juce::Colour(0xffdde1e6) : juce::Colour(0xffd5d9de),
                                     0.0f, bounds.getBottom(),
                                     false);
        g.setGradientFill(gradient);
        g.fillRoundedRectangle(bounds, 7.0f);
        g.setColour(juce::Colour(0x381c1e21));
        g.drawRoundedRectangle(bounds, 7.0f, 1.0f);
        g.setColour(juce::Colour(0xb3ffffff));
        g.drawLine(bounds.getX() + 7.0f,
                   bounds.getY() + 1.0f,
                   bounds.getRight() - 7.0f,
                   bounds.getY() + 1.0f,
                   1.0f);

        if (hasKeyboardFocus(true))
        {
            g.setColour(orange.withAlpha(0.75f));
            g.drawRoundedRectangle(bounds.reduced(1.5f), 6.0f, 1.5f);
        }

        if (style_ == ToggleStyle::power)
        {
            const bool powered = !getToggleState();
            const float labelH = labelBoxHeight(Cifrotronika::Label::power, language_, 6.8f);
            const float labelW = labelBoxWidth(Cifrotronika::Label::power, language_, 6.8f);
            const float ledCore = 8.5f;
            const float iconSize = 14.0f;
            const float gap = 8.0f;
            const float totalW = ledCore + gap + iconSize + gap + labelW;
            const float startX = bounds.getCentreX() - totalW * 0.5f;
            const float cy = bounds.getCentreY();

            drawLed(g,
                    powered ? Cifrotronika::ImageAsset::ledGreen
                            : Cifrotronika::ImageAsset::ledOff,
                    { startX + ledCore * 0.5f, cy },
                    22.0f);
            drawAsset(g,
                      Cifrotronika::ImageAsset::power,
                      juce::Rectangle<float>(startX + ledCore + gap, cy - iconSize * 0.5f, iconSize, iconSize));
            drawLabelVec(g,
                         Cifrotronika::Label::power,
                         language_,
                         startX + ledCore + gap + iconSize + gap,
                         cy - labelH * 0.5f,
                         6.8f,
                         ink);
        }
        else
        {
            drawLed(g,
                    getToggleState() ? Cifrotronika::ImageAsset::ledOrange
                                     : Cifrotronika::ImageAsset::ledOff,
                    bounds.getCentre(),
                    18.0f);
        }
    }

private:
    ToggleStyle style_ { ToggleStyle::led };
    Cifrotronika::Language language_ { Cifrotronika::Language::en };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment_;
};

class TapeDbAudioProcessorEditor::MainOledComponent final : public juce::Component
{
public:
    explicit MainOledComponent(TapeDbAudioProcessorEditor& editor) : owner_(editor)
    {
        setComponentID("mainOled");
        setName("mainOled");
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(true);
        setTitle("Switch VU source between input and output");
    }

    void paint(juce::Graphics& g) override { owner_.paintMainOled(g); }

    void mouseDown(const juce::MouseEvent&) override { grabKeyboardFocus(); }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mouseWasClicked())
            owner_.toggleVuSource();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
        {
            owner_.toggleVuSource();
            return true;
        }
        return false;
    }

private:
    TapeDbAudioProcessorEditor& owner_;
};

class TapeDbAudioProcessorEditor::ThdOledComponent final : public juce::Component
{
public:
    explicit ThdOledComponent(TapeDbAudioProcessorEditor& editor) : owner_(editor)
    {
        setComponentID("thdOled");
        setName("thdOled");
        setInterceptsMouseClicks(false, false);
        setTitle("Processor THD percentage; MOL threshold is 3 percent");
    }

    void paint(juce::Graphics& g) override { owner_.paintThdOled(g); }

private:
    TapeDbAudioProcessorEditor& owner_;
};

class TapeDbAudioProcessorEditor::ClipBezelComponent final : public juce::Component
{
public:
    explicit ClipBezelComponent(TapeDbAudioProcessorEditor& editor) : owner_(editor)
    {
        setComponentID("clipBezel");
        setName("clipBezel");
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(true);
        setTitle("Reset UI input clip hold");
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        if (isMouseOver())
        {
            g.setColour(juce::Colour(0x08000000));
            g.fillRoundedRectangle(bounds, 8.0f);
        }
        g.setColour(juce::Colour(0x061c1e21));
        g.fillRoundedRectangle(bounds, 8.0f);
        g.setColour(hairline);
        g.drawRoundedRectangle(bounds, 8.0f, 1.0f);

        const float clipW = labelBoxWidth(Cifrotronika::Label::clip, owner_.language_, 6.2f);
        drawLabelVec(g, Cifrotronika::Label::clip, owner_.language_,
                     bounds.getCentreX() - clipW * 0.5f, 11.0f, 6.2f, ink);

        drawLed(g,
                owner_.inputClipHoldL_ > 0.0f ? Cifrotronika::ImageAsset::ledRed
                                               : Cifrotronika::ImageAsset::ledOff,
                { bounds.getCentreX(), 56.0f },
                22.0f);
        const float chLW = labelBoxWidth(Cifrotronika::Label::channelLeft, owner_.language_, 5.4f);
        drawLabelVec(g, Cifrotronika::Label::channelLeft, owner_.language_,
                     bounds.getCentreX() - chLW * 0.5f, 66.0f, 5.4f, inkDim);

        drawLed(g,
                owner_.inputClipHoldR_ > 0.0f ? Cifrotronika::ImageAsset::ledRed
                                               : Cifrotronika::ImageAsset::ledOff,
                { bounds.getCentreX(), 92.0f },
                22.0f);
        const float chRW = labelBoxWidth(Cifrotronika::Label::channelRight, owner_.language_, 5.4f);
        drawLabelVec(g, Cifrotronika::Label::channelRight, owner_.language_,
                     bounds.getCentreX() - chRW * 0.5f, 102.0f, 5.4f, inkDim);

        if (hasKeyboardFocus(true))
        {
            g.setColour(orange.withAlpha(0.75f));
            g.drawRoundedRectangle(bounds.reduced(1.5f), 7.0f, 1.5f);
        }

        g.setFont(tinyMonoFont);
        g.setColour(inkDim);
        g.drawText(zeroDbfsText,
                   juce::Rectangle<float>(2.0f, bounds.getBottom() - 20.0f, bounds.getWidth() - 4.0f, 12.0f),
                   juce::Justification::centred);
    }

    void mouseDown(const juce::MouseEvent&) override { grabKeyboardFocus(); }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mouseWasClicked())
            owner_.resetClipIndicators();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
        {
            owner_.resetClipIndicators();
            return true;
        }
        return false;
    }

private:
    TapeDbAudioProcessorEditor& owner_;
};

class TapeDbAudioProcessorEditor::TransportComponent final : public juce::Component
{
public:
    explicit TransportComponent(TapeDbAudioProcessorEditor& editor) : owner_(editor)
    {
        setComponentID("transportDisplay");
        setName("transportDisplay");
        setInterceptsMouseClicks(false, false);
        setTitle("DAW transport state");
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(juce::Colour(0x071c1e21));
        g.fillRoundedRectangle(bounds, 8.0f);
        g.setColour(hairline);
        g.drawRoundedRectangle(bounds, 8.0f, 1.0f);

        const std::array<Cifrotronika::ImageAsset, 3> icons
        {
            Cifrotronika::ImageAsset::play,
            Cifrotronika::ImageAsset::stop,
            Cifrotronika::ImageAsset::record
        };
        const std::array<Cifrotronika::ImageAsset, 3> leds
        {
            owner_.hostPlaying_ ? Cifrotronika::ImageAsset::ledGreen : Cifrotronika::ImageAsset::ledOff,
            (!owner_.hostPlaying_ && !owner_.hostRecording_) ? Cifrotronika::ImageAsset::ledAmber : Cifrotronika::ImageAsset::ledOff,
            owner_.hostRecording_ ? Cifrotronika::ImageAsset::ledRed : Cifrotronika::ImageAsset::ledOff
        };
        const std::array<float, 3> pillX { 6.0f, 57.0f, 106.0f };
        const std::array<float, 3> pillW { 47.0f, 45.0f, 45.0f };
        const std::array<float, 3> iconW { 16.0f, 14.0f, 14.0f };

        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto pill = juce::Rectangle<float>(pillX[i], 5.0f, pillW[i], 26.0f);
            g.setColour(juce::Colour(0x0a181c22));
            g.fillRoundedRectangle(pill, 6.0f);
            g.setColour(juce::Colour(0x1f181c22));
            g.drawRoundedRectangle(pill, 6.0f, 1.0f);
            drawLed(g, leds[i], { pill.getX() + 11.5f, pill.getCentreY() }, 18.0f);
            drawAsset(g,
                      icons[i],
                      juce::Rectangle<float>(pill.getX() + 21.0f, pill.getCentreY() - 7.0f, iconW[i], 14.0f));
        }
    }

private:
    TapeDbAudioProcessorEditor& owner_;
};

class TapeDbAudioProcessorEditor::ChassisComponent final : public juce::Component
{
public:
    explicit ChassisComponent(TapeDbAudioProcessorEditor& editor) : owner_(editor)
    {
        setComponentID("chassis");
        setName("chassis");
        setOpaque(false);
    }

    void paint(juce::Graphics& g) override { owner_.paintChassis(g); }
    void resized() override { owner_.layoutControls(); }

private:
    TapeDbAudioProcessorEditor& owner_;
};

TapeDbAudioProcessorEditor::TapeDbAudioProcessorEditor(TapeDbAudioProcessor& ownerProcessor)
    : juce::AudioProcessorEditor(&ownerProcessor), processorRef(ownerProcessor)
{
    setResizable(true, false);
    if (auto* constrainer = getConstrainer())
    {
        constrainer->setFixedAspectRatio(static_cast<double>(logicalWidth) / static_cast<double>(closedHeight));
        setResizeLimits(480,
                        juce::roundToInt(480.0 * static_cast<double>(closedHeight) / static_cast<double>(logicalWidth)),
                        1920,
                        juce::roundToInt(1920.0 * static_cast<double>(closedHeight) / static_cast<double>(logicalWidth)));
    }
    setSize(logicalWidth, closedHeight);
    (void)cachedAssets(); // Decode embedded vectors and raster assets before the first paint.

    chassis_ = std::make_unique<ChassisComponent>(*this);
    addAndMakeVisible(chassis_.get());

    comboLookAndFeel_ = std::make_unique<RecessedComboLookAndFeel>();
    aluminum1x_ = Cifrotronika::getImage(Cifrotronika::ImageAsset::aluminum1x);
    aluminum2x_ = Cifrotronika::getImage(Cifrotronika::ImageAsset::aluminum2x);

    createControls();
    chassis_->setBounds(0, 0, logicalWidth, closedHeight);

    presetComboBox_.setLookAndFeel(comboLookAndFeel_.get());
    simProfileComboBox_.setLookAndFeel(comboLookAndFeel_.get());
    presetComboBox_.addListener(this);
    simProfileComboBox_.addListener(this);

    isUpdatingProfile_ = true;

    inputGainAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), TapeDbAudioProcessor::kParamInputGain, *inputGainSlider_);
    inputGainSlider_->onDragStart = [this] { processorRef.setUserAdjustingInputGain(true); };
    inputGainSlider_->onDragEnd = [this] { processorRef.setUserAdjustingInputGain(false); };
    outputGainAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), TapeDbAudioProcessor::kParamOutputGain, *outputGainSlider_);
    outputGainSlider_->onDragStart = [this] { processorRef.setUserAdjustingOutputGain(true); };
    outputGainSlider_->onDragEnd = [this] { processorRef.setUserAdjustingOutputGain(false); };
    dryWetAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), TapeDbAudioProcessor::kParamDryWet, *dryWetSlider_);
    wowFlutterDepthAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), TapeDbAudioProcessor::kParamWowFlutterDepth, *wowFlutterDepthSlider_);
    noiseLevelAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), TapeDbAudioProcessor::kParamNoiseLevel, *noiseLevelSlider_);

    attachToggle(*bypassButton_, TapeDbAudioProcessor::kParamBypass);
    attachToggle(*gainMatchButton_, TapeDbAudioProcessor::kParamGainMatch);
    attachToggle(*wowFlutterButton_, TapeDbAudioProcessor::kParamWowFlutterEnabled);
    attachToggle(*noiseButton_, TapeDbAudioProcessor::kParamNoiseEnabled);
    attachToggle(*azimuthButton_, TapeDbAudioProcessor::kParamAzimuthEnabled);
    attachToggle(*phaseDispersionButton_, TapeDbAudioProcessor::kParamPhaseDispersion);
    attachToggle(*slewRateButton_, TapeDbAudioProcessor::kParamSlewRateLimiter);
    attachToggle(*transportSyncButton_, TapeDbAudioProcessor::kParamTransportSync);
    attachToggle(*fixedLatencyButton_, TapeDbAudioProcessor::kParamFixedLatency);
    attachToggle(*flattestLinearButton_, TapeDbAudioProcessor::kParamFlattestLinear);

    isUpdatingProfile_ = false;

    for (auto* knob : { inputGainSlider_.get(), outputGainSlider_.get(), dryWetSlider_.get(),
                        wowFlutterDepthSlider_.get(), noiseLevelSlider_.get() })
    {
        if (knob != nullptr && knob->onValueChange)
            knob->onValueChange();
    }

    previousPresetButton_->addListener(this);
    nextPresetButton_->addListener(this);
    gearButton_->addListener(this);
    drawerCloseButton_->addListener(this);
    languageRuButton_->addListener(this);
    languageEnButton_->addListener(this);

    updateLanguage();
    refreshPresetList();
    syncSimulationProfileCombo();
    updateTelemetryText();
    layoutControls();
    updateScaledLayout();
    startTimerHz(60);
}

TapeDbAudioProcessorEditor::~TapeDbAudioProcessorEditor()
{
    stopTimer();
    fileChooser_.reset();
    presetComboBox_.removeListener(this);
    simProfileComboBox_.removeListener(this);
    presetComboBox_.setLookAndFeel(nullptr);
    simProfileComboBox_.setLookAndFeel(nullptr);
}

void TapeDbAudioProcessorEditor::createControls()
{
    const auto makeKnob = [this](const juce::String& id,
                                 Cifrotronika::ImageAsset asset,
                                 bool large,
                                 const juce::String& title,
                                 std::unique_ptr<TapeKnobSlider>& destination)
    {
        auto* parameter = processorRef.getAPVTS().getParameter(id);
        jassert(parameter != nullptr);
        destination = std::make_unique<TapeKnobSlider>(*parameter, id, asset, large);
        configureKnob(*destination, id, asset, title);
        chassis_->addAndMakeVisible(destination.get());
    };

    makeKnob(TapeDbAudioProcessor::kParamInputGain,
             Cifrotronika::ImageAsset::knobLarge1x, true, "Input Gain", inputGainSlider_);
    makeKnob(TapeDbAudioProcessor::kParamOutputGain,
             Cifrotronika::ImageAsset::knobLarge1x, true, "Output Gain", outputGainSlider_);
    makeKnob(TapeDbAudioProcessor::kParamDryWet,
             Cifrotronika::ImageAsset::knobMedium1x, false, "Dry / Wet", dryWetSlider_);
    makeKnob(TapeDbAudioProcessor::kParamWowFlutterDepth,
             Cifrotronika::ImageAsset::knobMedium1x, false, "Wow & Flutter Depth", wowFlutterDepthSlider_);
    makeKnob(TapeDbAudioProcessor::kParamNoiseLevel,
             Cifrotronika::ImageAsset::knobMedium1x, false, "Tape Noise Level", noiseLevelSlider_);
    wowFlutterDepthSlider_->setShowReadout(false);
    noiseLevelSlider_->setShowReadout(false);

    const auto makeToggle = [this](const juce::String& id,
                                   ToggleStyle style,
                                   const juce::String& title,
                                   std::unique_ptr<TapeToggleButton>& destination)
    {
        destination = std::make_unique<TapeToggleButton>(id, style);
        configureToggle(*destination, id, style, title);
        chassis_->addAndMakeVisible(destination.get());
    };

    makeToggle(TapeDbAudioProcessor::kParamBypass, ToggleStyle::power, "Power / Bypass", bypassButton_);
    makeToggle(TapeDbAudioProcessor::kParamGainMatch, ToggleStyle::led, "Gain Match", gainMatchButton_);
    makeToggle(TapeDbAudioProcessor::kParamWowFlutterEnabled, ToggleStyle::led, "Wow & Flutter", wowFlutterButton_);
    makeToggle(TapeDbAudioProcessor::kParamNoiseEnabled, ToggleStyle::led, "Tape Noise", noiseButton_);
    makeToggle(TapeDbAudioProcessor::kParamAzimuthEnabled, ToggleStyle::led, "Head Azimuth", azimuthButton_);
    makeToggle(TapeDbAudioProcessor::kParamPhaseDispersion, ToggleStyle::led, "Phase Dispersion", phaseDispersionButton_);
    makeToggle(TapeDbAudioProcessor::kParamSlewRateLimiter, ToggleStyle::led, "Slew Rate Limiter", slewRateButton_);
    makeToggle(TapeDbAudioProcessor::kParamTransportSync, ToggleStyle::led, "DAW Transport Sync", transportSyncButton_);
    makeToggle(TapeDbAudioProcessor::kParamFixedLatency, ToggleStyle::led, "Fixed Latency", fixedLatencyButton_);
    makeToggle(TapeDbAudioProcessor::kParamFlattestLinear, ToggleStyle::led, "Flattest Linear", flattestLinearButton_);

    for (auto* toggle : { bypassButton_.get(), gainMatchButton_.get(), wowFlutterButton_.get(),
                          noiseButton_.get(), azimuthButton_.get(), phaseDispersionButton_.get(),
                          slewRateButton_.get(), transportSyncButton_.get(), fixedLatencyButton_.get(),
                          flattestLinearButton_.get() })
        toggle->addListener(this);

    presetComboBox_.setComponentID("presetBrowser");
    presetComboBox_.setName("presetBrowser");
    presetComboBox_.setWantsKeyboardFocus(true);
    presetComboBox_.setMouseClickGrabsKeyboardFocus(true);
    presetComboBox_.setJustificationType(juce::Justification::centredLeft);
    presetComboBox_.setColour(juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    presetComboBox_.setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    presetComboBox_.setColour(juce::ComboBox::textColourId, ink);
    presetComboBox_.setColour(juce::ComboBox::arrowColourId, ink);
    chassis_->addAndMakeVisible(presetComboBox_);

    simProfileComboBox_.setComponentID(TapeDbAudioProcessor::kParamSimulationProfile);
    simProfileComboBox_.setName(TapeDbAudioProcessor::kParamSimulationProfile);
    simProfileComboBox_.setWantsKeyboardFocus(true);
    simProfileComboBox_.setMouseClickGrabsKeyboardFocus(true);
    simProfileComboBox_.setJustificationType(juce::Justification::centredLeft);
    simProfileComboBox_.setColour(juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    simProfileComboBox_.setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    simProfileComboBox_.setColour(juce::ComboBox::textColourId, ink);
    simProfileComboBox_.setColour(juce::ComboBox::arrowColourId, ink);
    chassis_->addAndMakeVisible(simProfileComboBox_);

    previousPresetButton_ = std::make_unique<MachinedButton>("<", "previousPreset");
    nextPresetButton_ = std::make_unique<MachinedButton>(">", "nextPreset");
    gearButton_ = std::make_unique<MachinedButton>("", "advancedDrawerToggle", true);
    drawerCloseButton_ = std::make_unique<MachinedButton>("CLOSE", "advancedDrawerClose");
    drawerCloseButton_->setStyle(MachinedButton::Style::textLink);
    languageRuButton_ = std::make_unique<MachinedButton>("RU", "languageRU");
    languageRuButton_->setStyle(MachinedButton::Style::langPill);
    languageEnButton_ = std::make_unique<MachinedButton>("EN", "languageEN");
    languageEnButton_->setStyle(MachinedButton::Style::langPill);
    chassis_->addAndMakeVisible(previousPresetButton_.get());
    chassis_->addAndMakeVisible(nextPresetButton_.get());
    chassis_->addAndMakeVisible(gearButton_.get());
    chassis_->addAndMakeVisible(drawerCloseButton_.get());
    chassis_->addAndMakeVisible(languageRuButton_.get());
    chassis_->addAndMakeVisible(languageEnButton_.get());

    mainOled_ = std::make_unique<MainOledComponent>(*this);
    thdOled_ = std::make_unique<ThdOledComponent>(*this);
    clipBezel_ = std::make_unique<ClipBezelComponent>(*this);
    transportDisplay_ = std::make_unique<TransportComponent>(*this);
    chassis_->addAndMakeVisible(mainOled_.get());
    chassis_->addAndMakeVisible(thdOled_.get());
    chassis_->addAndMakeVisible(clipBezel_.get());
    chassis_->addAndMakeVisible(transportDisplay_.get());
}

void TapeDbAudioProcessorEditor::configureKnob(TapeKnobSlider& knob,
                                               const juce::String& parameterID,
                                               Cifrotronika::ImageAsset,
                                               const juce::String& title)
{
    knob.setTitle(title);
    knob.onValueChange = [this, &knob, parameterID]
    {
        const double value = knob.getValue();
        if (parameterID == TapeDbAudioProcessor::kParamInputGain)
            knob.setReadoutText(formatGain(static_cast<float>(value)));
        else if (parameterID == TapeDbAudioProcessor::kParamOutputGain)
            knob.setReadoutText(formatGain(static_cast<float>(value)));
        else if (parameterID == TapeDbAudioProcessor::kParamDryWet)
            knob.setReadoutText(formatPercent(static_cast<float>(value), 1));
        else if (parameterID == TapeDbAudioProcessor::kParamWowFlutterDepth)
        {
            wowReadoutText_ = formatWow(static_cast<float>(value));
            knob.setReadoutText(wowReadoutText_);
            if (chassis_ != nullptr)
                chassis_->repaint(105, 646, 76, 28);
        }
        else if (parameterID == TapeDbAudioProcessor::kParamNoiseLevel)
        {
            noiseReadoutText_ = formatPercent(static_cast<float>(value), 0);
            knob.setReadoutText(noiseReadoutText_);
            if (chassis_ != nullptr)
                chassis_->repaint(553, 646, 76, 28);
        }
    };
}

void TapeDbAudioProcessorEditor::configureToggle(TapeToggleButton& toggle,
                                                 const juce::String& parameterID,
                                                 ToggleStyle,
                                                 const juce::String& title)
{
    toggle.setComponentID(parameterID);
    toggle.setName(parameterID);
    toggle.setTitle(title);
}

void TapeDbAudioProcessorEditor::attachToggle(TapeToggleButton& toggle, const juce::String& parameterID)
{
    toggle.setComponentID(parameterID);
    toggle.setName(parameterID);
    auto* parameter = processorRef.getAPVTS().getParameter(parameterID);
    jassert(parameter != nullptr);
    if (parameter != nullptr)
        toggle.attachButtonParameter(processorRef.getAPVTS(), parameterID);
}

void TapeDbAudioProcessorEditor::layoutControls()
{
    // Header row 1 & row 2 aligned 1:1 to web stand (1.22fr / 1fr grid, 20px outer pad).
    transportDisplay_->setBounds(533, 19, 158, 36);
    bypassButton_->setBounds(700, 21, 197, 32);
    gearButton_->setBounds(905, 21, 34, 32);

    previousPresetButton_->setBounds(21, 69, 30, 32);
    presetComboBox_.setBounds(57, 69, 424, 32);
    nextPresetButton_->setBounds(487, 69, 30, 32);
    simProfileComboBox_.setBounds(533, 69, 406, 32);

    // Telemetry & Metering OLED stack + Clip/MOL bezel column.
    mainOled_->setBounds(21, 151, 850, 160);
    clipBezel_->setBounds(881, 151, 58, 160);
    thdOled_->setBounds(21, 321, 850, 50);

    // Primary module: knobs include 78/60px stage + label gap + 22px readout at bottom.
    inputGainSlider_->setBounds(114, 424, 104, 119);
    gainMatchButton_->setBounds(323, 474, 50, 28);
    outputGainSlider_->setBounds(478, 424, 104, 119);
    dryWetSlider_->setBounds(746, 431, 96, 106);

    // Reproduce path cards (38..474 and 486..922, y=609..687): toggles left, 60x60 knobs right.
    wowFlutterButton_->setBounds(53, 648, 48, 24);
    wowFlutterDepthSlider_->setBounds(399, 618, 60, 60);
    noiseButton_->setBounds(501, 648, 48, 24);
    noiseLevelSlider_->setBounds(847, 618, 60, 60);

    // Collapsible Advanced DSP drawer (y=716..881).
    drawerCloseButton_->setBounds(864, 730, 75, 22);
    azimuthButton_->setBounds(265, 773, 44, 24);
    phaseDispersionButton_->setBounds(573, 773, 44, 24);
    slewRateButton_->setBounds(882, 773, 44, 24);
    transportSyncButton_->setBounds(265, 831, 44, 24);
    fixedLatencyButton_->setBounds(573, 831, 44, 24);
    flattestLinearButton_->setBounds(882, 831, 44, 24);

    for (auto* toggle : { azimuthButton_.get(), phaseDispersionButton_.get(), slewRateButton_.get(),
                          transportSyncButton_.get(), fixedLatencyButton_.get(), flattestLinearButton_.get() })
        toggle->setVisible(drawerOpen_);
    drawerCloseButton_->setVisible(drawerOpen_);

    const int footerY = drawerOpen_ ? 881 : 717;
    languageRuButton_->setBounds(878, footerY + 4, 28, 18);
    languageEnButton_->setBounds(910, footerY + 4, 28, 18);
}

void TapeDbAudioProcessorEditor::updateScaledLayout()
{
    if (getWidth() <= 0 || getHeight() <= 0 || chassis_ == nullptr)
        return;

    logicalHeight_ = drawerOpen_ ? openHeight : closedHeight;
    uiScale_ = std::min(static_cast<float>(getWidth()) / static_cast<float>(logicalWidth),
                        static_cast<float>(getHeight()) / static_cast<float>(logicalHeight_));
    if (!(uiScale_ > 0.0f))
        uiScale_ = 1.0f;

    const float scaledWidth = static_cast<float>(logicalWidth) * uiScale_;
    const float scaledHeight = static_cast<float>(logicalHeight_) * uiScale_;
    const float offsetX = (static_cast<float>(getWidth()) - scaledWidth) * 0.5f;
    const float offsetY = (static_cast<float>(getHeight()) - scaledHeight) * 0.5f;

    chassis_->setBounds(0, 0, logicalWidth, logicalHeight_);
    chassis_->setTransform(juce::AffineTransform::scale(uiScale_).translated(offsetX / uiScale_, offsetY / uiScale_));
}

void TapeDbAudioProcessorEditor::setDrawerOpen(bool shouldOpen)
{
    if (drawerOpen_ == shouldOpen)
        return;

    drawerOpen_ = shouldOpen;
    logicalHeight_ = drawerOpen_ ? openHeight : closedHeight;
    gearButton_->setActive(drawerOpen_);
    if (auto* constrainer = getConstrainer())
    {
        constrainer->setFixedAspectRatio(static_cast<double>(logicalWidth) / static_cast<double>(logicalHeight_));
        setResizeLimits(480,
                        juce::roundToInt(480.0 * static_cast<double>(logicalHeight_) / static_cast<double>(logicalWidth)),
                        1920,
                        juce::roundToInt(1920.0 * static_cast<double>(logicalHeight_) / static_cast<double>(logicalWidth)));
    }
    chassis_->setBounds(0, 0, logicalWidth, logicalHeight_);
    layoutControls();
    setSize(juce::roundToInt(static_cast<float>(logicalWidth) * uiScale_),
            juce::roundToInt(static_cast<float>(logicalHeight_) * uiScale_));
    updateScaledLayout();
    chassis_->repaint();
}

void TapeDbAudioProcessorEditor::resized()
{
    updateScaledLayout();
}

void TapeDbAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff14161a));
}

void TapeDbAudioProcessorEditor::refreshPresetList()
{
    presetFiles_ = processorRef.getDiscoveredPresets();
    const juce::String currentPath = processorRef.getCurrentPresetPath();

    if (currentPath.isNotEmpty())
    {
        const juce::File currentDirectory(currentPath);
        bool alreadyPresent = false;
        for (const auto& file : presetFiles_)
        {
            if (file.getFullPathName() == currentDirectory.getFullPathName())
            {
                alreadyPresent = true;
                break;
            }
        }
        if (!alreadyPresent && (currentDirectory.isDirectory() || currentDirectory.existsAsFile()))
            presetFiles_.add(currentDirectory);
    }

    processorRef.getLicenseManager().reloadLicenses();

    presetComboBox_.clear(juce::dontSendNotification);
    int selectedID = 0;
    for (int i = 0; i < presetFiles_.size(); ++i)
    {
        const int itemID = i + 1;
        juce::String displayName = readPresetDisplayName(presetFiles_[i], processorRef.getLicenseManager());
        if (presetFiles_[i].getFullPathName() == currentPath && processorRef.getCurrentPresetName().isNotEmpty())
            displayName = processorRef.getCurrentPresetName();
        presetComboBox_.addItem(displayName, itemID);
        if (presetFiles_[i].getFullPathName() == currentPath)
            selectedID = itemID;
    }

    const int customID = presetFiles_.size() + 2;
    const int machineCodeID = presetFiles_.size() + 3;
    presetComboBox_.addSeparator();
    presetComboBox_.addItem(customPresetText_, customID);
    presetComboBox_.addItem(machineCodeMenuText_, machineCodeID);
    presetComboBox_.setTextWhenNothingSelected(noTapeText_);

    if (selectedID > 0)
        presetComboBox_.setSelectedId(selectedID, juce::dontSendNotification);
    else
    {
        presetComboBox_.setSelectedId(0, juce::dontSendNotification);
        presetComboBox_.setText(noTapeText_, juce::dontSendNotification);
    }

    lastCurrentPresetPath_ = currentPath;
}

void TapeDbAudioProcessorEditor::loadPresetAt(int zeroBasedIndex)
{
    if (!juce::isPositiveAndBelow(zeroBasedIndex, presetFiles_.size()))
        return;

    if (processorRef.loadPresetFromDirectory(presetFiles_[zeroBasedIndex]))
    {
        refreshPresetList();
        updateTelemetryText();
        chassis_->repaint();
    }
    else
    {
        const juce::String licErr = processorRef.getLastLicenseError();
        if (licErr.isNotEmpty())
        {
            const juce::String machineCode = processorRef.getMachineCode();
            juce::SystemClipboard::copyTextToClipboard(machineCode);
            const juce::String title = localized("Профиль .tpdb заблокирован", "Locked .tpdb Profile", language_);
            const juce::String msg = localized(
                "Для открытия этого профиля требуется файл лицензии .cifrolic.\n\n"
                "Код вашей машины скопирован в буфер обмена:\n",
                "A .cifrolic license file is required to unlock this profile.\n\n"
                "Your Machine Code has been copied to clipboard:\n",
                language_) + machineCode + "\n\n" + localized(
                "Отправьте его в Telegram-бот, затем выберите полученный файл .cifrolic через «Загрузить свой .tapedb...» или положите в папку Documents/cifrotronika/TapeProfiles.",
                "Send it to the Telegram bot, then select the received .cifrolic file via 'Load Custom...' or place it in Documents/cifrotronika/TapeProfiles.",
                language_) + "\n\n[" + licErr + "]";
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, title, msg);
        }
        refreshPresetList();
    }
}

void TapeDbAudioProcessorEditor::browseForCustomPreset()
{
    refreshPresetList();
    fileChooser_ = std::make_unique<juce::FileChooser>(
        chooserTitleText_,
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.tpdb;*.cifrolic");

    constexpr auto flags = juce::FileBrowserComponent::openMode
                         | juce::FileBrowserComponent::canSelectDirectories
                         | juce::FileBrowserComponent::canSelectFiles;
    fileChooser_->launchAsync(flags, [this](const juce::FileChooser& chooser)
    {
        const auto result = chooser.getResult();
        if (result.existsAsFile() && result.hasFileExtension("cifrolic"))
        {
            juce::String err;
            if (processorRef.importLicenseFile(result, err))
            {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::InfoIcon,
                    localized("Лицензия активирована", "License Activated", language_),
                    localized("Файл лицензии .cifrolic успешно импортирован!", "The .cifrolic license file was imported successfully!", language_));
            }
            else
            {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::WarningIcon,
                    localized("Ошибка лицензии", "License Error", language_),
                    err);
            }
            refreshPresetList();
            return;
        }

        if ((result.isDirectory() || (result.existsAsFile() && result.hasFileExtension("tpdb"))) &&
            processorRef.loadPresetFromDirectory(result))
        {
            refreshPresetList();
            updateTelemetryText();
            chassis_->repaint();
        }
        else
        {
            const juce::String licErr = processorRef.getLastLicenseError();
            if (licErr.isNotEmpty())
            {
                const juce::String machineCode = processorRef.getMachineCode();
                juce::SystemClipboard::copyTextToClipboard(machineCode);
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::InfoIcon,
                    localized("Профиль .tpdb заблокирован", "Locked .tpdb Profile", language_),
                    localized("Код вашей машины скопирован в буфер обмена:\n",
                              "Your Machine Code has been copied to clipboard:\n",
                              language_) + machineCode);
            }
            refreshPresetList();
        }
    });
}

void TapeDbAudioProcessorEditor::showMachineCodeDialog()
{
    const juce::String machineCode = processorRef.getMachineCode();
    juce::SystemClipboard::copyTextToClipboard(machineCode);
    const juce::String profilesPath = TapeDbAudioProcessor::getTapeProfilesDirectory().getFullPathName();
    const juce::String title = localized("Код машины и активация .tpdb", "Machine Code & .tpdb Activation", language_);
    const juce::String msg = localized(
        "Код вашей машины скопирован в буфер обмена:\n",
        "Your Machine Code has been copied to clipboard:\n",
        language_) + machineCode + "\n\n" + localized(
        "1. Отправьте этот код боту @cifrotronika_bot в Telegram.\n"
        "2. Полученный файл .tpdb (или .cifrolic) перетащите прямо в окно плагина (Drag & Drop) или положите в папку:\n",
        "1. Send this code to @cifrotronika_bot on Telegram.\n"
        "2. Drag & drop the received .tpdb (or .cifrolic) file onto the plugin window, or place it in:\n",
        language_) + profilesPath;
    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, title, msg);
}

bool TapeDbAudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& path : files)
    {
        const juce::File f(path);
        if (f.hasFileExtension("tpdb;cifrolic;tapedb"))
            return true;
    }
    return false;
}

void TapeDbAudioProcessorEditor::filesDropped(const juce::StringArray& files, int /*x*/, int /*y*/)
{
    bool importedAny = false;
    bool loadedPreset = false;

    for (const auto& path : files)
    {
        const juce::File f(path);
        if (f.existsAsFile() && f.hasFileExtension("cifrolic"))
        {
            juce::String err;
            if (processorRef.importLicenseFile(f, err))
                importedAny = true;
            else
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::WarningIcon,
                    localized("Ошибка лицензии", "License Error", language_),
                    err);
        }
        else if (f.existsAsFile() && f.hasFileExtension("tpdb"))
        {
            const juce::File destDir = TapeDbAudioProcessor::getTapeProfilesDirectory();
            const juce::File targetFile = destDir.getChildFile(f.getFileName());
            if (f != targetFile)
                f.copyFileTo(targetFile);

            if (processorRef.loadPresetFromDirectory(targetFile))
            {
                loadedPreset = true;
            }
            else if (processorRef.getLastLicenseError().isNotEmpty())
            {
                showMachineCodeDialog();
            }
        }
        else if (f.isDirectory() && f.hasFileExtension("tapedb"))
        {
            if (processorRef.loadPresetFromDirectory(f))
                loadedPreset = true;
        }
    }

    refreshPresetList();
    if (loadedPreset)
    {
        updateTelemetryText();
        chassis_->repaint();
    }
    else if (importedAny)
    {
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::InfoIcon,
            localized("Лицензия активирована", "License Activated", language_),
            localized("Файл лицензии .cifrolic успешно добавлен!", "The .cifrolic license file was imported successfully!", language_));
    }
}

void TapeDbAudioProcessorEditor::selectSimulationProfile(int zeroBasedIndex)
{
    auto* parameter = dynamic_cast<juce::AudioParameterChoice*>(
        processorRef.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    if (parameter == nullptr || !juce::isPositiveAndBelow(zeroBasedIndex, 4))
        return;

    isUpdatingProfile_ = true;
    parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(zeroBasedIndex)));
    isUpdatingProfile_ = false;

    syncSimulationProfileCombo();
    if (zeroBasedIndex == 3)
        setDrawerOpen(true);
}

void TapeDbAudioProcessorEditor::markSimulationProfileCustom()
{
    auto* parameter = dynamic_cast<juce::AudioParameterChoice*>(
        processorRef.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    if (parameter == nullptr || parameter->getIndex() == 3)
        return;

    isUpdatingProfile_ = true;
    parameter->setValueNotifyingHost(parameter->convertTo0to1(3.0f));
    isUpdatingProfile_ = false;
    syncSimulationProfileCombo();
}

void TapeDbAudioProcessorEditor::syncSimulationProfileCombo()
{
    auto* parameter = dynamic_cast<juce::AudioParameterChoice*>(
        processorRef.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    if (parameter == nullptr)
        return;

    const int index = parameter->getIndex();
    simProfileComboBox_.setSelectedId(index + 1, juce::dontSendNotification);
    if (index != lastProfileIndex_)
    {
        lastProfileIndex_ = index;
        updateProfileText();
    }
}

void TapeDbAudioProcessorEditor::updateLanguage()
{
    noTapeText_ = localized("Нет загруженного TapeDB", "No TapeDB loaded", language_);
    customPresetText_ = localized("Загрузить свой .tapedb / .tpdb...", "Load Custom .tapedb / .tpdb...", language_);
    machineCodeMenuText_ = localized("Код машины / Активация...", "Machine Code / Activation...", language_);
    chooserTitleText_ = localized("Выберите профиль .tpdb / .tapedb или лицензию .cifrolic", "Select .tpdb / .tapedb Profile or .cifrolic License", language_);
    closeDrawerText_ = localized("\xc3\x97 \xd0\x97\xd0\x90\xd0\x9a\xd0\xa0\xd0\xab\xd0\xa2\xd0\xac", "\xc3\x97 CLOSE", language_);
    drawerCloseButton_->setButtonText(closeDrawerText_);
    languageRuButton_->setActive(language_ == Cifrotronika::Language::ru);
    languageEnButton_->setActive(language_ == Cifrotronika::Language::en);

    inOledLabelText_ = localized("ВХ dBFS", "IN dBFS", language_);
    outOledLabelText_ = localized("ВЫХ dBFS", "OUT dBFS", language_);
    channelLeftText_ = localized("ЛК", "L", language_);
    channelRightText_ = localized("ПК", "R", language_);
    thdLabelText_ = localized("КНИ", "THD", language_);
    bypassedText_ = localized("ОТКЛЮЧЕН", "BYPASSED", language_);

    const std::array<juce::String, 6> ruTitles
    {
        String::fromUTF8("Перекос азимута"),
        String::fromUTF8("Фазовая дисперсия"),
        String::fromUTF8("Ограничитель скорости"),
        String::fromUTF8("Синхронизация DAW"),
        String::fromUTF8("Фикс. задержка (PDC)"),
        String::fromUTF8("Линейный мастер")
    };
    const std::array<juce::String, 6> ruDescriptions
    {
        String::fromUTF8("Межканальный фазовый сдвиг ВЧ"),
        String::fromUTF8("Фазовый сдвиг и контур-эффект"),
        String::fromUTF8("Саморазмагничивание ВЧ-пиков"),
        String::fromUTF8("Привязка фазы детонации к хосту"),
        String::fromUTF8("Постоянная задержка передискретизации"),
        String::fromUTF8("Симметричная передаточная кривая")
    };
    const std::array<juce::String, 6> enTitles
    {
        String("Head Azimuth Skew"), String("Phase Dispersion"), String("Slew Rate Limiter"),
        String("DAW Transport Sync"), String("Fixed Latency (PDC)"), String("Flattest Linear")
    };
    const std::array<juce::String, 6> enDescriptions
    {
        String("Inter-channel HF phase drift"), String("All-pass head bump & smear"),
        String("Self-erasure HF transient cap"), String("Lock flutter phase to host"),
        String("Constant oversampling delay"), String("Symmetric mastering curve")
    };

    for (std::size_t i = 0; i < advancedTitleTexts_.size(); ++i)
    {
        advancedTitleTexts_[i] = language_ == Cifrotronika::Language::ru ? ruTitles[i] : enTitles[i];
        advancedDescriptionTexts_[i] = language_ == Cifrotronika::Language::ru ? ruDescriptions[i] : enDescriptions[i];
    }

    inputGainSlider_->setTitle(localized("Вход: уровень записи", "Input Gain", language_));
    outputGainSlider_->setTitle(localized("Выходной уровень", "Output Gain", language_));
    dryWetSlider_->setTitle(localized("Микс сухого и обработанного сигнала", "Dry / Wet Mix", language_));
    wowFlutterDepthSlider_->setTitle(localized("Глубина детонации", "Wow & Flutter Depth", language_));
    noiseLevelSlider_->setTitle(localized("Уровень шума ленты", "Tape Noise Level", language_));
    bypassButton_->setTitle(localized("Сеть / отключение обработки", "Power / Bypass", language_));
    gainMatchButton_->setTitle(localized("Связь: сохранение суммы входного и выходного усиления",
                                          "Gain Match: preserve the input + output gain sum", language_));
    wowFlutterButton_->setTitle(localized("Детонация", "Wow & Flutter", language_));
    noiseButton_->setTitle(localized("Шум ленты", "Tape Noise", language_));
    gearButton_->setTitle(localized("Настройки тракта", "Advanced DSP Settings", language_));
    previousPresetButton_->setTitle(localized("Предыдущий пресет", "Previous Preset", language_));
    nextPresetButton_->setTitle(localized("Следующий пресет", "Next Preset", language_));
    presetComboBox_.setTitle(localized("Обнаруженные пресеты TapeDB", "Discovered TapeDB Presets", language_));
    simProfileComboBox_.setTitle(localized("Профиль симуляции", "Simulation Profile", language_));
    mainOled_->setTitle(localized("Переключить источник VU: вход / выход", "Switch VU source: input / output", language_));
    clipBezel_->setTitle(localized("Сбросить индикацию входного пика", "Reset input clip hold", language_));

    for (auto* toggle : { bypassButton_.get(), gainMatchButton_.get(), wowFlutterButton_.get(),
                          noiseButton_.get(), azimuthButton_.get(), phaseDispersionButton_.get(),
                          slewRateButton_.get(), transportSyncButton_.get(), fixedLatencyButton_.get(),
                          flattestLinearButton_.get() })
        toggle->setLanguage(language_);

    const std::array<juce::String, 4> ruProfiles
    {
        String::fromUTF8("Точная модель"),
        String::fromUTF8("Идеальный мастер"),
        String::fromUTF8("Минимальная задержка"),
        String::fromUTF8("Пользовательский")
    };
    const std::array<juce::String, 4> enProfiles
    {
        String("Precise Simulation"), String("Perfect Master"),
        String("Minimum Delay"), String("Custom")
    };
    const int selectedIndex = simProfileComboBox_.getSelectedItemIndex();
    simProfileComboBox_.clear(juce::dontSendNotification);
    for (std::size_t i = 0; i < ruProfiles.size(); ++i)
        simProfileComboBox_.addItem(language_ == Cifrotronika::Language::ru ? ruProfiles[i] : enProfiles[i],
                                    static_cast<int>(i + 1));
    simProfileComboBox_.setSelectedId(selectedIndex >= 0 ? selectedIndex + 1 : 1, juce::dontSendNotification);

    updateProfileText();
    refreshPresetList();
    updateTelemetryText();
    chassis_->repaint();
}

void TapeDbAudioProcessorEditor::updateProfileText()
{
    std::size_t profileIndex = 0;
    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*>(
            processorRef.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile)))
        profileIndex = static_cast<std::size_t>(std::clamp(parameter->getIndex(), 0, 3));

    engineModeText_ = localized("РЕЖИМ ТРАКТА", "ENGINE MODE", language_);
    const std::array<juce::String, 4> ruSummaries
    {
        String::fromUTF8("ФИЗИКА ЛЕНТЫ"),
        String::fromUTF8("ИДЕАЛИЗИРОВАННАЯ МОДЕЛЬ"),
        String::fromUTF8("УПРОЩЕННАЯ ОБРАБОТКА"),
        String::fromUTF8("РУЧНАЯ НАСТРОЙКА")
    };
    const std::array<juce::String, 4> enSummaries
    {
        String("TAPE PHYSICS"), String("IDEALIZED MODEL"),
        String("SIMPLIFIED PROCESSING"), String("CUSTOM DSP")
    };
    const std::array<juce::String, 4> ruBadges
    {
        String::fromUTF8("ТОЧНАЯ МОДЕЛЬ"),
        String::fromUTF8("ИДЕАЛИЗИРОВАННАЯ МОДЕЛЬ"),
        String::fromUTF8("УПРОЩЕННАЯ ОБРАБОТКА"),
        String::fromUTF8("ПОЛЬЗОВАТЕЛЬСКИЙ")
    };
    const std::array<juce::String, 4> enBadges
    {
        String("PRECISE SIMULATION"), String("IDEALIZED MODEL"),
        String("SIMPLIFIED PROCESSING"), String("CUSTOM")
    };

    profileSummaryText_ = language_ == Cifrotronika::Language::ru ? ruSummaries[profileIndex] : enSummaries[profileIndex];
    profileBadgeText_ = language_ == Cifrotronika::Language::ru ? ruBadges[profileIndex] : enBadges[profileIndex];
}

void TapeDbAudioProcessorEditor::updateTelemetryText()
{
    const double speedCmS = processorRef.getTapeSpeedCmS();
    const double speedIps = processorRef.getTapeSpeedIps();
    const double calibration = processorRef.getNominal0vuRmsDbfs();

    calibrationText_ = processorRef.isPresetLoaded()
        ? juce::String::formatted("0 VU = %.1f dBFS", calibration)
        : localized("0 VU = н/д", "0 VU = n/a", language_);
    vuStatusText_ = vuSourceIsOutput_
        ? localized("VU: ВЫХ", "VU: OUT", language_)
        : localized("VU: ВХ", "VU: IN", language_);

    inPeakLText_ = channelLeftText_ + " " + formatDb(displayedInPeakL_);
    inPeakRText_ = channelRightText_ + " " + formatDb(displayedInPeakR_);
    outPeakLText_ = channelLeftText_ + " " + formatDb(displayedOutPeakL_);
    outPeakRText_ = channelRightText_ + " " + formatDb(displayedOutPeakR_);
    thdValueText_ = juce::String::formatted("%.1f%%", bypassButton_->getToggleState() ? 0.0 : displayedThd_);

    if (processorRef.isPresetLoaded() && speedCmS > 0.0)
    {
        const std::array<double, 3> speeds { 9.53, 19.05, 38.10 };
        std::size_t nearest = 0;
        double distance = std::abs(speedCmS - speeds[0]);
        for (std::size_t i = 1; i < speeds.size(); ++i)
        {
            const double candidate = std::abs(speedCmS - speeds[i]);
            if (candidate < distance)
            {
                distance = candidate;
                nearest = i;
            }
        }
        speedAssetIndex_ = nearest == 0 ? 9 : (nearest == 1 ? 19 : 38);

        juce::String eq = processorRef.getEqStandard();
        if (eq.isEmpty())
            eq = localized("EQ н/д", "EQ n/a", language_);
        infoBadgeText_ = juce::String::formatted("[ %.2f cm/s (%.2f ips) | %s | 0 VU = %.1f dBFS ]",
                                                  speedCmS,
                                                  speedIps,
                                                  eq.toRawUTF8(),
                                                  calibration);
    }
    else
    {
        speedAssetIndex_ = -1;
        infoBadgeText_ = noTapeText_;
    }
}

void TapeDbAudioProcessorEditor::updateMeters(float dt)
{
    const float rawInL = finiteDb(processorRef.consumeLatchedInPeakL());
    const float rawInR = finiteDb(processorRef.consumeLatchedInPeakR());
    const float rawOutL = finiteDb(processorRef.consumeLatchedOutPeakL());
    const float rawOutR = finiteDb(processorRef.consumeLatchedOutPeakR());
    const float attack = 1.0f - std::exp(-28.0f * dt);
    const float release = 1.0f - std::exp(-5.5f * dt);

    const auto smoothPeak = [](float current, float target, float attackAmount, float releaseAmount)
    {
        return current + (target - current) * (target > current ? attackAmount : releaseAmount);
    };

    const float prevInPeakL = displayedInPeakL_;
    const float prevInPeakR = displayedInPeakR_;
    const float prevOutPeakL = displayedOutPeakL_;
    const float prevOutPeakR = displayedOutPeakR_;
    const float prevHeldInL = heldInPeakL_;
    const float prevHeldInR = heldInPeakR_;
    const float prevHeldOutL = heldOutPeakL_;
    const float prevHeldOutR = heldOutPeakR_;
    const float prevInVuL = displayedInVuL_;
    const float prevInVuR = displayedInVuR_;
    const float prevOutVuL = displayedOutVuL_;
    const float prevOutVuR = displayedOutVuR_;
    const float prevThd = displayedThd_;
    const bool prevClipL = inputClipHoldL_ > 0.0f;
    const bool prevClipR = inputClipHoldR_ > 0.0f;

    displayedInPeakL_ = smoothPeak(displayedInPeakL_, rawInL, attack, release);
    displayedInPeakR_ = smoothPeak(displayedInPeakR_, rawInR, attack, release);
    displayedOutPeakL_ = smoothPeak(displayedOutPeakL_, rawOutL, attack, release);
    displayedOutPeakR_ = smoothPeak(displayedOutPeakR_, rawOutR, attack, release);

    const float holdDecay = 12.0f * dt;
    heldInPeakL_ = std::max(rawInL, heldInPeakL_ - holdDecay);
    heldInPeakR_ = std::max(rawInR, heldInPeakR_ - holdDecay);
    heldOutPeakL_ = std::max(rawOutL, heldOutPeakL_ - holdDecay);
    heldOutPeakR_ = std::max(rawOutR, heldOutPeakR_ - holdDecay);

    // Ported tape-gui IN-13 ballistics: fast attack (40.0/s, ~25 ms) + smooth release (5.0/s, ~200 ms)
    // evaluated at 60 Hz for fluid transient response and continuous decay.
    const float vuAttack = 1.0f - std::exp(-40.0f * dt);
    const float vuRelease = 1.0f - std::exp(-5.0f * dt);
    displayedInVuL_ = smoothPeak(displayedInVuL_, std::clamp(processorRef.getInVuLevelL(), -20.0f, 3.0f), vuAttack, vuRelease);
    displayedInVuR_ = smoothPeak(displayedInVuR_, std::clamp(processorRef.getInVuLevelR(), -20.0f, 3.0f), vuAttack, vuRelease);
    displayedOutVuL_ = smoothPeak(displayedOutVuL_, std::clamp(processorRef.getOutVuLevelL(), -20.0f, 3.0f), vuAttack, vuRelease);
    displayedOutVuR_ = smoothPeak(displayedOutVuR_, std::clamp(processorRef.getOutVuLevelR(), -20.0f, 3.0f), vuAttack, vuRelease);

    const bool bypassed = bypassButton_->getToggleState();
    const float rawThd = processorRef.getThdPercent();
    const float targetThd = (bypassed || !std::isfinite(rawThd)) ? 0.0f : std::clamp(rawThd, 0.0f, 10.0f);
    const float thdAttack = 1.0f - std::exp(-18.0f * dt);
    const float thdRelease = 1.0f - std::exp(-7.5f * dt);
    displayedThd_ += (targetThd - displayedThd_) * (targetThd > displayedThd_ ? thdAttack : thdRelease);
    if (displayedThd_ < 0.02f && targetThd <= 0.0f)
        displayedThd_ = 0.0f;

    inputClipHoldL_ = (rawInL >= -0.05f || rawOutL >= -0.05f) ? 1.8f : std::max(0.0f, inputClipHoldL_ - dt);
    inputClipHoldR_ = (rawInR >= -0.05f || rawOutR >= -0.05f) ? 1.8f : std::max(0.0f, inputClipHoldR_ - dt);

    const float activeAlpha = bypassed ? 0.58f : 1.0f;
    for (juce::Component* c : { static_cast<juce::Component*>(mainOled_.get()),
                                static_cast<juce::Component*>(thdOled_.get()),
                                static_cast<juce::Component*>(clipBezel_.get()),
                                static_cast<juce::Component*>(inputGainSlider_.get()),
                                static_cast<juce::Component*>(outputGainSlider_.get()),
                                static_cast<juce::Component*>(dryWetSlider_.get()),
                                static_cast<juce::Component*>(gainMatchButton_.get()),
                                static_cast<juce::Component*>(wowFlutterButton_.get()),
                                static_cast<juce::Component*>(noiseButton_.get()),
                                static_cast<juce::Component*>(wowFlutterDepthSlider_.get()),
                                static_cast<juce::Component*>(noiseLevelSlider_.get()) })
    {
        if (c != nullptr && std::abs(c->getAlpha() - activeAlpha) > 0.01f)
            c->setAlpha(activeAlpha);
    }

    const bool playing = processorRef.isHostPlaying();
    const bool recording = processorRef.isHostRecording();
    if (playing != hostPlaying_ || recording != hostRecording_)
    {
        hostPlaying_ = playing;
        hostRecording_ = recording;
        transportDisplay_->repaint();
    }

    wowFlutterDepthSlider_->setDimmed(!wowFlutterButton_->getToggleState());
    noiseLevelSlider_->setDimmed(!noiseButton_->getToggleState());

    syncSimulationProfileCombo();
    const juce::String currentPresetPath = processorRef.getCurrentPresetPath();
    if (currentPresetPath != lastCurrentPresetPath_)
        refreshPresetList();

    const bool mainMetersChanged =
        std::abs(displayedInPeakL_ - prevInPeakL) > 0.01f ||
        std::abs(displayedInPeakR_ - prevInPeakR) > 0.01f ||
        std::abs(displayedOutPeakL_ - prevOutPeakL) > 0.01f ||
        std::abs(displayedOutPeakR_ - prevOutPeakR) > 0.01f ||
        std::abs(heldInPeakL_ - prevHeldInL) > 0.01f ||
        std::abs(heldInPeakR_ - prevHeldInR) > 0.01f ||
        std::abs(heldOutPeakL_ - prevHeldOutL) > 0.01f ||
        std::abs(heldOutPeakR_ - prevHeldOutR) > 0.01f ||
        std::abs(displayedInVuL_ - prevInVuL) > 0.005f ||
        std::abs(displayedInVuR_ - prevInVuR) > 0.005f ||
        std::abs(displayedOutVuL_ - prevOutVuL) > 0.005f ||
        std::abs(displayedOutVuR_ - prevOutVuR) > 0.005f;
    const bool thdChanged = std::abs(displayedThd_ - prevThd) > 0.01f;
    const bool molChanged = (displayedThd_ >= 3.0f) != (prevThd >= 3.0f);
    const bool clipChanged = (inputClipHoldL_ > 0.0f) != prevClipL || (inputClipHoldR_ > 0.0f) != prevClipR;

    if (mainMetersChanged || thdChanged)
        updateTelemetryText();
    if (mainMetersChanged)
        mainOled_->repaint();
    if (thdChanged)
        thdOled_->repaint();
    if (molChanged || thdChanged)
        chassis_->repaint(juce::Rectangle<int>(874, 321, 66, 50));
    if (clipChanged)
        clipBezel_->repaint();
}

void TapeDbAudioProcessorEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = lastTimerTimeMs_ < 0.0
        ? 1.0f / 60.0f
        : std::clamp(static_cast<float>((now - lastTimerTimeMs_) / 1000.0), 0.0f, 0.05f);
    lastTimerTimeMs_ = now;
    updateMeters(dt);
}

void TapeDbAudioProcessorEditor::resetClipIndicators()
{
    inputClipHoldL_ = 0.0f;
    inputClipHoldR_ = 0.0f;
    clipBezel_->repaint();
}

void TapeDbAudioProcessorEditor::toggleVuSource()
{
    vuSourceIsOutput_ = !vuSourceIsOutput_;
    updateTelemetryText();
    mainOled_->repaint();
}

void TapeDbAudioProcessorEditor::comboBoxChanged(juce::ComboBox* comboBoxThatHasChanged)
{
    if (comboBoxThatHasChanged == &presetComboBox_)
    {
        const int selectedID = presetComboBox_.getSelectedId();
        if (selectedID >= 1 && selectedID <= presetFiles_.size())
            loadPresetAt(selectedID - 1);
        else if (selectedID == presetFiles_.size() + 2)
            browseForCustomPreset();
        else if (selectedID == presetFiles_.size() + 3)
        {
            refreshPresetList();
            showMachineCodeDialog();
        }
    }
    else if (comboBoxThatHasChanged == &simProfileComboBox_)
    {
        selectSimulationProfile(simProfileComboBox_.getSelectedItemIndex());
    }
}

void TapeDbAudioProcessorEditor::buttonClicked(juce::Button* button)
{
    if (button == previousPresetButton_.get())
    {
        if (presetFiles_.isEmpty())
            return;
        const juce::String currentPath = processorRef.getCurrentPresetPath();
        int currentIndex = -1;
        for (int i = 0; i < presetFiles_.size(); ++i)
        {
            if (presetFiles_[i].getFullPathName() == currentPath)
            {
                currentIndex = i;
                break;
            }
        }
        const int previous = currentIndex < 0 ? presetFiles_.size() - 1
                                               : (currentIndex + presetFiles_.size() - 1) % presetFiles_.size();
        loadPresetAt(previous);
    }
    else if (button == nextPresetButton_.get())
    {
        if (presetFiles_.isEmpty())
            return;
        const juce::String currentPath = processorRef.getCurrentPresetPath();
        int currentIndex = -1;
        for (int i = 0; i < presetFiles_.size(); ++i)
        {
            if (presetFiles_[i].getFullPathName() == currentPath)
            {
                currentIndex = i;
                break;
            }
        }
        loadPresetAt(currentIndex < 0 ? 0 : (currentIndex + 1) % presetFiles_.size());
    }
    else if (button == gearButton_.get())
    {
        setDrawerOpen(!drawerOpen_);
    }
    else if (button == drawerCloseButton_.get())
    {
        setDrawerOpen(false);
    }
    else if (button == languageRuButton_.get())
    {
        language_ = Cifrotronika::Language::ru;
        updateLanguage();
    }
    else if (button == languageEnButton_.get())
    {
        language_ = Cifrotronika::Language::en;
        updateLanguage();
    }
    else if (!isUpdatingProfile_ &&
             (button == wowFlutterButton_.get() || button == noiseButton_.get() ||
              button == azimuthButton_.get() || button == phaseDispersionButton_.get() ||
              button == slewRateButton_.get() || button == transportSyncButton_.get() ||
              button == fixedLatencyButton_.get() || button == flattestLinearButton_.get()))
    {
        auto* toggle = dynamic_cast<TapeToggleButton*>(button);
        auto* parameter = processorRef.getAPVTS().getParameter(toggle->getComponentID());
        const bool parameterMatchesButton = parameter != nullptr
            && ((parameter->getValue() > 0.5f) == toggle->getToggleState());
        if (!parameterMatchesButton)
            markSimulationProfileCustom();
    }
}

void TapeDbAudioProcessorEditor::paintChassis(juce::Graphics& g)
{
    const auto fullBounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(logicalWidth), static_cast<float>(logicalHeight_));

    g.setColour(juce::Colour(0x59000000));
    g.fillRoundedRectangle(fullBounds.translated(0.0f, 9.0f), 18.0f);
    g.setColour(juce::Colour(0x33000000));
    g.fillRoundedRectangle(fullBounds.translated(0.0f, 4.0f), 17.0f);
    g.setColour(juce::Colour(0xffb8bdc4));
    g.fillRoundedRectangle(fullBounds, 16.0f);

    const float resolution = juce::Component::getApproximateScaleFactorForComponent(chassis_.get());
    const bool use2x = resolution > 1.2f;
    const auto& texture = use2x ? aluminum2x_ : aluminum1x_;
    if (texture.isValid())
    {
        g.saveState();
        juce::Path clipPath;
        clipPath.addRoundedRectangle(fullBounds, 16.0f);
        g.reduceClipRegion(clipPath);
        g.setFillType(juce::FillType(texture, use2x ? juce::AffineTransform::scale(0.5f) : juce::AffineTransform()));
        g.fillRect(fullBounds);
        g.restoreState();
    }
    else
    {
        g.setColour(aluminum);
        g.fillRoundedRectangle(fullBounds, 16.0f);
    }

    g.saveState();
    juce::Path chassisClip;
    chassisClip.addRoundedRectangle(fullBounds.reduced(1.0f), 15.0f);
    g.reduceClipRegion(chassisClip);
    juce::ColourGradient chassisLight(juce::Colour(0x47ffffff), 0.0f, 0.0f,
                                      juce::Colour(0x00ffffff), 0.0f, 210.0f, false);
    chassisLight.addColour(0.72, juce::Colour(0x0a000000));
    g.setGradientFill(chassisLight);
    g.fillRect(fullBounds);
    g.restoreState();

    g.setColour(juce::Colour(0xffb8bdc4));
    g.drawRoundedRectangle(fullBounds, 16.0f, 1.0f);
    g.setColour(juce::Colour(0xd9ffffff));
    g.drawRoundedRectangle(fullBounds.reduced(1.5f), 15.0f, 1.0f);
    g.setColour(hairline);
    g.drawLine(1.0f, 137.0f, 959.0f, 137.0f, 1.0f);

    drawLabel(g, Cifrotronika::Label::logo, language_, { 21.0f, 17.0f, 40.0f, 40.0f }, ink);
    drawLabelVec(g, Cifrotronika::Label::title, language_, 73.0f, 21.4f, 12.2f, ink);
    const float subtitleW = labelBoxWidth(Cifrotronika::Label::subtitle, language_, 5.8f);
    drawLabelVec(g, Cifrotronika::Label::subtitle, language_, 73.0f, 43.3f, 5.8f, inkDim);
    drawLabelVec(g, Cifrotronika::Label::stereo, language_, 73.0f + subtitleW + 12.0f, 41.5f, 8.4f, orange);

    float infoBadgeX = 25.0f;
    if (speedAssetIndex_ > 0)
    {
        const auto speedLabel = speedAssetIndex_ == 9 ? Cifrotronika::Label::speed9
                                                      : (speedAssetIndex_ == 19 ? Cifrotronika::Label::speed19
                                                                                : Cifrotronika::Label::speed38);
        drawLabel(g, speedLabel, language_, { 25.0f, 107.5f, 34.0f, 14.0f }, ink, false);
        infoBadgeX = 67.0f;
    }
    g.setFont(smallMonoFont);
    g.setColour(inkDim);
    g.drawText(infoBadgeText_, juce::Rectangle<float>(infoBadgeX, 107.0f, 515.0f - infoBadgeX, 15.0f), juce::Justification::centredLeft);
    g.drawText(engineModeText_, juce::Rectangle<float>(537.0f, 107.0f, 150.0f, 15.0f), juce::Justification::centredLeft);
    g.setColour(ink);
    g.drawText(profileSummaryText_, juce::Rectangle<float>(690.0f, 107.0f, 246.0f, 15.0f), juce::Justification::centredRight);

    const bool bypassed = bypassButton_->getToggleState();
    if (bypassed)
        g.beginTransparencyLayer(0.58f);

    // Main recessed OLED stack is drawn by its child components; MOL bezel sits beside THD OLED.
    drawModule(g, { 881.0f, 321.0f, 58.0f, 50.0f }, 8.0f);
    drawLed(g,
            !bypassed && displayedThd_ >= 3.0f ? Cifrotronika::ImageAsset::ledRed
                                               : Cifrotronika::ImageAsset::ledOff,
            { 910.0f, 338.0f },
            22.0f);
    const float molW = labelBoxWidth(Cifrotronika::Label::mol, language_, 6.0f);
    drawLabelVec(g, Cifrotronika::Label::mol, language_, 910.0f - molW * 0.5f, 350.0f, 6.0f, ink);

    // Primary record/output/mix module.
    drawModule(g, { 21.0f, 383.0f, 918.0f, 175.0f });
    drawLabelVec(g, Cifrotronika::Label::recordLevel, language_, 38.0f, 396.0f, 8.5f, ink);
    g.setColour(hairline);
    g.drawLine(38.0f, 414.0f, 922.0f, 414.0f, 1.0f);

    // Unclipped downward drop shadows drawn onto the chassis behind labels and readouts.
    drawKnobDropShadow(g, { 166.0f, 463.0f }, 27.0f, 1.0f);
    drawKnobDropShadow(g, { 530.0f, 463.0f }, 27.0f, 1.0f);
    drawKnobDropShadow(g, { 794.0f, 461.0f }, 21.0f, 1.0f);

    drawAsset(g, Cifrotronika::ImageAsset::gainMatch, { 332.0f, 449.0f, 32.0f, 16.0f });
    const float inputW = labelBoxWidth(Cifrotronika::Label::input, language_, 6.8f);
    const float matchW = labelBoxWidth(Cifrotronika::Label::match, language_, 6.5f);
    const float outputW = labelBoxWidth(Cifrotronika::Label::output, language_, 6.8f);
    const float mixW = labelBoxWidth(Cifrotronika::Label::mix, language_, 6.5f);
    const float mixH = labelBoxHeight(Cifrotronika::Label::mix, language_, 6.5f);

    drawLabelVec(g, Cifrotronika::Label::input, language_, 166.0f - inputW * 0.5f, 508.3f, 6.8f, ink);
    drawLabelVec(g, Cifrotronika::Label::match, language_, 348.0f - matchW * 0.5f, 509.5f, 6.5f, ink);
    drawLabelVec(g, Cifrotronika::Label::output, language_, 530.0f - outputW * 0.5f, 508.3f, 6.8f, ink);

    const float mixGroupW = 14.0f + 4.0f + mixW;
    const float mixStartX = 794.0f - mixGroupW * 0.5f;
    drawAsset(g, Cifrotronika::ImageAsset::stereoMix,
              { mixStartX, 499.5f + mixH * 0.5f - 7.0f, 14.0f, 14.0f });
    drawLabelVec(g, Cifrotronika::Label::mix, language_, mixStartX + 18.0f, 499.5f, 6.5f, ink);

    // Reproduce path module and its two compact flavor cards.
    drawModule(g, { 21.0f, 570.0f, 918.0f, 130.0f });
    drawLabelVec(g, Cifrotronika::Label::path, language_, 38.0f, 583.3f, 8.2f, ink);
    g.setColour(hairline);
    g.drawLine(38.0f, 601.0f, 922.0f, 601.0f, 1.0f);
    drawModule(g, { 38.0f, 609.0f, 436.0f, 78.0f }, 9.0f);
    drawModule(g, { 486.0f, 609.0f, 436.0f, 78.0f }, 9.0f);

    drawKnobDropShadow(g, { 429.0f, 648.0f }, 21.0f, wowFlutterButton_->getToggleState() ? 1.0f : 0.45f);
    drawKnobDropShadow(g, { 877.0f, 648.0f }, 21.0f, noiseButton_->getToggleState() ? 1.0f : 0.45f);

    drawAsset(g, Cifrotronika::ImageAsset::wow, { 53.0f, 624.0f, 16.0f, 16.0f });
    drawLabelVec(g, Cifrotronika::Label::wow, language_, 77.0f, 627.5f, 6.8f, ink);
    drawAsset(g, Cifrotronika::ImageAsset::noise, { 501.0f, 625.0f, 16.0f, 14.0f });
    drawLabelVec(g, Cifrotronika::Label::noise, language_, 525.0f, 627.5f, 6.8f, ink);

    const auto wowReadoutRect = juce::Rectangle<float>(109.0f, 649.0f, 68.0f, 22.0f);
    drawRecessedWell(g, wowReadoutRect);
    g.setFont(monoFont);
    g.setColour(wowFlutterButton_->getToggleState() ? ink : inkDim);
    g.drawText(wowReadoutText_, wowReadoutRect, juce::Justification::centred);

    const auto noiseReadoutRect = juce::Rectangle<float>(557.0f, 649.0f, 68.0f, 22.0f);
    drawRecessedWell(g, noiseReadoutRect);
    g.setFont(monoFont);
    g.setColour(noiseButton_->getToggleState() ? ink : inkDim);
    g.drawText(noiseReadoutText_, noiseReadoutRect, juce::Justification::centred);

    if (bypassed)
        g.endTransparencyLayer();

    if (drawerOpen_)
    {
        g.setColour(juce::Colour(0x0a181c22));
        g.fillRect(1.0f, 716.0f, 958.0f, 165.0f);
        g.setColour(hairline);
        g.drawLine(1.0f, 716.0f, 959.0f, 716.0f, 1.0f);
        drawLabelVec(g, Cifrotronika::Label::drawer, language_, 21.0f, 735.4f, 8.0f, ink);

        const float drawerTitleW = labelBoxWidth(Cifrotronika::Label::drawer, language_, 8.0f);
        const float badgeX = 21.0f + drawerTitleW + 12.0f;
        g.setColour(ink);
        g.fillRoundedRectangle(badgeX, 731.0f, 164.0f, 19.0f, 4.0f);
        g.setFont(smallMonoFont);
        g.setColour(juce::Colour(0xffeef1f4));
        g.drawText(profileBadgeText_, juce::Rectangle<float>(badgeX + 4.0f, 731.0f, 156.0f, 19.0f), juce::Justification::centred);

        const std::array<float, 3> cardX { 21.0f, 329.5f, 638.0f };
        const std::array<float, 2> cardY { 761.0f, 819.0f };
        for (int row = 0; row < 2; ++row)
        {
            for (int column = 0; column < 3; ++column)
            {
                const int index = row * 3 + column;
                const auto card = juce::Rectangle<float>(cardX[static_cast<std::size_t>(column)],
                                                         cardY[static_cast<std::size_t>(row)],
                                                         296.5f,
                                                         50.0f);
                g.setColour(juce::Colour(0x73ffffff));
                g.fillRoundedRectangle(card, 8.0f);
                g.setColour(hairline);
                g.drawRoundedRectangle(card, 8.0f, 1.0f);
                g.setFont(monoFont);
                g.setColour(ink);
                g.drawText(advancedTitleTexts_[static_cast<std::size_t>(index)],
                           juce::Rectangle<float>(card.getX() + 12.0f, card.getY() + 7.5f, 224.0f, 15.0f),
                           juce::Justification::centredLeft);
                g.setFont(drawerDescFont);
                g.setColour(inkDim);
                g.drawFittedText(advancedDescriptionTexts_[static_cast<std::size_t>(index)],
                                 static_cast<int>(card.getX() + 12.0f),
                                 static_cast<int>(card.getY() + 25.0f),
                                 224,
                                 16,
                                 juce::Justification::centredLeft,
                                 1);
            }
        }
    }

    const int footerY = drawerOpen_ ? 881 : 717;
    g.setColour(hairline);
    g.drawLine(1.0f, static_cast<float>(footerY), 959.0f, static_cast<float>(footerY), 1.0f);
    const float ussrH = labelBoxHeight(Cifrotronika::Label::madeInUssr, language_, 6.6f);
    drawLabelVec(g, Cifrotronika::Label::madeInUssr, language_, 21.0f, static_cast<float>(footerY) + 13.0f - ussrH * 0.5f, 6.6f, inkDim);

    const std::array<Cifrotronika::Label, 3> specLabels
    {
        Cifrotronika::Label::specsElectronicControl,
        Cifrotronika::Label::specsFourHeads,
        Cifrotronika::Label::specsReverse
    };
    const float specGap = 14.0f;
    float totalSpecsW = specGap * 2.0f;
    for (const auto label : specLabels)
        totalSpecsW += labelBoxWidth(label, language_, 6.0f);

    float specX = 864.0f - totalSpecsW;
    for (std::size_t i = 0; i < specLabels.size(); ++i)
    {
        const auto label = specLabels[i];
        const float w = labelBoxWidth(label, language_, 6.0f);
        const float h = labelBoxHeight(label, language_, 6.0f);
        const float y = static_cast<float>(footerY) + 13.0f - h * 0.5f;
        drawLabelVec(g, label, language_, specX, y, 6.0f, inkDim);
        specX += w;
        if (i + 1 < specLabels.size())
        {
            g.setColour(inkDim);
            g.fillEllipse(specX + specGap * 0.5f - 1.3f, static_cast<float>(footerY) + 13.0f - 1.3f, 2.6f, 2.6f);
            specX += specGap;
        }
    }
}

void TapeDbAudioProcessorEditor::paintMainOled(juce::Graphics& g)
{
    const auto bounds = mainOled_->getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff06080b));
    g.fillRoundedRectangle(bounds, 10.0f);
    g.setColour(juce::Colour(0xb80c1016));
    g.drawRoundedRectangle(bounds, 10.0f, 1.0f);

    const auto screen = bounds.reduced(6.0f);
    g.saveState();
    juce::Path screenClip;
    screenClip.addRoundedRectangle(screen, 5.0f);
    g.reduceClipRegion(screenClip);
    g.setColour(oledBlack);
    g.fillRect(screen);
    g.addTransform(juce::AffineTransform::translation(screen.getX(), screen.getY()));

    const float statusHeight = 22.0f;
    const float meterHeight = screen.getHeight() - statusHeight;
    const float sideWidth = 102.0f;
    const float centreX = sideWidth + 6.0f;
    const float centreWidth = screen.getWidth() - sideWidth * 2.0f - 12.0f;

    g.setColour(juce::Colour(0x29b4e0ff));
    g.fillRect(sideWidth + 2.0f, 4.0f, 1.0f, meterHeight - 8.0f);
    g.fillRect(screen.getWidth() - sideWidth - 3.0f, 4.0f, 1.0f, meterHeight - 8.0f);

    drawDbfsZone(g, 0.0f, sideWidth, meterHeight, inOledLabelText_,
                 displayedInPeakL_, displayedInPeakR_, heldInPeakL_, heldInPeakR_,
                 inPeakLText_, inPeakRText_);
    drawCenterVu(g, centreX, centreWidth, meterHeight,
                 vuSourceIsOutput_ ? displayedOutVuL_ : displayedInVuL_,
                 vuSourceIsOutput_ ? displayedOutVuR_ : displayedInVuR_,
                 bypassButton_->getToggleState(), channelLeftText_, channelRightText_);
    drawDbfsZone(g, screen.getWidth() - sideWidth, sideWidth, meterHeight, outOledLabelText_,
                 displayedOutPeakL_, displayedOutPeakR_, heldOutPeakL_, heldOutPeakR_,
                 outPeakLText_, outPeakRText_);

    g.setColour(juce::Colour(0x29b4e0ff));
    g.fillRect(6.0f, meterHeight, screen.getWidth() - 12.0f, 1.0f);
    const float statusCentre = meterHeight + statusHeight * 0.5f + 1.0f;
    g.setFont(smallMonoFont);
    g.setColour(juce::Colour(0xc7d2e8ff));
    g.drawText(calibrationText_, juce::Rectangle<float>(10.0f, statusCentre - 7.0f, 220.0f, 14.0f), juce::Justification::centredLeft);
    g.setColour(oledWhite);
    g.drawText(vuStatusText_, juce::Rectangle<float>(screen.getWidth() * 0.5f - 80.0f, statusCentre - 7.0f, 160.0f, 14.0f),
               juce::Justification::centred);
    g.setColour(bypassButton_->getToggleState() ? oledRed : juce::Colour(0x8cd2e8ff));
    g.drawText(bypassButton_->getToggleState() ? bypassedText_ : ansiText,
               juce::Rectangle<float>(screen.getWidth() - 170.0f, statusCentre - 7.0f, 160.0f, 14.0f),
               juce::Justification::centredRight);

    drawOledGrid(g, screen.getWidth(), screen.getHeight());
    juce::Path glassSheen;
    glassSheen.startNewSubPath(0.0f, 0.0f);
    glassSheen.lineTo(343.0f, 0.0f);
    glassSheen.lineTo(193.0f, screen.getHeight());
    glassSheen.lineTo(0.0f, screen.getHeight());
    glassSheen.closeSubPath();
    g.setColour(juce::Colour(0x16dcf0ff));
    g.fillPath(glassSheen);
    g.restoreState();

    g.setColour(juce::Colour(0x70bee8ff));
    g.drawRoundedRectangle(bounds.reduced(2.0f), 8.0f, 1.0f);
    if (mainOled_->hasKeyboardFocus(true))
    {
        g.setColour(orange.withAlpha(0.75f));
        g.drawRoundedRectangle(bounds.reduced(1.5f), 9.0f, 1.5f);
    }
}

void TapeDbAudioProcessorEditor::paintThdOled(juce::Graphics& g)
{
    const auto bounds = thdOled_->getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff06080b));
    g.fillRoundedRectangle(bounds, 9.0f);
    g.setColour(juce::Colour(0xb80c1016));
    g.drawRoundedRectangle(bounds, 9.0f, 1.0f);

    const auto screen = bounds.reduced(6.0f);
    g.saveState();
    juce::Path screenClip;
    screenClip.addRoundedRectangle(screen, 4.0f);
    g.reduceClipRegion(screenClip);
    g.setColour(oledBlack);
    g.fillRect(screen);
    g.addTransform(juce::AffineTransform::translation(screen.getX(), screen.getY()));

    const float readoutWidth = 112.0f;
    const float dividerX = screen.getWidth() - readoutWidth;
    const float barX = 8.0f;
    const float barWidth = std::max(60.0f, dividerX - barX - 10.0f);
    const float barY = 7.0f;
    const float barHeight = 12.0f;
    const float molX = barX + barWidth * 0.62f;
    const bool bypassed = bypassButton_->getToggleState();

    g.setColour(oledTrack);
    g.fillRect(barX, barY, barWidth, barHeight);
    if (!bypassed && displayedThd_ > 0.02f)
    {
        const float currentX = barX + thdToNorm(displayedThd_) * barWidth;
        const float whiteEnd = std::min(currentX, molX);
        if (whiteEnd > barX)
        {
            g.setColour(juce::Colour(0x52d2ecff));
            g.fillRect(barX - 1.0f, barY - 1.0f, whiteEnd - barX + 2.0f, barHeight + 2.0f);
            g.setColour(oledWhite);
            g.fillRect(barX, barY + 1.0f, whiteEnd - barX, barHeight - 2.0f);
        }
        if (currentX > molX)
        {
            g.setColour(juce::Colour(0x68ff3326));
            g.fillRect(molX, barY - 1.0f, currentX - molX + 2.0f, barHeight + 2.0f);
            g.setColour(oledRed);
            g.fillRect(molX + 1.0f, barY + 1.0f, currentX - molX - 1.0f, barHeight - 2.0f);
        }
    }

    g.setFont(tinyMonoFont);
    for (std::size_t i = 0; i < thdScaleValues.size(); ++i)
    {
        const float x = barX + thdToNorm(thdScaleValues[i]) * barWidth;
        g.setColour(thdScaleValues[i] >= 3.0f ? oledRed : juce::Colour(0x8ccde4ff));
        g.fillRect(std::round(x), barY + barHeight + 1.0f, 1.0f, 2.5f);
        if (i == 0)
        {
            g.drawText(thdScaleLabels[i],
                       juce::Rectangle<float>(x, barY + barHeight + 4.5f, 36.0f, 10.0f),
                       juce::Justification::centredLeft);
        }
        else if (i == thdScaleValues.size() - 1)
        {
            g.drawText(thdScaleLabels[i],
                       juce::Rectangle<float>(x - 36.0f, barY + barHeight + 4.5f, 36.0f, 10.0f),
                       juce::Justification::centredRight);
        }
        else
        {
            g.drawText(thdScaleLabels[i],
                       juce::Rectangle<float>(x - 24.0f, barY + barHeight + 4.5f, 48.0f, 10.0f),
                       juce::Justification::centred);
        }
    }

    g.setColour(juce::Colour(0x29b4e0ff));
    g.fillRect(dividerX, 4.0f, 1.0f, screen.getHeight() - 8.0f);
    g.setFont(smallMonoFont);
    g.setColour(juce::Colour(0xadd2e8ff));
    g.drawText(thdLabelText_, juce::Rectangle<float>(dividerX + 10.0f, screen.getHeight() * 0.5f - 7.0f, 42.0f, 14.0f),
               juce::Justification::centredLeft);
    g.setFont(oledValueFont);
    g.setColour(!bypassed && displayedThd_ >= 3.0f ? oledRed : oledWhite);
    g.drawText(thdValueText_, juce::Rectangle<float>(dividerX + 42.0f, screen.getHeight() * 0.5f - 10.0f, 62.0f, 20.0f),
               juce::Justification::centredRight);

    drawOledGrid(g, screen.getWidth(), screen.getHeight());
    // Continue the exact same diagonal glass reflection plane from mainOled (dy = 170)
    juce::Path thdSheen;
    thdSheen.startNewSubPath(0.0f, 0.0f);
    thdSheen.lineTo(170.5f, 0.0f);
    thdSheen.lineTo(132.0f, screen.getHeight());
    thdSheen.lineTo(0.0f, screen.getHeight());
    thdSheen.closeSubPath();
    g.setColour(juce::Colour(0x16dcf0ff));
    g.fillPath(thdSheen);
    g.restoreState();

    g.setColour(juce::Colour(0x70bee8ff));
    g.drawRoundedRectangle(bounds.reduced(2.0f), 7.0f, 1.0f);
}
