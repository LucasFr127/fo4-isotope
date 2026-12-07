// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the AGPL-3.0-only flim adaptation in src/tonemap/Flim.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace fo4hdr {

class FlimTransform;
struct FlimTransformDeleter
{
    void operator()(const FlimTransform* transform) const noexcept;
};
using FlimTransformHandle = std::unique_ptr<const FlimTransform, FlimTransformDeleter>;

// flim at the selected look's settings. Its display-linear BT.709 picture, white at 1,
// is the SDR output; HDR expands that picture with SpektraLab's family A gain curve,
// Y 1 at 203 nits, at FlimHdrHeadroomEv's headroom and the display's share of it. A
// picture the curve cannot model keeps a gain of 1. Valid peaks are
// kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; invalid settings fail creation.
[[nodiscard]] FlimTransformHandle CreateFlimTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The SDR picture alone.
[[nodiscard]] FlimTransformHandle CreateSdrFlimTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// The CPU reference for linear Rec.709 scene RGB, before the display's containment:
// absolute display-linear BT.2020 nits, 1.0 of flim's output being 203 nits.
[[nodiscard]] LinearRgb EvaluateFlimNits(const FlimTransform& transform, LinearRgb sceneLinear) noexcept;

// The HDR gain table's registers: 256 samples, four to a register.
inline constexpr std::size_t kFlimGainRegisters{64};

// What the shaders read to evaluate flim per pixel (FlimConstants.hlsli), 80 registers.
struct FlimShaderConstants
{
    // The rows of the matrix into the extended gamut and of its inverse, acting on a
    // column of linear Rec.709 RGB.
    std::array<std::array<float, 4>, 3> inset{};
    std::array<std::array<float, 4>, 3> outset{};
    // xyz: the pre-exposure gain times the pre-formation filter.
    std::array<float, 4> preGain{};
    // xyz: the print's backlight in the extended gamut.
    std::array<float, 4> backlight{};
    // xyz: the reciprocal of the print's white.
    std::array<float, 4> whiteInverse{};
    // xyz: the post-formation filter.
    std::array<float, 4> postFilter{};
    // xyz: the normalized luminance weights; w: the black point.
    std::array<float, 4> weights{};
    // The negative's exposure gain and density, then the print's.
    std::array<float, 4> stages{};
    // 2^log2 minimum, log2 minimum, 1 / (log2 maximum - log2 minimum) and Midtone
    // Saturation's factor.
    std::array<float, 4> range{};
    // The curve's toe: 1 / toe x, toe y, its power and toe x.
    std::array<float, 4> toe{};
    // Its shoulder: 1 / (1 - shoulder x), 1 - shoulder y, its power and shoulder x.
    std::array<float, 4> shoulder{};
    // Its straight part's slope and intercept, and the HDR gain's display weight, 0 in
    // SDR; w is padding.
    std::array<float, 4> straight{};
    // The HDR gain in stops over log2 Y from -12 to 0.
    std::array<std::array<float, 4>, kFlimGainRegisters> gain{};

    bool operator==(const FlimShaderConstants&) const = default;
};

// The selected look's constants at a display peak, or without the gain for SDR;
// empty for invalid settings or peaks.
[[nodiscard]] std::optional<FlimShaderConstants> ComputeFlimShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept;
[[nodiscard]] std::optional<FlimShaderConstants> ComputeSdrFlimShaderConstants(
    const ToneMapperParameters& parameters) noexcept;

}  // namespace fo4hdr
