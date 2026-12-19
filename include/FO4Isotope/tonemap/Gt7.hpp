// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <memory>
#include <optional>

namespace fo4hdr {

class Gt7Transform;
struct Gt7TransformDeleter
{
    void operator()(const Gt7Transform* transform) const noexcept;
};
using Gt7TransformHandle =
    std::unique_ptr<const Gt7Transform, Gt7TransformDeleter>;

// The official sample's SDR paper white: initializeAsSDR maps it to output 1.
// It is also the lowest supported peak.
inline constexpr double kGt7SdrPaperWhiteNits{250.0};

// One immutable evaluation context; invalid settings fail creation.
[[nodiscard]] Gt7TransformHandle CreateGt7Transform(
    double displayPeakNits,
    const ToneMapperParameters& parameters = {}) noexcept;

// SDR configuration at kGt7SdrPaperWhiteNits. Parameters follow the SDR ranges.
[[nodiscard]] Gt7TransformHandle CreateSdrGt7Transform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

[[nodiscard]] LinearRgb EvaluateGt7Nits(
    const Gt7Transform& transform, LinearRgb sceneLinear) noexcept;

// The prepared curve and color volume in the lanes of Fo4HdrGt7Constants
// (Gt7Constants.hlsli), in GT7's 100-nit framebuffer units.
struct Gt7ShaderConstants
{
    // Toe strength, the shoulder's start, and the shoulder's A and B.
    std::array<float, 4> curve{};
    // The shoulder's C, the toe's end (the sample's mid point), its reciprocal, and the peak.
    std::array<float, 4> shoulder{};
    // The fade's gain and offset on ICtCp intensity, the blend ratio, and padding.
    std::array<float, 4> color{};
    bool operator==(const Gt7ShaderConstants&) const = default;
};

// Empty for settings or peaks GT7 rejects.
[[nodiscard]] std::optional<Gt7ShaderConstants> ComputeGt7ShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept;
// At kGt7SdrPaperWhiteNits; empty for settings outside the SDR ranges.
[[nodiscard]] std::optional<Gt7ShaderConstants> ComputeSdrGt7ShaderConstants(
    const ToneMapperParameters& parameters) noexcept;

// Preserves the official HDR/ICtCp input and output contract: linear Rec.2020
// framebuffer values where 1.0 represents 100 cd/m². Valid peaks are 250-10000.
[[nodiscard]] LinearRgb MapGt7ReferenceRec2020(
    LinearRgb framebufferRec2020,
    double displayPeakNits) noexcept;

// Scene-linear BT.709 uses a fixed 203-nit reference. The native Rec.2020
// result is published as contained absolute linear BT.2020 nits. UI white
// remains independent.
[[nodiscard]] LinearRgb MapGt7ToBt2020Nits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters = {}) noexcept;

// Without the official final peak clamp, which MapGt7ToBt2020Nits applies.
// This is not a composition-ready output or a different artistic operator.
[[nodiscard]] LinearRgb EvaluateGt7Nits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters = {}) noexcept;

// Comparison oracle only. Never use this inverse-BT.709 gamut fit in the
// production shader graph.
[[nodiscard]] LinearRgb MapGt7ToBt709NitsM12(
    LinearRgb sceneLinear,
    double displayPeakNits) noexcept;

}  // namespace fo4hdr
