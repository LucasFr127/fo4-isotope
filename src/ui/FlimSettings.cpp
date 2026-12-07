// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <cstdio>
#include <span>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

[[nodiscard]] FlimParameters& LookSettings(HdrSettings& settings, FlimLook look) noexcept
{
    return FlimLookParameters(settings.toneMapperParameters, look);
}

[[nodiscard]] bool LookSelected(FlimLook look) noexcept
{
    const auto& draft = Draft();
    return draft.productionAlgorithm == ProductionToneMapperAlgorithm::flim &&
        draft.toneMapperParameters.flimLook == look;
}

// One of flim's sliders. Each changes only shader constants, so it publishes while
// dragged.
struct FlimControl
{
    const char* suffix;
    const char* label;
    const char* description;
    double& (*value)(FlimParameters&) noexcept;
    SliderRange range;
};

constexpr SliderRange kPreExposureRange{0.0, kMaximumFlimPreExposureEv, "%.2f EV", 1.0, Publish::whileDragging};
constexpr SliderRange kFilterRange{0.0, 1.0, "%.3f", 1.0, Publish::whileDragging};
constexpr SliderRange kStrengthRange{0.0, kMaximumFlimFilterStrengthPercent, "%.0f%%", 1.0, Publish::whileDragging};
constexpr SliderRange kAttenuationRange{0.0, kMaximumFlimAttenuationPercent, "%.1f%%", 1.0, Publish::whileDragging};
constexpr SliderRange kRotationRange{
    -kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees, "%+.1f deg", 1.0, Publish::whileDragging};
constexpr SliderRange kMultiplierRange{
    kMinimumFlimMultiplier, kMaximumFlimMultiplier, "%.3f", 1.0, Publish::whileDragging};
constexpr SliderRange kBacklightRange{
    kMinimumFlimBacklight, kMaximumFlimBacklight, "%.3f", 1.0, Publish::whileDragging};
constexpr SliderRange kWeightRange{
    kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight, "%.2f", 1.0, Publish::whileDragging};
constexpr auto kFilterStrength = "Strength of the filter. 0% removes it.";

// The rows of the tone mapper's own settings group.
constexpr std::array<FlimControl, 3> kSettingsControls{{
    {"contrast", "Curve Contrast", "Slope of the curve around middle gray.",
        [](FlimParameters& p) noexcept -> double& { return p.curveContrast; },
        {kMinimumFlimCurveContrast, kMaximumFlimCurveContrast, "%+.2f", 1.0, Publish::whileDragging}},
    {"target-black", "Target Black", "Brightness of black, as a share of white.",
        [](FlimParameters& p) noexcept -> double& { return p.targetBlack; },
        {0.0, kMaximumFlimTargetBlack, "%.4f%%", 0.01, Publish::whileDragging}},
    {"midtone-saturation", "Midtone Saturation", "Color intensity of mid-tones. 100% leaves them unchanged.",
        [](FlimParameters& p) noexcept -> double& { return p.midtoneSaturationPercent; },
        {0.0, kMaximumFlimMidtoneSaturationPercent, "%.0f%%", 1.0, Publish::whileDragging}},
}};

constexpr std::array<FlimControl, 5> kPreFormationControls{{
    {"pre-exposure", "Exposure", "Exposure of the scene before the filter and the film.",
        [](FlimParameters& p) noexcept -> double& { return p.preExposureEv; }, kPreExposureRange},
    {"pre-filter-red", "Filter R",
        "Red transmission of the filter over the scene. Lower values tint shadows and mid-tones cyan.",
        [](FlimParameters& p) noexcept -> double& { return p.preFormationFilter[0]; }, kFilterRange},
    {"pre-filter-green", "Filter G",
        "Green transmission of the filter over the scene. Lower values tint shadows and mid-tones magenta.",
        [](FlimParameters& p) noexcept -> double& { return p.preFormationFilter[1]; }, kFilterRange},
    {"pre-filter-blue", "Filter B",
        "Blue transmission of the filter over the scene. Lower values tint shadows and mid-tones yellow.",
        [](FlimParameters& p) noexcept -> double& { return p.preFormationFilter[2]; }, kFilterRange},
    {"pre-filter-strength", "Filter Strength", kFilterStrength,
        [](FlimParameters& p) noexcept -> double& { return p.preFormationFilterStrengthPercent; }, kStrengthRange},
}};

constexpr std::array<FlimControl, 9> kExtendedGamutControls{{
    {"red-attenuation", "Red Attenuation",
        "Pulls the red primary toward white before the curve, so bright reds fade to white sooner.",
        [](FlimParameters& p) noexcept -> double& { return p.attenuationPercent[0]; }, kAttenuationRange},
    {"green-attenuation", "Green Attenuation",
        "Pulls the green primary toward white before the curve, so bright greens fade to white sooner.",
        [](FlimParameters& p) noexcept -> double& { return p.attenuationPercent[1]; }, kAttenuationRange},
    {"blue-attenuation", "Blue Attenuation",
        "Pulls the blue primary toward white before the curve, so bright blues fade to white sooner.",
        [](FlimParameters& p) noexcept -> double& { return p.attenuationPercent[2]; }, kAttenuationRange},
    {"red-rotation", "Red Rotation",
        "Turns the red primary's hue before the curve, so bright reds shift hue as they near white.",
        [](FlimParameters& p) noexcept -> double& { return p.rotationDegrees[0]; }, kRotationRange},
    {"green-rotation", "Green Rotation",
        "Turns the green primary's hue before the curve, so bright greens shift hue as they near white.",
        [](FlimParameters& p) noexcept -> double& { return p.rotationDegrees[1]; }, kRotationRange},
    {"blue-rotation", "Blue Rotation",
        "Turns the blue primary's hue before the curve, so bright blues shift hue as they near white.",
        [](FlimParameters& p) noexcept -> double& { return p.rotationDegrees[2]; }, kRotationRange},
    {"red-multiplier", "Red Multiplier",
        "Gain of the red primary in the extended gamut. Higher values tint the whole picture cyan.",
        [](FlimParameters& p) noexcept -> double& { return p.multiplier[0]; }, kMultiplierRange},
    {"green-multiplier", "Green Multiplier",
        "Gain of the green primary in the extended gamut. Higher values tint the whole picture magenta.",
        [](FlimParameters& p) noexcept -> double& { return p.multiplier[1]; }, kMultiplierRange},
    {"blue-multiplier", "Blue Multiplier",
        "Gain of the blue primary in the extended gamut. Higher values tint the whole picture yellow.",
        [](FlimParameters& p) noexcept -> double& { return p.multiplier[2]; }, kMultiplierRange},
}};

constexpr std::array<FlimControl, 2> kFilmControls{{
    {"film-exposure", "Exposure", "Exposure of the negative.",
        [](FlimParameters& p) noexcept -> double& { return p.filmExposureEv; },
        {kMinimumFlimFilmExposureEv, kMaximumFlimFilmExposureEv, "%.2f EV", 1.0, Publish::whileDragging}},
    {"film-density", "Density", "Maximum dye density of the negative.",
        [](FlimParameters& p) noexcept -> double& { return p.filmDensity; },
        {kMinimumFlimFilmDensity, kMaximumFlimFilmDensity, "%.2f", 1.0, Publish::whileDragging}},
}};

constexpr std::array<FlimControl, 5> kPrintControls{{
    {"print-exposure", "Exposure", "Exposure of the print. Higher values darken the print.",
        [](FlimParameters& p) noexcept -> double& { return p.printExposureEv; },
        {kMinimumFlimPrintExposureEv, kMaximumFlimPrintExposureEv, "%.2f EV", 1.0, Publish::whileDragging}},
    {"print-density", "Density",
        "Maximum dye density of the print. Higher values darken the print and raise its contrast.",
        [](FlimParameters& p) noexcept -> double& { return p.printDensity; },
        {kMinimumFlimPrintDensity, kMaximumFlimPrintDensity, "%.1f", 1.0, Publish::whileDragging}},
    {"backlight-red", "Backlight R",
        "Red of the light the print is exposed with. Higher values tint shadows and mid-tones cyan.",
        [](FlimParameters& p) noexcept -> double& { return p.printBacklight[0]; }, kBacklightRange},
    {"backlight-green", "Backlight G",
        "Green of the light the print is exposed with. Higher values tint shadows and mid-tones magenta.",
        [](FlimParameters& p) noexcept -> double& { return p.printBacklight[1]; }, kBacklightRange},
    {"backlight-blue", "Backlight B",
        "Blue of the light the print is exposed with. Higher values tint shadows and mid-tones yellow.",
        [](FlimParameters& p) noexcept -> double& { return p.printBacklight[2]; }, kBacklightRange},
}};

constexpr std::array<FlimControl, 6> kCurveControls{{
    {"toe-x", "Toe X", "Input position where the curve's toe ends. Higher values brighten the print.",
        [](FlimParameters& p) noexcept -> double& { return p.toeX; },
        {kMinimumFlimToeX, kMaximumFlimToeX, "%.3f", 1.0, Publish::whileDragging}},
    {"toe-y", "Toe Y", "Height where the curve's toe ends. Higher values darken the print.",
        [](FlimParameters& p) noexcept -> double& { return p.toeY; },
        {kMinimumFlimToeY, kMaximumFlimToeY, "%.3f", 1.0, Publish::whileDragging}},
    {"shoulder-x", "Shoulder X",
        "Input position where the curve's shoulder starts. Higher values darken the print.",
        [](FlimParameters& p) noexcept -> double& { return p.shoulderX; },
        {kMinimumFlimShoulderX, kMaximumFlimShoulderX, "%.3f", 1.0, Publish::whileDragging}},
    {"shoulder-y", "Shoulder Y", "Height where the curve's shoulder starts. Higher values brighten the print.",
        [](FlimParameters& p) noexcept -> double& { return p.shoulderY; },
        {kMinimumFlimShoulderY, kMaximumFlimShoulderY, "%.3f", 1.0, Publish::whileDragging}},
    {"log2-minimum", "Log2 Minimum", "Lower end of the exposure range the curve spans.",
        [](FlimParameters& p) noexcept -> double& { return p.log2Minimum; },
        {kMinimumFlimLog2Minimum, kMaximumFlimLog2Minimum, "%+.1f EV", 1.0, Publish::whileDragging}},
    {"log2-maximum", "Log2 Maximum",
        "Upper end of the exposure range the curve spans. Higher values darken the print and lower its contrast.",
        [](FlimParameters& p) noexcept -> double& { return p.log2Maximum; },
        {kMinimumFlimLog2Maximum, kMaximumFlimLog2Maximum, "%+.1f EV", 1.0, Publish::whileDragging}},
}};

constexpr std::array<FlimControl, 7> kPostFormationControls{{
    {"post-filter-red", "Filter R",
        "Red transmission of the filter over the print. Lower values tint the whole picture cyan.",
        [](FlimParameters& p) noexcept -> double& { return p.postFormationFilter[0]; }, kFilterRange},
    {"post-filter-green", "Filter G",
        "Green transmission of the filter over the print. Lower values tint the whole picture magenta.",
        [](FlimParameters& p) noexcept -> double& { return p.postFormationFilter[1]; }, kFilterRange},
    {"post-filter-blue", "Filter B",
        "Blue transmission of the filter over the print. Lower values tint the whole picture yellow.",
        [](FlimParameters& p) noexcept -> double& { return p.postFormationFilter[2]; }, kFilterRange},
    {"post-filter-strength", "Filter Strength", kFilterStrength,
        [](FlimParameters& p) noexcept -> double& { return p.postFormationFilterStrengthPercent; }, kStrengthRange},
    {"luminance-weight-red", "Luminance Weight R",
        "Share of red in the luminance Target Black and Midtone Saturation use.",
        [](FlimParameters& p) noexcept -> double& { return p.luminanceWeights[0]; }, kWeightRange},
    {"luminance-weight-green", "Luminance Weight G",
        "Share of green in the luminance Target Black and Midtone Saturation use.",
        [](FlimParameters& p) noexcept -> double& { return p.luminanceWeights[1]; }, kWeightRange},
    {"luminance-weight-blue", "Luminance Weight B",
        "Share of blue in the luminance Target Black and Midtone Saturation use.",
        [](FlimParameters& p) noexcept -> double& { return p.luminanceWeights[2]; }, kWeightRange},
}};

// A group of flim's rows, in flim's processing order.
struct FlimSection
{
    const char* group;
    const char* label;
    const char* icon;
    bool expanded;
    std::span<const FlimControl> controls;
};

constexpr std::array<FlimSection, 6> kFlimSections{{
    {"flim-pre-formation", "Pre-Formation", "funnel", false, kPreFormationControls},
    {"flim-extended-gamut", "Extended Gamut", "triangle", false, kExtendedGamutControls},
    {"flim-film", "Film", "film-strip", true, kFilmControls},
    {"flim-print", "Print", "cards", true, kPrintControls},
    {"flim-curve", "Curve", "bezier-curve", false, kCurveControls},
    {"flim-post-formation", "Post-Formation", "funnel-simple", false, kPostFormationControls}}};

// Standard's ids keep the plain "flim-" prefix; the other looks add their key.
[[nodiscard]] std::array<char, 64> RowId(const ChoiceEntry<FlimLook>& entry, const char* suffix) noexcept
{
    std::array<char, 64> id{};
    if (entry.value == FlimLook::standard)
        std::snprintf(id.data(), id.size(), "flim-%s", suffix);
    else
        std::snprintf(id.data(), id.size(), "flim-%s-%s", entry.key, suffix);
    return id;
}

// A look's row, shown while flim and that look are selected.
void AddRow(SettingsPageBuilder& page, const ChoiceEntry<FlimLook>& entry, const FlimControl& control)
{
    const auto look = entry.value;
    page.Number({RowId(entry, control.suffix).data(), control.label, control.description}, control.range,
        [look, value = control.value](HdrSettings& settings) -> double& {
            return value(LookSettings(settings, look));
        }).isVisible = [look] { return LookSelected(look); };
}

// SpektraLab's HDR Peak Brightness, HDR only, as spektrafilm's: HDR Headroom follows
// Peak Brightness while Auto HDR Headroom is on, and then shows the headroom in use.
void AddHeadroomRows(SettingsPageBuilder& page, const ChoiceEntry<FlimLook>& entry)
{
    const auto look = entry.value;
    page.Toggle({RowId(entry, "hdr-headroom-auto").data(), "Auto HDR Headroom",
        "Sets HDR Headroom to the display's own headroom, from Peak Brightness."},
        [look](HdrSettings& settings) -> bool& { return LookSettings(settings, look).hdrHeadroomAuto; })
        .isVisible = [look] { return LookSelected(look); };
    auto& headroom = page.Number({RowId(entry, "hdr-headroom").data(), "HDR Headroom",
        "Limit on how far highlights brighten over SDR. Past the display's own headroom, higher values dim "
        "the print's white."},
        {.minimum = kMinimumFlimHdrHeadroomEv, .maximum = kMaximumFlimHdrHeadroomEv, .format = "%.1f EV",
            .publish = Publish::whileDragging, .step = 0.1},
        [look](HdrSettings& settings) -> double& { return LookSettings(settings, look).hdrHeadroomEv; });
    headroom.isVisible = [look] { return LookSelected(look); };
    headroom.isEnabled = [look] { return !LookSettings(Draft(), look).hdrHeadroomAuto; };
    headroom.binding.get = [look]() -> dmui::SettingValue {
        auto& draft = Draft();
        return FlimHdrHeadroomEv(LookSettings(draft, look), draft.displayPeakNits);
    };
}

// The rows in the tone mapper's own settings group, every look's.
void AddSettingsRows(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    for (const auto& entry : kFlimLooks)
    {
        for (const auto& control : kSettingsControls) AddRow(page, entry, control);
        if (!sdr) AddHeadroomRows(page, entry);
    }
}

void AddSection(SettingsPageBuilder& page, const FlimSection& section)
{
    page.Group(section.group, section.label, section.icon, section.expanded);
    for (const auto& entry : kFlimLooks)
        for (const auto& control : section.controls) AddRow(page, entry, control);
}

}  // namespace

void AddFlimSettings(SettingsPageBuilder& page)
{
    AddSettingsRows(page);
    for (const auto& section : kFlimSections) AddSection(page, section);
}

}  // namespace fo4hdr
