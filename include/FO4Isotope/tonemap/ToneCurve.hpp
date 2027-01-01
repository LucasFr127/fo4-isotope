// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Tone Curve after the tone mapper: its brightness scale, the curve through its points
// and what the shaders read of it.
#pragma once

#include "FO4Isotope/config/ToneCurveSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// The scale of a curve's levels: sRGB's codes for light up to white, both 1, and above it a logarithm that starts
// with their slope and puts +4 EV at 500 of 255. Light below black counts as black.
[[nodiscard]] double ToneCurveLevel(double light) noexcept;
[[nodiscard]] double ToneCurveLight(double level) noexcept;

// A picture's levels as the percentages of points: up to white the same in every picture, and above it stretched to
// where the picture ends.
struct ToneCurveScale
{
    // The level of the brightest light that the picture shows; white in SDR.
    double top{1.0};

    // For a display with this peak.
    [[nodiscard]] static ToneCurveScale UpTo(double displayPeakNits) noexcept;
    [[nodiscard]] double Level(double percent) const noexcept;
    [[nodiscard]] double Percent(double level) const noexcept;
};

// A curve in levels: its points' inputs, and from each to the next the cubic a + d(b + d(c + de)) of the distance d
// from it. Past the last point it goes on beside the line that changes nothing.
struct ToneCurveFit
{
    std::array<double, kMaximumToneCurvePoints> inputs{};
    std::array<std::array<double, 4>, kMaximumToneCurvePoints> cubics{};
    std::size_t count{};
};

// The curve passes through its points and never falls (Fritsch and Carlson 1980). With a point at white the tones that it
// keeps below white are the same on every display, unless the limit against falling acts on the slope there.
[[nodiscard]] ToneCurveFit FitToneCurve(const ToneCurve& curve, const ToneCurveScale& scale) noexcept;
[[nodiscard]] double EvaluateToneCurve(const ToneCurveFit& fit, double level) noexcept;

// The curve for a picture that ends at white or at the peak. From HDR to SDR the part above white goes, and white gets
// the output that it has in HDR on this scale. From SDR to HDR the picture above white keeps the distance that white has
// from the straight line.
[[nodiscard]] ToneCurve ToneCurveEndingAt(
    const ToneCurve& curve, double endPercent, const ToneCurveScale& hdr) noexcept;

// The day's curves, then the night's.
inline constexpr std::size_t kToneCurveFits{2 * kToneCurveCount};

// As shaders/tonemap/ToneCurveConstants.hlsli reads them; without a curve all stay as they are here.
struct ToneCurveShaderConstants
{
    // 1 for the main curve and 2 for red's, green's and blue's.
    std::uint32_t active{};
    float saturation{1.0F};
    // How far the night's curves have come in; 0 leaves them out.
    float nightShare{};
    // How far the game's own fade to black has come, 0 to 1, which only the LUT pass's per-draw constants set.
    float fadeToBlack{};
    // What all curves together and, in the last lane, the main one alone make of black, as light.
    std::array<float, 4> black{};
    // Each curve's inputs, four to a register and unused ones out of reach, then the cubic from each.
    std::array<std::array<float, 4>, kToneCurveFits * kMaximumToneCurvePoints / 4> inputs{};
    std::array<std::array<float, 4>, kToneCurveFits * kMaximumToneCurvePoints> cubics{};
};
static_assert(sizeof(ToneCurveShaderConstants) == 1312);

inline constexpr std::uint32_t kMainToneCurve{1U};
inline constexpr std::uint32_t kChannelToneCurves{2U};

// For HDR, up to this peak, and for SDR, which ends at white.
[[nodiscard]] ToneCurveShaderConstants ComputeToneCurveShaderConstants(
    const ToneCurveSettings& settings, double displayPeakNits) noexcept;
[[nodiscard]] ToneCurveShaderConstants ComputeSdrToneCurveShaderConstants(const ToneCurveSettings& settings) noexcept;

}  // namespace fo4hdr
