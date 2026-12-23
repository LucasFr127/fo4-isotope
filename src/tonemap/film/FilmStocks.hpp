// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/params_builder.py
// Modified by FO4Isotope on 2026-11-29: the films and print papers of the
// spektrafilm tone mapper, the stock data its private film chain reads, with
// each stock's illuminant-dependent tables as params_builder.py's profiles
// select them. The CommonLib exceptions do not apply to this file.
#pragma once

#include "FilmModel.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace fo4hdr::film {

inline constexpr std::size_t kTcLutValues{192U * 192U * 3U};

// A profile's use, which decides the film's base and so how far its halation spreads, and
// how well its anti-halation layer keeps that light from coming back.
enum class FilmUse : std::uint8_t
{
    still,
    cine
};
enum class AntiHalation : std::uint8_t
{
    strong,
    weak
};

// A negative's spektrafilm profile id, its characteristic curves on their
// exposure grid, whole and by emulsion sub-layer, its dye and base spectral
// densities, its hanatos2025 film exposure table, linear BT.709 and colour's
// sRGB to XYZ, CAT16-adapted to its reference illuminant, and its profile's
// target print, use and anti-halation layer.
struct NegativeStock
{
    std::string_view id;
    std::span<const double, kCurveSize> logExposure;
    std::span<const double, kCurveSize * 3U> densityCurves;
    std::span<const double, kCurveSize * 9U> densityCurveLayers;
    std::span<const double, kSpectrumSize * 3U> channelDensity;
    std::span<const double, kSpectrumSize> baseDensity;
    std::span<const float, kTcLutValues> tcLut;
    Mat3 rgbToXyz;
    Mat3 srgbToXyz;
    SpektrafilmPrint targetPrint;
    FilmUse use;
    AntiHalation antiHalation;
};

// A paper's spektrafilm profile id, its sampled curves, its CDF-sum curve model
// by channel and layer, its dye and base spectral densities, its log10 spectral
// sensitivities, and its viewing illuminant with XYZ under it to linear BT.709
// and BT.2020 by CAT02.
struct PrintStock
{
    std::string_view id;
    std::span<const double, kCurveSize> logExposure;
    std::span<const double, kCurveSize * 3U> densityCurves;
    std::span<const double, 9> curveCenters;
    std::span<const double, 9> curveAmplitudes;
    std::span<const double, 9> curveSigmas;
    std::span<const double, kSpectrumSize * 3U> channelDensity;
    std::span<const double, kSpectrumSize> baseDensity;
    std::span<const double, kSpectrumSize * 3U> logSensitivity;
    std::span<const double, kSpectrumSize> viewingIlluminant;
    Mat3 xyzToBt709;
    Mat3 xyzToBt2020;
};

// Null for a film or paper outside the settings' stocks.
[[nodiscard]] const NegativeStock* FindNegativeStock(SpektrafilmFilm film) noexcept;
[[nodiscard]] const PrintStock* FindPrintStock(SpektrafilmPrint print) noexcept;
// The neutral enlarger pack, Kodak CC C/M/Y, for the film on the print under
// TH-KG3, from spektrafilm's database; null outside the settings' stocks.
[[nodiscard]] const Vec3* FindNeutralPrintFilters(SpektrafilmFilm film, SpektrafilmPrint print) noexcept;

}  // namespace fo4hdr::film
