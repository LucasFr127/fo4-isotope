// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Sky & Water page's settings, in the menu's units, and what the game's own sky, fog and water get from
// them and from the Fog page's.
#pragma once

#include "FO4Isotope/config/FogSettings.hpp"

#include <array>

namespace fo4hdr {

struct SkySettings
{
    // The sky with its clouds, and with it the fog outdoors and what water mirrors, but not sun, moon and stars.
    double brightnessEv{};
    double saturationPercent{100.0};
    double temperature{};
    double tint{};
    // The water's own color, without what it mirrors.
    double waterBrightnessEv{};
    double waterTemperature{};
    double waterTint{};
    bool operator==(const SkySettings&) const = default;
};

// Rows over linear BT.709.
using ColorMatrix = std::array<float, 9>;
inline constexpr ColorMatrix kSameColors{1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F};

struct FogChanges
{
    // Times the game's own fog: all of it, and on top of that close to the player.
    float amount{1.0F};
    float closeBy{1.0F};
    // Added up to a height above the sea, in the game's units, as a share of the game's own.
    float ground{};
    float groundHeight{};
    float onSky{};
    // Times as wide.
    float sunGlow{1.0F};
    // Outdoors, where the fog follows the sky, and in rooms, which have none.
    ColorMatrix outdoors{kSameColors};
    ColorMatrix rooms{kSameColors};
    bool operator==(const FogChanges&) const = default;
};

// How the game is to color its sky, fog and water; as it does by itself unless this says otherwise.
struct SkyChanges
{
    ColorMatrix sky{kSameColors};
    // The fog over far land ends in this part of the sky, so it has the fog's hue.
    ColorMatrix horizon{kSameColors};
    // Red, green and blue. The game has one multiplier for each over the water's color.
    std::array<float, 3> water{1.0F, 1.0F, 1.0F};
    FogChanges fog{};
    bool operator==(const SkyChanges&) const = default;
};

[[nodiscard]] SkyChanges DeriveSkyChanges(const SkySettings& sky, const FogSettings& fog) noexcept;

}  // namespace fo4hdr
