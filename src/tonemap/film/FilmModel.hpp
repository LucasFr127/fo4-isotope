// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/pipeline.py
// Modified by FO4Isotope on 2026-11-29: the private model of the spektrafilm tone
// mapper, spektrafilm's per-pixel film, print and scan chain for one stock pair,
// and SpektraLab's HDR gain curve (JamesQiu2005/SpektraLab@e6fdcdb7). The
// CommonLib exceptions do not apply to this file.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr::film {

struct NegativeStock;
struct PrintStock;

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
    // spektrafilm's one-sided lightness roll-off toward the output white.
    bool lightness{};
};

// One characteristic curve per channel, on its stock's exposure grid.
using ChannelCurves = std::array<std::array<double, kCurveSize>, 3>;

// Every pixel-independent value of the chain for one output gamut and its settings.
struct FilmModel
{
    const NegativeStock* film{};
    const PrintStock* paper{};
    // The pair's neutral enlarger pack, Kodak CC C/M/Y.
    Vec3 neutralFilters{};
    Mat3 rgbToXyz{};
    // 2^Film Exposure, on the negative's raw exposure.
    double filmExposure{};
    ChannelCurves filmCurves{};
    ChannelCurves preCouplerCurves{};
    Mat3 couplers{};
    bool couplersEnabled{};
    std::array<double, kSpectrumSize> printLight{};
    std::array<Vec3, kSpectrumSize> paperSensitivity{};
    double printGain{};
    // The preflash's raw paper exposure, added after the mid-grey gain.
    Vec3 preflash{};
    double printExposure{};
    double printCorrection{};
    ChannelCurves printCurves{};
    double scanNormalization{};
    // With both scanner corrections off, the scan is left as it is.
    bool scanCorrection{};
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

// The SDR rendition compresses into BT.709 and the HDR rendition into BT.2020,
// both with the lightness roll-off. Fails for a film or print whose data is not
// compiled in, and for settings that leave the print without a finite gain,
// re-timing or white correction.
[[nodiscard]] bool BuildFilmModel(OutputGamut gamut, bool lightness, FilmModel& model,
    const SpektrafilmParameters& parameters = {}) noexcept;
// rgb_to_raw_hanatos2025: each film layer's exposure, scaled so mid-grey is near 1.
[[nodiscard]] Vec3 FilmRaw(const NegativeStock& film, const Mat3& rgbToXyz, const Vec3& rgb) noexcept;
[[nodiscard]] Vec3 EvaluateFilm(
    const FilmModel& model, Vec3 sceneLinearBt709, FilmStages* stages = nullptr) noexcept;
// EvaluateFilm from the negative's density on, for a density the caller has changed.
[[nodiscard]] Vec3 EvaluatePrintScan(
    const FilmModel& model, const Vec3& filmDensity, FilmStages* stages = nullptr) noexcept;
// numpy's np.interp, with the ends held.
[[nodiscard]] double Interpolate(
    double x, std::span<const double> xs, std::span<const double> ys) noexcept;
// _remove_sRGB_cctf: a scanner level's code value as linear Y. colour's sRGB
// EOTF is followed by its sRGB-to-sRGB matrix, which is not quite the identity,
// averaged over the channels.
[[nodiscard]] double DecodeScannerLevel(double level) noexcept;

// Family A on a medium's neutral ramp: rampEv in stops over the 0.184 mid-grey,
// rising, and rampY its CIE Y. Fails when the medium has no mid-grey, gamma or
// knee, or a white at or above Y = 1.
[[nodiscard]] bool BuildHdrGainCurve(std::span<const double> rampEv, std::span<const double> rampY,
    double headroom, HdrGainCurve& curve) noexcept;
// The linear gain for a pixel of luminance Y, read from the smoothed table.
[[nodiscard]] double HdrGain(const HdrGainCurve& curve, double y) noexcept;
// Exposures in stops over the ramp's mid-grey, and the log2 gains read at them.
struct ExposureGains
{
    std::span<const double> ev;
    std::span<double> log2Gain;
};
// Family A read by scene exposure: the expanded curve's log2 gain over the
// medium at each exposure, 0 at and below the knee. Fails as BuildHdrGainCurve does, and
// for spans of different sizes, leaving every gain at 0.
[[nodiscard]] bool BuildHdrExposureGains(std::span<const double> rampEv, std::span<const double> rampY,
    double headroom, const ExposureGains& gains) noexcept;

}  // namespace fo4hdr::film
