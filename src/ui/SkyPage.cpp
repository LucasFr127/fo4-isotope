// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.

#include "SettingsPages.hpp"

#include <array>

namespace fo4hdr {
namespace {

struct SkyControl
{
    FieldText text;
    double SkySettings::* value;
    SliderRange range;
};

void AddSkyControl(SettingsPageBuilder& page, const SkyControl& control)
{
    (void)page.Number(control.text, control.range,
        [value = control.value](HdrSettings& settings) -> double& { return settings.sky.*value; });
}

constexpr SliderRange kBrightness{
    kMinimumSceneExposureEv, kMaximumSceneExposureEv, "%+.2f EV", 1.0, Publish::whileDragging};
constexpr SliderRange kAdjustment{
    kMinimumImageAdjustment, kMaximumImageAdjustment, "%+.0f", 1.0, Publish::whileDragging};

constexpr std::array kSkyControls{
    SkyControl{{"sky-brightness", "Sky Brightness",
        "Brightness of the sky and its clouds. +1 EV doubles it. Sun, moon and stars stay. With a darker sky the "
        "game's exposure brightens the ground a little."},
        &SkySettings::brightnessEv, kBrightness},
    SkyControl{{"sky-saturation", "Sky Saturation", "Color intensity of the sky and its clouds."},
        &SkySettings::saturationPercent,
        {kMinimumSaturationPercent, kMaximumSaturationPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    SkyControl{{"sky-temperature", "Sky Temperature",
        "Cools or warms the sky and its clouds. Positive values are warmer."}, &SkySettings::temperature, kAdjustment},
    SkyControl{{"sky-tint", "Sky Tint",
        "Turns the sky and its clouds green or magenta. Positive values are more magenta."},
        &SkySettings::tint, kAdjustment}};

constexpr SkyControl kFog{{"fog", "Fog",
    "How much fog is in the air, also inside. 100% is the game's own, and 200% is twice as much. Low values can "
    "show where the land ends."},
    &SkySettings::fogPercent, {0.0, kMaximumFogPercent, "%.0f%%", 1.0, Publish::whileDragging}};

constexpr std::array kWaterControls{
    SkyControl{{"water-brightness", "Water Brightness",
        "Brightness of the water's own color, which deep water shows most. +1 EV doubles it. What it mirrors stays."},
        &SkySettings::waterBrightnessEv, kBrightness},
    SkyControl{{"water-temperature", "Water Temperature",
        "Cools or warms the water's own color. Positive values are warmer."},
        &SkySettings::waterTemperature, kAdjustment},
    SkyControl{{"water-tint", "Water Tint",
        "Turns the water's own color green or magenta. Positive values are more magenta."},
        &SkySettings::waterTint, kAdjustment}};

[[nodiscard]] StatusList Messages() noexcept
{
    const auto& view = *CurrentSettingsFrame().view;
    auto messages = ColorSettingsMessages();
    messages[1] = view.skyStatus;
    if (view.gameScene && view.gameScene->interior)
        messages[2] = {"You are in an interior. Where no sky shows, only Fog works.", StatusSeverity::info};
    return messages;
}

}  // namespace

void BuildSkyPage(SettingsPageBuilder& page)
{
    page.Status(Messages);
    page.Group("sky", "Sky", "cloud");
    page.Note("sky-note", "The fog outdoors and the sky that water mirrors take on these colors too.");
    for (const auto& control : kSkyControls) AddSkyControl(page, control);
    page.Group("fog", "Fog", "cloud-fog");
    AddSkyControl(page, kFog);
    page.AlsoCalled("fog", "haze, dehaze, mist");
    page.Group("water", "Water", "drop");
    for (const auto& control : kWaterControls) AddSkyControl(page, control);
}

}  // namespace fo4hdr
