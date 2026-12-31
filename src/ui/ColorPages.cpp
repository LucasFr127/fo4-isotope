// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

struct ImageControl
{
    FieldText text;
    double HdrSettings::* value;
    SliderRange range;
};

// Image adjustments only change shader constants, so they publish while dragging.
constexpr SliderRange kSignedAdjustment{
    kMinimumImageAdjustment, kMaximumImageAdjustment, "%+.0f", 1.0, Publish::whileDragging};
constexpr SliderRange kSaturationRange{
    kMinimumSaturationPercent, kMaximumSaturationPercent, "%.0f%%", 1.0, Publish::whileDragging};
constexpr SliderRange kRangeContrast{
    kMinimumRangeContrast, kMaximumRangeContrast, "%+.0f", 1.0, Publish::whileDragging};

constexpr std::array kExposureContrastControls{
    ImageControl{{"exposure", "Exposure", "Scene brightness before grading. +1 EV doubles it."},
        &HdrSettings::exposureEv,
        {kMinimumSceneExposureEv, kMaximumSceneExposureEv, "%+.2f EV", 1.0, Publish::whileDragging}},
    ImageControl{{"contrast", "Contrast",
        "Darkens what is below the Contrast Midpoint and brightens what is above it. 0 leaves both "
        "unchanged."},
        &HdrSettings::contrast, kSignedAdjustment}};

// After Contrast's Preserve Color switch.
constexpr std::array kRangeContrastControls{
    ImageControl{{"shadow-contrast", "Shadow Contrast",
        "Contrast below the Contrast Midpoint only. Positive values darken shadows. 0 leaves them "
        "unchanged."},
        &HdrSettings::shadowContrast, kRangeContrast},
    ImageControl{{"highlight-contrast", "Highlight Contrast",
        "Contrast above the Contrast Midpoint only. Positive values brighten highlights. 0 leaves them "
        "unchanged."},
        &HdrSettings::highlightContrast, kRangeContrast},
    ImageControl{{"contrast-midpoint", "Contrast Midpoint",
        "The brightness the contrasts pivot around. 0 EV is middle gray."},
        &HdrSettings::contrastMidpointEv,
        {kMinimumContrastMidpointEv, kMaximumContrastMidpointEv, "%+.2f EV", 1.0,
            Publish::whileDragging}}};

constexpr std::array kHighlightsShadowsControls{
    ImageControl{{"highlights", "Highlights", "Brightness of bright scene detail."},
        &HdrSettings::highlights, kSignedAdjustment},
    ImageControl{{"shadows", "Shadows",
        "Brightness of dark scene detail, over a wider range than Blacks."},
        &HdrSettings::shadows, kSignedAdjustment},
    ImageControl{{"blacks", "Blacks", "Brightness of the darkest detail. True black stays black."},
        &HdrSettings::blacks, kSignedAdjustment}};

// The whole image's own, before what corrects the light in the scene.
constexpr std::array kWhiteBalanceControls{
    ImageControl{{"temperature", "Temperature",
        "Warms or cools the image. Positive values are warmer. 0 leaves it unchanged."},
        &HdrSettings::temperature, kSignedAdjustment},
    ImageControl{{"tint", "Tint",
        "Turns the image magenta or green. Positive values are more magenta. 0 leaves it unchanged."},
        &HdrSettings::tint, kSignedAdjustment}};

constexpr ImageControl kAutoWhiteBalance{{"auto-white-balance", "Auto White Balance",
    "Removes the color of the scene's light, such as a blue or orange room's, as eyes get used to it. "
    "Strong colors are only partly removed. 0% leaves the image unchanged."},
    &HdrSettings::autoWhiteBalancePercent,
    {kMinimumColorPercent, kMaximumColorPercent, "%.0f%%", 1.0, Publish::whileDragging}};

constexpr std::array kLightControls{
    ImageControl{{"light-temperature", "Light Temperature",
        "The light to correct for. Higher values warm the image, lower values cool it. 6500 K leaves "
        "it unchanged."},
        &HdrSettings::lightTemperatureKelvin,
        {kMinimumLightTemperatureKelvin, kMaximumLightTemperatureKelvin, "%.0f K", 1.0,
            Publish::whileDragging}},
    ImageControl{{"light-tint", "Light Tint",
        "The tint to correct for. Positive values make the image more magenta, negative values "
        "greener. 0 leaves it unchanged."},
        &HdrSettings::lightTint, kSignedAdjustment}};

struct LightSource
{
    const char* key;
    const char* label;
    double temperatureKelvin;
    double tint;
};

// From warm to cool: CIE A, F2 at the settings that leave it neutral, D55, D65 and D75.
constexpr std::array kLightSources{LightSource{"tungsten", "Tungsten", 2856.0, 0.0},
    LightSource{"fluorescent", "Fluorescent", 4220.0, 4.0},
    LightSource{"sunlight", "Sunlight", 5500.0, 0.0},
    LightSource{"daylight", "Daylight", kDefaultLightTemperatureKelvin, 0.0},
    LightSource{"shade", "Shade", 7500.0, 0.0}};

constexpr SliderRange kColorPercent{
    kMinimumColorPercent, kMaximumColorPercent, "%.0f%%", 1.0, Publish::whileDragging};
constexpr SliderRange kHueDegrees{0.0, kMaximumHueDegrees, "%.0f deg", 1.0, Publish::whileDragging};

constexpr std::array<ChoiceEntry<SaturationMethod>, 2> kSaturationMethods{{
    {SaturationMethod::luminance, "luminance", "Luminance"},
    {SaturationMethod::perceptual, "perceptual", "Perceptual"}}};

constexpr std::array kSaturationControls{
    ImageControl{{"saturation", "Saturation", "Color intensity. Method sets what stays the same."},
        &HdrSettings::saturationPercent, kSaturationRange},
    ImageControl{{"color-boost", "Color Boost",
        "Raises the intensity of dull colors most. Fully saturated colors stay the same."},
        &HdrSettings::colorBoostPercent, kColorPercent},
    ImageControl{{"highlight-saturation", "Highlight Saturation",
        "Color intensity of bright scene detail."},
        &HdrSettings::highlightSaturationPercent, kSaturationRange},
    ImageControl{{"shadow-saturation", "Shadow Saturation",
        "Color intensity of dark scene detail."},
        &HdrSettings::shadowSaturationPercent, kSaturationRange},
    ImageControl{{"film-saturation", "Film Saturation",
        "How much added saturation also darkens a color, as film dye does. 0% follows Method "
        "alone."},
        &HdrSettings::filmSaturationPercent, kColorPercent},
    ImageControl{{"neon-colors", "Neon Colors",
        "Turns colors brighter than white toward yellow, cyan or magenta and dims them slightly, "
        "so they keep their color longer. 0% leaves them unchanged."},
        &HdrSettings::neonColorsPercent, kColorPercent}};

constexpr ImageControl kDensity{{"density", "Density",
    "Deepens and darkens saturated colors, as film dye does. Grays stay the same."},
    &HdrSettings::densityPercent, kColorPercent};
constexpr ImageControl kDensityRange{{"density-range", "Density Range",
    "Where Density applies: negative values the darks, positive values the brights, "
    "0 everywhere."},
    &HdrSettings::densityRange, kSignedAdjustment};

constexpr SliderRange kAutoExposurePlaces{
    0.0, kMaximumAutoExposurePlacesPercent, "%.0f%%", 1.0, Publish::whileDragging};

constexpr std::array kAutoExposureControls{
    ImageControl{{"auto-exposure-dark-places", "Dark Places",
        "How much auto exposure brightens dark places, as eyes get used to the dark. 0% leaves them dark. 100% is "
        "the game's own."},
        &HdrSettings::autoExposureDarkPlacesPercent, kAutoExposurePlaces},
    ImageControl{{"auto-exposure-bright-places", "Bright Places",
        "How much auto exposure dims bright places and views, such as the sky. 0% leaves them bright. 100% is the "
        "game's own."},
        &HdrSettings::autoExposureBrightPlacesPercent, kAutoExposurePlaces},
    ImageControl{{"auto-exposure-speed", "Speed",
        "How fast auto exposure follows a change of light. 100% is the game's own."},
        &HdrSettings::autoExposureSpeedPercent,
        {kMinimumAutoExposureSpeedPercent, kMaximumAutoExposureSpeedPercent, "%.0f%%", 1.0,
            Publish::whileDragging}}};

constexpr std::array kBloomControls{
    ImageControl{{"bloom", "Bloom Strength", "Strength of the game's bloom. 0% removes it."},
        &HdrSettings::bloomStrengthPercent,
        {kMinimumBloomStrengthPercent, kMaximumBloomStrengthPercent, "%.0f%%", 1.0,
            Publish::whileDragging}},
    ImageControl{{"bloom-threshold", "Bloom Threshold",
        "How bright light must be to glow. Higher values leave only the brightest lights, such as neon and fire. "
        "Lower values let more of the picture glow. 100% is the game's own."},
        &HdrSettings::bloomThresholdPercent,
        {0.0, kMaximumBloomThresholdPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    ImageControl{{"bloom-saturation", "Bloom Saturation", "Color intensity of the glow. 0% makes it white."},
        &HdrSettings::bloomSaturationPercent,
        {0.0, kMaximumBloomSaturationPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    ImageControl{{"soft-glow", "Soft Glow",
        "Spreads part of the bloom wide and soft, in the light's own color, the same at every resolution. "
        "0% keeps the game's bloom."},
        &HdrSettings::softGlowPercent, {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging}},
    ImageControl{{"soft-glow-size", "Soft Glow Size",
        "How far Soft Glow spreads. 200% is twice as wide as 100%."},
        &HdrSettings::softGlowSizePercent,
        {kMinimumSoftGlowSizePercent, kMaximumSoftGlowSizePercent, "%.0f%%", 1.0, Publish::whileDragging}}};

constexpr ImageControl kDistanceBlurControl{{"distance-blur", "Distance Blur Strength",
    "Strength of the game's distance blur, also behind the Pip-Boy. 0% removes it."},
    &HdrSettings::distanceBlurStrengthPercent,
    {kMinimumDistanceBlurStrengthPercent, kMaximumDistanceBlurStrengthPercent, "%.0f%%", 1.0,
        Publish::whileDragging}};

constexpr ImageControl kHalationAmountControl{{"halation-amount", "Halation Amount",
    "Strength of the glow. 100% is the film's own."},
    &HdrSettings::halationAmountPercent,
    {0.0, kMaximumHalationAmountPercent, "%.0f%%", 1.0, Publish::whileDragging}};

constexpr auto kFilmGrainText = "Adds color film's grain to the scene. spektrafilm uses its own film; the other "
    "tone mappers use Kodak Portra 400.";
constexpr auto kSdrFilmGrainText = "Adds color film's grain to the scene. spektrafilm uses its own film; the other "
    "tone mappers use Kodak Portra 400. No grain while Upscaling Custom both upscales and generates frames.";
constexpr std::array kFilmGrainControls{
    ImageControl{{"film-grain-amount", "Grain Amount", "Strength of the grain. 100% is the film's own."},
        &HdrSettings::filmGrainAmountPercent,
        {0.0, kMaximumFilmGrainAmountPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    ImageControl{{"film-grain-size", "Grain Size", "How coarse the grain is. 100% is the film's own."},
        &HdrSettings::filmGrainSizePercent,
        {kMinimumFilmGrainSizePercent, kMaximumFilmGrainSizePercent, "%.0f%%"}},
    ImageControl{{"film-grain-color", "Grain Color",
        "Color intensity of the grain. 100% is the film's own, and 0% makes it gray."},
        &HdrSettings::filmGrainColorPercent, {0.0, kMaximumFilmGrainColorPercent, "%.0f%%"}}};

constexpr SliderRange kGradePercent{kMinimumVanillaColorGradingPercent,
    kMaximumVanillaColorGradingPercent, "%.0f%%", 1.0, Publish::whileDragging};

constexpr std::array kGradeMasterControls{
    ImageControl{{"grade-luminance", "Grade Luminance",
        "How much the game's grade changes brightness. "
        "0% keeps the original scene brightness."},
        &HdrSettings::vanillaColorGradingLuminancePercent, kGradePercent},
    ImageControl{{"grade-color", "Grade Color",
        "How much the game's grade changes hue and saturation. "
        "0% keeps the original scene colors."},
        &HdrSettings::vanillaColorGradingColorPercent, kGradePercent}};

constexpr std::array kFallbackGradeControls{
    ImageControl{{"fallback-grade-luminance", "Fallback Grade Luminance",
        "The share of Grade Luminance kept in scenes Weather Response does not cover."},
        &HdrSettings::fallbackGradeLuminancePercent,
        {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent, "%.0f%%"}},
    ImageControl{{"fallback-grade-color", "Fallback Grade Color",
        "The share of Grade Color kept in scenes Weather Response does not cover."},
        &HdrSettings::fallbackGradeColorPercent,
        {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent, "%.0f%%"}}};

dmui::SettingDescriptor& AddImageControl(SettingsPageBuilder& page, const ImageControl& control)
{
    return page.Number(control.text, control.range,
        [value = control.value](HdrSettings& settings) -> double& { return settings.*value; });
}

template <std::size_t Count>
void AddImageControls(SettingsPageBuilder& page, const std::array<ImageControl, Count>& controls)
{
    for (const auto& control : controls) (void)AddImageControl(page, control);
}

// The light the two sliders are at. Its key is the one of kLightSources that both match, or empty.
[[nodiscard]] LightSource LightInUse(const HdrSettings& settings)
{
    const LightSource custom{"", "", settings.lightTemperatureKelvin, settings.lightTint};
    const auto found = std::ranges::find_if(kLightSources, [&custom](const LightSource& light) {
        return light.temperatureKelvin == custom.temperatureKelvin && light.tint == custom.tint;
    });
    return found == kLightSources.end() ? custom : *found;
}

// Light Source stores nothing: a choice sets the two sliders, and Revert restores them
// through their own rows.
void AddLightSource(SettingsPageBuilder& page)
{
    dmui::ChoiceSettingControl control{.options = {}, .unmatchedLabel = "Custom"};
    for (const auto& light : kLightSources) control.options.push_back({light.key, light.label});
    // On a scene's page its Reset returns to the light of the level above, which may have no key of its own.
    auto reset = LightInUse(page.Defaults());
    if (std::string_view{reset.key}.empty()) reset.key = "followed";
    const auto key = [reset] {
        const auto light = LightInUse(Draft());
        const bool atReset = light.temperatureKelvin == reset.temperatureKelvin && light.tint == reset.tint;
        return std::string{atReset ? reset.key : light.key};
    };
    dmui::SettingDescriptor setting{.id = "light-source", .label = "Light Source",
        .description = "Sets Light Temperature and Light Tint for a common light.",
        .control = std::move(control), .defaultValue = std::string{reset.key}};
    setting.binding = dmui::BindSetting(key, [key, reset](std::string selected) {
        const auto found = std::ranges::find(kLightSources, selected, &LightSource::key);
        const auto& light = found == kLightSources.end() ? reset : *found;
        Draft().lightTemperatureKelvin = light.temperatureKelvin;
        Draft().lightTint = light.tint;
        return key();
    });
    setting.isModified = [key, reset] { return key() != reset.key; };
    setting.isDirty = [] {
        const auto& frame = CurrentSettingsFrame();
        return frame.draft->lightTemperatureKelvin != frame.session->lightTemperatureKelvin ||
            frame.draft->lightTint != frame.session->lightTint;
    };
    setting.onEdit = PublishOnRelease;
    (void)page.Custom(std::move(setting), {});
}

// The Fallback Grade counts only while Weather Response is on, so its rows stay
// visible but disabled while it is off.
[[nodiscard]] bool FallbackGradeApplies() noexcept
{
    return EffectiveWeatherGradeResponse(Draft()).enabled;
}

[[nodiscard]] std::optional<dmui::FieldFeedback> FallbackGradeFeedback()
{
    if (FallbackGradeApplies()) return std::nullopt;
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo,
        "Applies only while Weather Response is on."};
}

// spektrafilm's Grade Share scales Grade Luminance and Grade Color; the rows keep
// their saved values.
[[nodiscard]] std::optional<dmui::FieldFeedback> GradeShareFeedback()
{
    if (GradeShare(Draft()) == 1.0) return std::nullopt;
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo,
        "Scaled by Grade Share on the Global Tone Mapping page."};
}

void AddGradeStrengths(SettingsPageBuilder& page)
{
    page.Group("master", "Master", "faders");
    for (const auto& control : kGradeMasterControls)
        AddImageControl(page, control).resolveFeedback = GradeShareFeedback;
    page.Group("fallback-grade", "Fallback Grade", "swap", false);
    for (const auto& control : kFallbackGradeControls)
    {
        auto& row = AddImageControl(page, control);
        row.isEnabled = FallbackGradeApplies;
        row.resolveFeedback = FallbackGradeFeedback;
    }
}

constexpr std::array<ChoiceEntry<ColorGradingMethod>, 2> kGradingMethods{{
    {ColorGradingMethod::rgbRatio, "rgb-ratio", "RGB Ratio"},
    {ColorGradingMethod::affine, "affine", "Affine"}}};
constexpr std::array<ChoiceEntry<ColorGradingCurve>, 2> kGradingCurves{{
    {ColorGradingCurve::gamma22, "gamma22", "Gamma 2.2"},
    {ColorGradingCurve::srgb, "srgb", "sRGB"}}};

// Hosted HDR grades with RGB Ratio only, so the method row stays visible but disabled.
[[nodiscard]] bool OwnsGradingMethod() noexcept { return !CurrentSettingsFrame().view->hostedHdr; }

[[nodiscard]] std::optional<dmui::FieldFeedback> GradingMethodFeedback()
{
    const auto& view = *CurrentSettingsFrame().view;
    if (view.hostedHdr)
        return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo,
            "Hosted Presentation uses RGB Ratio."};
    if (view.activeSettings.colorGradingMethod != ColorGradingMethod::affine ||
        view.affineStatus.text == nullptr)
        return std::nullopt;
    const auto& affine = view.affineStatus;
    return dmui::FieldFeedback{FeedbackSeverity(affine.severity), affine.text};
}

// Both lift the game's SDR LUTs into HDR, so SDR has neither.
void AddHdrConversion(SettingsPageBuilder& page)
{
    page.Group("hdr-conversion", "HDR Conversion", "arrows-out");
    auto& method = page.Choice<ColorGradingMethod>({"grading-method", "Grading Method",
        "How the game's LUT applies to HDR colors. RGB Ratio reads it at each color's own hue "
        "and saturation; Affine reads it as the game does for closer vanilla tints, at a higher "
        "GPU cost."},
        [](HdrSettings& settings) -> ColorGradingMethod& { return settings.colorGradingMethod; },
        std::span<const ChoiceEntry<ColorGradingMethod>>{kGradingMethods});
    method.resolveFeedback = GradingMethodFeedback;
    method.isEnabled = OwnsGradingMethod;
    (void)page.Choice<ColorGradingCurve>({"grading-curve", "Grading Curve",
        "How the game's LUT colors are read. Gamma 2.2 keeps deeper shadows; sRGB lifts them."},
        [](HdrSettings& settings) -> ColorGradingCurve& { return settings.colorGradingCurve; },
        std::span<const ChoiceEntry<ColorGradingCurve>>{kGradingCurves});
}

// One number column of a settings table: its id suffix, header, its cells'
// description, the member it edits, its slider and its drag speed.
template <class Row>
struct TableColumn
{
    const char* suffix;
    const char* label;
    const char* description;
    double Row::* value;
    SliderRange range;
    float dragSpeed;
};

// Rows that share one set of number columns, with a Reset per row, at the top of a section.
template <class Row, std::size_t Rows, std::size_t Columns>
struct SettingsTable
{
    const char* section;
    const char* label;
    const char* tableId;
    const char* rowHeader;
    const char* note;
    std::array<const char*, Rows> rowIds;
    std::array<const char*, Rows> rowNames;
    std::array<TableColumn<Row>, Columns> columns;
    std::array<Row, Rows>& (*rows)(HdrSettings&);
    // The hue in degrees that a row is about, shown beside its name; null where the names say enough.
    double (*hue)(const Row& row, std::size_t index){};
};

constexpr SettingsTable<PerHueRegionSettings, kPerHueRegionCount, 3> kHueTable{
    "hues", "Hues", "per-hue-table", "Color",
    "Hue shifts by degrees. Hue 0, Saturation 100% and Brightness 0 leave a color unchanged.",
    {"red", "orange", "yellow", "green", "cyan", "blue", "magenta"},
    {"Red", "Orange", "Yellow", "Green", "Cyan", "Blue", "Magenta"},
    {{{"hue", "Hue", "Shifts this color's hue in degrees. 0 leaves it unchanged.",
          &PerHueRegionSettings::hueDegrees,
          {-10.0, 10.0, "%+.2f deg", 1.0, Publish::whileDragging}, 0.1F},
        {"saturation", "Saturation", "This color's saturation. 100% leaves it unchanged.",
            &PerHueRegionSettings::saturationPercent,
            {50.0, 150.0, "%.0f%%", 1.0, Publish::whileDragging}, 0.1F},
        {"brightness", "Brightness",
            "This color's brightness. Saturated colors change most, and gray stays unchanged.",
            &PerHueRegionSettings::brightness,
            {-100.0, 100.0, "%+.0f", 1.0, Publish::whileDragging}, 0.1F}}},
    [](HdrSettings& settings) -> std::array<PerHueRegionSettings, kPerHueRegionCount>& {
        return settings.perHue.regions;
    },
    [](const PerHueRegionSettings&, std::size_t index) {
        constexpr std::array<double, kPerHueRegionCount> hues{0.0, 30.0, 60.0, 120.0, 180.0, 240.0, 300.0};
        return hues[index];
    }};

constexpr SettingsTable<ColorBalanceChannelSettings, kColorBalanceChannelCount, 3>
    kColorBalanceTable{"color-balance", "Color Balance", "color-balance-table", "Channel",
        "Offset adds to a channel, Power curves it and Slope multiplies it. Offset 0, "
        "Power 1 and Slope 1 leave it unchanged.",
        {"red", "green", "blue"}, {"Red", "Green", "Blue"},
        {{{"offset", "Offset", "Adds to this channel. 0 leaves it unchanged.",
              &ColorBalanceChannelSettings::offset,
              {kMinimumColorBalanceOffset, kMaximumColorBalanceOffset, "%+.3f", 1.0,
                  Publish::whileDragging}, 0.0005F},
            {"power", "Power", "Curves this channel. 1 leaves it unchanged.",
                &ColorBalanceChannelSettings::power,
                {kMinimumColorBalanceScale, kMaximumColorBalanceScale, "%.2f", 1.0,
                    Publish::whileDragging}, 0.005F},
            {"slope", "Slope", "Multiplies this channel. 1 leaves it unchanged.",
                &ColorBalanceChannelSettings::slope,
                {kMinimumColorBalanceScale, kMaximumColorBalanceScale, "%.2f", 1.0,
                    Publish::whileDragging}, 0.005F}}},
        [](HdrSettings& settings)
            -> std::array<ColorBalanceChannelSettings, kColorBalanceChannelCount>& {
            return settings.colorBalance;
        }};

constexpr SettingsTable<SplitToneTintSettings, kSplitToneTintCount, 3> kSplitToneTable{
    "split-tone", "Split Tone", "split-tone-table", "Tone",
    "Strength 0% removes a tint. Range moves where it fades out: positive values reach further.",
    {"split-tone-shadows", "split-tone-midtones", "split-tone-highlights"},
    {"Shadows", "Midtones", "Highlights"},
    {{{"hue", "Hue", "Hue of this tint.", &SplitToneTintSettings::hueDegrees, kHueDegrees, 1.0F},
        {"strength", "Strength", "Strength of this tint. 0% removes it.",
            &SplitToneTintSettings::strengthPercent, kColorPercent, 0.5F},
        {"range", "Range", "Where this tint fades out. Positive values reach further.",
            &SplitToneTintSettings::rangeEv,
            {kMinimumSplitToneRangeEv, kMaximumSplitToneRangeEv, "%+.1f EV", 1.0,
                Publish::whileDragging}, 0.02F}}},
    [](HdrSettings& settings) -> std::array<SplitToneTintSettings, kSplitToneTintCount>& {
        return settings.splitTone.tints;
    },
    [](const SplitToneTintSettings& tint, std::size_t) { return tint.hueDegrees; }};

[[nodiscard]] bool PerHueEnabled() noexcept { return Draft().perHue.enabled; }

struct PerHueControl
{
    FieldText text;
    double PerHueSettings::* value;
    SliderRange range;
};

constexpr SliderRange kPerHueMask{
    kMinimumPerHueMask, kMaximumPerHueMask, "%+.0f", 1.0, Publish::whileDragging};

constexpr std::array kPerHueSelectionControls{
    PerHueControl{{"per-hue-hue-range", "Hue Range",
        "How far each color's adjustment reaches into neighboring hues."},
        &PerHueSettings::hueRangePercent,
        {kMinimumPerHueHueRangePercent, kMaximumPerHueHueRangePercent, "%.0f%%", 1.0,
            Publish::whileDragging}},
    PerHueControl{{"per-hue-saturation-mask", "Saturation Mask",
        "Where the adjustments apply: negative values dull colors, positive values "
        "saturated colors, 0 everywhere."},
        &PerHueSettings::saturationMask, kPerHueMask},
    PerHueControl{{"per-hue-value-mask", "Value Mask",
        "Where the adjustments apply: negative values the darks, positive values the "
        "brights, 0 everywhere."},
        &PerHueSettings::valueMask, kPerHueMask}};

void AddPerHueSelection(SettingsPageBuilder& page)
{
    page.Group("selection", "Selection", "circle-dashed");
    for (const auto& control : kPerHueSelectionControls)
        page.Number(control.text, control.range,
            [value = control.value](HdrSettings& settings) -> double& {
                return settings.perHue.*value;
            }).isEnabled = PerHueEnabled;
}

// The HSV color of a hue at full strength, which Split Tone's tints start from.
[[nodiscard]] dmui::ui::Vec4 HueColor(double degrees) noexcept
{
    const auto channel = [sextant = degrees / 60.0](double offset) {
        const auto place = std::fmod(offset + sextant, 6.0);
        return static_cast<float>(1.0 - std::clamp(std::min(place, 4.0 - place), 0.0, 1.0));
    };
    return {channel(5.0), channel(3.0), channel(1.0), 1.0F};
}

// A row's name on the line of its numbers, with a square in its hue at the end of the cell.
void DrawRowName(const char* name, const double* hue) noexcept
{
    namespace ui = dmui::ui;
    const auto corner = ui::GetCursorScreenPos();
    const auto height = ui::GetFrameHeight();
    if (hue != nullptr)
    {
        const auto size = ui::GetFontSize() * 0.6F;
        const auto right = corner.x + ui::GetContentRegionAvail().x;
        const auto top = corner.y + (height - size) * 0.5F;
        ui::WindowDrawList().AddRectFilled(
            {right - size, top}, {right, top + size}, ui::GetColorU32(HueColor(*hue)), size * 0.2F);
    }
    ui::SetCursorScreenPos({corner.x, corner.y + (height - ui::CalcTextSize(name).y) * 0.5F});
    ui::TextUnformatted(name);
}

template <class Row, std::size_t Rows, std::size_t Columns>
void DrawTableRow(const SettingsTable<Row, Rows, Columns>& table, std::size_t index,
    Row& row, const Row& defaults) noexcept
{
    namespace ui = dmui::ui;
    ui::PushID(static_cast<std::int32_t>(index));
    ui::TableNextRow();
    (void)ui::TableNextColumn();
    const auto hue = table.hue != nullptr ? table.hue(row, index) : 0.0;
    DrawRowName(table.rowNames[index], table.hue != nullptr ? &hue : nullptr);
    for (const auto& column : table.columns)
    {
        (void)ui::TableNextColumn();
        ui::SetNextItemWidth(-1.0F);
        const auto& range = column.range;
        auto& value = row.*column.value;
        ui::PushID(column.suffix);
        const bool changed = ui::DragScalar("##value", &value, column.dragSpeed,
            &range.minimum, &range.maximum, range.format, ui::SliderFlags::kAlwaysClamp);
        const bool released = ui::IsItemDeactivatedAfterEdit();
        if (changed || released) PublishWhileDragging({value, changed, released});
        ui::PopID();
    }
    (void)ui::TableNextColumn();
    const auto enabled = row != defaults;
    if (DrawResetButton(ui::GetCursorScreenPos(), enabled, ResetTooltip("row", enabled).data()))
    {
        row = defaults;
        RequestSettingsCommit();
    }
    ui::PopID();
}

// The table's column headers and one row each.
template <class Row, std::size_t Rows, std::size_t Columns>
void DrawTableRows(const SettingsTable<Row, Rows, Columns>& table,
    std::array<Row, Rows>& rows, const std::array<Row, Rows>& defaults) noexcept
{
    namespace ui = dmui::ui;
    using ui::TableColumnFlags;
    // Padded at its outer edges like the host's settings tables, so each row's
    // Reset lines up with the Resets of the page's other rows.
    constexpr auto flags = ui::TableFlags::kRowBg | ui::TableFlags::kBordersInnerH |
        ui::TableFlags::kSizingStretchProp | ui::TableFlags::kPadOuterX;
    if (!ui::BeginTable(table.tableId, static_cast<int>(Columns + 2), flags)) return;
    ui::TableSetupColumn(table.rowHeader, TableColumnFlags::kWidthFixed, ui::GetFontSize() * 5.0F);
    for (const auto& column : table.columns)
        ui::TableSetupColumn(column.label, TableColumnFlags::kWidthStretch, 1.0F);
    ui::TableSetupColumn("##reset", TableColumnFlags::kWidthFixed, ResetButtonWidth());
    ui::TableHeadersRow();
    for (std::size_t index = 0; index < Rows; ++index) DrawTableRow(table, index, rows[index], defaults[index]);
    ui::EndTable();
}

// Every row in one table, so the rows compare at a glance.
template <class Row, std::size_t Rows, std::size_t Columns>
void DrawSettingsTable(const SettingsTable<Row, Rows, Columns>& table,
    const std::array<Row, Rows>& defaults, bool enabled) noexcept
{
    (void)dmui::DrawStyledText(*CurrentSettingsFrame().client, table.note,
        {.tone = dmui::TextTone::kMuted, .wrapped = true});
    const dmui::DisabledScope off{!enabled};
    DrawTableRows(table, table.rows(Draft()), defaults);
}

// Starts the table's section, with a setting per cell; the table edits them while enabled.
template <class Row, std::size_t Rows, std::size_t Columns>
void AddSettingsTable(SettingsPageBuilder& page, const SettingsTable<Row, Rows, Columns>& table,
    const char* icon, bool (*enabled)() noexcept = [] () noexcept { return true; })
{
    page.Group(table.section, table.label, icon);
    for (std::size_t row = 0; row < Rows; ++row)
        for (const auto& column : table.columns)
        {
            std::array<char, 32> id{};
            std::snprintf(id.data(), id.size(), "%s-%s", table.rowIds[row], column.suffix);
            const auto label = std::string{table.rowNames[row]} + " " + column.label;
            (void)page.Number({id.data(), label.c_str(), column.description}, column.range,
                [row, value = column.value, rows = table.rows](HdrSettings& settings) -> double& {
                    return rows(settings)[row].*value;
                });
        }
    auto defaults = page.Defaults();
    page.Table(Rows, [&table, rows = table.rows(defaults), enabled] {
        DrawSettingsTable(table, rows, enabled());
    });
}

// Only a switch disables other rows. A slider never does, so the rows that shape
// Density and Split Tone stay enabled at 0% and can be set before it moves.
void AddDensity(SettingsPageBuilder& page)
{
    page.Group("density", "Density", "drop-half");
    (void)AddImageControl(page, kDensity);
    (void)AddImageControl(page, kDensityRange);
    (void)page.Toggle({"density-preserve-luminance", "Preserve Luminance",
        "Keeps each color's luminance, so Density deepens colors without darkening them."},
        [](HdrSettings& settings) -> bool& { return settings.densityPreserveLuminance; });
}

void AddSplitTone(SettingsPageBuilder& page)
{
    AddSettingsTable(page, kSplitToneTable, "circle-half-tilt");
    page.AlsoCalled("split-tone", "split toning, color toning, color wheels");
    (void)page.Number({"split-tone-amount", "Amount",
        "Strength of all three tints. Negative values swap the shadow and highlight tints. 0% "
        "removes them."},
        {kMinimumImageAdjustment, kMaximumImageAdjustment, "%.0f%%", 1.0, Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.splitTone.amountPercent; });
    (void)page.Number({"split-tone-balance", "Balance",
        "Where the shadow tint gives way to the highlight tint. Higher values tint more "
        "of the image as shadows."},
        kSignedAdjustment,
        [](HdrSettings& settings) -> double& { return settings.splitTone.balance; });
    (void)page.Number({"split-tone-smoothness", "Smoothness",
        "How gradually the shadow tint gives way to the highlight tint."},
        kColorPercent,
        [](HdrSettings& settings) -> double& { return settings.splitTone.smoothnessPercent; });
    (void)page.Toggle({"split-tone-colorize", "Colorize",
        "Moves every color toward the tint and keeps its luminance. When off, the tints multiply "
        "the image."},
        [](HdrSettings& settings) -> bool& { return settings.splitTone.colorize; });
    // Colorize keeps luminance by itself.
    page.Toggle({"split-tone-preserve-luminance", "Preserve Luminance",
        "Keeps each color's luminance, so the tints change only hue and saturation."},
        [](HdrSettings& settings) -> bool& { return settings.splitTone.preserveLuminance; })
        .isEnabled = [] { return !Draft().splitTone.colorize; };
}

[[nodiscard]] bool HalationEnabled() noexcept { return Draft().halation; }

void AddHalation(SettingsPageBuilder& page)
{
    page.Group("halation", "Halation", "sun-dim");
    (void)page.Toggle({"halation", "Halation",
        "Adds the red glow that film gives bright lights. spektrafilm uses its own film; the other "
        "tone mappers use Kodak Portra 400."},
        [](HdrSettings& settings) -> bool& { return settings.halation; });
    AddImageControl(page, kHalationAmountControl).isEnabled = HalationEnabled;
    page.Toggle({"remove-anti-halation-layer", "Remove Anti-Halation Layer",
        "Removes the film layer that holds the glow back, so bright lights glow strongly in orange."},
        [](HdrSettings& settings) -> bool& { return settings.antiHalationLayerRemoved; })
        .isEnabled = HalationEnabled;
}

[[nodiscard]] std::optional<dmui::FieldFeedback> AutoWhiteBalanceFeedback()
{
    const auto& status = CurrentSettingsFrame().view->sceneLightStatus;
    if (Draft().autoWhiteBalancePercent <= 0.0 || status.text == nullptr) return std::nullopt;
    // The status itself is for the Lighting page and names the settings there.
    return dmui::FieldFeedback{FeedbackSeverity(status.severity),
        "Isotope did not find the game's light in this picture, so Auto White Balance has no effect."};
}

[[nodiscard]] std::optional<dmui::FieldFeedback> SteadyExposureFeedback()
{
    const auto& status = CurrentSettingsFrame().view->steadyExposureStatus;
    // The status is of the scene in the picture, which can have it on where this one has it off.
    if (!Draft().steadyExposure || status.text == nullptr) return std::nullopt;
    return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
}

// Hosted HDR's temporal AA is the host's and would average the LUT pass's grain away.
[[nodiscard]] std::optional<dmui::FieldFeedback> FilmGrainFeedback()
{
    if (!CurrentSettingsFrame().view->hostedHdr) return std::nullopt;
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo,
        "TAA removes the grain. DLSS, FSR and Native AA in Community Shaders keep it."};
}

}  // namespace

void BuildLuminancePage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("exposure-contrast", "Exposure & Contrast", "circle-half");
    AddImageControls(page, kExposureContrastControls);
    // Enabled at Contrast 0 too: a slider disables no other row.
    (void)page.Toggle({"contrast-preserve-color", "Preserve Color",
        "Keeps each color's hue and saturation, so Contrast changes only brightness."},
        [](HdrSettings& settings) -> bool& { return settings.contrastPreserveColor; });
    AddImageControls(page, kRangeContrastControls);
    page.Group("highlights-shadows", "Highlights & Shadows", "subtract");
    AddImageControls(page, kHighlightsShadowsControls);
}

void BuildColorsPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("white-balance", "White Balance", "lightbulb");
    AddImageControls(page, kWhiteBalanceControls);
    AddImageControl(page, kAutoWhiteBalance).resolveFeedback = AutoWhiteBalanceFeedback;
    AddLightSource(page);
    AddImageControls(page, kLightControls);
    page.Group("saturation", "Saturation", "drop-half-bottom");
    (void)page.Choice<SaturationMethod>({"saturation-method", "Method",
        "What Saturation, Color Boost, Highlight Saturation and Shadow Saturation keep: "
        "Luminance keeps each color's luminance; Perceptual keeps its perceived lightness "
        "and hue."},
        [](HdrSettings& settings) -> SaturationMethod& { return settings.saturationMethod; },
        std::span<const ChoiceEntry<SaturationMethod>>{kSaturationMethods});
    AddImageControls(page, kSaturationControls);
    page.AlsoCalled("color-boost", "vibrance");
    AddSplitTone(page);
    AddDensity(page);
    AddSettingsTable(page, kColorBalanceTable, "intersect-three");
    page.AlsoCalled("color-balance", "lift, gamma, gain, color wheels");
    // The row Colorize disables skips the host's Reset all, so reset it here.
    page.AlsoOnReset([preserve = page.Defaults().splitTone.preserveLuminance] {
        Draft().splitTone.preserveLuminance = preserve;
    });
}

void BuildEffectsPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("auto-exposure", "Auto Exposure", "aperture");
    page.AlsoCalled("auto-exposure", "eye adaptation");
    AddImageControls(page, kAutoExposureControls);
    page.Toggle({"steady-exposure", "Steady Exposure",
        "Lamps, windows and flashes darken the rest of the picture less. Off is the game's own."},
        [](HdrSettings& settings) -> bool& { return settings.steadyExposure; })
        .resolveFeedback = SteadyExposureFeedback;
    page.Group("bloom", "Bloom", "sparkle");
    AddImageControls(page, kBloomControls);
    page.AlsoCalled("bloom", "glare");
    page.Group("distance-blur", "Distance Blur", "mountains");
    AddImageControl(page, kDistanceBlurControl);
    page.AlsoCalled("distance-blur", "depth of field, DOF");
    page.Group("film-grain", "Film Grain", "film-strip");
    page.Toggle({"film-grain", "Film Grain", page.Sdr() ? kSdrFilmGrainText : kFilmGrainText},
        [](HdrSettings& settings) -> bool& { return settings.filmGrain; })
        .resolveFeedback = FilmGrainFeedback;
    for (const auto& control : kFilmGrainControls)
        AddImageControl(page, control).isEnabled = [] { return Draft().filmGrain; };
    AddHalation(page);
    // Disabled rows skip the host's Reset all, so reset them here.
    page.AlsoOnReset([defaults = page.Defaults()] {
        Draft().halationAmountPercent = defaults.halationAmountPercent;
        Draft().antiHalationLayerRemoved = defaults.antiHalationLayerRemoved;
        for (const auto& control : kFilmGrainControls) Draft().*control.value = defaults.*control.value;
    });
}

void BuildGradePage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    AddGradeStrengths(page);
    if (!page.Sdr()) AddHdrConversion(page);
    // Rows disabled while Weather Response is off or Hosted Presentation is on skip
    // the host's Reset all, so reset them here.
    page.AlsoOnReset([luminance = page.Defaults().fallbackGradeLuminancePercent,
                         color = page.Defaults().fallbackGradeColorPercent,
                         method = page.Defaults().colorGradingMethod, hdr = !page.Sdr()] {
        Draft().fallbackGradeLuminancePercent = luminance;
        Draft().fallbackGradeColorPercent = color;
        if (hdr) Draft().colorGradingMethod = method;
    });
}

void BuildPerHuePage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("master", "Master", "faders");
    (void)page.Toggle({"per-hue-enabled", "Enabled", "Applies the per-hue adjustments below."},
        [](HdrSettings& settings) -> bool& { return settings.perHue.enabled; });
    page.Number({"per-hue-strength", "Strength",
        "Strength of all per-hue adjustments. 0% removes them."},
        {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.perHue.strengthPercent; })
        .isEnabled = PerHueEnabled;
    AddPerHueSelection(page);
    AddSettingsTable(page, kHueTable, "eyedropper-sample", PerHueEnabled);
    for (const auto* group : {"master", "hues"})
        page.AlsoCalled(group, "HSL, HSV, color mixer, color equalizer");
    // Rows disabled while Per Hue is off skip the host's Reset all, so reset them here.
    page.AlsoOnReset([defaults = page.Defaults().perHue] {
        Draft().perHue = defaults;
    });
}

}  // namespace fo4hdr
