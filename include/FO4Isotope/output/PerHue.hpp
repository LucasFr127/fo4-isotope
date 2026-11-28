// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <array>
#include <cstddef>

namespace fo4hdr {

inline constexpr std::size_t kPerHueRegionCount{7};
inline constexpr double kMinimumPerHueHueDegrees{-10.0};
inline constexpr double kMaximumPerHueHueDegrees{10.0};
inline constexpr double kMinimumPerHueSaturationPercent{50.0};
inline constexpr double kMaximumPerHueSaturationPercent{150.0};
inline constexpr double kMinimumPerHueBrightness{-100.0};
inline constexpr double kMaximumPerHueBrightness{100.0};
inline constexpr double kMinimumPerHueStrengthPercent{0.0};
inline constexpr double kMaximumPerHueStrengthPercent{100.0};
inline constexpr double kMinimumPerHueHueRangePercent{0.0};
inline constexpr double kMaximumPerHueHueRangePercent{100.0};
inline constexpr double kDefaultPerHueHueRangePercent{50.0};
inline constexpr double kMinimumPerHueMask{-100.0};
inline constexpr double kMaximumPerHueMask{100.0};
// The upstream Polar Smoothness, which the default Hue Range keeps.
inline constexpr double kDefaultPerHuePolarSmoothness{5.0};

struct PerHueRegionSettings
{
    double hueDegrees{};
    double saturationPercent{100.0};
    double brightness{};
    bool operator==(const PerHueRegionSettings&) const = default;
};

struct PerHueSettings
{
    bool enabled{};
    double strengthPercent{100.0};
    // Selection: how far each region reaches toward its neighbors, and which
    // colors the result applies to (negative dull or dark, positive saturated or bright).
    double hueRangePercent{kDefaultPerHueHueRangePercent};
    double saturationMask{};
    double valueMask{};
    std::array<PerHueRegionSettings,
        kPerHueRegionCount> regions{};
    bool operator==(const PerHueSettings&) const = default;
};

struct PerHueRgb
{
    double red{};
    double green{};
    double blue{};
};

struct PerHuePrepared
{
    bool effectiveActive{};
    // The weights' exponent scale from Hue Range; larger narrows each region.
    double polarSmoothness{kDefaultPerHuePolarSmoothness};
    // Saturation Mask and Value Mask, -1 to 1.
    double saturationMask{};
    double valueMask{};
    // Per region: folded hue radians, saturation multiplier, gain stops.
    std::array<std::array<double, 3>,
        kPerHueRegionCount> regions{};
    // Origin-constrained planes for output A and B. The gain lane stays zero: its
    // chroma-squared weight is already flat at gray.
    std::array<double, 3> planeA{};
    std::array<double, 3> planeB{};
};

[[nodiscard]] bool ValidatePerHueSettings(
    const PerHueSettings& settings) noexcept;
[[nodiscard]] bool IsPerHueEffective(
    const PerHueSettings& settings) noexcept;
[[nodiscard]] bool PreparePerHue(
    const PerHueSettings& settings,
    PerHuePrepared& prepared) noexcept;
[[nodiscard]] PerHueRgb ApplyPerHue(
    PerHueRgb input,
    const PerHuePrepared& prepared) noexcept;
[[nodiscard]] double EvaluatePerHueShiftDegrees(
    double inputHueDegrees,
    const PerHuePrepared& prepared) noexcept;

}  // namespace fo4hdr
