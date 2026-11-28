// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/pipeline.py
// Modified by FO4Isotope on 2026-11-29: the private model of the spektrafilm tone
// mapper, spektrafilm's per-pixel film, print and scan chain for one stock pair,
// and SpektraLab's HDR gain curve (JamesQiu2005/SpektraLab@e6fdcdb7). The
// CommonLib exceptions do not apply to this file.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr::film {

using Vec3 = std::array<double, 3>;
// Row-major: out = M * in.
using Mat3 = std::array<double, 9>;

inline constexpr std::size_t kSpectrumSize{81};
inline constexpr std::size_t kCurveSize{256};
inline constexpr std::size_t kHdrGainSamples{256};

enum class OutputGamut : std::uint8_t
{
    bt709,
    bt2020
};

// spektrafilm's CAM16-UCS output gamut compression into one output cube.
struct GamutCompression
{
    double n{};
    double luminanceAdaptation{};
    double nbb{};
    double ncb{};
    double z{};
    double achromaticWhite{};
    Vec3 adaptation{};
    Mat3 rgbToXyz{};
    Mat3 xyzToRgb{};
    double whiteJp{};
    const float* cmax{};
    // SDR's one-sided lightness roll-off toward the output white.
    bool lightness{};
};

// One characteristic curve per channel, on its stock's exposure grid.
using ChannelCurves = std::array<std::array<double, kCurveSize>, 3>;

// Every pixel-independent value of the chain for one output gamut.
struct FilmModel
{
    Mat3 rgbToXyz{};
    ChannelCurves filmCurves{};
    ChannelCurves preCouplerCurves{};
    Mat3 couplers{};
    std::array<double, kSpectrumSize> printLight{};
    std::array<Vec3, kSpectrumSize> paperSensitivity{};
    double printGain{};
    double printCorrection{};
    ChannelCurves printCurves{};
    double scanNormalization{};
    double whiteScale{};
    double blackOffset{};
    Mat3 xyzToRgb{};
    GamutCompression gamut{};
};

// The chain's values at spektrafilm's pipeline taps, for parity tests.
struct FilmStages
{
    Vec3 logExposureFilm{};
    Vec3 densityFilm{};
    Vec3 logExposurePrint{};
    Vec3 densityPrint{};
    Vec3 rgbOut{};
};

// SpektraLab's Enable HDR gain curve ("family A"): log2 gain over log2 Y from
// -12 to 0, and the same table smoothed by 0.12 stop, which its kernels apply.
struct HdrGainCurve
{
    std::array<double, kHdrGainSamples> log2Gain{};
    std::array<double, kHdrGainSamples> smoothed{};
    double headroom{};
    double kneeEv{};
    double kneeLog2Y{};
    double delta{};
    double whiteY{};
};

[[nodiscard]] bool BuildGamutCompression(
    OutputGamut gamut, bool lightness, GamutCompression& compression) noexcept;
[[nodiscard]] Vec3 CompressGamut(const GamutCompression& compression, Vec3 rgb) noexcept;
[[nodiscard]] Vec3 XyzToCam16Ucs(const GamutCompression& compression, Vec3 xyz) noexcept;
[[nodiscard]] Vec3 Cam16UcsToXyz(const GamutCompression& compression, Vec3 jab) noexcept;

// The SDR rendition compresses into BT.709 with the lightness roll-off; the HDR
// rendition into BT.2020 without it.
[[nodiscard]] bool BuildFilmModel(
    OutputGamut gamut, bool lightness, FilmModel& model) noexcept;
[[nodiscard]] Vec3 EvaluateFilm(
    const FilmModel& model, Vec3 sceneLinearBt709, FilmStages* stages = nullptr) noexcept;

// Family A on a medium's neutral ramp: rampEv in stops over the 0.184 mid-grey,
// rising, and rampY its CIE Y. Fails when the medium has no mid-grey, gamma or
// knee, or a white at or above Y = 1.
[[nodiscard]] bool BuildHdrGainCurve(std::span<const double> rampEv, std::span<const double> rampY,
    double headroom, HdrGainCurve& curve) noexcept;
// The linear gain for a pixel of luminance Y, read from the smoothed table.
[[nodiscard]] double HdrGain(const HdrGainCurve& curve, double y) noexcept;

}  // namespace fo4hdr::film
