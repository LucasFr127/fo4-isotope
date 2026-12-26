// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Fog page's settings, in the menu's units.
#pragma once

namespace fo4hdr {

// At four times its strength the fog of most weathers is a wall over near ground.
inline constexpr double kMaximumFogPercent{400.0};
inline constexpr double kMinimumGroundFogHeightMeters{10.0};
// Past the highest places of the Commonwealth.
inline constexpr double kMaximumGroundFogHeightMeters{300.0};
inline constexpr double kMaximumSunGlowPercent{400.0};
// The game's mist hides at most what its opacity allows, which twice the game's own often reaches.
inline constexpr double kMaximumMistPercent{200.0};
inline constexpr double kMaximumGodRaysPercent{400.0};

struct FogSettings
{
    // How much of the game's fog is in the air, and of that how much close to the player.
    double fogPercent{100.0};
    double nearFogPercent{100.0};
    // Fog on top of the game's, as a share of it, up to this height above the world's sea level.
    double groundFogPercent{};
    double groundFogHeightMeters{40.0};
    // How far the fog hides the sky, which the game keeps out of it.
    double fogOnSkyPercent{};
    // On top of what the sky's own settings give the fog outdoors.
    double brightnessEv{};
    double saturationPercent{100.0};
    double temperature{};
    double tint{};
    // How far around the sun the fog takes the color of its light.
    double sunGlowPercent{100.0};
    // Sheets of mist and dusty light beams that stand in the scene, and shafts of light. Neither is part of the fog.
    double mistPercent{100.0};
    double godRaysPercent{100.0};
    bool operator==(const FogSettings&) const = default;
};

}  // namespace fo4hdr
