// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "OklabGamutClip.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>

namespace fo4hdr::tests {
namespace {

using oklab::Gamut;
using Rgb = std::array<double, 3>;

constexpr std::array kGamuts{Gamut::bt709, Gamut::bt2020};
// Halley's steps against bisection: the saturation within 6e-7, the edge within 1e-9.
constexpr double kReferenceTolerance{1e-5};
// The blue primaries' Oklab hues, near which the cusp folds (the post's "some blue hues").
constexpr double kBt709BlueHueDegrees{264.05};
constexpr double kBt2020BlueHueDegrees{245.07};
constexpr double kFoldDegrees{1.0};

// Oklab with the post's sRGB matrices; BT.2020 goes through FO4Isotope's primaries.
[[nodiscard]] Rgb ToOklab(const Rgb& rgb, Gamut gamut) noexcept
{
    const auto bt709 = gamut == Gamut::bt2020 ? ConvertBt2020ToBt709({rgb[0], rgb[1], rgb[2]}) :
                                                LinearRgb{rgb[0], rgb[1], rgb[2]};
    const double l = std::cbrt(0.4122214708 * bt709.red + 0.5363325363 * bt709.green + 0.0514459929 * bt709.blue);
    const double m = std::cbrt(0.2119034982 * bt709.red + 0.6806995451 * bt709.green + 0.1073969566 * bt709.blue);
    const double s = std::cbrt(0.0883024619 * bt709.red + 0.2817188376 * bt709.green + 0.6299787005 * bt709.blue);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
        0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}

[[nodiscard]] Rgb FromOklab(const Rgb& lab, Gamut gamut) noexcept
{
    const double l = std::pow(lab[0] + 0.3963377774 * lab[1] + 0.2158037573 * lab[2], 3.0);
    const double m = std::pow(lab[0] - 0.1055613458 * lab[1] - 0.0638541728 * lab[2], 3.0);
    const double s = std::pow(lab[0] - 0.0894841775 * lab[1] - 1.2914855480 * lab[2], 3.0);
    LinearRgb rgb{4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s, -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s};
    if (gamut == Gamut::bt2020) rgb = ConvertBt709ToBt2020(rgb);
    return {rgb.red, rgb.green, rgb.blue};
}

[[nodiscard]] bool InRange(const Rgb& rgb, double slack = 0.0) noexcept
{
    return std::ranges::all_of(rgb, [slack](double channel) { return channel >= -slack && channel <= 1.0 + slack; });
}

[[nodiscard]] double HueDegrees(const Rgb& lab) noexcept
{
    const double degrees = std::atan2(lab[2], lab[1]) * 180.0 / std::numbers::pi;
    return degrees < 0.0 ? degrees + 360.0 : degrees;
}

// The reference projection: the cusp at the first saturation, at lightness 1, where a
// channel goes negative, found by a scan and bisection, and the gamut's edge by bisection
// along the line toward the cusp's lightness from above it, or at the color's own lightness
// from below.
[[nodiscard]] Rgb ReferenceProjection(const Rgb& rgb, Gamut gamut) noexcept
{
    const Rgb lab = ToOklab(rgb, gamut);
    const double chroma = std::max(1e-5, std::hypot(lab[1], lab[2]));
    const double a = lab[1] / chroma;
    const double b = lab[2] / chroma;
    const auto atSaturation = [&](double saturation) { return FromOklab({1.0, saturation * a, saturation * b}, gamut); };
    double low = 0.0;
    double high = 0.01;
    while (std::ranges::min(atSaturation(high)) >= 0.0 && high < 64.0)
    {
        low = high;
        high += 0.01;
    }
    for (int step = 0; step < 60; ++step)
    {
        const double middle = 0.5 * (low + high);
        (std::ranges::min(atSaturation(middle)) >= 0.0 ? low : high) = middle;
    }
    const double target = std::clamp(lab[0], 0.0, std::cbrt(1.0 / std::ranges::max(atSaturation(low))));
    const auto atT = [&](double t) {
        return FromOklab({target + t * (lab[0] - target), t * chroma * a, t * chroma * b}, gamut);
    };
    double inside = 0.0;
    double outside = 1.0;
    for (int step = 0; step < 60; ++step)
    {
        const double middle = 0.5 * (inside + outside);
        (InRange(atT(middle)) ? inside : outside) = middle;
    }
    return atT(inside);
}

// A color from a fixed spread of 2^U(-4, 4) times a random direction with random signs.
[[nodiscard]] Rgb SpreadColor(std::uint64_t& state) noexcept
{
    const auto next = [&state] {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11U) / 9007199254740992.0;
    };
    Rgb rgb{next(), next(), next()};
    for (auto& channel : rgb) channel = channel * channel - (next() < 0.1 ? 0.15 : 0.0);
    const double scale = std::exp2(-4.0 + 8.0 * next()) / std::max(std::ranges::max(rgb), 1e-3);
    for (auto& channel : rgb) channel *= scale;
    return rgb;
}

// Colors within [0, 1], edges included, stay exactly.
void TestColorsInRangeStay()
{
    for (const Gamut gamut : kGamuts)
        for (const Rgb rgb : {Rgb{0.0, 0.0, 0.0}, Rgb{1.0, 1.0, 1.0}, Rgb{1.0, 0.0, 0.0}, Rgb{0.2, 1.0, 0.0},
                 Rgb{0.18, 0.18, 0.18}, Rgb{0.5, 0.25, 0.75}})
            FO4HDR_CHECK(oklab::ProjectToCusp(rgb, gamut) == rgb);
}

// Neutrals over white go to white and those under black to black.
void TestNeutrals()
{
    for (const Gamut gamut : kGamuts)
    {
        for (const double level : {1.0001, 1.6, 16.0, 65504.0})
            for (const double channel : oklab::ProjectToCusp({level, level, level}, gamut))
                FO4HDR_CHECK(std::abs(channel - 1.0) <= 1e-6);
        for (const double channel : oklab::ProjectToCusp({-0.1, -0.1, -0.1}, gamut))
            FO4HDR_CHECK(std::abs(channel) <= 1e-6);
    }
}

// Whether the reference cannot judge a color: its hue is within a degree of the gamut's blue
// fold, or it has too little chroma for a hue to measure.
[[nodiscard]] bool OutsideReference(const Rgb& lab, Gamut gamut) noexcept
{
    const double fold = gamut == Gamut::bt2020 ? kBt2020BlueHueDegrees : kBt709BlueHueDegrees;
    const double hueOff = std::abs(std::remainder(HueDegrees(lab) - fold, 360.0));
    return hueOff < kFoldDegrees || std::hypot(lab[1], lab[2]) < 1e-3;
}

// The step never brightens a color or moves it outward: lightness and chroma only fall, within
// the 1e-6 the post's ten-digit matrices leave on a round trip.
void CheckNeverOutward(const Rgb& lab, const Rgb& fitted, Gamut gamut)
{
    const Rgb after = ToOklab(fitted, gamut);
    FO4HDR_CHECK(after[0] <= std::max(lab[0], 0.0) + 1e-6);
    FO4HDR_CHECK(std::hypot(after[1], after[2]) <= std::hypot(lab[1], lab[2]) * (1.0 + 1e-6));
}

// Checks one out-of-range color and returns whether the reference judged it.
[[nodiscard]] bool CheckOutOfRange(const Rgb& rgb, Gamut gamut)
{
    const Rgb fitted = oklab::ProjectToCusp(rgb, gamut);
    const bool finite = std::ranges::all_of(fitted, [](double channel) { return std::isfinite(channel); });
    FO4HDR_CHECK(finite && InRange(fitted, 0.05));
    const Rgb lab = ToOklab(rgb, gamut);
    CheckNeverOutward(lab, fitted, gamut);
    if (OutsideReference(lab, gamut)) return false;
    const Rgb reference = ReferenceProjection(rgb, gamut);
    for (std::size_t channel = 0; channel < 3U; ++channel)
        FO4HDR_CHECK(std::abs(fitted[channel] - reference[channel]) <= kReferenceTolerance);
    FO4HDR_CHECK(InRange(fitted, kReferenceTolerance));
    // The hue holds: the result's a and b stay on the input's hue line.
    const Rgb result = ToOklab(fitted, gamut);
    FO4HDR_CHECK(std::abs(lab[1] * result[2] - lab[2] * result[1]) / std::hypot(lab[1], lab[2]) <= 1e-7);
    return true;
}

// Out-of-range colors land on the gamut's edge at their own hue, where the reference puts
// them, never brighter or more chromatic; within a degree of a blue primary's hue they stay
// finite and near the gamut.
void TestReference()
{
    for (const Gamut gamut : kGamuts)
    {
        std::uint64_t state{0x0b0775011ab5eedULL};
        std::size_t compared{};
        for (int sample = 0; sample < 1500; ++sample)
        {
            const Rgb rgb = SpreadColor(state);
            if (!InRange(rgb) && CheckOutOfRange(rgb, gamut)) ++compared;
        }
        FO4HDR_CHECK(compared > 500U);
    }
}

// A bright saturated light keeps its hue and color and darkens, where a pull toward its own
// luminance would have whitened it.
void TestBrightSaturatedLight()
{
    const Rgb red{8.0, 0.32, 0.32};
    const Rgb fitted = oklab::ProjectToCusp(red, Gamut::bt709);
    FO4HDR_CHECK(std::abs(std::ranges::max(fitted) - 1.0) <= 1e-6);
    FO4HDR_CHECK((std::ranges::max(fitted) - std::ranges::min(fitted)) / std::ranges::max(fitted) >= 0.65);
    FO4HDR_CHECK(0.2126 * fitted[0] + 0.7152 * fitted[1] + 0.0722 * fitted[2] <= 0.5);
}

// Dark colors outside BT.709 keep their lightness and lose chroma, where a pull toward the
// cusp's lightness would have brightened them up to tenfold.
void TestDarkColorsKeepLightness()
{
    for (const Rgb rgb : {Rgb{0.02, -0.002, -0.002}, Rgb{-0.005, 0.03, -0.005}, Rgb{-0.002, -0.002, 0.07}})
    {
        const Rgb fitted = oklab::ProjectToCusp(rgb, Gamut::bt709);
        const Rgb lab = ToOklab(rgb, Gamut::bt709);
        const Rgb after = ToOklab(fitted, Gamut::bt709);
        FO4HDR_CHECK(std::abs(after[0] - lab[0]) <= 1e-6);
        FO4HDR_CHECK(std::hypot(after[1], after[2]) < std::hypot(lab[1], lab[2]));
        FO4HDR_CHECK(InRange(fitted, 1e-6));
    }
}

// Where the gamut folds at BT.709's blue primary, a blue just outside it, as Kinematic's
// picture of pure blue is, or with a little green, keeps its lightness instead of jumping by
// half a stop either way.
void TestBlueFold()
{
    for (const Rgb rgb : {Rgb{-1e-7, -1e-7, 0.008171}, Rgb{-1e-7, 0.000016, 0.008197}, Rgb{-1e-7, 0.000168, 0.008431}})
    {
        const Rgb fitted = oklab::ProjectToCusp(rgb, Gamut::bt709);
        FO4HDR_CHECK(std::abs(ToOklab(fitted, Gamut::bt709)[0] - ToOklab(rgb, Gamut::bt709)[0]) <= 1e-6);
        FO4HDR_CHECK(InRange(fitted, 1e-4));
    }
}

}  // namespace

void RunOklabGamutClipTests()
{
    TestColorsInRangeStay();
    TestNeutrals();
    TestReference();
    TestBrightSaturatedLight();
    TestDarkColorsKeepLightness();
    TestBlueFold();
}

}  // namespace fo4hdr::tests
