// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings of Bouhon BaseCurve, libre-dt-lab's base curve, which its
// workflows Cinematic DRT, Dynamic and Kinematic share as upstream's module does, in the
// units the menu shows.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fo4hdr {

// The workflow the base curve runs, in the menu's order: upstream's default, Cinematic
// DRT, first, then the others alphabetically.
enum class BasecurveWorkflow : std::uint8_t
{
    cinematicDrt,
    dynamic,
    kinematic
};
inline constexpr std::size_t kBasecurveWorkflowCount{3};
// The INI's tokens for the workflows, in the enum's order.
inline constexpr std::array<std::string_view, kBasecurveWorkflowCount> kBasecurveWorkflowIds{
    "CinematicDRT", "Dynamic", "Kinematic"};

// basecurve.c's color looks, in upstream's order; Neutral is the identity.
enum class BasecurveLook : std::uint8_t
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
    brightAtmosphere
};
inline constexpr std::size_t kBasecurveLookCount{11};
// The INI's tokens for the looks, in the enum's order.
inline constexpr std::array<std::string_view, kBasecurveLookCount> kBasecurveLookIds{"Neutral",
    "NaturalLook", "Portrait", "Vibrant", "Nature", "BlueSky", "SoftWarm", "Soft", "DeepCool",
    "AuthenticCinema", "BrightAtmosphere"};

// Upstream's slider ranges, in the percentages it shows. Highlight Gain and Shadow
// Correction show their value v as (v - 1) x 100%, so 0% is upstream's 1; its sliders stop
// at +-75%, short of the typed-in +-100%, where Shadow Correction makes every channel 1.
// HDR Headroom is SpektraLab's HDR Peak Brightness range in stops over Cinematic DRT's
// 100-nit SDR white.
inline constexpr double kMaximumBasecurveSaturationBalancePercent{75.0};
inline constexpr double kMaximumBasecurveSaturationBoostPercent{100.0};
inline constexpr double kMaximumBasecurveHighlightHueSatPercent{100.0};
inline constexpr double kMaximumBasecurveHighlightRollOffPercent{100.0};
inline constexpr double kMaximumBasecurveShadowCorrectionPercent{75.0};
inline constexpr double kMaximumBasecurveContrastPercent{100.0};
inline constexpr double kMaximumBasecurveHighlightGainPercent{75.0};
inline constexpr double kMaximumBasecurveGamutPercent{100.0};
inline constexpr double kMinimumBasecurveHdrHeadroomEv{0.5};
inline constexpr double kMaximumBasecurveHdrHeadroomEv{4.0};
// The most points the curve takes: upstream allows 20 (MAXNODES), but its automatic curve
// uses 5 in the scene workflows and most of its camera presets 6 or 8.
inline constexpr std::size_t kMaximumBasecurvePoints{8};
// The least gap between two points' inputs, in percent: the menu keeps the points this far
// apart, and far closer ones leave the spline's fit too few digits.
inline constexpr double kMinimumBasecurveInputGapPercent{0.01};

// A point of the base curve: its input and output in percent of the curve's range.
struct BasecurvePoint
{
    double inputPercent{};
    double outputPercent{};
    bool operator==(const BasecurvePoint&) const = default;
};

// The base curve's settings at upstream's scene-referred defaults, with FO4Isotope's Preserve
// Color on. Shadow Correction and Preserve Color act in Kinematic and Dynamic; Contrast and
// the HDR headroom in Cinematic DRT.
struct BasecurveParameters
{
    // The selected workflow while the base curve is the tone mapper, and the one Method
    // returns to after another tone mapper.
    BasecurveWorkflow workflow{BasecurveWorkflow::cinematicDrt};
    // The curve before the look, upstream's base curve in its workflows: its points from
    // black to white, inputs rising from 0% to 100%, at upstream's default straight line
    // through three points. The entries after the count stay zero.
    std::array<BasecurvePoint, kMaximumBasecurvePoints> curvePoints{{{0.0, 0.0}, {50.0, 50.0}, {100.0, 100.0}}};
    std::size_t curvePointCount{3};
    BasecurveLook look{BasecurveLook::neutral};
    double lookIntensityPercent{100.0};
    double saturationBoostPercent{};
    double saturationBalancePercent{20.0};
    double highlightHueSatPercent{};
    double highlightRollOffPercent{};
    double shadowCorrectionPercent{};
    // Upstream shows its brilliance power p as (p - 1) x 400%.
    double contrastPercent{};
    double highlightGainPercent{};
    // The gamut compression's strength, and its thresholds and limits for colors low in
    // red (cyan), green (magenta) and blue (yellow), upstream's defaults.
    double gamutCompressionPercent{};
    double cyanThresholdPercent{15.0};
    double magentaThresholdPercent{15.0};
    double yellowThresholdPercent{15.0};
    double cyanLimitPercent{20.0};
    double magentaLimitPercent{30.0};
    double yellowLimitPercent{20.0};
    // Preserve Color, Kinematic's and Dynamic's final step: Ottosson's gamut clip while on,
    // upstream's clip toward luminance while off.
    bool preserveColor{false};
    // The HDR expansion's headroom, HDR only: the display's own while hdrHeadroomAuto
    // is on, else hdrHeadroomEv.
    bool hdrHeadroomAuto{true};
    double hdrHeadroomEv{2.0};
    bool operator==(const BasecurveParameters&) const = default;
};

}  // namespace fo4hdr
