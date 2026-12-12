// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only libre-dt-lab 3D Colorimetric Film adaptation in
// src/tonemap/Dcf.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <array>
#include <memory>
#include <optional>

namespace fo4hdr {

class DcfTransform;
struct DcfTransformDeleter
{
    void operator()(const DcfTransform* transform) const noexcept;
};
using DcfTransformHandle = std::unique_ptr<const DcfTransform, DcfTransformDeleter>;

// 3DCF at its settings, its input 0.7 EV under upstream's. SDR is upstream's picture for
// an sRGB display target, white at 100 nits, with Ottosson's final step in place of
// upstream's gamut compression. HDR runs its ACES 2 tone scale at twice the
// display peak, scaled by Curve Peak, normalized by the peak, so white is the peak.
// Valid peaks are kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; invalid settings
// fail creation.
[[nodiscard]] DcfTransformHandle CreateDcfTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;
[[nodiscard]] DcfTransformHandle CreateSdrDcfTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// The CPU reference for linear Rec.709 scene RGB: absolute display-linear BT.2020 nits,
// SDR white at 100 nits, clamped to the display peak in HDR; SDR output still needs its
// BT.709 conversion and clamp. Its final step is Ottosson's projection toward the cusp, into
// the sRGB target in SDR and into BT.2020 at the peak in HDR.
[[nodiscard]] LinearRgb EvaluateDcfNits(const DcfTransform& transform, LinearRgb sceneLinear) noexcept;

// The same input's working values before the final step and the look: working Rec.2020 with
// white at 1, the SDR white or the display peak. Upstream's st_gamut_compress,
// st_output_gamut_protect and look on it give upstream's output.
[[nodiscard]] LinearRgb EvaluateDcfPicture(const DcfTransform& transform, LinearRgb sceneLinear) noexcept;

// What the shaders read to evaluate 3DCF per pixel (DcfConstants.hlsli), 8 registers.
struct DcfShaderConstants
{
    // The tone scale's s2, m2, g and t1.
    std::array<float, 4> toneScale{};
    // 100 nits over the normalizing luminance, the output scale, 1 for the monochrome
    // look; w is padding.
    std::array<float, 4> output{};
    // The S-curve's contrast and pivot, the toe and shoulder powers.
    std::array<float, 4> curve{};
    // Gamma's power, vibrance, chromatic boost and the highlight hue rotation.
    std::array<float, 4> grade{};
    // Highlight roll-off, its threshold, the gamut knee and steepness.
    std::array<float, 4> rollOff{};
    // The look's rows on working Rec.2020, blended by Look Intensity; the first row's w
    // is 1 while a look applies.
    std::array<std::array<float, 4>, 3> look{};

    bool operator==(const DcfShaderConstants&) const = default;
};

[[nodiscard]] std::optional<DcfShaderConstants> ComputeDcfShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept;
[[nodiscard]] std::optional<DcfShaderConstants> ComputeSdrDcfShaderConstants(
    const ToneMapperParameters& parameters) noexcept;

}  // namespace fo4hdr
