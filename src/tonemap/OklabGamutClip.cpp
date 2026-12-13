// SPDX-License-Identifier: MIT
// Copyright (c) 2021 Björn Ottosson
// Upstream: bottosson/bottosson.github.io@7561fbab5c8b982020ed212aebb0b8620c44b228/posts/gamutclipping/index.html
// linear_srgb_to_oklab(), oklab_to_linear_srgb(), compute_max_saturation(), find_cusp(),
// find_gamut_intersection(), gamut_clip_preserve_chroma() and gamut_clip_project_to_L_cusp().
// Modified by FO4Isotope on 2026-12-13: in double, for linear BT.709 and BT.2020 with white at
// 1. BT.709 keeps the post's coefficients and takes two Halley steps toward the maximum
// saturation, as the post suggests for blue hues. BT.2020, whose constants the post leaves to
// be derived, goes through FO4Isotope's BT.2020 primaries, starts from BT.709's estimate,
// which BT.2020's gamut contains, and takes four Halley steps on the channel that reaches zero
// between its primaries' hues. The intersection takes two Halley steps and skips a step no
// channel takes. Colors within [0, 1], edges included, pass unchanged, and one with under
// 1e-5 of Oklab chroma, whose hue has no direction, clamps to [0, 1]. A color darker than its
// hue's cusp keeps its lightness, as gamut_clip_preserve_chroma() does, so the projection
// toward the cusp's lightness only darkens, and the step is capped so it never moves a color
// outward, which the folds near the blue primaries can otherwise produce.
// shaders/tonemap/OklabGamutClip.hlsli runs the same steps in float.
// See THIRD_PARTY_NOTICES.md for the MIT permission text.
#include "OklabGamutClip.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace fo4hdr::oklab {
namespace {

using Vec2 = std::array<double, 2>;
using Vec3 = std::array<double, 3>;
using Matrix3 = std::array<Vec3, 3>;

[[nodiscard]] constexpr double Dot(const Vec3& left, const Vec3& right) noexcept
{
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

[[nodiscard]] constexpr Vec3 Multiply(const Matrix3& matrix, const Vec3& value) noexcept
{
    return {Dot(matrix[0], value), Dot(matrix[1], value), Dot(matrix[2], value)};
}

[[nodiscard]] constexpr Matrix3 Multiply(const Matrix3& left, const Matrix3& right) noexcept
{
    Matrix3 result{};
    for (std::size_t row = 0; row < 3U; ++row)
        for (std::size_t column = 0; column < 3U; ++column)
            result[row][column] =
                left[row][0] * right[0][column] + left[row][1] * right[1][column] + left[row][2] * right[2][column];
    return result;
}

// The post's linear sRGB to LMS and back, and Oklab's cube-rooted LMS to Lab and back.
constexpr Matrix3 kBt709ToLms{{{0.4122214708, 0.5363325363, 0.0514459929},
    {0.2119034982, 0.6806995451, 0.1073969566}, {0.0883024619, 0.2817188376, 0.6299787005}}};
constexpr Matrix3 kLmsToBt709{{{4.0767416621, -3.3077115913, 0.2309699292},
    {-1.2684380046, 2.6097574011, -0.3413193965}, {-0.0041960863, -0.7034186147, 1.7076147010}}};
constexpr Matrix3 kLmsToLab{{{0.2104542553, 0.7936177850, -0.0040720468},
    {1.9779984951, -2.4285922050, 0.4505937099}, {0.0259040371, 0.7827717662, -0.8086757660}}};
constexpr Matrix3 kLabToLms{{{1.0, 0.3963377774, 0.2158037573}, {1.0, -0.1055613458, -0.0638541728},
    {1.0, -0.0894841775, -1.2914855480}}};
// FO4Isotope's BT.709-to-BT.2020 matrix and its inverse (src/output/Hdr10Color.cpp), which take
// BT.2020 through the post's sRGB matrices.
constexpr Matrix3 kBt709ToBt2020{{{0.627403895934699, 0.329283038377884, 0.043313065687417},
    {0.069097289358232, 0.919540395075459, 0.011362315566309},
    {0.016391438875150, 0.088013307877226, 0.895595253247624}}};
constexpr Matrix3 kBt2020ToBt709{{{1.6604909457791666, -0.5876410948776531, -0.0728498646690886},
    {-0.12455046636659303, 1.1328998802803918, -0.008349422033247976},
    {-0.01815076427030725, -0.10057889487266629, 1.118729662272663}}};
constexpr Matrix3 kBt2020ToLms{Multiply(kBt709ToLms, kBt2020ToBt709)};
constexpr Matrix3 kLmsToBt2020{Multiply(kBt709ToBt2020, kLmsToBt709)};

constexpr int kBt709SaturationSteps{2};
constexpr int kBt2020SaturationSteps{4};
constexpr int kIntersectionSteps{2};
constexpr double kMinimumChroma{1e-5};

[[nodiscard]] const Matrix3& FromLms(Gamut gamut) noexcept
{
    return gamut == Gamut::bt2020 ? kLmsToBt2020 : kLmsToBt709;
}

[[nodiscard]] Vec3 ToOklab(const Vec3& rgb, Gamut gamut) noexcept
{
    Vec3 lms = Multiply(gamut == Gamut::bt2020 ? kBt2020ToLms : kBt709ToLms, rgb);
    for (auto& cone : lms) cone = std::cbrt(cone);
    return Multiply(kLmsToLab, lms);
}

[[nodiscard]] Vec3 FromOklab(const Vec3& lab, Gamut gamut) noexcept
{
    Vec3 lms = Multiply(kLabToLms, lab);
    for (auto& cone : lms) cone = cone * cone * cone;
    return Multiply(FromLms(gamut), lms);
}

// Each cone's change per unit of chroma along a hue: the post's k_l, k_m and k_s.
[[nodiscard]] Vec3 ConeRates(const Vec2& hue) noexcept
{
    return Multiply(kLabToLms, Vec3{0.0, hue[0], hue[1]});
}

// Halley steps toward the saturation, chroma over lightness at lightness 1, where one
// channel, a row of the LMS-to-RGB matrix, reaches zero.
[[nodiscard]] double HalleySaturation(double saturation, const Vec3& rates, const Vec3& channel, int steps) noexcept
{
    for (int step = 0; step < steps; ++step)
    {
        Vec3 cube{};
        Vec3 first{};
        Vec3 second{};
        for (std::size_t cone = 0; cone < 3U; ++cone)
        {
            const double value = 1.0 + saturation * rates[cone];
            cube[cone] = value * value * value;
            first[cone] = 3.0 * rates[cone] * value * value;
            second[cone] = 6.0 * rates[cone] * rates[cone] * value;
        }
        const double f = Dot(channel, cube);
        const double f1 = Dot(channel, first);
        saturation -= f * f1 / (f1 * f1 - 0.5 * f * Dot(channel, second));
    }
    return saturation;
}

// compute_max_saturation()'s first guess: the BT.709 channel that leaves first and the
// polynomial in the hue's a and b that approximates where it does.
struct SaturationGuess
{
    std::array<double, 5> coefficients;
    std::size_t channel;
};

[[nodiscard]] SaturationGuess Bt709Guess(const Vec2& hue) noexcept
{
    if (-1.88170328 * hue[0] - 0.80936493 * hue[1] > 1.0)
        return {{1.19086277, 1.76576728, 0.59662641, 0.75515197, 0.56771245}, 0U};
    if (1.81444104 * hue[0] - 1.19445276 * hue[1] > 1.0)
        return {{0.73956515, -0.45954404, 0.08285427, 0.12541070, 0.14503204}, 1U};
    return {{1.35733652, -0.00915799, -1.15130210, -0.50559606, 0.00692167}, 2U};
}

// A BT.2020 primary's Oklab hue as a unit direction.
[[nodiscard]] Vec2 Bt2020PrimaryHue(std::size_t channel) noexcept
{
    Vec3 rgb{};
    rgb[channel] = 1.0;
    const Vec3 lab = ToOklab(rgb, Gamut::bt2020);
    const double chroma = std::hypot(lab[1], lab[2]);
    return {lab[1] / chroma, lab[2] / chroma};
}

// Whether a hue lies counterclockwise from one direction and before the next.
[[nodiscard]] bool Between(const Vec2& hue, const Vec2& from, const Vec2& to) noexcept
{
    return from[0] * hue[1] - from[1] * hue[0] >= 0.0 && hue[0] * to[1] - hue[1] * to[0] >= 0.0;
}

// The BT.2020 channel at zero where a hue meets the gamut's lower edge: blue between its red
// and green primaries' hues, red between green and blue, green between blue and red.
[[nodiscard]] std::size_t Bt2020Channel(const Vec2& hue) noexcept
{
    static const std::array<Vec2, 3> primaries{Bt2020PrimaryHue(0U), Bt2020PrimaryHue(1U), Bt2020PrimaryHue(2U)};
    if (Between(hue, primaries[0], primaries[1])) return 2U;
    if (Between(hue, primaries[1], primaries[2])) return 0U;
    return 1U;
}

[[nodiscard]] double MaxSaturation(const Vec2& hue, Gamut gamut) noexcept
{
    const auto [coefficients, channel] = Bt709Guess(hue);
    const auto [k0, k1, k2, k3, k4] = coefficients;
    const double guess = k0 + k1 * hue[0] + k2 * hue[1] + k3 * hue[0] * hue[0] + k4 * hue[0] * hue[1];
    const Vec3 rates = ConeRates(hue);
    const double bt709 = HalleySaturation(guess, rates, kLmsToBt709[channel], kBt709SaturationSteps);
    if (gamut == Gamut::bt709) return bt709;
    return HalleySaturation(bt709, rates, kLmsToBt2020[Bt2020Channel(hue)], kBt2020SaturationSteps);
}

// find_cusp(): the lightness and chroma of the most chromatic color at a hue.
struct Cusp
{
    double lightness;
    double chroma;
};

[[nodiscard]] Cusp FindCusp(const Vec2& hue, Gamut gamut) noexcept
{
    const double saturation = MaxSaturation(hue, gamut);
    const Vec3 rgb = FromOklab({1.0, saturation * hue[0], saturation * hue[1]}, gamut);
    const double lightness = std::cbrt(1.0 / std::max({rgb[0], rgb[1], rgb[2]}));
    return {lightness, lightness * saturation};
}

// The line from (L0, 0) to (L1, C1) in a hue's lightness-chroma plane.
struct Line
{
    double lightness0;
    double lightness1;
    double chroma1;
};

// One Halley step from t toward the first channel to reach 1 along the line, or none.
[[nodiscard]] double IntersectionStep(double t, const Line& line, const Vec3& rates, const Matrix3& toRgb) noexcept
{
    const auto [l0, l1, c1] = line;
    const double lightness = l0 + t * (l1 - l0);
    Vec3 cube{};
    Vec3 first{};
    Vec3 second{};
    for (std::size_t cone = 0; cone < 3U; ++cone)
    {
        const double value = lightness + t * c1 * rates[cone];
        const double rate = (l1 - l0) + c1 * rates[cone];
        cube[cone] = value * value * value;
        first[cone] = 3.0 * rate * value * value;
        second[cone] = 6.0 * rate * rate * value;
    }
    double step = std::numeric_limits<double>::max();
    for (const auto& channel : toRgb)
    {
        const double f = Dot(channel, cube) - 1.0;
        const double f1 = Dot(channel, first);
        const double u = f1 / (f1 * f1 - 0.5 * f * Dot(channel, second));
        if (u >= 0.0) step = std::min(step, -f * u);
    }
    return step < std::numeric_limits<double>::max() ? step : 0.0;
}

// find_gamut_intersection(): how far along the line the gamut's edge lies. The lower half,
// from black to the cusp, is exact; the upper half starts at the triangle's edge.
[[nodiscard]] double FindIntersection(const Vec2& hue, const Line& line, const Cusp& cusp, Gamut gamut) noexcept
{
    const auto [l0, l1, c1] = line;
    if ((l1 - l0) * cusp.chroma - (cusp.lightness - l0) * c1 <= 0.0)
        return cusp.chroma * l0 / (c1 * cusp.lightness + cusp.chroma * (l0 - l1));
    double t = cusp.chroma * (l0 - 1.0) / (c1 * (cusp.lightness - 1.0) + cusp.chroma * (l0 - l1));
    const Vec3 rates = ConeRates(hue);
    for (int step = 0; step < kIntersectionSteps; ++step) t += IntersectionStep(t, line, rates, FromLms(gamut));
    return t;
}

}  // namespace

std::array<double, 3> ProjectToCusp(const std::array<double, 3>& rgb, Gamut gamut) noexcept
{
    if (std::ranges::all_of(rgb, [](double channel) { return channel >= 0.0 && channel <= 1.0; })) return rgb;
    const Vec3 lab = ToOklab(rgb, gamut);
    const double chroma = std::hypot(lab[1], lab[2]);
    // Without chroma there is no hue to keep: the color clamps, as a neutral clips to black or
    // white, where the post divides by its 1e-5 floor and loses the hue's direction.
    if (!(chroma >= kMinimumChroma))
        return {std::clamp(rgb[0], 0.0, 1.0), std::clamp(rgb[1], 0.0, 1.0), std::clamp(rgb[2], 0.0, 1.0)};
    const Vec2 hue{lab[1] / chroma, lab[2] / chroma};
    const Cusp cusp = FindCusp(hue, gamut);
    const double l0 = std::clamp(lab[0], 0.0, cusp.lightness);
    // At most 1: in the fold the estimate can place the edge beyond the color, and the step
    // would then push it further out.
    const double t = std::min(FindIntersection(hue, {l0, lab[0], chroma}, cusp, gamut), 1.0);
    return FromOklab({l0 + t * (lab[0] - l0), t * chroma * hue[0], t * chroma * hue[1]}, gamut);
}

}  // namespace fo4hdr::oklab
