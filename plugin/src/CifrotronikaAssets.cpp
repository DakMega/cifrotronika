#include "CifrotronikaAssets.hpp"

#include <CifrotronikaBinaryData.h>

#include <array>
#include <cmath>
#include <mutex>

namespace Cifrotronika
{
    namespace
    {
        struct RasterAsset
        {
            const char* data;
            int size;
            juce::Image image;
        };

        struct VectorAsset
        {
            const char* data;
            int size;
            std::unique_ptr<juce::Drawable> drawable;
            float aspectRatio;
        };

        struct AssetCache : juce::DeletedAtShutdown
        {
            std::array<RasterAsset, 11> rasterAssets
            {{
                { CifrotronikaBinary::aluminum_1x_png, CifrotronikaBinary::aluminum_1x_pngSize, {} },
            { CifrotronikaBinary::aluminum_2x_png, CifrotronikaBinary::aluminum_2x_pngSize, {} },
            { CifrotronikaBinary::knob_large_1x_png, CifrotronikaBinary::knob_large_1x_pngSize, {} },
            { CifrotronikaBinary::knob_large_2x_png, CifrotronikaBinary::knob_large_2x_pngSize, {} },
            { CifrotronikaBinary::knob_medium_1x_png, CifrotronikaBinary::knob_medium_1x_pngSize, {} },
            { CifrotronikaBinary::knob_medium_2x_png, CifrotronikaBinary::knob_medium_2x_pngSize, {} },
            { CifrotronikaBinary::led_off_png, CifrotronikaBinary::led_off_pngSize, {} },
            { CifrotronikaBinary::led_green_png, CifrotronikaBinary::led_green_pngSize, {} },
            { CifrotronikaBinary::led_orange_png, CifrotronikaBinary::led_orange_pngSize, {} },
            { CifrotronikaBinary::led_amber_png, CifrotronikaBinary::led_amber_pngSize, {} },
            { CifrotronikaBinary::led_red_png, CifrotronikaBinary::led_red_pngSize, {} }
            }};

            std::array<VectorAsset, 9> iconAssets
            {{
                { CifrotronikaBinary::icon_play_svg, CifrotronikaBinary::icon_play_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_stop_svg, CifrotronikaBinary::icon_stop_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_record_svg, CifrotronikaBinary::icon_record_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_power_svg, CifrotronikaBinary::icon_power_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_gear_svg, CifrotronikaBinary::icon_gear_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_gain_match_svg, CifrotronikaBinary::icon_gain_match_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_stereo_mix_svg, CifrotronikaBinary::icon_stereo_mix_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_wow_svg, CifrotronikaBinary::icon_wow_svgSize, {}, 1.0f },
            { CifrotronikaBinary::icon_noise_svg, CifrotronikaBinary::icon_noise_svgSize, {}, 1.0f }
            }};

            std::array<VectorAsset, 25> labelAssetsRu
            {{
                { CifrotronikaBinary::title_ru_svg, CifrotronikaBinary::title_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::subtitle_ru_svg, CifrotronikaBinary::subtitle_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::stereo_ru_svg, CifrotronikaBinary::stereo_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::power_ru_svg, CifrotronikaBinary::power_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::clip_ru_svg, CifrotronikaBinary::clip_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::channel_left_ru_svg, CifrotronikaBinary::channel_left_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::channel_right_ru_svg, CifrotronikaBinary::channel_right_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::mol_ru_svg, CifrotronikaBinary::mol_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::record_level_ru_svg, CifrotronikaBinary::record_level_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::input_ru_svg, CifrotronikaBinary::input_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::match_ru_svg, CifrotronikaBinary::match_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::output_ru_svg, CifrotronikaBinary::output_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::mix_ru_svg, CifrotronikaBinary::mix_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::path_ru_svg, CifrotronikaBinary::path_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::wow_ru_svg, CifrotronikaBinary::wow_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::noise_ru_svg, CifrotronikaBinary::noise_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::drawer_ru_svg, CifrotronikaBinary::drawer_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::made_in_ussr_ru_svg, CifrotronikaBinary::made_in_ussr_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_electronic_control_ru_svg, CifrotronikaBinary::specs_electronic_control_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_four_heads_ru_svg, CifrotronikaBinary::specs_four_heads_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_reverse_ru_svg, CifrotronikaBinary::specs_reverse_ru_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_9_svg, CifrotronikaBinary::speed_9_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_19_svg, CifrotronikaBinary::speed_19_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_38_svg, CifrotronikaBinary::speed_38_svgSize, {}, 1.0f },
            { CifrotronikaBinary::logo_cifrotronika_svg, CifrotronikaBinary::logo_cifrotronika_svgSize, {}, 1.0f }
            }};

            std::array<VectorAsset, 25> labelAssetsEn
            {{
                { CifrotronikaBinary::title_en_svg, CifrotronikaBinary::title_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::subtitle_en_svg, CifrotronikaBinary::subtitle_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::stereo_en_svg, CifrotronikaBinary::stereo_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::power_en_svg, CifrotronikaBinary::power_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::clip_en_svg, CifrotronikaBinary::clip_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::channel_left_en_svg, CifrotronikaBinary::channel_left_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::channel_right_en_svg, CifrotronikaBinary::channel_right_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::mol_en_svg, CifrotronikaBinary::mol_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::record_level_en_svg, CifrotronikaBinary::record_level_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::input_en_svg, CifrotronikaBinary::input_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::match_en_svg, CifrotronikaBinary::match_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::output_en_svg, CifrotronikaBinary::output_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::mix_en_svg, CifrotronikaBinary::mix_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::path_en_svg, CifrotronikaBinary::path_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::wow_en_svg, CifrotronikaBinary::wow_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::noise_en_svg, CifrotronikaBinary::noise_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::drawer_en_svg, CifrotronikaBinary::drawer_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::made_in_ussr_en_svg, CifrotronikaBinary::made_in_ussr_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_electronic_control_en_svg, CifrotronikaBinary::specs_electronic_control_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_four_heads_en_svg, CifrotronikaBinary::specs_four_heads_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::specs_reverse_en_svg, CifrotronikaBinary::specs_reverse_en_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_9_svg, CifrotronikaBinary::speed_9_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_19_svg, CifrotronikaBinary::speed_19_svgSize, {}, 1.0f },
            { CifrotronikaBinary::speed_38_svg, CifrotronikaBinary::speed_38_svgSize, {}, 1.0f },
            { CifrotronikaBinary::logo_cifrotronika_svg, CifrotronikaBinary::logo_cifrotronika_svgSize, {}, 1.0f }
        }};

            std::mutex rasterMutex;
            std::mutex vectorMutex;
            std::mutex iconImageMutex;
            std::mutex fontMutex;
            std::array<juce::Image, 9> rasterisedIcons;
            juce::Typeface::Ptr regularTypeface;
            juce::Typeface::Ptr mediumTypeface;
            juce::Typeface::Ptr boldTypeface;
        };

        static AssetCache& cache()
        {
            static AssetCache* instance = new AssetCache;
            return *instance;
        }

        static bool isIcon (ImageAsset asset)
        {
            return asset >= ImageAsset::play && asset <= ImageAsset::noise;
        }

        static size_t iconIndex (ImageAsset asset)
        {
            return static_cast<size_t> (asset) - static_cast<size_t> (ImageAsset::play);
        }

        static VectorAsset* findLabelAsset (Label label, Language language)
        {
            const auto languageIndex = static_cast<size_t> (language);
            const auto labelIndex = static_cast<size_t> (label);
            auto& assets = cache();

            if (languageIndex > 1 || labelIndex >= assets.labelAssetsRu.size())
                return nullptr;

            return languageIndex == 0 ? &assets.labelAssetsRu[labelIndex] : &assets.labelAssetsEn[labelIndex];
        }

        static void decodeVectorIfNeeded (VectorAsset& asset)
        {
            if (asset.drawable != nullptr)
                return;

            const auto svg = juce::String::createStringFromData (asset.data,
                                                                  static_cast<int> (asset.size));
            asset.drawable = juce::Drawable::createFromSVGString (svg);

            if (asset.drawable != nullptr)
            {
                const auto content = asset.drawable->getContentBounds();

                if (content.getWidth() > 0.0f && content.getHeight() > 0.0f)
                    asset.aspectRatio = content.getWidth() / content.getHeight();
            }
        }

        static void recolourDrawable (juce::Drawable& drawable, juce::Colour colour)
        {
            if (auto* shape = dynamic_cast<juce::DrawableShape*> (&drawable))
            {
                const auto& fill = shape->getFill();

                if (fill.isColour() && ! fill.isInvisible())
                    shape->setFill (juce::FillType (colour.withMultipliedAlpha (fill.getOpacity())));

                const auto& strokeFill = shape->getStrokeFill();

                if (strokeFill.isColour() && ! strokeFill.isInvisible())
                    shape->setStrokeFill (juce::FillType (colour.withMultipliedAlpha (strokeFill.getOpacity())));
            }

            if (auto* text = dynamic_cast<juce::DrawableText*> (&drawable))
            {
                text->setColour (colour);
                auto stroke = text->getStrokeOptions();

                if (stroke.getWidth() > 0.0f)
                    text->setStrokeOptions (stroke.withColour (colour));
            }

            if (auto* composite = dynamic_cast<juce::DrawableComposite*> (&drawable))
            {
                for (int i = 0; i < composite->getNumChildren(); ++i)
                    recolourDrawable (composite->getChild (i), colour);
            }
        }

        static void drawVector (juce::Graphics& g, juce::Drawable& drawable,
                                juce::Rectangle<float> bounds, juce::Colour colour)
        {
            if (bounds.isEmpty() || drawable.getContentBounds().isEmpty())
                return;

            recolourDrawable (drawable, colour);
            drawable.setDrawableTransformToFit (bounds, juce::RectanglePlacement::centred);
            drawable.draw (g, 1.0f);
        }
    }

    juce::Image getImage (ImageAsset asset)
    {
        auto& assets = cache();
        const auto index = static_cast<size_t> (asset);

        if (index < assets.rasterAssets.size())
        {
            auto& entry = assets.rasterAssets[index];
            const std::lock_guard lock (assets.rasterMutex);

            if (! entry.image.isValid())
                entry.image = juce::ImageCache::getFromMemory (entry.data,
                                                               static_cast<int> (entry.size));

            return entry.image;
        }

        if (! isIcon (asset))
            return {};

        const auto currentIconIndex = iconIndex (asset);
        const std::lock_guard iconLock (assets.iconImageMutex);

        if (assets.rasterisedIcons[currentIconIndex].isValid())
            return assets.rasterisedIcons[currentIconIndex];

        auto drawable = createSvg (asset);

        if (drawable == nullptr)
            return {};

        const auto nativeBounds = drawable->getContentBounds();
        const auto width = std::max (1, static_cast<int> (std::ceil (nativeBounds.getWidth())));
        const auto height = std::max (1, static_cast<int> (std::ceil (nativeBounds.getHeight())));
        auto image = juce::Image (juce::Image::ARGB, width, height, true);
        juce::Graphics g (image);
        drawable->setDrawableTransformToFit (juce::Rectangle<float> (0.0f, 0.0f,
                                                                     static_cast<float> (width),
                                                                     static_cast<float> (height)),
                                             juce::RectanglePlacement::centred);
        drawable->draw (g, 1.0f);
        assets.rasterisedIcons[currentIconIndex] = image;
        return image;
    }

    std::unique_ptr<juce::Drawable> createSvg (ImageAsset asset)
    {
        if (! isIcon (asset))
            return nullptr;

        auto& assets = cache();
        auto& entry = assets.iconAssets[iconIndex (asset)];
        const std::lock_guard lock (assets.vectorMutex);
        decodeVectorIfNeeded (entry);
        return entry.drawable == nullptr ? nullptr : entry.drawable->createCopy();
    }

    std::unique_ptr<juce::Drawable> createSvg (Label label, Language language)
    {
        auto* entry = findLabelAsset (label, language);

        if (entry == nullptr)
            return nullptr;

        const std::lock_guard lock (cache().vectorMutex);
        decodeVectorIfNeeded (*entry);
        return entry->drawable == nullptr ? nullptr : entry->drawable->createCopy();
    }

    void drawSvg (juce::Graphics& g, ImageAsset asset,
                  juce::Rectangle<float> bounds, juce::Colour colour)
    {
        auto drawable = createSvg (asset);

        if (drawable != nullptr)
            drawVector (g, *drawable, bounds, colour);
    }

    void drawSvg (juce::Graphics& g, Label label, Language language,
                  juce::Rectangle<float> bounds, juce::Colour colour)
    {
        auto drawable = createSvg (label, language);

        if (drawable != nullptr)
            drawVector (g, *drawable, bounds, colour);
    }

    float getAspectRatio (ImageAsset asset)
    {
        auto& assets = cache();
        const auto index = static_cast<size_t> (asset);

        if (index < assets.rasterAssets.size())
        {
            const auto image = getImage (asset);
            return image.getWidth() > 0 && image.getHeight() > 0
                       ? static_cast<float> (image.getWidth()) / static_cast<float> (image.getHeight())
                       : 1.0f;
        }

        if (! isIcon (asset))
            return 1.0f;

        auto& entry = assets.iconAssets[iconIndex (asset)];
        const std::lock_guard lock (assets.vectorMutex);
        decodeVectorIfNeeded (entry);
        return entry.aspectRatio;
    }

    float getAspectRatio (Label label, Language language)
    {
        auto* entry = findLabelAsset (label, language);

        if (entry == nullptr)
            return 1.0f;

        const std::lock_guard lock (cache().vectorMutex);
        decodeVectorIfNeeded (*entry);
        return entry->aspectRatio;
    }

    juce::Typeface::Ptr getUiTypeface (FontWeight weight)
    {
        auto& assets = cache();
        const std::lock_guard lock (assets.fontMutex);

        switch (weight)
        {
            case FontWeight::medium:
                if (assets.mediumTypeface == nullptr)
                    assets.mediumTypeface = juce::Typeface::createSystemTypefaceFor (
                        CifrotronikaBinary::IosevkaAileMedium_ttf,
                        static_cast<size_t> (CifrotronikaBinary::IosevkaAileMedium_ttfSize));
                return assets.mediumTypeface;

            case FontWeight::bold:
                if (assets.boldTypeface == nullptr)
                    assets.boldTypeface = juce::Typeface::createSystemTypefaceFor (
                        CifrotronikaBinary::IosevkaAileBold_ttf,
                        static_cast<size_t> (CifrotronikaBinary::IosevkaAileBold_ttfSize));
                return assets.boldTypeface;

            case FontWeight::regular:
            default:
                if (assets.regularTypeface == nullptr)
                    assets.regularTypeface = juce::Typeface::createSystemTypefaceFor (
                        CifrotronikaBinary::IosevkaAileRegular_ttf,
                        static_cast<size_t> (CifrotronikaBinary::IosevkaAileRegular_ttfSize));
                return assets.regularTypeface;
        }
    }

    juce::Font makeUiFont (float height, FontWeight weight)
    {
        if (auto typeface = getUiTypeface (weight))
            return juce::Font (juce::FontOptions (typeface).withHeight (height));

        const int style = (weight == FontWeight::bold || weight == FontWeight::medium)
                              ? juce::Font::bold
                              : juce::Font::plain;
        return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), height, style));
    }
}
