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
    // Per region: folded hue radians, saturation multiplier, gain stops.
    std::array<std::array<double, 3>,
        kPerHueRegionCount> regions{};
    // Three simultaneous origin-constrained planes: output AB and gain.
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
