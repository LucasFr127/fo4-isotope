// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Color Mode's settings, in the menu's units.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// How the global tone mapper treats color. Tone Mapper keeps the operator's own color
// handling; the others tone map a color's brightness through the operator's response to
// gray and keep its chromaticity: MaxRGB by its largest channel (ITU-R BT.2408), EVILS
// (Sobotka) and LPM (AMD) by its luminance.
enum class ColorMode : std::uint8_t
{
    toneMapper,
    maxRgb,
    evils,
    lpm
};
inline constexpr std::size_t kColorModeCount{4};

inline constexpr double kDefaultColorModeAmountPercent{100.0};
inline constexpr double kDefaultPathToWhitePercent{25.0};
// Path to White at 0% fades nothing; above it Lottes' crosstalk exponent runs from this
// at 0% down to 1 at 100%, where a color reaches white as linearly as its maximum.
inline constexpr double kMaximumPathToWhiteExponent{32.0};

struct ColorModeSettings
{
    ColorMode mode{ColorMode::toneMapper};
    // How much the color mode replaces the operator's own color, 0 to 100.
    double amountPercent{kDefaultColorModeAmountPercent};
    // MaxRGB only: how early very bright colors fade to white, 0 to 100.
    double pathToWhitePercent{kDefaultPathToWhitePercent};
    bool operator==(const ColorModeSettings&) const = default;
};

// The mode changes the image only while it is selected and replaces some of the color.
[[nodiscard]] constexpr bool ColorModeActive(const ColorModeSettings& settings) noexcept
{
    return settings.mode != ColorMode::toneMapper && settings.amountPercent > 0.0;
}

// Lottes' crosstalk exponent, 32^(1 - percent / 100); 0% fades nothing on its own.
[[nodiscard]] inline double PathToWhiteExponent(double percent) noexcept
{
    return std::pow(kMaximumPathToWhiteExponent, 1.0 - percent / 100.0);
}

[[nodiscard]] constexpr bool ValidColorModeSettings(const ColorModeSettings& settings) noexcept
{
    const auto percent = [](double value) { return value >= 0.0 && value <= 100.0; };
    return static_cast<std::size_t>(settings.mode) < kColorModeCount &&
        percent(settings.amountPercent) && percent(settings.pathToWhitePercent);
}

}  // namespace fo4hdr
