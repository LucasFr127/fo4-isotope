// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings of libre-dt-lab's base curve workflows: Kinematic, Dynamic and
// Cinematic DRT, each with its own copy, in the units the menu shows.
#pragma once

#include <cstddef>
#include <cstdint>

namespace fo4hdr {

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

// Upstream's ranges, as percentages of its values. Shadow Correction keeps middle gray
// within about a stop of its default; upstream's 25-175% flattens the picture
// toward black or white. Highlight Gain keeps upstream's soft range. HDR Headroom is
// SpektraLab's HDR Peak Brightness range in stops over Cinematic DRT's 100-nit SDR white.
inline constexpr double kMaximumBasecurveSaturationBalancePercent{75.0};
inline constexpr double kMaximumBasecurveHighlightHueSatPercent{100.0};
inline constexpr double kMaximumBasecurveHighlightRollOffPercent{100.0};
inline constexpr double kMinimumBasecurveShadowCorrectionPercent{75.0};
inline constexpr double kMaximumBasecurveShadowCorrectionPercent{125.0};
inline constexpr double kMaximumBasecurveContrastPercent{100.0};
inline constexpr double kMinimumBasecurveHighlightGainPercent{25.0};
inline constexpr double kMaximumBasecurveHighlightGainPercent{175.0};
inline constexpr double kMinimumBasecurveHdrHeadroomEv{0.5};
inline constexpr double kMaximumBasecurveHdrHeadroomEv{4.0};

// One workflow's settings at upstream's scene-referred defaults. Shadow Correction acts in
// Kinematic and Dynamic, Contrast, Highlight Gain and the HDR headroom in Cinematic DRT;
// each workflow ignores the others'.
struct BasecurveParameters
{
    BasecurveLook look{BasecurveLook::neutral};
    double lookIntensityPercent{100.0};
    double saturationBalancePercent{20.0};
    double highlightHueSatPercent{};
    double highlightRollOffPercent{};
    double shadowCorrectionPercent{100.0};
    // Upstream shows its brilliance power p as (p - 1) x 400%.
    double contrastPercent{};
    double highlightGainPercent{100.0};
    // The HDR expansion's headroom, HDR only: the display's own while hdrHeadroomAuto
    // is on, else hdrHeadroomEv.
    bool hdrHeadroomAuto{true};
    double hdrHeadroomEv{2.0};
    bool operator==(const BasecurveParameters&) const = default;
};

}  // namespace fo4hdr
