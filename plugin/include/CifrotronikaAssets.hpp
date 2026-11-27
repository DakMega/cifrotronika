#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace Cifrotronika
{
    enum class Language { ru, en };

    enum class ImageAsset
    {
        aluminum1x, aluminum2x,
        knobLarge1x, knobLarge2x,
        knobMedium1x, knobMedium2x,
        ledOff, ledGreen, ledOrange, ledAmber, ledRed,
        play, stop, record, power, gear, gainMatch, stereoMix, wow, noise
    };

    enum class Label
    {
        title, subtitle, stereo, power, clip,
        channelLeft, channelRight, mol,
        recordLevel, input, match, output, mix, path, wow, noise, drawer,
        madeInUssr, specsElectronicControl, specsFourHeads, specsReverse,
        speed9, speed19, speed38, logo
    };

    juce::Image getImage (ImageAsset asset);
    std::unique_ptr<juce::Drawable> createSvg (ImageAsset asset);
    std::unique_ptr<juce::Drawable> createSvg (Label label, Language language);

    void drawSvg (juce::Graphics& g, ImageAsset asset,
                  juce::Rectangle<float> bounds,
                  juce::Colour colour = juce::Colour (0xff1c1e21));

    void drawSvg (juce::Graphics& g, Label label, Language language,
                  juce::Rectangle<float> bounds,
                  juce::Colour colour = juce::Colour (0xff1c1e21));

    float getAspectRatio (ImageAsset asset);
    float getAspectRatio (Label label, Language language);

    enum class FontWeight { regular, medium, bold };
    juce::Typeface::Ptr getUiTypeface (FontWeight weight = FontWeight::regular);
    juce::Font makeUiFont (float height, FontWeight weight = FontWeight::regular);
}
