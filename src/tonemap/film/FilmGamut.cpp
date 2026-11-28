// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Hanze Qiu
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/engine/src/core/cam16.cpp
// Modified by FO4Isotope on 2026-11-29: SpektraLab's double-precision CAM16-UCS
// forward and inverse, which match Colour's XYZ_to_CAM16UCS and
// CAM16UCS_to_XYZ under spektrafilm's viewing conditions, joined with
// spektrafilm's compress_rgb_cam16ucs_chroma (andreavolpato/spektrafilm@3bb2c2d2,
// src/spektrafilm/utils/gamut_compression.py): its lightness roll-off, C_max
// lookup and chroma knee. The C_max tables are compiled data instead of
// bisected at setup, and the per-colourspace setup takes compiled matrices.
// SpektraLab's code is GPL-3.0-or-later and used here as GPL-3.0-only. The
// CommonLib exceptions do not apply to this file.

#include "FilmModel.hpp"

#include "FilmData.generated.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace fo4hdr::film {
namespace {

// gamut_compression._CAM16UCS_L_A / _Y_B and Colour's Average surround.
constexpr double kAdaptingLuminance{64.0};
constexpr double kBackgroundLuminance{20.0};
constexpr double kSurroundF{1.0};
constexpr double kSurroundC{0.69};
constexpr double kSurroundNc{1.0};
// spektrafilm's reinhard_knee: threshold, limit and power.
struct Knee
{
    double threshold;
    double limit;
    double power;
};

// OutputGamutCompressSpec's chroma knee and lightness compression.
constexpr Knee kChromaKnee{0.0, 1.0, 6.0};
constexpr Knee kLightnessKnee{0.7, 1.0, 2.2};
// _get_output_c_max_table's grid: J' from 1 to 110, hues from -pi without the endpoint.
constexpr double kCmaxLightnessLow{1.0};
constexpr double kCmaxLightnessHigh{110.0};

// colour.appearance.cam16.MATRIX_16.
constexpr Mat3 kM16{
    0.401288, 0.650173, -0.051461,
    -0.250268, 1.204414, 0.045854,
    -0.002079, 0.048952, 0.953127};

[[nodiscard]] Vec3 Apply(const Mat3& matrix, const Vec3& value) noexcept
{
    return {matrix[0] * value[0] + matrix[1] * value[1] + matrix[2] * value[2],
        matrix[3] * value[0] + matrix[4] * value[1] + matrix[5] * value[2],
        matrix[6] * value[0] + matrix[7] * value[1] + matrix[8] * value[2]};
}

// Colour builds the inverse with np.linalg.inv; the published eight-digit
// inverse moves the C_max bisection's in-gamut test, so it is derived.
[[nodiscard]] Mat3 Inverse(const Mat3& m) noexcept
{
    const double c00 = m[4] * m[8] - m[5] * m[7];
    const double c01 = m[5] * m[6] - m[3] * m[8];
    const double c02 = m[3] * m[7] - m[4] * m[6];
    const double determinant = m[0] * c00 + m[1] * c01 + m[2] * c02;
    return {c00 / determinant, (m[2] * m[7] - m[1] * m[8]) / determinant,
        (m[1] * m[5] - m[2] * m[4]) / determinant,
        c01 / determinant, (m[0] * m[8] - m[2] * m[6]) / determinant,
        (m[2] * m[3] - m[0] * m[5]) / determinant,
        c02 / determinant, (m[1] * m[6] - m[0] * m[7]) / determinant,
        (m[0] * m[4] - m[1] * m[3]) / determinant};
}

const Mat3& M16Inverse() noexcept
{
    static const Mat3 inverse = Inverse(kM16);
    return inverse;
}

[[nodiscard]] double Sign(double value) noexcept
{
    return value < 0.0 ? -1.0 : (value > 0.0 ? 1.0 : 0.0);
}

// colour.algebra.spow: the sign kept, as for a negative achromatic response.
[[nodiscard]] double SignedPower(double value, double power) noexcept
{
    return Sign(value) * std::pow(std::abs(value), power);
}

[[nodiscard]] double AdaptedResponse(const GamutCompression& compression, double coneResponse) noexcept
{
    const double f =
        std::pow(compression.luminanceAdaptation * std::abs(coneResponse) / 100.0, 0.42);
    return 400.0 * Sign(coneResponse) * f / (27.13 + f) + 0.1;
}

// Identity up to the threshold, asymptotic to the limit.
[[nodiscard]] double ReinhardKnee(double value, const Knee& knee) noexcept
{
    if (!(value > knee.threshold)) return value;
    const double scale = knee.limit - knee.threshold;
    const double x = (value - knee.threshold) / scale;
    return knee.threshold +
        scale * x / std::pow(1.0 + std::pow(x, knee.power), 1.0 / knee.power);
}

// _c_max_lookup at a CAM16-UCS color: bilinear in J' (clamped) and hue (wrapped).
[[nodiscard]] double LookupCmax(const GamutCompression& compression, const Vec3& jab) noexcept
{
    constexpr auto lightnessCount = static_cast<int>(data::kCmaxLightnessCount);
    constexpr auto hueCount = static_cast<int>(data::kCmaxHueCount);
    const float* table = compression.cmax;
    const double lightness = std::clamp(jab[0], kCmaxLightnessLow, kCmaxLightnessHigh);
    const double hue = std::atan2(jab[2], jab[1]);
    const double hueStep = 2.0 * std::numbers::pi / static_cast<double>(hueCount);
    const double hueIndex = (hue + std::numbers::pi) / hueStep;
    const double hueFloor = std::floor(hueIndex);
    const int hueLow = ((static_cast<int>(hueFloor) % hueCount) + hueCount) % hueCount;
    const int hueHigh = (hueLow + 1) % hueCount;
    const double hueFraction = hueIndex - hueFloor;
    const double lightnessIndex = (lightness - kCmaxLightnessLow) /
        (kCmaxLightnessHigh - kCmaxLightnessLow) * static_cast<double>(lightnessCount - 1);
    const int lightnessLow =
        std::clamp(static_cast<int>(std::floor(lightnessIndex)), 0, lightnessCount - 2);
    const double lightnessFraction = lightnessIndex - static_cast<double>(lightnessLow);
    const auto at = [table](int row, int column) noexcept {
        return static_cast<double>(table[row * hueCount + column]);
    };
    return at(lightnessLow, hueLow) * (1.0 - lightnessFraction) * (1.0 - hueFraction) +
        at(lightnessLow, hueHigh) * (1.0 - lightnessFraction) * hueFraction +
        at(lightnessLow + 1, hueLow) * lightnessFraction * (1.0 - hueFraction) +
        at(lightnessLow + 1, hueHigh) * lightnessFraction * hueFraction;
}

}  // namespace

bool BuildGamutCompression(
    OutputGamut gamut, bool lightness, GamutCompression& compression) noexcept
{
    compression = {};
    const auto& white = data::kCam16WhiteXyz;
    const Vec3 white100{white[0] * 100.0, white[1] * 100.0, white[2] * 100.0};
    const double whiteY = white100[1];
    // CIE 159:2004's viewing-condition parameters and degree of adaptation.
    compression.n = kBackgroundLuminance / whiteY;
    const double k = 1.0 / (5.0 * kAdaptingLuminance + 1.0);
    const double k4 = k * k * k * k;
    compression.luminanceAdaptation = 0.2 * k4 * (5.0 * kAdaptingLuminance) +
        0.1 * (1.0 - k4) * (1.0 - k4) * std::cbrt(5.0 * kAdaptingLuminance);
    compression.nbb = 0.725 * std::pow(1.0 / compression.n, 0.2);
    compression.ncb = compression.nbb;
    compression.z = 1.48 + std::sqrt(compression.n);
    const double degree = std::clamp(
        kSurroundF * (1.0 - (1.0 / 3.6) * std::exp((-kAdaptingLuminance - 42.0) / 92.0)), 0.0, 1.0);
    const auto coneWhite = Apply(kM16, white100);
    Vec3 adaptedWhite{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        compression.adaptation[channel] = degree * whiteY / coneWhite[channel] + 1.0 - degree;
        adaptedWhite[channel] =
            AdaptedResponse(compression, compression.adaptation[channel] * coneWhite[channel]);
    }
    compression.achromaticWhite = (2.0 * adaptedWhite[0] + adaptedWhite[1] +
        adaptedWhite[2] / 20.0 - 0.305) * compression.nbb;
    const bool narrow = gamut == OutputGamut::bt709;
    compression.rgbToXyz = narrow ? data::kBt709ToXyz : data::kBt2020ToXyz;
    compression.xyzToRgb = narrow ? data::kXyzToBt709 : data::kXyzToBt2020;
    compression.cmax = narrow ? data::kCmaxBt709.data() : data::kCmaxBt2020.data();
    compression.lightness = lightness;
    compression.whiteJp = XyzToCam16Ucs(compression, white)[0];
    return std::isfinite(compression.whiteJp) && compression.whiteJp > 0.0;
}

Vec3 XyzToCam16Ucs(const GamutCompression& compression, Vec3 xyz) noexcept
{
    for (auto& component : xyz) component *= 100.0;
    const auto cone = Apply(kM16, xyz);
    Vec3 adapted{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        adapted[channel] =
            AdaptedResponse(compression, compression.adaptation[channel] * cone[channel]);
    const double a = adapted[0] - 12.0 * adapted[1] / 11.0 + adapted[2] / 11.0;
    const double b = (adapted[0] + adapted[1] - 2.0 * adapted[2]) / 9.0;
    const double hue = std::atan2(b, a);
    const double eccentricity = 0.25 * (std::cos(hue + 2.0) + 3.8);
    const double achromatic =
        (2.0 * adapted[0] + adapted[1] + adapted[2] / 20.0 - 0.305) * compression.nbb;
    const double lightness = 100.0 * SignedPower(achromatic / compression.achromaticWhite,
        kSurroundC * compression.z);
    const double denominator = adapted[0] + adapted[1] + 21.0 * adapted[2] / 20.0;
    const double t = denominator != 0.0 ?
        (50000.0 / 13.0 * kSurroundNc * compression.ncb * eccentricity * std::sqrt(a * a + b * b)) /
            denominator : 0.0;
    const double chroma = t > 0.0 ? std::pow(t, 0.9) * std::sqrt(std::abs(lightness) / 100.0) *
        std::pow(1.64 - std::pow(0.29, compression.n), 0.73) : 0.0;
    const double colourfulness = chroma * std::pow(compression.luminanceAdaptation, 0.25);
    const double colourfulnessUcs = (1.0 / 0.0228) * std::log(1.0 + 0.0228 * colourfulness);
    return {1.7 * lightness / (1.0 + 0.007 * lightness),
        colourfulnessUcs * std::cos(hue), colourfulnessUcs * std::sin(hue)};
}

Vec3 Cam16UcsToXyz(const GamutCompression& compression, Vec3 jab) noexcept
{
    const double lightness = jab[0] / (1.7 - 0.007 * jab[0]);
    const double colourfulnessUcs = std::hypot(jab[1], jab[2]);
    const double hue = std::atan2(jab[2], jab[1]);
    const double colourfulness = (std::exp(colourfulnessUcs * 0.0228) - 1.0) / 0.0228;
    const double chroma = colourfulness / std::pow(compression.luminanceAdaptation, 0.25);
    const double root = std::sqrt(std::abs(lightness) / 100.0);
    const double eccentricityC = std::pow(1.64 - std::pow(0.29, compression.n), 0.73);
    const double t = root > 0.0 && chroma > 0.0 ?
        std::pow(chroma / (root * eccentricityC), 1.0 / 0.9) : 0.0;
    const double eccentricity = 0.25 * (std::cos(hue + 2.0) + 3.8);
    const double achromatic = compression.achromaticWhite *
        SignedPower(lightness / 100.0, 1.0 / (kSurroundC * compression.z));
    const double cosine = std::cos(hue);
    const double sine = std::sin(hue);
    const double p2 = achromatic / compression.nbb + 0.305;
    constexpr double p3 = 21.0 / 20.0;
    double a = 0.0;
    double b = 0.0;
    if (t != 0.0)
    {
        // The CIECAM inverse's 460/1403 normalisation factors.
        const double p1 = ((50000.0 / 13.0) * kSurroundNc * compression.ncb * eccentricity) / t;
        if (std::abs(sine) >= std::abs(cosine))
        {
            const double p4 = p1 / sine;
            b = (p2 * (2.0 + p3) * (460.0 / 1403.0)) /
                (p4 + (2.0 + p3) * (220.0 / 1403.0) * (cosine / sine) - (27.0 / 1403.0) +
                    p3 * (6300.0 / 1403.0));
            a = b * (cosine / sine);
        }
        else
        {
            const double p5 = p1 / cosine;
            a = (p2 * (2.0 + p3) * (460.0 / 1403.0)) /
                (p5 + (2.0 + p3) * (220.0 / 1403.0) -
                    ((27.0 / 1403.0) - p3 * (6300.0 / 1403.0)) * (sine / cosine));
            b = a * (sine / cosine);
        }
    }
    const Vec3 adapted{(460.0 * p2 + 451.0 * a + 288.0 * b) / 1403.0,
        (460.0 * p2 - 891.0 * a - 261.0 * b) / 1403.0,
        (460.0 * p2 - 220.0 * a - 6300.0 * b) / 1403.0};
    Vec3 cone{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        // Colour's unguarded inverse compression: past 400 the response stays signed.
        const double response = adapted[channel] - 0.1;
        const double base = (27.13 * std::abs(response)) / (400.0 - std::abs(response));
        cone[channel] = (100.0 / compression.luminanceAdaptation) * Sign(response) *
            SignedPower(base, 1.0 / 0.42) / compression.adaptation[channel];
    }
    auto xyz = Apply(M16Inverse(), cone);
    for (auto& component : xyz) component /= 100.0;
    return xyz;
}

Vec3 CompressGamut(const GamutCompression& compression, Vec3 rgb) noexcept
{
    auto jab = XyzToCam16Ucs(compression, Apply(compression.rgbToXyz, rgb));
    if (compression.lightness)
        jab[0] = compression.whiteJp * ReinhardKnee(jab[0] / compression.whiteJp, kLightnessKnee);
    const double chroma = std::hypot(jab[1], jab[2]);
    const double hue = std::atan2(jab[2], jab[1]);
    const double limit = std::max(LookupCmax(compression, jab), 1e-9);
    const double compressed = ReinhardKnee(chroma / limit, kChromaKnee) * limit;
    const Vec3 mapped{jab[0], compressed * std::cos(hue), compressed * std::sin(hue)};
    return Apply(compression.xyzToRgb, Cam16UcsToXyz(compression, mapped));
}

}  // namespace fo4hdr::film
