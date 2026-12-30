// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Color Processing's settings, in the menu's units.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// How the global tone mapper treats color. Tone Mapper keeps the operator's own color
// handling; the others tone map a color's brightness through the operator's response to
// gray and keep its chromaticity: MaxRGB by its largest channel (ITU-R BT.2408), EVILS
// (Sobotka) and LPM (AMD) by its luminance.
enum class ColorProcessingMethod : std::uint8_t
{
    toneMapper,
    maxRgb,
    evils,
    lpm
};
inline constexpr std::size_t kColorProcessingMethodCount{4};

inline constexpr double kDefaultColorProcessingAmountPercent{100.0};
// Lottes' crosstalk 4, as AMD's sample of his tone mapper sets it: 32^(1 - 60 / 100).
inline constexpr double kDefaultPathToWhitePercent{60.0};
// Path to White at 0% fades nothing; above it Lottes' crosstalk exponent runs from this
// at 0% down to 1 at 100%, where a color reaches white as linearly as its maximum.
inline constexpr double kMaximumPathToWhiteExponent{32.0};
// Lottes' crossSaturation: 1 is his direct path to white. AMD's sample sets it to 16 times
// its saturation, which Color Processing keeps at 1.
inline constexpr double kMinimumCrossSaturation{1.0};
inline constexpr double kMaximumCrossSaturation{32.0};
inline constexpr double kDefaultCrossSaturation{16.0};
// LPM's crosstalk per channel, by default its setup example and AMD's samples' value. It
// must stay above zero; 1/128 is the lowest its header suggests.
inline constexpr double kMinimumLpmCrosstalk{1.0 / 128.0};
inline constexpr double kDefaultLpmCrosstalkRed{1.0};
inline constexpr double kDefaultLpmCrosstalkGreen{0.5};
inline constexpr double kDefaultLpmCrosstalkBlue{1.0 / 32.0};

struct ColorProcessingSettings
{
    ColorProcessingMethod method{ColorProcessingMethod::toneMapper};
    // Each method's own Amount: how much it replaces the operator's own color, 0 to 100.
    double evilsAmountPercent{kDefaultColorProcessingAmountPercent};
    double lpmAmountPercent{kDefaultColorProcessingAmountPercent};
    double maxRgbAmountPercent{kDefaultColorProcessingAmountPercent};
    // MaxRGB only: how early very bright colors fade to white, 0 to 100.
    double pathToWhitePercent{kDefaultPathToWhitePercent};
    // MaxRGB only: Lottes' crossSaturation, 1 to 32.
    double crossSaturation{kDefaultCrossSaturation};
    // LPM only: its crosstalk, 1/128 to 1 per channel; only their ratios matter.
    double crosstalkRed{kDefaultLpmCrosstalkRed};
    double crosstalkGreen{kDefaultLpmCrosstalkGreen};
    double crosstalkBlue{kDefaultLpmCrosstalkBlue};
    // HDR only, with every method, 0 to 100: how far saturated colors move from BT.709's edge
    // toward P3-D65's after the tone mapper.
    double gamutExpansionPercent{100.0};
    bool operator==(const ColorProcessingSettings&) const = default;
};

// A method's own Amount; Tone Mapper has none.
[[nodiscard]] constexpr double ColorProcessingSettings::* ColorProcessingAmountField(
    ColorProcessingMethod method) noexcept
{
    switch (method)
    {
    case ColorProcessingMethod::evils: return &ColorProcessingSettings::evilsAmountPercent;
    case ColorProcessingMethod::lpm: return &ColorProcessingSettings::lpmAmountPercent;
    case ColorProcessingMethod::maxRgb: return &ColorProcessingSettings::maxRgbAmountPercent;
    default: return nullptr;
    }
}

// The selected method's Amount; 0 for Tone Mapper.
[[nodiscard]] constexpr double ColorProcessingAmountPercent(const ColorProcessingSettings& settings) noexcept
{
    const auto field = ColorProcessingAmountField(settings.method);
    return field == nullptr ? 0.0 : settings.*field;
}

// The method changes the image only while it is selected and replaces some of the color.
[[nodiscard]] constexpr bool ColorProcessingActive(const ColorProcessingSettings& settings) noexcept
{
    return ColorProcessingAmountPercent(settings) > 0.0;
}

// Lottes' crosstalk exponent, 32^(1 - percent / 100); 0% fades nothing on its own.
[[nodiscard]] inline double PathToWhiteExponent(double percent) noexcept
{
    return std::pow(kMaximumPathToWhiteExponent, 1.0 - percent / 100.0);
}

[[nodiscard]] constexpr bool ValidColorProcessingSettings(const ColorProcessingSettings& settings) noexcept
{
    const auto within = [](double value, double minimum, double maximum) { return value >= minimum && value <= maximum; };
    const auto percent = [&within](double value) { return within(value, 0.0, 100.0); };
    const auto crosstalk = [&within](double value) { return within(value, kMinimumLpmCrosstalk, 1.0); };
    const std::array percents{settings.evilsAmountPercent, settings.lpmAmountPercent, settings.maxRgbAmountPercent,
        settings.pathToWhitePercent, settings.gamutExpansionPercent};
    const std::array crosstalks{settings.crosstalkRed, settings.crosstalkGreen, settings.crosstalkBlue};
    return static_cast<std::size_t>(settings.method) < kColorProcessingMethodCount &&
        std::ranges::all_of(percents, percent) &&
        within(settings.crossSaturation, kMinimumCrossSaturation, kMaximumCrossSaturation) &&
        std::ranges::all_of(crosstalks, crosstalk);
}

}  // namespace fo4hdr
