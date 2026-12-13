// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <span>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

[[nodiscard]] bool DcfSelected() noexcept
{
    return Draft().productionAlgorithm == ProductionToneMapperAlgorithm::dcf;
}

// A look other than Neutral, for which upstream shows look opacity.
[[nodiscard]] bool DcfLookSelected() noexcept
{
    return DcfSelected() && Draft().toneMapperParameters.dcf.look != DcfLook::neutral;
}

// A color look: not Neutral, and not Monochrome, which has no opacity.
[[nodiscard]] bool DcfColorLookSelected() noexcept
{
    const auto look = Draft().toneMapperParameters.dcf.look;
    return DcfSelected() && look != DcfLook::neutral && look != DcfLook::monochrome;
}

// One of 3DCF's sliders. Each changes only shader constants, so it publishes while
// dragged.
struct DcfControl
{
    const char* id;
    const char* label;
    const char* description;
    double DcfParameters::* value;
    SliderRange range;
};

[[nodiscard]] constexpr SliderRange Percent(double minimum, double maximum, const char* format = "%.0f%%") noexcept
{
    return {minimum, maximum, format, 1.0, Publish::whileDragging};
}

// Upstream's tone tab, without its auto-adjust and input exposure.
constexpr std::array<DcfControl, 6> kToneControls{{
    {"3dcf-curve-peak", "Curve Peak",
        "Peak of the curve's own tone scale. Higher values reach white sooner and harden highlights; 0% sets it "
        "to twice white.",
        &DcfParameters::curvePeakPercent,
        Percent(kMinimumDcfCurvePeakPercent, kMaximumDcfCurvePeakPercent, "%+.0f%%")},
    {"3dcf-contrast", "Contrast", "Steepness of the S-curve around its pivot. 0% keeps 3DCF's own.",
        &DcfParameters::contrastPercent, Percent(-kMaximumDcfContrastPercent, kMaximumDcfContrastPercent, "%+.0f%%")},
    {"3dcf-contrast-pivot", "Contrast Pivot", "Where the S-curve turns. Higher values brighten the image.",
        &DcfParameters::contrastPivotPercent,
        Percent(-kMaximumDcfContrastPivotPercent, kMaximumDcfContrastPivotPercent, "%+.0f%%")},
    {"3dcf-shoulder-power", "Shoulder Power",
        "Shape of the S-curve above its pivot. Higher values brighten highlights.", &DcfParameters::shoulderPowerPercent,
        Percent(kMinimumDcfCurvePowerPercent, kMaximumDcfCurvePowerPercent, "%+.0f%%")},
    {"3dcf-toe-power", "Toe Power", "Shape of the S-curve below its pivot. Higher values deepen shadows.",
        &DcfParameters::toePowerPercent,
        Percent(kMinimumDcfCurvePowerPercent, kMaximumDcfCurvePowerPercent, "%+.0f%%")},
    {"3dcf-gamma", "Gamma", "Brightness of mid-tones after the curve. Higher values brighten them.",
        &DcfParameters::gammaPercent, Percent(-kMaximumDcfSignedPercent, kMaximumDcfSignedPercent, "%+.0f%%")},
}};

// The Look group's row, under Look: upstream's look opacity.
constexpr DcfControl kLookIntensity{"3dcf-look-intensity", "Look Intensity",
    "Strength of the look. 0% removes it.", &DcfParameters::lookIntensityPercent, Percent(0.0, 100.0)};

// Upstream's colors tab after its look and look opacity, without the X/Z chroma contrast and
// green filter.
constexpr std::array<DcfControl, 5> kColorsControls{{
    {"3dcf-vibrance", "Vibrance",
        "Saturation of muted colors; raising it spares saturated ones. 0% leaves them unchanged.",
        &DcfParameters::vibrancePercent,
        Percent(-kMaximumDcfVibrancePercent, kMaximumDcfVibrancePercent, "%+.0f%%")},
    {"3dcf-chromatic-boost", "Chromatic Boost",
        "Adds color to mid-tones, a little more to blues than to yellows. 0% turns it off.",
        &DcfParameters::chromaticBoostPercent, Percent(0.0, 100.0)},
    {"3dcf-highlight-hue-rotation", "Highlight Hue Rotation",
        "Turns the hue of bright colors as they near white, positive values toward magenta. 0% leaves them "
        "unchanged.",
        &DcfParameters::highlightHueRotationPercent,
        Percent(-kMaximumDcfSignedPercent, kMaximumDcfSignedPercent, "%+.0f%%")},
    {"3dcf-highlight-roll-off", "Highlight Roll-off", "How strongly highlights fade to white. 0% turns it off.",
        &DcfParameters::highlightRollOffPercent, Percent(0.0, 100.0)},
    {"3dcf-desaturation-threshold", "Desaturation Threshold",
        "Scene level where Highlight Roll-off starts. Higher values start it later.",
        &DcfParameters::desaturationThresholdPercent, Percent(0.0, 100.0)},
}};

// Upstream's advanced tab: its gamut section.
constexpr std::array<DcfControl, 2> kAdvancedControls{{
    {"3dcf-gamut-knee", "Gamut Knee", "Saturation where the gamut roll-off starts. Lower values start it sooner.",
        &DcfParameters::gamutKneePercent, Percent(0.0, 100.0)},
    {"3dcf-gamut-steepness", "Gamut Steepness",
        "How gently colors past the knee roll off. Higher values roll them off more gently.",
        &DcfParameters::gamutSteepnessPercent, Percent(0.0, 100.0)},
}};

// A group of 3DCF's rows, one of upstream's tabs.
struct DcfSection
{
    const char* group;
    const char* label;
    const char* icon;
    bool expanded;
    std::span<const DcfControl> controls;
};

constexpr std::array<DcfSection, 3> kDcfSections{{
    {"3dcf-tone", "Tone", "bezier-curve", true, kToneControls},
    {"3dcf-colors", "Colors", "palette", true, kColorsControls},
    {"3dcf-advanced", "Advanced", "triangle", false, kAdvancedControls}}};

// A row shown while 3DCF is selected; Look Intensity only for a look other than Neutral,
// as upstream's look opacity, and greyed at Monochrome rather than hidden.
void AddRow(SettingsPageBuilder& page, const DcfControl& control)
{
    auto& row = page.Number({control.id, control.label, control.description}, control.range,
        [value = control.value](HdrSettings& settings) -> double& {
            return settings.toneMapperParameters.dcf.*value;
        });
    const bool lookIntensity = control.value == &DcfParameters::lookIntensityPercent;
    row.isVisible = lookIntensity ? DcfLookSelected : DcfSelected;
    if (lookIntensity) row.isEnabled = DcfColorLookSelected;
}

}  // namespace

void AddDcfLook(SettingsPageBuilder& page)
{
    page.Choice<DcfLook>({"3dcf-look", "Look", "Color look applied to the finished picture."},
        [](HdrSettings& settings) -> DcfLook& { return settings.toneMapperParameters.dcf.look; }, kDcfLooks)
        .isVisible = DcfSelected;
    AddRow(page, kLookIntensity);
}

void AddDcfSections(SettingsPageBuilder& page)
{
    for (const auto& section : kDcfSections)
    {
        page.Group(section.group, section.label, section.icon, section.expanded);
        for (const auto& control : section.controls) AddRow(page, control);
    }
    // The final step ends Advanced, upstream's gamut section.
    page.Toggle({"3dcf-preserve-color", "Preserve Color", kPreserveColorDescription},
        [](HdrSettings& settings) -> bool& { return settings.toneMapperParameters.dcf.preserveColor; })
        .isVisible = DcfSelected;
}

}  // namespace fo4hdr
