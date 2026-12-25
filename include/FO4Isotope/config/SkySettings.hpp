// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Sky & Water page's settings, in the menu's units, and what the game's own colors get from them.
#pragma once

#include <array>

namespace fo4hdr {

// At four times its strength the fog of most weathers is a wall over near ground.
inline constexpr double kMaximumFogPercent{400.0};

struct SkySettings
{
    // The sky with its clouds, and with it the fog outdoors and what water mirrors, but not sun, moon and stars.
    double brightnessEv{};
    double saturationPercent{100.0};
    double temperature{};
    double tint{};
    // How much of the game's fog is in the air.
    double fogPercent{100.0};
    // The water's own color, without what it mirrors.
    double waterBrightnessEv{};
    double waterTemperature{};
    double waterTint{};
    bool operator==(const SkySettings&) const = default;
};

// How the game is to color its sky, fog and water; as it does by itself unless this says otherwise.
struct SkyChanges
{
    // Rows of a matrix over linear BT.709.
    std::array<float, 9> sky{1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F};
    float fog{1.0F};
    // Red, green and blue. The game has one multiplier for each over the water's color.
    std::array<float, 3> water{1.0F, 1.0F, 1.0F};
    bool operator==(const SkyChanges&) const = default;
};

[[nodiscard]] SkyChanges DeriveSkyChanges(const SkySettings& settings) noexcept;

}  // namespace fo4hdr
