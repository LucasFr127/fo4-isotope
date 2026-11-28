// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only spektrafilm adaptation in src/tonemap/Spektrafilm.cpp and
// src/tonemap/film/.
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"

#include <memory>

namespace fo4hdr {

class SpektrafilmTransform;
struct SpektrafilmTransformDeleter
{
    void operator()(const SpektrafilmTransform* transform) const noexcept;
};
using SpektrafilmTransformHandle =
    std::unique_ptr<const SpektrafilmTransform, SpektrafilmTransformDeleter>;

// The SDR rendition's display white.
inline constexpr double kSpektrafilmSdrPeakNits{100.0};

// Kodak Portra 400 printed on Kodak Portra Endura and scanned, compressed into
// BT.2020 without the SDR lightness roll-off, then expanded by SpektraLab's HDR
// gain curve from a 203-nit print white to the display peak. Valid peaks are
// kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; creation fails otherwise.
[[nodiscard]] SpektrafilmTransformHandle CreateSpektrafilmTransform(
    double displayPeakNits) noexcept;

// The same print compressed into BT.709 with spektrafilm's lightness roll-off.
[[nodiscard]] SpektrafilmTransformHandle CreateSdrSpektrafilmTransform() noexcept;

// LUT-bake intermediate for linear Rec.709 scene RGB, before the display clamp:
// absolute display-linear BT.2020 nits in HDR, and BT.709 nits with white at
// kSpektrafilmSdrPeakNits in SDR. Black stays the paper's lifted black.
[[nodiscard]] LinearRgb EvaluateSpektrafilmLutNits(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept;

}  // namespace fo4hdr
