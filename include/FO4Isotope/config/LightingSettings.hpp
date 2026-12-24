// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Lighting page's settings, in the menu's units.
#pragma once

namespace fo4hdr {

// A dimmer screen than this cannot be read.
inline constexpr double kMinimumPipBoyBrightnessPercent{25.0};
inline constexpr double kMaximumPipBoyBrightnessPercent{400.0};
// SDR has nothing above the game's own screen, whose text is already at white.
inline constexpr double kMaximumSdrPipBoyBrightnessPercent{100.0};

struct LightingSettings
{
    // The Pip-Boy's screen while the player holds it up. The game draws the one inside power armor
    // and the full-screen one some mods add after its tone map, where this cannot reach.
    double pipBoyBrightnessPercent{100.0};
    bool operator==(const LightingSettings&) const = default;
};

}  // namespace fo4hdr
