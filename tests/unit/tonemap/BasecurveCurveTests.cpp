// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/BasecurveCurve.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>

namespace fo4hdr::tests {
namespace {

using Algorithm = ProductionToneMapperAlgorithm;

// The base curve through these points, in percent.
[[nodiscard]] BasecurveParameters Curve(std::initializer_list<BasecurvePoint> points)
{
    BasecurveParameters parameters;
    parameters.curvePoints = {};
    parameters.curvePointCount = 0;
    for (const auto& point : points) parameters.curvePoints[parameters.curvePointCount++] = point;
    return parameters;
}

[[nodiscard]] double At(const BasecurveParameters& parameters, double input)
{
    const auto spline = FitBasecurveSpline(parameters);
    FO4HDR_CHECK(spline.has_value());
    return spline ? EvaluateBasecurveSpline(*spline, input) : std::numeric_limits<double>::quiet_NaN();
}

// Upstream's default straight line reads back its input, continued by a power of 1, and more
// points on the line leave it straight.
void TestStraightLine()
{
    const BasecurveParameters straight;
    FO4HDR_CHECK(IsValidBasecurveCurve(straight));
    FO4HDR_CHECK(IsStraightBasecurveCurve(straight));
    for (const double input : {0.0, 1e-4, 0.1108, 0.5, 0.9999, 1.0, 4.0, 256.0})
        FO4HDR_CHECK(std::abs(At(straight, input) - input) <= 1e-12 * std::max(1.0, input));
    FO4HDR_CHECK(IsStraightBasecurveCurve(Curve({{0.0, 0.0}, {10.0, 10.0}, {37.5, 37.5}, {100.0, 100.0}})));
}

// The natural spline through (0, 0), (0.5, 0.6) and (1, 1) has 6 x (1 - 2 x 0.6) for its second
// derivative at 0.5, so it reads 0.31875 at 0.25. A middle point at 0.95 overshoots 1, which the
// clamp holds, so the power past 1 is 0. Under 0 the curve holds its first output.
void TestSpline()
{
    const auto raised = Curve({{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    FO4HDR_CHECK(!IsStraightBasecurveCurve(raised));
    FO4HDR_CHECK(std::abs(At(raised, 0.25) - 0.31875) <= 1e-12);
    FO4HDR_CHECK(std::abs(At(raised, 0.5) - 0.6) <= 1e-12);
    FO4HDR_CHECK(At(raised, -1.0) == 0.0);
    const auto clipped = Curve({{0.0, 0.0}, {50.0, 95.0}, {100.0, 100.0}});
    FO4HDR_CHECK(At(clipped, 0.75) == 1.0);
    FO4HDR_CHECK(std::abs(At(clipped, 16.0) - 1.0) <= 1e-12);
    // Two points: a straight line from lifted black to lowered white, continuous at 1.
    const auto ends = Curve({{0.0, 5.0}, {100.0, 90.0}});
    FO4HDR_CHECK(At(ends, -1.0) == 0.05);
    FO4HDR_CHECK(std::abs(At(ends, 0.5) - 0.475) <= 1e-12);
    FO4HDR_CHECK(std::abs(At(ends, 1.0) - 0.9) <= 1e-12);
    FO4HDR_CHECK(std::abs(At(ends, 1.0 - 1e-9) - 0.9) <= 1e-8);
    FO4HDR_CHECK(At(ends, 4.0) > At(ends, 2.0));
}

// A steep curve fits a power of about 22 past 1, which the shaders' float would overflow on a
// bright channel; the continuation stops at 65504, the most a sanitized scene channel holds.
void TestCeiling()
{
    const auto steep = Curve({{0.0, 0.0}, {90.0, 10.0}, {100.0, 100.0}});
    FO4HDR_CHECK(BasecurveCurveRises(steep));
    const double bright = At(steep, 1.2);
    FO4HDR_CHECK(bright > 1.2 && bright < 65504.0);
    FO4HDR_CHECK(At(steep, 40000.0) == 65504.0);
    FO4HDR_CHECK(At(BasecurveParameters{}, 40000.0) == 40000.0);
}

// Points upstream's spline cannot take.
void TestInvalidCurves()
{
    for (const auto& invalid : {Curve({{0.0, 0.0}}), Curve({{1.0, 0.0}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {99.0, 100.0}}), Curve({{0.0, 0.0}, {50.0, 50.0}, {50.0, 60.0}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {60.0, 50.0}, {40.0, 60.0}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {50.0, 101.0}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {50.0, std::numeric_limits<double>::quiet_NaN()}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {1e-13, 50.0}, {100.0, 100.0}}),
             Curve({{0.0, 0.0}, {50.0, 50.0}, {50.005, 60.0}, {100.0, 100.0}})})
    {
        FO4HDR_CHECK(!IsValidBasecurveCurve(invalid));
        FO4HDR_CHECK(!FitBasecurveSpline(invalid).has_value());
    }
    auto many = BasecurveParameters{};
    many.curvePointCount = kMaximumBasecurvePoints + 1U;
    FO4HDR_CHECK(!IsValidBasecurveCurve(many));
    // Inputs the menu's gap apart pass, as its own stops leave them; far closer ones leave the
    // fit too few digits and darken everything past white.
    FO4HDR_CHECK(IsValidBasecurveCurve(Curve({{0.0, 0.0}, {0.01, 50.0}, {59.99, 60.0}, {60.0, 70.0}, {100.0, 100.0}})));
}

// The clamp hides a middle point's overshoot, so three points always rise; outputs that fall
// between points make the curve fall.
void TestRising()
{
    for (const double output : {0.0, 10.0, 60.0, 90.0, 100.0})
        FO4HDR_CHECK(BasecurveCurveRises(Curve({{0.0, 0.0}, {50.0, output}, {100.0, 100.0}})));
    FO4HDR_CHECK(!BasecurveCurveRises(Curve({{0.0, 0.0}, {30.0, 60.0}, {40.0, 20.0}, {100.0, 100.0}})));
    FO4HDR_CHECK(!BasecurveCurveRises(Curve({{0.0, 0.0}, {30.0, 100.0}, {60.0, 60.0}, {100.0, 100.0}})));
}

// End inputs stay put, inner inputs stay between their neighbours, and both stop where the
// curve would start to fall: on a straight line through 30% and 60%, the 30% point's input at
// about 10.6%, where the spline starts to dip after its steep start, and its output at about
// 53.4% (a float model of the spline, sampled).
void TestLimits()
{
    const auto line = Curve({{0.0, 0.0}, {30.0, 30.0}, {60.0, 60.0}, {100.0, 100.0}});
    FO4HDR_CHECK(BasecurveInputLimits(line, 0).minimum == 0.0 && BasecurveInputLimits(line, 0).maximum == 0.0);
    FO4HDR_CHECK(BasecurveInputLimits(line, 3).minimum == 100.0 && BasecurveInputLimits(line, 3).maximum == 100.0);
    const auto input = BasecurveInputLimits(line, 1);
    FO4HDR_CHECK(input.minimum > 10.0 && input.minimum < 11.0);
    FO4HDR_CHECK(std::abs(input.maximum - 59.99) <= 1e-9);
    auto atInput = line;
    atInput.curvePoints[1].inputPercent = input.minimum;
    FO4HDR_CHECK(BasecurveCurveRises(atInput));
    atInput.curvePoints[1].inputPercent = input.minimum - 0.5;
    FO4HDR_CHECK(!BasecurveCurveRises(atInput));
    atInput.curvePoints[1].inputPercent = input.maximum;
    FO4HDR_CHECK(IsValidBasecurveCurve(atInput) && BasecurveCurveRises(atInput));
    const auto output = BasecurveOutputLimits(line, 1);
    FO4HDR_CHECK(output.minimum == 0.0);
    FO4HDR_CHECK(output.maximum > 53.0 && output.maximum < 54.0);
    auto atLimit = line;
    atLimit.curvePoints[1].outputPercent = output.maximum;
    FO4HDR_CHECK(BasecurveCurveRises(atLimit));
    atLimit.curvePoints[1].outputPercent = output.maximum + 0.5;
    FO4HDR_CHECK(!BasecurveCurveRises(atLimit));
    // Three points: every middle output rises.
    const auto middle = BasecurveOutputLimits(BasecurveParameters{}, 1);
    FO4HDR_CHECK(middle.minimum == 0.0 && middle.maximum == 100.0);
    // A curve that already falls keeps the plain limits, so the menu can mend it.
    const auto falling = BasecurveOutputLimits(Curve({{0.0, 0.0}, {30.0, 60.0}, {40.0, 20.0}, {100.0, 100.0}}), 2);
    FO4HDR_CHECK(falling.minimum == 0.0 && falling.maximum == 100.0);
}

// Places space the points evenly from black to white: upstream's three at 0, 50 and 100, eight
// every 100/7.
void TestPlaces()
{
    FO4HDR_CHECK(BasecurvePlacePercent(0, 3) == 0.0 && BasecurvePlacePercent(1, 3) == 50.0);
    FO4HDR_CHECK(BasecurvePlacePercent(2, 3) == 100.0 && BasecurvePlacePercent(7, 8) == 100.0);
    for (std::size_t point = 0; point < kMaximumBasecurvePoints; ++point)
        FO4HDR_CHECK(std::abs(BasecurvePlacePercent(point, 8) - 100.0 * static_cast<double>(point) / 7.0) <= 1e-12);
}

// Resampling puts each point at its place with its output read off the curve, so the new
// curve passes through the old one there, and keeps the straight line straight. It refuses a
// count outside 2 to 8 and a change that would make a rising curve fall: the steep curve
// overshoots by about 2.6% through four points, and this toe dips by about 2.5% through four.
void TestResample()
{
    const auto raised = Curve({{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    for (std::size_t count = 2; count <= kMaximumBasecurvePoints; ++count)
    {
        const auto resampled = ResampleBasecurveCurve(raised, count);
        FO4HDR_CHECK(resampled.has_value());
        if (!resampled) continue;
        FO4HDR_CHECK(resampled->curvePointCount == count && IsValidBasecurveCurve(*resampled));
        for (std::size_t point = 0; point < count; ++point)
        {
            const auto& value = resampled->curvePoints[point];
            FO4HDR_CHECK(value.inputPercent == BasecurvePlacePercent(point, count));
            FO4HDR_CHECK(std::abs(value.outputPercent - 100.0 * At(raised, value.inputPercent / 100.0)) <= 1e-9);
        }
    }
    const auto straight = ResampleBasecurveCurve(BasecurveParameters{}, kMaximumBasecurvePoints);
    FO4HDR_CHECK(straight.has_value() && IsStraightBasecurveCurve(straight.value_or(BasecurveParameters{})));
    FO4HDR_CHECK(!ResampleBasecurveCurve(raised, 1).has_value());
    FO4HDR_CHECK(!ResampleBasecurveCurve(raised, kMaximumBasecurvePoints + 1U).has_value());
    FO4HDR_CHECK(!ResampleBasecurveCurve(Curve({{0.0, 0.0}, {90.0, 10.0}, {100.0, 100.0}}), 4).has_value());
    const auto toe = Curve({{0.0, 0.0}, {25.0, 0.0}, {50.0, 5.0}, {75.0, 20.0}, {100.0, 100.0}});
    FO4HDR_CHECK(BasecurveCurveRises(toe) && !ResampleBasecurveCurve(toe, 4).has_value());
}

// Plus five times and minus five times bring the straight line back exactly: points a rounding
// off it land on it.
void TestResampleRoundTrip()
{
    auto stepped = BasecurveParameters{};
    std::size_t steps{};
    for (const std::size_t count : std::initializer_list<std::size_t>{4, 5, 6, 7, 8, 7, 6, 5, 4, 3})
    {
        const auto next = ResampleBasecurveCurve(stepped, count);
        steps += next.has_value() ? 1U : 0U;
        stepped = next.value_or(stepped);
    }
    FO4HDR_CHECK(steps == 10U && stepped == BasecurveParameters{});
}

// A neighbour one gap away, where 32.01 - 0.01 rounds under 32: the input's limits still take
// in its value, so it can move down.
void TestLimitsTakeValue()
{
    const auto touching = BasecurveInputLimits(Curve({{0.0, 0.0}, {32.0, 32.0}, {32.01, 32.01}, {100.0, 100.0}}), 1);
    FO4HDR_CHECK(touching.minimum < 32.0 && touching.maximum == 32.0);
}

[[nodiscard]] LinearRgb Evaluate(Algorithm algorithm, const BasecurveParameters& baseCurve, LinearRgb scene)
{
    auto parameters = kDefaultSdrToneMapperParameters;
    parameters.baseCurve = baseCurve;
    const auto transform = CreateSdrBasecurveTransform(algorithm, parameters);
    FO4HDR_CHECK(transform != nullptr);
    return transform ? EvaluateBasecurveNits(*transform, scene) : LinearRgb{};
}

// Points on the straight line leave every workflow's picture exactly as without them; a
// raised middle point brightens middle gray in each.
void TestWorkflowsApplyCurve()
{
    const auto onLine = Curve({{0.0, 0.0}, {20.0, 20.0}, {50.0, 50.0}, {100.0, 100.0}});
    const auto raised = Curve({{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    for (const auto algorithm : {Algorithm::kinematic, Algorithm::dynamic, Algorithm::cinematicDrt})
    {
        for (const LinearRgb scene : {LinearRgb{0.18, 0.18, 0.18}, LinearRgb{1.0, 0.35, 0.05}})
        {
            const auto plain = Evaluate(algorithm, BasecurveParameters{}, scene);
            const auto straight = Evaluate(algorithm, onLine, scene);
            FO4HDR_CHECK(plain.red == straight.red && plain.green == straight.green && plain.blue == straight.blue);
        }
        FO4HDR_CHECK(Evaluate(algorithm, raised, {0.18, 0.18, 0.18}).green >
            Evaluate(algorithm, BasecurveParameters{}, {0.18, 0.18, 0.18}).green);
    }
}

// The curve's lanes: off for the straight line, with the look rows from scene Rec.709; on for a
// curve, each point's input, output and slope, inputs of 2 past the last point, and look rows
// that start from the curve's output.
void TestCurveLanes()
{
    auto parameters = ToneMapperParameters{};
    const auto straight = ComputeBasecurveShaderConstants(Algorithm::kinematic, 1000.0, parameters);
    parameters.baseCurve = Curve({{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    const auto curved = ComputeBasecurveShaderConstants(Algorithm::kinematic, 1000.0, parameters);
    const bool computed = straight.has_value() && curved.has_value();
    FO4HDR_CHECK(computed);
    if (!computed) return;
    FO4HDR_CHECK(straight->curveTail[0] == 0.0F);
    FO4HDR_CHECK(std::abs(straight->look[0][0] - 0.627403895934699 * std::exp2(-0.7)) <= 1e-6);
    FO4HDR_CHECK(curved->curveTail[0] == 1.0F);
    FO4HDR_CHECK(curved->look[0][0] == 1.0F && curved->look[0][1] == 0.0F && curved->look[1][1] == 1.0F);
    FO4HDR_CHECK(curved->curvePoints[1][0] == 0.5F && std::abs(curved->curvePoints[1][1] - 0.6F) <= 1e-7F);
    FO4HDR_CHECK(curved->curvePoints[3][0] == 2.0F && curved->curvePoints[kMaximumBasecurvePoints - 1U][0] == 2.0F);
    FO4HDR_CHECK(curved->curveTail[1] == 1.0F);
}

}  // namespace

void RunBasecurveCurveTests()
{
    TestStraightLine();
    TestSpline();
    TestCeiling();
    TestInvalidCurves();
    TestRising();
    TestLimits();
    TestLimitsTakeValue();
    TestPlaces();
    TestResample();
    TestResampleRoundTrip();
    TestWorkflowsApplyCurve();
    TestCurveLanes();
}

}  // namespace fo4hdr::tests
