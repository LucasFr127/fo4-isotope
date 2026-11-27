// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only OpenDRT adaptation in src/tonemap/OpenDrt.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <memory>

namespace fo4hdr {

class OpenDrtTransform;
struct OpenDrtTransformDeleter
{
    void operator()(const OpenDrtTransform* transform) const noexcept;
};
using OpenDrtTransformHandle =
    std::unique_ptr<const OpenDrtTransform, OpenDrtTransformDeleter>;

// The sRGB Display preset's peak, the SDR configuration's white.
inline constexpr double kOpenDrtSdrPeakNits{100.0};

// The OpenDRT look the settings select, at its Look Intensity, with the Rec.2100
// PQ / Rec.2020 (P3 Limited) preset at the display peak and that look's Display
// Grey Luminance, Contrast, Toe and HDR Purity. Valid peaks are 100-10000 nits;
// invalid settings fail creation.
[[nodiscard]] OpenDrtTransformHandle CreateOpenDrtTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The selected look with the sRGB Display / Rec.709 preset at its 100-nit peak,
// where HDR Purity has no effect.
[[nodiscard]] OpenDrtTransformHandle CreateSdrOpenDrtTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// LUT-bake intermediate for linear Rec.709 scene RGB, before the preset's clamp
// and display encoding: absolute display-linear BT.2020 nits in HDR, and BT.709
// nits with white at kOpenDrtSdrPeakNits in SDR. Black stays OpenDRT's lifted
// black.
[[nodiscard]] LinearRgb EvaluateOpenDrtLutNits(
    const OpenDrtTransform& transform, LinearRgb sceneLinear) noexcept;

}  // namespace fo4hdr
