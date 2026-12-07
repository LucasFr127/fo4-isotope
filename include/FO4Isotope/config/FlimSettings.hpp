// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// flim's settings: each look's copy of flim's preset parameters, in the
// units the menu shows, with Curve Contrast and the HDR headroom.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// flim's looks, its presets: Standard, upstream's "default", then the others
// alphabetically.
enum class FlimLook : std::uint8_t
{
    standard,
    nostalgia,
    silver
};
inline constexpr std::size_t kFlimLookCount{3};

// Every look is offered in both profiles.
[[nodiscard]] constexpr bool IsSelectableFlimLook(FlimLook look, [[maybe_unused]] bool sdrProfile) noexcept
{
    return static_cast<std::size_t>(look) < kFlimLookCount;
}

// The ranges keep every look's response monotonic with its HDR curve built at each
// end. Curve Contrast offsets Print Exposure in stops; Target Black is in
// hundredths of a percent of white, Midtone Saturation and the filter strengths in
// percent, Attenuation in percent of upstream's 1 - 1/scale, Rotation in degrees and
// the exposures in stops.
inline constexpr double kMinimumFlimCurveContrast{-1.5};
inline constexpr double kMaximumFlimCurveContrast{1.0};
inline constexpr double kMaximumFlimTargetBlack{100.0};
inline constexpr double kMaximumFlimMidtoneSaturationPercent{200.0};
inline constexpr double kMaximumFlimPreExposureEv{8.0};
inline constexpr double kMaximumFlimFilterStrengthPercent{100.0};
inline constexpr double kMaximumFlimAttenuationPercent{50.0};
inline constexpr double kMaximumFlimRotationDegrees{22.918};
inline constexpr double kMinimumFlimMultiplier{0.8};
inline constexpr double kMaximumFlimMultiplier{1.25};
inline constexpr double kMinimumFlimFilmExposureEv{2.0};
inline constexpr double kMaximumFlimFilmExposureEv{9.0};
inline constexpr double kMinimumFlimFilmDensity{2.0};
inline constexpr double kMaximumFlimFilmDensity{10.0};
inline constexpr double kMinimumFlimPrintExposureEv{3.0};
inline constexpr double kMaximumFlimPrintExposureEv{9.0};
inline constexpr double kMinimumFlimPrintDensity{10.0};
inline constexpr double kMaximumFlimPrintDensity{50.0};
inline constexpr double kMinimumFlimBacklight{0.8};
inline constexpr double kMaximumFlimBacklight{1.25};
// The curve's ranges keep the toe below the shoulder and both powers at 1.49 or more
// in any combination.
inline constexpr double kMinimumFlimToeX{0.38};
inline constexpr double kMaximumFlimToeX{0.48};
inline constexpr double kMinimumFlimToeY{0.2};
inline constexpr double kMaximumFlimToeY{0.34};
inline constexpr double kMinimumFlimShoulderX{0.55};
inline constexpr double kMaximumFlimShoulderX{0.65};
inline constexpr double kMinimumFlimShoulderY{0.7};
inline constexpr double kMaximumFlimShoulderY{0.85};
inline constexpr double kMinimumFlimLog2Minimum{-14.0};
inline constexpr double kMaximumFlimLog2Minimum{-6.0};
inline constexpr double kMinimumFlimLog2Maximum{18.0};
inline constexpr double kMaximumFlimLog2Maximum{26.0};
inline constexpr double kMinimumFlimLuminanceWeight{0.05};
inline constexpr double kMaximumFlimLuminanceWeight{1.0};
// HDR Headroom, SpektraLab's HDR Peak Brightness range: stops over SDR white.
inline constexpr double kMinimumFlimHdrHeadroomEv{0.5};
inline constexpr double kMaximumFlimHdrHeadroomEv{4.0};

// A look's settings, at Standard's preset. Values sit at the INI's three decimals,
// within 2e-6 of upstream's: Attenuation 4.762, 10.714 and 4.306% for its 1.05, 1.12
// and 1.045. Target Black 0 is upstream's auto black point.
struct FlimParameters
{
    double curveContrast{};
    double targetBlack{};
    double midtoneSaturationPercent{102.0};
    // The HDR expansion's headroom, HDR only: the display's own while
    // hdrHeadroomAuto is on, else hdrHeadroomEv.
    bool hdrHeadroomAuto{true};
    double hdrHeadroomEv{2.0};
    double preExposureEv{4.3};
    std::array<double, 3> preFormationFilter{1.0, 1.0, 1.0};
    double preFormationFilterStrengthPercent{100.0};
    std::array<double, 3> attenuationPercent{4.762, 10.714, 4.306};
    std::array<double, 3> rotationDegrees{0.5, 2.0, 0.1};
    std::array<double, 3> multiplier{1.0, 1.0, 1.0};
    double filmExposureEv{6.0};
    double filmDensity{5.0};
    double printExposureEv{6.0};
    double printDensity{27.5};
    std::array<double, 3> printBacklight{1.0, 1.0, 1.0};
    double toeX{0.44};
    double toeY{0.28};
    double shoulderX{0.591};
    double shoulderY{0.779};
    double log2Minimum{-10.0};
    double log2Maximum{22.0};
    std::array<double, 3> postFormationFilter{1.0, 1.0, 1.0};
    double postFormationFilterStrengthPercent{100.0};
    std::array<double, 3> luminanceWeights{0.3, 0.5, 0.2};
    bool operator==(const FlimParameters&) const = default;
};

// Nostalgia and Silver at their presets' values, except Nostalgia's Target Black,
// which is Silver's: the lift Silver's absolute black point gives over the print's
// own black at those values. Nostalgia's own black point would lift black to 0.5% of
// white.
inline constexpr std::array<FlimParameters, kFlimLookCount - 1> kDefaultFlimLooks{{
    {.targetBlack = 4.908,
        .midtoneSaturationPercent = 110.0,
        .preExposureEv = 5.563,
        .multiplier = {1.1, 1.0, 1.2},
        .filmExposureEv = 5.8,
        .printDensity = 40.0,
        .printBacklight = {0.99, 1.1, 1.036},
        .log2Maximum = 23.0},
    {.targetBlack = 4.908,
        .midtoneSaturationPercent = 100.0,
        .preExposureEv = 3.9,
        .preFormationFilter = {0.0, 0.5, 1.0},
        .preFormationFilterStrengthPercent = 5.0,
        .multiplier = {1.0, 1.0, 1.06},
        .filmExposureEv = 4.7,
        .filmDensity = 7.0,
        .printExposureEv = 4.7,
        .printDensity = 30.0,
        .printBacklight = {0.999, 0.99, 1.0},
        .postFormationFilter = {1.0, 1.0, 0.0},
        .postFormationFilterStrengthPercent = 4.0}}};

// A non-standard look's place in ToneMapperParameters::flimLooks.
[[nodiscard]] constexpr bool IsFlimLookSlot(FlimLook look) noexcept
{
    return look != FlimLook::standard && static_cast<std::size_t>(look) < kFlimLookCount;
}

[[nodiscard]] constexpr std::size_t FlimLookSlot(FlimLook look) noexcept
{
    return static_cast<std::size_t>(look) - 1U;
}

}  // namespace fo4hdr
