// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"
#include "TestHarness.hpp"
#include "ToneCurveLanes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <random>
#include <span>
#include <utility>

namespace fo4hdr::tests {
namespace {

constexpr double kPeaks[]{400.0, 1000.0, 2000.0};

[[nodiscard]] ToneCurveScale ScaleTo(double peakNits) noexcept { return ToneCurveScale::UpTo(peakNits); }

[[nodiscard]] double At(const ToneCurve& curve, const ToneCurveScale& scale, double level)
{
    return EvaluateToneCurve(FitToneCurve(curve, scale), level);
}

[[nodiscard]] bool Near(double actual, double expected, double tolerance = 1.0e-9)
{
    return std::abs(actual - expected) <= tolerance;
}

// Rising points at random places, with flat parts among them.
[[nodiscard]] ToneCurve RandomPoints(std::mt19937& random, double end)
{
    std::uniform_real_distribution<double> place{0.0, end};
    std::array<double, kMaximumToneCurvePoints> inputs{};
    std::array<double, kMaximumToneCurvePoints> outputs{};
    const auto count = 2U + random() % (kMaximumToneCurvePoints - 1U);
    std::ranges::generate(std::span(inputs).first(count), [&] { return place(random); });
    std::ranges::generate(std::span(outputs).first(count), [&] { return place(random); });
    inputs[0] = 0.0;
    inputs[1] = end;
    std::ranges::sort(std::span(inputs).first(count));
    std::ranges::sort(std::span(outputs).first(count));
    if (random() % 3U == 0U) outputs[1] = outputs[0];
    ToneCurve curve{.points = {}, .count = count};
    for (std::size_t point = 0; point < count; ++point) curve.points[point] = {inputs[point], outputs[point]};
    return curve;
}

[[nodiscard]] ToneCurve RandomCurve(std::mt19937& random, double end)
{
    auto curve = RandomPoints(random, end);
    while (!IsValidToneCurve(curve)) curve = RandomPoints(random, end);
    return curve;
}

// sRGB's codes up to white, then +4 EV at 500 of 255, with one slope where they meet. Light below black is black.
void CheckLevels()
{
    for (const auto& [light, level] : {std::pair{0.0, 0.0}, {0.18, 0.4613561}, {1.0, 1.0}, {16.0, 500.0 / 255.0}})
        FO4HDR_CHECK(Near(ToneCurveLevel(light), level, 1.0e-6));
    FO4HDR_CHECK(ToneCurveLevel(-1.0) == 0.0);
    FO4HDR_CHECK(ToneCurveLight(-1.0) == 0.0);
    constexpr double step{1.0e-5};
    const double below = (1.0 - ToneCurveLevel(1.0 - step)) / step;
    const double above = (ToneCurveLevel(1.0 + step) - 1.0) / step;
    FO4HDR_CHECK(Near(below, above, 1.0e-4));
    for (const double light : {1.0e-6, 0.002, 0.0031308, 0.0032, 0.5, 0.999, 1.0, 1.001, 2.0, 9.85})
        FO4HDR_CHECK(Near(ToneCurveLight(ToneCurveLevel(light)), light, 1.0e-7 * light));
}

// 100% is white, and 200% the peak whatever it is.
void CheckScale()
{
    for (const auto& [nits, top] : {std::pair{400.0, 1.2685}, {600.0, 1.4110}, {1000.0, 1.5832}, {2000.0, 1.8073}})
    {
        const auto scale = ScaleTo(nits);
        FO4HDR_CHECK(Near(scale.top, top, 1.0e-3));
        FO4HDR_CHECK(scale.Level(40.0) == 0.4);
        FO4HDR_CHECK(scale.Level(100.0) == 1.0);
        FO4HDR_CHECK(Near(scale.Level(200.0), scale.top));
        FO4HDR_CHECK(Near(scale.Percent(scale.Level(150.0)), 150.0));
    }
    FO4HDR_CHECK(ToneCurveScale{}.Percent(0.75) == 75.0);
}

// A straight curve gives back what it gets, with as many points on the line as it likes.
void CheckStraightFit()
{
    const auto straight = CurveOf({{0.0, 0.0}, {30.0, 30.0}, {150.0, 150.0}, {200.0, 200.0}});
    FO4HDR_CHECK(IsStraightToneCurve(straight));
    for (const double nits : kPeaks)
        for (const double level : {0.0, 0.1, 0.77, 1.0, 1.2, 1.9})
        {
            FO4HDR_CHECK(Near(At(straight, ScaleTo(nits), level), level));
            FO4HDR_CHECK(Near(At(ToneCurve{}, ScaleTo(nits), level), level));
        }
}

// A single point bends the line along the parabola through it, here y = 1.4x - 0.4x^2. Above white SDR's curve goes on
// beside the straight line.
void CheckBentFit()
{
    const auto raised = CurveOf({{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    FO4HDR_CHECK(!IsStraightToneCurve(raised));
    FO4HDR_CHECK(Near(At(raised, {}, 0.25), 0.325));
    FO4HDR_CHECK(At(raised, {}, 0.5) == 0.6);
    FO4HDR_CHECK(At(raised, {}, -1.0) == 0.0);
    const auto faded = CurveOf({{0.0, 8.0}, {100.0, 92.0}});
    FO4HDR_CHECK(Near(At(faded, {}, 1.05), 0.97));
    FO4HDR_CHECK(At(faded, {}, 0.0) == 0.08);
}

// With a point at white the tones up to it are the same on every display.
void CheckPeakLeavesTones()
{
    const auto curve = CurveOf({{0.0, 0.0}, {30.0, 20.0}, {100.0, 95.0}, {200.0, 160.0}});
    for (const double nits : kPeaks)
        for (int step = 0; step <= 50; ++step)
            FO4HDR_CHECK(Near(At(curve, ScaleTo(nits), 0.02 * step), At(curve, ScaleTo(1000.0), 0.02 * step)));
}

// Between black and white alone the line is straight, as in SDR, whatever lies above: a steep rise, lowered highlights or
// nothing brighter than white.
void CheckHighlightsLeaveTones()
{
    const auto sdr = CurveOf({{0.0, 8.0}, {100.0, 92.0}});
    for (const auto& curve : {CurveOf({{0.0, 8.0}, {100.0, 92.0}, {200.0, 192.0}}),
             CurveOf({{0.0, 8.0}, {100.0, 92.0}, {110.0, 150.0}, {200.0, 200.0}}),
             CurveOf({{0.0, 8.0}, {100.0, 92.0}, {150.0, 130.0}, {200.0, 140.0}}),
             CurveOf({{0.0, 8.0}, {100.0, 92.0}, {200.0, 92.0}})})
        for (const double nits : kPeaks)
            for (int step = 0; step <= 50; ++step)
                FO4HDR_CHECK(Near(At(curve, ScaleTo(nits), 0.02 * step), At(sdr, {}, 0.02 * step)));
}

// Points that take tones above white evenly leave them even on every display.
void CheckEvenRiseAboveWhite()
{
    const auto curve = CurveOf({{0.0, 0.0}, {70.0, 105.0}, {85.0, 127.0}, {100.0, 149.0}, {200.0, 200.0}});
    for (const double nits : kPeaks)
    {
        const double rise = (At(curve, ScaleTo(nits), 1.0) - At(curve, ScaleTo(nits), 0.85)) / 0.15;
        const double between = (At(curve, ScaleTo(nits), 0.926) - At(curve, ScaleTo(nits), 0.924)) / 0.002;
        FO4HDR_CHECK(Near(between, rise, 0.1 * rise));
    }
}

[[nodiscard]] bool Rises(const ToneCurveFit& fit, double top)
{
    std::array<double, 401> levels{};
    for (std::size_t step = 0; step < levels.size(); ++step)
        levels[step] = EvaluateToneCurve(fit, top * static_cast<double>(step) / 400.0);
    return std::ranges::adjacent_find(levels, [](double from, double to) { return to < from - 1.0e-12; }) == levels.end();
}

[[nodiscard]] bool PassesThrough(const ToneCurveFit& fit, const ToneCurve& curve, const ToneCurveScale& scale)
{
    return std::ranges::all_of(std::span(curve.points).first(curve.count), [&](const ToneCurvePoint& point) {
        return Near(EvaluateToneCurve(fit, scale.Level(point.inputPercent)), scale.Level(point.outputPercent));
    });
}

// Whatever its points, a curve passes through them and never falls.
void CheckCurvesRise()
{
    std::mt19937 random{7};
    for (int trial = 0; trial < 500; ++trial)
    {
        const auto sdr = RandomCurve(random, kToneCurveWhitePercent);
        const auto fit = FitToneCurve(sdr, {});
        FO4HDR_CHECK(Rises(fit, 1.0));
        FO4HDR_CHECK(PassesThrough(fit, sdr, {}));
        for (const double nits : {400.0, 2000.0})
        {
            const auto curve = RandomCurve(random, kToneCurvePeakPercent);
            const auto hdr = FitToneCurve(curve, ScaleTo(nits));
            FO4HDR_CHECK(Rises(hdr, ScaleTo(nits).top));
            FO4HDR_CHECK(PassesThrough(hdr, curve, ScaleTo(nits)));
        }
    }
}

void CheckMix(const ToneCurveSettings& settings, const ToneCurveShaderConstants& constants, const ToneCurveScale& scale)
{
    for (std::size_t curve = 0; curve < kToneCurveCount; ++curve)
        for (int step = 0; step <= 100; ++step)
        {
            const double level = scale.top * step / 100.0;
            const double day = At(settings.curves[curve], scale, level);
            const double night = At(settings.nightCurves[curve], scale, level);
            FO4HDR_CHECK(Near(LaneCurve(constants, curve, level), std::lerp(day, night, settings.nightShare), 1.0e-5));
        }
}

// The constants give every curve back, by day and at dusk mixed with the night's, wherever their points lie.
void CheckDuskMix()
{
    std::mt19937 random{11};
    const auto fill = [&random](ToneCurveSettings& settings, double end) {
        std::ranges::generate(settings.curves, [&] { return RandomCurve(random, end); });
        std::ranges::generate(settings.nightCurves, [&] { return RandomCurve(random, end); });
    };
    for (int trial = 0; trial < 100; ++trial)
    {
        ToneCurveSettings settings{.nightShare = (trial % 256) / 256.0};
        fill(settings, kToneCurveWhitePercent);
        CheckMix(settings, ComputeSdrToneCurveShaderConstants(settings), {});
        fill(settings, kToneCurvePeakPercent);
        CheckMix(settings, ComputeToneCurveShaderConstants(settings, 1000.0), ScaleTo(1000.0));
    }
}

[[nodiscard]] ToneCurve ToSdr(const ToneCurve& curve) { return ToneCurveEndingAt(curve, kToneCurveWhitePercent, ScaleTo(1000.0)); }
[[nodiscard]] ToneCurve ToHdr(const ToneCurve& curve) { return ToneCurveEndingAt(curve, kToneCurvePeakPercent, {}); }

// SDR ends at white and HDR at the peak. A curve taken over keeps its points up to white, and one that has nothing to
// give up comes back as it was.
void CheckOtherEnd()
{
    const std::array pairs{std::pair{SdrStraightToneCurve(), ToneCurve{}},
        std::pair{CurveOf({{0.0, 0.0}, {25.0, 20.0}, {75.0, 80.0}, {100.0, 100.0}}),
            CurveOf({{0.0, 0.0}, {25.0, 20.0}, {75.0, 80.0}, {100.0, 100.0}, {200.0, 200.0}})},
        std::pair{CurveOf({{0.0, 8.0}, {100.0, 100.0}}), CurveOf({{0.0, 8.0}, {100.0, 100.0}, {200.0, 200.0}})},
        // 92.302 + 100 is not 192.302 in binary.
        std::pair{CurveOf({{0.0, 8.0}, {100.0, 92.302}}), CurveOf({{0.0, 8.0}, {100.0, 92.302}, {200.0, 192.302}})}};
    for (const auto& [sdr, hdr] : pairs)
    {
        FO4HDR_CHECK(ToHdr(sdr) == hdr);
        FO4HDR_CHECK(ToSdr(hdr) == sdr);
    }
    FO4HDR_CHECK(ToSdr(CurveOf({{0.0, 0.0}, {60.0, 120.0}, {200.0, 200.0}})) ==
        CurveOf({{0.0, 0.0}, {60.0, 100.0}, {100.0, 100.0}}));
}

// Without a point at white SDR's end is where the curve passes white on the HDR display, in the INI's steps.
void CheckWhiteWithoutPoint()
{
    const auto curve = CurveOf({{0.0, 0.0}, {50.0, 40.0}, {200.0, 200.0}});
    for (const double nits : kPeaks)
    {
        const auto cut = ToneCurveEndingAt(curve, kToneCurveWhitePercent, ScaleTo(nits));
        const double white = cut.points[2].outputPercent;
        FO4HDR_CHECK(Near(white, 100.0 * At(curve, ScaleTo(nits), 1.0), 5.0e-4));
        FO4HDR_CHECK(white == std::round(1000.0 * white) / 1000.0);
    }
}

// Eight points leave no room for the peak's, so it takes white's place.
void CheckFullCurve()
{
    ToneCurve full{.points = {}, .count = kMaximumToneCurvePoints};
    for (std::size_t point = 0; point < full.count; ++point)
        full.points[point] = {10.0 * static_cast<double>(point), 10.0 * static_cast<double>(point)};
    full.points[7] = {100.0, 90.0};
    const auto taken = ToHdr(full);
    FO4HDR_CHECK(taken.count == kMaximumToneCurvePoints);
    FO4HDR_CHECK((taken.points[7] == ToneCurvePoint{200.0, 190.0}));
}

void CheckAnyOtherEnd()
{
    std::mt19937 random{23};
    for (int trial = 0; trial < 500; ++trial)
    {
        const auto hdr = ToHdr(RandomCurve(random, kToneCurveWhitePercent));
        FO4HDR_CHECK(IsValidToneCurve(hdr));
        FO4HDR_CHECK(ToneCurveEndPercent(hdr) == kToneCurvePeakPercent);
        const auto sdr = ToSdr(RandomCurve(random, kToneCurvePeakPercent));
        FO4HDR_CHECK(IsValidToneCurve(sdr));
        FO4HDR_CHECK(ToneCurveEndPercent(sdr) == kToneCurveWhitePercent);
    }
}

[[nodiscard]] bool Same(const ToneCurveShaderConstants& left, const ToneCurveShaderConstants& right)
{
    return std::memcmp(&left, &right, sizeof(left)) == 0;
}

// Straight curves leave the constants of a picture without one, whatever Curve Saturation is. Otherwise they say which
// curves act and what becomes of black, for the blue channel after the main curve too.
void CheckConstants()
{
    ToneCurveSettings settings{.saturationPercent = 40.0};
    FO4HDR_CHECK(Same(ComputeToneCurveShaderConstants(settings, 1000.0), {}));
    settings.curves[0] = CurveOf({{0.0, 10.0}, {200.0, 190.0}});
    const auto main = ComputeToneCurveShaderConstants(settings, 1000.0);
    FO4HDR_CHECK(main.active == kMainToneCurve);
    FO4HDR_CHECK(main.saturation == 0.4F);
    const auto floor = static_cast<float>(ToneCurveLight(0.1));
    FO4HDR_CHECK((main.black == std::array{floor, floor, floor, floor}));
    settings.curves[3] = CurveOf({{0.0, 0.0}, {10.0, 20.0}, {200.0, 200.0}});
    const auto both = ComputeToneCurveShaderConstants(settings, 1000.0);
    FO4HDR_CHECK(both.active == (kMainToneCurve | kChannelToneCurves));
    FO4HDR_CHECK((both.black == std::array{floor, floor, static_cast<float>(ToneCurveLight(0.2)), floor}));
    settings.curves[0] = {};
    FO4HDR_CHECK(ComputeToneCurveShaderConstants(settings, 1000.0).active == kChannelToneCurves);
}

// Night's curve acts as soon as it comes in, and the day's until it is gone.
void CheckDuskActivity()
{
    ToneCurveSettings dusk{.nightShare = 1.0 / 256.0};
    dusk.nightCurves[2] = CurveOf({{0.0, 5.0}, {200.0, 200.0}});
    const auto constants = ComputeToneCurveShaderConstants(dusk, 1000.0);
    FO4HDR_CHECK(constants.active == kChannelToneCurves);
    FO4HDR_CHECK(constants.nightShare == 1.0F / 256.0F);
    FO4HDR_CHECK(constants.black[1] == static_cast<float>(ToneCurveLight(0.05 / 256.0)));
    std::swap(dusk.curves, dusk.nightCurves);
    FO4HDR_CHECK(ToneCurveActive(dusk));
    dusk.nightShare = 1.0;
    FO4HDR_CHECK(!ToneCurveActive(dusk));
}

void CheckValidity()
{
    for (const auto& curve : {ToneCurve{}, SdrStraightToneCurve(),
             CurveOf({{0.0, 20.0}, {50.0, 20.0}, {51.0, 90.0}, {100.0, 90.0}})})
        FO4HDR_CHECK(IsValidToneCurve(curve));
    const double none = std::nan("");
    // A point past the count would make two equal curves differ.
    auto rest = ToneCurve{};
    rest.points[5].inputPercent = 1.0;
    for (const auto& curve : {rest, CurveOf({{0.0, 0.0}}), CurveOf({{0.0, 0.0}, {150.0, 150.0}}),
             CurveOf({{5.0, 0.0}, {100.0, 100.0}}), CurveOf({{0.0, 0.0}, {50.0, 60.0}, {50.5, 70.0}, {100.0, 100.0}}),
             CurveOf({{0.0, 0.0}, {50.0, 60.0}, {70.0, 55.0}, {100.0, 100.0}}), CurveOf({{0.0, -1.0}, {100.0, 100.0}}),
             CurveOf({{0.0, 0.0}, {100.0, 101.0}}), CurveOf({{0.0, none}, {100.0, 100.0}}),
             CurveOf({{0.0, 0.0}, {none, 50.0}, {100.0, 100.0}}), CurveOf({{0.0, 0.0}, {50.0, none}, {100.0, 100.0}})})
        FO4HDR_CHECK(!IsValidToneCurve(curve));
}

}  // namespace

void RunToneCurveTests()
{
    for (const auto check : {CheckLevels, CheckScale, CheckValidity, CheckStraightFit, CheckBentFit, CheckPeakLeavesTones,
             CheckHighlightsLeaveTones, CheckEvenRiseAboveWhite, CheckCurvesRise, CheckDuskMix, CheckOtherEnd,
             CheckWhiteWithoutPoint, CheckFullCurve, CheckAnyOtherEnd, CheckConstants, CheckDuskActivity})
        check();
}

}  // namespace fo4hdr::tests
