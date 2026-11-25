// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Jed Smith
// Upstream: jedypod/open-display-transform@d6e81ea69be2bea68ad93fc08bf4b711d1460395/display-transforms/opendrt/OpenDRT.dctl
// Modified by FO4Isotope: the interface of its C++ adaptation of OpenDRT v1.1.0.
// The CommonLib exceptions do not apply to this file.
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

// OpenDRT's Standard look with the Rec.2100 PQ / Rec.2020 (P3 Limited) preset
// at the display peak, with the settings' Display Grey Luminance, Contrast, Toe
// and HDR Purity. Valid peaks are 100-10000 nits; invalid settings fail creation.
[[nodiscard]] OpenDrtTransformHandle CreateOpenDrtTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The Standard look with the sRGB Display / Rec.709 preset at its 100-nit peak,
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
