// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only darktable sigmoid adaptation in src/tonemap/Sigmoid.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <array>
#include <memory>
#include <optional>

namespace fo4hdr {

class SigmoidTransform;
struct SigmoidTransformDeleter
{
    void operator()(const SigmoidTransform* transform) const noexcept;
};
using SigmoidTransformHandle = std::unique_ptr<const SigmoidTransform, SigmoidTransformDeleter>;

// darktable's reference white, 1.0 of its output, the SDR configuration's white.
inline constexpr double kSigmoidSdrPeakNits{kSceneReferenceWhiteNits};

// darktable sigmoid at the selected look's settings with "follow output peak": the
// target white scaled by the display's headroom over 203 nits. Valid peaks are
// kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; invalid settings fail
// creation.
[[nodiscard]] SigmoidTransformHandle CreateSigmoidTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The same curve at a headroom of 1, upstream's SDR output.
[[nodiscard]] SigmoidTransformHandle CreateSdrSigmoidTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// The CPU reference for linear Rec.709 scene RGB, before any clamp: absolute
// display-linear BT.2020 nits, 1.0 of darktable's output being 203 nits. Black is
// the target black.
[[nodiscard]] LinearRgb EvaluateSigmoidNits(
    const SigmoidTransform& transform, LinearRgb sceneLinear) noexcept;

// What the shaders read to evaluate sigmoid per pixel (SigmoidConstants.hlsli).
struct SigmoidShaderConstants
{
    // The white and black targets, the paper exposure and the film fog.
    std::array<float, 4> curve0{};
    // The film and paper powers, hue preservation and 1 for RGB Ratio.
    std::array<float, 4> curve1{};
    // The rows of the base-to-rendering and rendering-to-base matrices, acting on a
    // column of linear Rec.2020 RGB; Per Channel only.
    std::array<std::array<float, 4>, 3> baseToRendering{};
    std::array<std::array<float, 4>, 3> renderingToBase{};

    bool operator==(const SigmoidShaderConstants&) const = default;
};

// The selected look's constants at a display peak, or at a headroom of 1 for SDR;
// empty for invalid settings or peaks.
[[nodiscard]] std::optional<SigmoidShaderConstants> ComputeSigmoidShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept;
[[nodiscard]] std::optional<SigmoidShaderConstants> ComputeSdrSigmoidShaderConstants(
    const ToneMapperParameters& parameters) noexcept;

}  // namespace fo4hdr
