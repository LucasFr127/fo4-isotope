// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Lighting page's settings, in the menu's units.
#pragma once

namespace fo4hdr {

// A dimmer screen than this cannot be read.
inline constexpr double kMinimumPipBoyBrightnessPercent{25.0};
inline constexpr double kMaximumPipBoyBrightnessPercent{400.0};
// SDR has nothing above the game's own screen, whose text is already at white.
inline constexpr double kMaximumSdrPipBoyBrightnessPercent{100.0};

// Four times is two stops: past it a lamp or a highlight is only a white blot.
inline constexpr double kMaximumLampBrightnessPercent{400.0};
inline constexpr double kMaximumHighlightStrengthPercent{400.0};
inline constexpr double kMaximumLightEffectsPercent{400.0};
inline constexpr double kMaximumRimLightPercent{400.0};
inline constexpr double kMaximumFillLightPercent{200.0};
inline constexpr double kMinimumLightContrastPercent{-50.0};
inline constexpr double kMaximumLightContrastPercent{100.0};

struct LightingSettings
{
    // The light lamps, signs and screens give off themselves, not the light they cast.
    double lampBrightnessPercent{100.0};
    // The scene's highlights: light mirrored by metal, wet ground and gloss.
    double highlightStrengthPercent{100.0};
    // How much further the light on surfaces is from the scene's usual light, in stops: at 100% twice
    // as far, at -50% half as far.
    double lightContrastPercent{};
    // The Pip-Boy's screen while the player holds it up. The game draws the one inside power armor
    // and the full-screen one some mods add after its tone map, where this cannot reach.
    double pipBoyBrightnessPercent{100.0};
    // Effects that give light, such as neon, lasers and sparks, as the game draws them, so that its bloom
    // and its exposure follow.
    double lightEffectsPercent{100.0};
    // How far neon tubes are shaded like lit glass, bright along the middle, instead of in one flat color.
    double neonRoundnessPercent{};
    // The game's light on actors: on their edges from behind, and on their front from the camera's side. The
    // game leaves the second at 0, and 100% is as strong a number as it gives the first.
    double rimLightPercent{100.0};
    double fillLightPercent{};
    // Whether both weaken in dark places, where a fixed part of them outshines all else.
    bool characterLightFades{};
    bool operator==(const LightingSettings&) const = default;
};

}  // namespace fo4hdr
