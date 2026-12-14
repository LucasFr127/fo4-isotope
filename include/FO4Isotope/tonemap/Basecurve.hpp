// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only libre-dt-lab base curve adaptation in
// src/tonemap/Basecurve.cpp: Kinematic, Dynamic and Cinematic DRT.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace fo4hdr {

class BasecurveTransform;
struct BasecurveTransformDeleter
{
    void operator()(const BasecurveTransform* transform) const noexcept;
};
using BasecurveTransformHandle = std::unique_ptr<const BasecurveTransform, BasecurveTransformDeleter>;

// A base curve workflow (kinematic, dynamic or cinematicDrt) at its settings, its input
// 0.7 EV under upstream's. SDR is upstream's picture with white at 100 nits, Kinematic's and
// Dynamic's with Ottosson's final step while Preserve Color is on. In HDR, Kinematic and
// Dynamic run FO4Isotope's fit of
// the ACES 1.1 Output Transform tone scale at the display peak in place of their fits, and
// Cinematic DRT multiplies its SDR picture by family A's gain read by scene exposure. Valid
// peaks are kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; other algorithms and invalid
// settings fail creation.
[[nodiscard]] BasecurveTransformHandle CreateBasecurveTransform(ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;
[[nodiscard]] BasecurveTransformHandle CreateSdrBasecurveTransform(ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// The CPU reference for linear Rec.709 scene RGB: absolute display-linear BT.2020 nits,
// SDR white at 100 nits, after the final step and before the BT.709 containment of SDR
// output. Cinematic DRT ends with upstream's final clip, and so do Kinematic and Dynamic
// while Preserve Color is off; while it is on they end with Ottosson's gamut clip, into
// BT.2020 at the display peak in HDR and into BT.709 in SDR.
[[nodiscard]] LinearRgb EvaluateBasecurveNits(const BasecurveTransform& transform, LinearRgb sceneLinear) noexcept;

// Upstream's final clip on BT.2020, which Cinematic DRT keeps: a color outside
// [0, ceiling] moves toward its luminance, itself clamped to that range, until every
// channel fits.
[[nodiscard]] LinearRgb ClipBasecurveOutput(LinearRgb bt2020, double ceiling) noexcept;

// Cinematic DRT's HDR gain table: log2 gain over scene stops above 0.18, 256 samples
// four to a register, held at both ends.
inline constexpr std::size_t kBasecurveGainRegisters{64};
inline constexpr double kCinematicGainLowEv{0.0};
inline constexpr double kCinematicGainHighEv{16.0};

// What the shaders read for a base curve workflow (BasecurveConstants.hlsli), 88
// registers.
struct BasecurveShaderConstants
{
    // The look's rows, blended by Look Intensity, from linear Rec.709 scene RGB to the
    // looked BT.2020 working values, the input gain included, or from the curve's output
    // while it applies; the first row's w is 1 while a look applies.
    std::array<std::array<float, 4>, 3> look{};
    // Saturation Balance, and Cinematic DRT's Contrast power, Highlight Gain plus
    // upstream's 1.189 and saturation gate power.
    std::array<float, 4> stage{};
    // Highlight Hue/Sat, Highlight Roll-off, Cinematic DRT's HDR gain weight, 0 in SDR,
    // and Kinematic's and Dynamic's Shadow Correction exponent.
    std::array<float, 4> highlights{};
    // Kinematic's and Dynamic's curve: the final step's ceiling over SDR white, the fit's
    // input scale, the tone scale's input over the fit's, 0 while the fit runs (SDR), and 1
    // for Hill's fit; then, while the fitted ACES 1.1 tone scale replaces the fit (HDR), its
    // log10 nits and slope at each of its 11 knots, two knots to a register.
    std::array<std::array<float, 4>, 7> toneScale{};
    // Cinematic DRT's HDR gain in stops.
    std::array<std::array<float, 4>, kBasecurveGainRegisters> gain{};
    // Saturation Boost, then 1 while Preserve Color ends Kinematic or Dynamic with Ottosson's
    // projection, else 0; the other lanes are free.
    std::array<float, 4> saturation{};
    // Gamut Compression's distance thresholds for red, green and blue and its strength,
    // then its curve's scales for the same channels.
    std::array<std::array<float, 4>, 2> gamut{};
    // The base curve's own curve before the look (BasecurveCurve.hpp): each point's input,
    // output and slope, one to a register, the registers past the last point at an input of
    // 2; then 1 while the curve applies, else 0, its value at 1 and the power that continues
    // it above 1.
    std::array<std::array<float, 4>, kMaximumBasecurvePoints> curvePoints{};
    std::array<float, 4> curveTail{};

    bool operator==(const BasecurveShaderConstants&) const = default;
};

// The selected workflow's constants at a display peak, or for SDR; empty for invalid
// settings or peaks.
[[nodiscard]] std::optional<BasecurveShaderConstants> ComputeBasecurveShaderConstants(
    ProductionToneMapperAlgorithm algorithm, double displayPeakNits, const ToneMapperParameters& parameters) noexcept;
[[nodiscard]] std::optional<BasecurveShaderConstants> ComputeSdrBasecurveShaderConstants(
    ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& parameters) noexcept;

}  // namespace fo4hdr
