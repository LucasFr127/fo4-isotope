// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only darktable sigmoid adaptation in src/tonemap/Sigmoid.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <memory>

namespace fo4hdr {

class SigmoidTransform;
struct SigmoidTransformDeleter
{
    void operator()(const SigmoidTransform* transform) const noexcept;
};
using SigmoidTransformHandle = std::unique_ptr<const SigmoidTransform, SigmoidTransformDeleter>;

// darktable's reference white, 1.0 of its output, the SDR configuration's white.
inline constexpr double kSigmoidSdrPeakNits{kSceneReferenceWhiteNits};

// darktable sigmoid at its settings with "follow output peak": the target white
// scaled by the display's headroom over 203 nits. Valid peaks are
// kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; invalid settings fail
// creation.
[[nodiscard]] SigmoidTransformHandle CreateSigmoidTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The same curve at a headroom of 1, upstream's SDR output.
[[nodiscard]] SigmoidTransformHandle CreateSdrSigmoidTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// LUT-bake intermediate for linear Rec.709 scene RGB, before any clamp: absolute
// display-linear BT.2020 nits, 1.0 of darktable's output being 203 nits. Black is
// the target black.
[[nodiscard]] LinearRgb EvaluateSigmoidLutNits(
    const SigmoidTransform& transform, LinearRgb sceneLinear) noexcept;

}  // namespace fo4hdr
