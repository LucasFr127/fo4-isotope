// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings of libre-dt-lab's 3D Colorimetric Film, 3DCF, in the units
// the menu shows: upstream's own percentages of its parameters.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fo4hdr {

// 3dcf.c's color looks, in upstream's order: basecurve.c's eleven, then Monochrome.
enum class DcfLook : std::uint8_t
{
    neutral,
    naturalLook,
    portrait,
    vibrant,
    nature,
    blueSky,
    softWarm,
    soft,
    deepCool,
    authenticCinema,
    brightAtmosphere,
    monochrome
};
inline constexpr std::size_t kDcfLookCount{12};
// The INI's tokens for the looks, in the enum's order.
inline constexpr std::array<std::string_view, kDcfLookCount> kDcfLookIds{"Neutral", "NaturalLook",
    "Portrait", "Vibrant", "Nature", "BlueSky", "SoftWarm", "Soft", "DeepCool", "AuthenticCinema",
    "BrightAtmosphere", "Monochrome"};

// Upstream's ranges in its menu's units. Contrast shows the S-curve's exponent c as
// 50c - 112.5%, Contrast Pivot its pivot p as 100p - 50%, the toe and shoulder powers and
// Vibrance their values v as 100v - 100%. Curve Peak stops at -50%: below it the curve's
// white is never reached.
inline constexpr double kMaximumDcfContrastPercent{100.0};
inline constexpr double kMinimumDcfCurvePeakPercent{-50.0};
inline constexpr double kMaximumDcfCurvePeakPercent{100.0};
inline constexpr double kMinimumDcfCurvePowerPercent{-75.0};
inline constexpr double kMaximumDcfCurvePowerPercent{200.0};
inline constexpr double kMaximumDcfContrastPivotPercent{49.0};
inline constexpr double kMaximumDcfVibrancePercent{100.0};
inline constexpr double kMaximumDcfSignedPercent{100.0};

// 3DCF's settings at upstream's scene-referred default preset.
struct DcfParameters
{
    DcfLook look{DcfLook::neutral};
    double lookIntensityPercent{100.0};
    double contrastPercent{};
    double curvePeakPercent{};
    double highlightRollOffPercent{25.0};
    double toePowerPercent{};
    double shoulderPowerPercent{};
    double contrastPivotPercent{};
    double desaturationThresholdPercent{50.0};
    double chromaticBoostPercent{};
    double highlightHueRotationPercent{};
    double gammaPercent{};
    double vibrancePercent{};
    double gamutKneePercent{20.0};
    double gamutSteepnessPercent{50.0};
    // Preserve Color, the final step: Ottosson's gamut clip while on, upstream's
    // st_gamut_compress and st_output_gamut_protect while off.
    bool preserveColor{false};
    bool operator==(const DcfParameters&) const = default;
};

// SDR's defaults, apart from HDR's, which stay upstream's: at upstream's a neutral reaches
// white 4 stops over middle gray, at these it stays under white 5 stops over it.
inline constexpr DcfParameters kDefaultSdrDcfParameters{.curvePeakPercent = -50.0,
    .toePowerPercent = -12.0,
    .shoulderPowerPercent = -30.0,
    .contrastPivotPercent = -3.0,
    .gammaPercent = -15.6};

}  // namespace fo4hdr
