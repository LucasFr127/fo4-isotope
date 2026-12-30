// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Lighting page's settings, in the menu's units.
#pragma once

namespace fo4hdr {

// Four times is two stops: past it a lamp or a highlight is only a white blot.
inline constexpr double kMaximumLampBrightnessPercent{400.0};
inline constexpr double kMaximumHighlightStrengthPercent{400.0};
inline constexpr double kMaximumLightEffectsPercent{400.0};
inline constexpr double kMaximumNeonBrightnessPercent{400.0};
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
    // Effects that give light, such as neon, lasers and sparks, as the game draws them, so that its bloom
    // and its exposure follow.
    double lightEffectsPercent{100.0};
    // The same for neon signs alone, where only what is dimmer than the game's blue neon gets brighter.
    double neonBrightnessPercent{100.0};
    // How far neon tubes are shaded like lit glass, bright along the middle, instead of in one flat color.
    double neonRoundnessPercent{};
    // With it, whether each spot of a sign is lit only once, where the game adds up all its layers, and whether the
    // bends of tubes, which are corners in the meshes, run in a curve.
    bool neonHidesOverlaps{true};
    bool neonSmoothsBends{true};
    // How strongly neon tubes light the sign or wall right behind them, which the game leaves dark.
    double neonSurfaceLightPercent{};
    // The game's light on actors: on their edges from behind, and on their front from the camera's side. The
    // game leaves the second at 0, and 100% is as strong a number as it gives the first.
    double rimLightPercent{100.0};
    double fillLightPercent{};
    // Whether both weaken in dark places, where a fixed part of them outshines all else.
    bool characterLightFades{};
    bool operator==(const LightingSettings&) const = default;
};

}  // namespace fo4hdr
