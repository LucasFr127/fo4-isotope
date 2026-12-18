// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <memory>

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

// Retain one immutable context per LUT bake; invalid settings fail creation.
[[nodiscard]] Gt7TransformHandle CreateGt7Transform(
    double displayPeakNits,
    const ToneMapperParameters& parameters = {}) noexcept;

// The slope at which the SDR shoulder meets the paper white, CustomToneMappingURP's
// default for the sample's alpha. The sample's 0.25 crosses white at 1.47 times
// the peak input, scene 1.8, and clips everything above it; at 0.01 the same
// shoulder settles onto white.
inline constexpr double kGt7SdrShoulderAlpha{0.01};

// SDR configuration at kGt7SdrPaperWhiteNits: the official algorithm with
// kGt7SdrShoulderAlpha. Parameters follow the SDR ranges.
[[nodiscard]] Gt7TransformHandle CreateSdrGt7Transform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

[[nodiscard]] LinearRgb EvaluateGt7LutNits(
    const Gt7Transform& transform, LinearRgb sceneLinear) noexcept;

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

// LUT-bake intermediate only. The official final peak clamp is deferred to
// sampling, so interpolation does not smooth across an already clipped knee.
// This is not a composition-ready output or a different artistic operator.
[[nodiscard]] LinearRgb EvaluateGt7LutNits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters = {}) noexcept;

// Comparison oracle only. Never use this inverse-BT.709 gamut fit in the
// production shader graph.
[[nodiscard]] LinearRgb MapGt7ToBt709NitsM12(
    LinearRgb sceneLinear,
    double displayPeakNits) noexcept;

}  // namespace fo4hdr
