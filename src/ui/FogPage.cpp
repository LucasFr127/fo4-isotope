// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.

#include "SettingsPages.hpp"

#include <algorithm>
#include <array>

namespace fo4hdr {
namespace {

struct FogControl
{
    FieldText text;
    double FogSettings::* value;
    SliderRange range;
    // Only the search knows them.
    const char* otherNames{};
};

void AddFogControl(SettingsPageBuilder& page, const FogControl& control)
{
    (void)page.Number(control.text, control.range,
        [value = control.value](HdrSettings& settings) -> double& { return settings.fog.*value; });
    if (control.otherNames != nullptr) page.AlsoCalled(control.text.id, control.otherNames);
}

[[nodiscard]] constexpr SliderRange Percent(double maximum) noexcept
{
    return {0.0, maximum, "%.0f%%", 1.0, Publish::whileDragging};
}
constexpr SliderRange kAdjustment{
    kMinimumImageAdjustment, kMaximumImageAdjustment, "%+.0f", 1.0, Publish::whileDragging};

constexpr std::array kAmountControls{
    FogControl{{"fog", "Fog",
        "How much fog is in the air, also inside. 100% is the game's own, and 200% is twice as much. Low values can "
        "show where the land ends."},
        &FogSettings::fogPercent, Percent(kMaximumFogPercent), "haze, dehaze, density"},
    FogControl{{"near-fog", "Near Fog",
        "How much of that fog is close to you. 100% is the game's own. Lower values clear the land around you and "
        "still hide its far end."},
        &FogSettings::nearFogPercent, Percent(kMaximumFogPercent), "fog start, start distance, fog line"},
    FogControl{{"ground-fog", "Ground Fog",
        "Adds fog that lies on low ground, so that hills and towers rise out of it. 100% adds as much as the game's "
        "own fog. Works outdoors."},
        &FogSettings::groundFogPercent, Percent(kMaximumFogPercent), "height fog, valley fog, low fog"},
    FogControl{{"ground-fog-height", "Ground Fog Height",
        "Ground fog thins out around this height above the sea. In the Commonwealth, Boston lies up to 17 m above it, "
        "Concord 82 m and Sanctuary 111 m."},
        &FogSettings::groundFogHeightMeters,
        {kMinimumGroundFogHeightMeters, kMaximumGroundFogHeightMeters, "%.0f m", 1.0, Publish::whileDragging}},
    FogControl{{"fog-on-the-sky", "Fog on the Sky",
        "How far the fog also hides the sky, which the game keeps clear of it. Thick fog hides more of it. Clouds, "
        "sun, moon and stars fade too."},
        &FogSettings::fogOnSkyPercent, Percent(100.0)}};

constexpr std::array kColorControls{
    FogControl{{"fog-brightness", "Fog Brightness",
        "Brightness of the fog itself, also inside. +1 EV doubles it. With negative values fog glows less in dark "
        "rooms and at night."},
        &FogSettings::brightnessEv,
        {kMinimumSceneExposureEv, kMaximumSceneExposureEv, "%+.2f EV", 1.0, Publish::whileDragging}},
    FogControl{{"fog-saturation", "Fog Saturation",
        "Color intensity of the fog, and outdoors of the sky close to the horizon."},
        &FogSettings::saturationPercent,
        {kMinimumSaturationPercent, kMaximumSaturationPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    FogControl{{"fog-temperature", "Fog Temperature",
        "Cools or warms the fog, and outdoors the sky close to the horizon. Positive values are warmer."},
        &FogSettings::temperature, kAdjustment},
    FogControl{{"fog-tint", "Fog Tint",
        "Turns the fog green or magenta, and outdoors the sky close to the horizon. Positive values are more "
        "magenta."},
        &FogSettings::tint, kAdjustment},
    FogControl{{"sun-glow", "Sun Glow",
        "How far around the sun the fog takes on the color of its light, most of all at dawn and dusk. 100% is the "
        "game's own."},
        &FogSettings::sunGlowPercent, Percent(kMaximumSunGlowPercent), "scattering"}};

constexpr std::array kMistControls{
    FogControl{{"mist", "Mist",
        "Density of the sheets of mist and the dusty light beams that stand in many rooms and some places outside. "
        "100% is the game's own, and 0% removes most of them."},
        &FogSettings::mistPercent, Percent(kMaximumMistPercent)},
    FogControl{{"god-rays", "God Rays",
        "Strength of the shafts of light in the air, if the game's own Godrays option is on. 100% is the game's own. "
        "At 0% they are not drawn, which spares the graphics card."},
        &FogSettings::godRaysPercent, Percent(kMaximumGodRaysPercent),
        "volumetric lighting, light shafts, sun shafts, sunbeams"}};

[[nodiscard]] StatusList Messages() noexcept
{
    const auto& view = *CurrentSettingsFrame().view;
    auto messages = ColorSettingsMessages();
    const auto next = std::ranges::copy(view.fogStatus, messages.begin() + 1).out;
    if (view.gameScene && view.gameScene->interior)
        *next = {"You are in an interior. Ground Fog works only outdoors. Fog on the Sky and Sun Glow also work in the "
                 "few interiors that the sky lights.", StatusSeverity::info};
    return messages;
}

}  // namespace

void BuildFogPage(SettingsPageBuilder& page)
{
    page.Status(Messages);
    page.Group("fog-amount", "Fog", "cloud-fog");
    for (const auto& control : kAmountControls) AddFogControl(page, control);
    page.Group("fog-color", "Color", "palette");
    page.Note("fog-color-note", "Outdoors these come on top of the Sky settings, which color the fog too.");
    for (const auto& control : kColorControls) AddFogControl(page, control);
    page.Group("mist-and-god-rays", "Mist & God Rays", "sun-horizon");
    for (const auto& control : kMistControls) AddFogControl(page, control);
}

}  // namespace fo4hdr
