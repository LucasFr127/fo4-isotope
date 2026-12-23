// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only spektrafilm adaptation in src/tonemap/Spektrafilm.cpp and
// src/tonemap/film/.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <array>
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

// The selected film printed on the selected paper and scanned, compressed into
// BT.2020 with spektrafilm's lightness roll-off, then expanded by SpektraLab's
// HDR gain curve with Y 1 at 203 nits, at SpektrafilmHdrHeadroomEv's headroom:
// the HDR Headroom setting, or with Auto HDR Headroom the display's own, of which
// a display with less headroom over 203 nits shows its share. A print the curve
// cannot model keeps a gain of 1, as SpektraLab shows its SDR picture. Valid
// peaks are kMinimumDisplayPeakNits-kMaximumDisplayPeakNits; creation fails
// otherwise, and where the film model cannot be built: for a film or paper whose
// data is not compiled in, or settings that leave the print without a finite
// gain, re-timing or white correction.
[[nodiscard]] SpektrafilmTransformHandle CreateSpektrafilmTransform(
    double displayPeakNits, const ToneMapperParameters& parameters = {}) noexcept;

// The same print compressed into BT.709 with spektrafilm's lightness roll-off.
[[nodiscard]] SpektrafilmTransformHandle CreateSdrSpektrafilmTransform(
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters) noexcept;

// LUT-bake intermediate for linear Rec.709 scene RGB, before the display clamp:
// absolute display-linear BT.2020 nits in HDR, and BT.709 nits with white at
// kSpektrafilmSdrPeakNits in SDR. Black stays the paper's lifted black.
[[nodiscard]] LinearRgb EvaluateSpektrafilmLutNits(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept;

// EvaluateSpektrafilmLutNits in its two steps. The scanned print, relative
// BT.2020 in HDR and relative BT.709 in SDR, does not depend on the display
// peak, so bakes of one table at several peaks can share it; scaling it to the
// transform's display gives the same result, bit for bit.
[[nodiscard]] LinearRgb EvaluateSpektrafilmPrint(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept;

[[nodiscard]] LinearRgb ScaleSpektrafilmPrint(
    const SpektrafilmTransform& transform, LinearRgb print) noexcept;

// The film developed alone, as net C/M/Y density, and such a density printed and
// scanned as EvaluateSpektrafilmPrint returns it. Film grain moves the density between them.
[[nodiscard]] std::array<double, 3> DevelopSpektrafilm(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept;

[[nodiscard]] LinearRgb PrintSpektrafilmDensity(
    const SpektrafilmTransform& transform, const std::array<double, 3>& density) noexcept;

// The paper Auto Print uses for a film, as SpektraLab recommends it: the film
// profile's target print, except Supra Endura for Ektar 100 and Gold 200 and
// Ultra Endura for Ultramax 400. The default paper for a film not compiled in.
[[nodiscard]] SpektrafilmPrint RecommendedSpektrafilmPrint(SpektrafilmFilm film) noexcept;

}  // namespace fo4hdr
