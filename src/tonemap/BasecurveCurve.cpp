// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Christian Bouhon
// SPDX-FileCopyrightText: darktable developers
// SPDX-FileCopyrightText: Shawn Freeman, Udi Fuchs
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/iop/basecurve.c
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/common/curve_tools.c
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/develop/imageop_math.h
// Modified by FO4Isotope on 2026-12-14: a C++ adaptation, in double, of the base curve's own
// curve in its scene workflows: commit_params' cubic spline through the nodes, with
// spline_cubic_set's natural ends and CurveDataSample's clamp to 0 to 1, and its continuation
// above 1 by dt_iop_estimate_exp and dt_iop_eval_exp, which apply_legacy_curve applies to each
// channel, evaluated exactly in place of its 16-bit table; then the graph's node rules
// (Ctrl+click's add with its 0.025 gap, right-click's delete) for a menu without the graph.
// libre-dt-lab is GPL-3.0-or-later and used here as GPL-3.0-only. The CommonLib exceptions do
// not apply to this file.

#include "FO4Isotope/tonemap/BasecurveCurve.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <span>

namespace fo4hdr {
namespace {

constexpr double kPercent{0.01};
// The gap an added point keeps from each neighbour, upstream's 0.025, in percent.
constexpr double kAddGapPercent{2.5};
// A point within this of the straight line, in percent, lies on it.
constexpr double kStraightTolerancePercent{1e-9};
// A fall smaller than this, in the curve's units, is rounding.
constexpr double kFallTolerance{1e-9};
constexpr int kLimitSteps{40};
// The continuation's ceiling, the FP16 maximum a sanitized scene channel holds, so a steep
// power stays finite in the shaders' float, where upstream's float overflows.
constexpr double kMaximumCurveValue{65504.0};

// One segment's cubic in t from 0 to 1: a t^3 + b t^2 + c t + d.
struct Cubic
{
    double a{};
    double b{};
    double c{};
    double d{};
};

[[nodiscard]] Cubic SegmentCubic(const BasecurveSpline& spline, std::size_t segment) noexcept
{
    const double width = spline.inputs[segment + 1U] - spline.inputs[segment];
    const double start = spline.outputs[segment];
    const double end = spline.outputs[segment + 1U];
    const double startSlope = spline.slopes[segment] * width;
    const double endSlope = spline.slopes[segment + 1U] * width;
    return {2.0 * (start - end) + startSlope + endSlope, 3.0 * (end - start) - 2.0 * startSlope - endSlope,
        startSlope, start};
}

[[nodiscard]] double CubicValue(const Cubic& cubic, double t) noexcept
{
    return ((cubic.a * t + cubic.b) * t + cubic.c) * t + cubic.d;
}

[[nodiscard]] double CubicSlope(const Cubic& cubic, double t) noexcept
{
    return (3.0 * cubic.a * t + 2.0 * cubic.b) * t + cubic.c;
}

// The segment holding an input: the last point at or below it, short of the last point.
[[nodiscard]] std::size_t SegmentOf(const BasecurveSpline& spline, double input) noexcept
{
    std::size_t segment = 0;
    while (segment + 2U < spline.count && spline.inputs[segment + 1U] <= input) ++segment;
    return segment;
}

// The spline itself, before CurveDataSample's clamp.
[[nodiscard]] double SplineValue(const BasecurveSpline& spline, double input) noexcept
{
    const auto segment = SegmentOf(spline, input);
    const double width = spline.inputs[segment + 1U] - spline.inputs[segment];
    return CubicValue(SegmentCubic(spline, segment), (input - spline.inputs[segment]) / width);
}

[[nodiscard]] double ClampedValue(const BasecurveSpline& spline, double input) noexcept
{
    return std::clamp(SplineValue(spline, input), 0.0, 1.0);
}

// The natural cubic spline's slope at each point, from its second derivatives with zero at
// both ends, spline_cubic_set's boundary conditions 2 and 0, solved as the tridiagonal system
// it solves.
void SetNaturalSlopes(BasecurveSpline& spline) noexcept
{
    const auto& x = spline.inputs;
    const auto& y = spline.outputs;
    const std::size_t last = spline.count - 1U;
    std::array<double, kMaximumBasecurvePoints> diagonal{};
    std::array<double, kMaximumBasecurvePoints> right{};
    for (std::size_t point = 1; point < last; ++point)
    {
        const double before = x[point] - x[point - 1U];
        const double after = x[point + 1U] - x[point];
        diagonal[point] = 2.0 * (before + after);
        right[point] = 6.0 * ((y[point + 1U] - y[point]) / after - (y[point] - y[point - 1U]) / before);
        if (point == 1U) continue;
        const double factor = before / diagonal[point - 1U];
        diagonal[point] -= factor * before;
        right[point] -= factor * right[point - 1U];
    }
    std::array<double, kMaximumBasecurvePoints> curvature{};
    for (std::size_t point = last - 1U; point >= 1U && point < last; --point)
        curvature[point] = (right[point] - (x[point + 1U] - x[point]) * curvature[point + 1U]) / diagonal[point];
    for (std::size_t point = 0; point < last; ++point)
    {
        const double width = x[point + 1U] - x[point];
        spline.slopes[point] =
            (y[point + 1U] - y[point]) / width - width * (2.0 * curvature[point] + curvature[point + 1U]) / 6.0;
    }
    const double width = x[last] - x[last - 1U];
    spline.slopes[last] = (y[last] - y[last - 1U]) / width + width * (curvature[last - 1U] + 2.0 * curvature[last]) / 6.0;
}

// commit_params' continuation above 1: dt_iop_estimate_exp through the clamped curve at 70%,
// 80%, 90% and 100% of the last point, which sits at 1, read exactly.
void FitPower(BasecurveSpline& spline) noexcept
{
    spline.top = ClampedValue(spline, 1.0);
    double sum{};
    int count{};
    for (const double input : {0.7, 0.8, 0.9})
    {
        const double ratio = ClampedValue(spline, input) / spline.top;
        if (!(ratio > 0.0)) continue;
        sum += std::log(ratio) / std::log(input);
        ++count;
    }
    // A curve black at 1 stays black above it.
    spline.power = count > 0 && spline.top > 0.0 ? sum / count : 1.0;
}

// 0, the derivative's roots between 0 and 1, then 1: the ends of the parts where the cubic
// only rises or only falls.
[[nodiscard]] std::span<const double> Turns(const Cubic& cubic, std::array<double, 4>& turns) noexcept
{
    std::size_t size = 0;
    turns[size++] = 0.0;
    const auto add = [&turns, &size](double root) {
        if (root > 0.0 && root < 1.0) turns[size++] = root;
    };
    const double a = 3.0 * cubic.a;
    const double b = 2.0 * cubic.b;
    const double discriminant = b * b - 4.0 * a * cubic.c;
    if (a == 0.0 && b != 0.0) add(-cubic.c / b);
    if (a != 0.0 && discriminant > 0.0)
    {
        // The stable form: b and the root add with one sign, so a nearly quadratic segment's
        // turn keeps its digits rather than cancelling to 0.
        const double q = -0.5 * (b + std::copysign(std::sqrt(discriminant), b));
        add(q / a);
        add(cubic.c / q);
    }
    std::sort(turns.begin() + 1, turns.begin() + static_cast<std::ptrdiff_t>(size));
    turns[size++] = 1.0;
    return std::span(turns).first(size);
}

// True where the segment falls between 0 and 1, which the clamp leaves visible.
[[nodiscard]] bool SegmentFalls(const BasecurveSpline& spline, std::size_t segment) noexcept
{
    const auto cubic = SegmentCubic(spline, segment);
    std::array<double, 4> storage{};
    const auto turns = Turns(cubic, storage);
    for (std::size_t part = 0; part + 1U < turns.size(); ++part)
    {
        const double start = turns[part];
        const double end = turns[part + 1U];
        if (!(CubicSlope(cubic, 0.5 * (start + end)) < 0.0)) continue;
        const double fall = std::clamp(CubicValue(cubic, start), 0.0, 1.0) - std::clamp(CubicValue(cubic, end), 0.0, 1.0);
        if (fall > kFallTolerance) return true;
    }
    return false;
}

// From the current value, which keeps the curve rising, toward target: target where the curve
// still rises, else the last value that keeps it rising.
[[nodiscard]] double Reach(
    const BasecurveParameters& parameters, std::size_t point, double BasecurvePoint::* member, double target) noexcept
{
    auto trial = parameters;
    auto& value = trial.curvePoints[point].*member;
    const auto rises = [&trial, &value](double candidate) noexcept {
        value = candidate;
        return BasecurveCurveRises(trial);
    };
    if (rises(target)) return target;
    double safe = parameters.curvePoints[point].*member;
    double unsafe = target;
    for (int step = 0; step < kLimitSteps; ++step)
    {
        const double middle = 0.5 * (safe + unsafe);
        (rises(middle) ? safe : unsafe) = middle;
    }
    return safe;
}

// A curve of count points takes one more after point.
[[nodiscard]] bool HasRoomAfter(std::size_t count, std::size_t point) noexcept
{
    return count < kMaximumBasecurvePoints && point < count;
}

[[nodiscard]] bool IsInnerPoint(std::size_t count, std::size_t point) noexcept
{
    return point > 0U && point + 1U < count;
}

[[nodiscard]] bool IsInCurveRange(double percent) noexcept
{
    return percent >= 0.0 && percent <= 100.0;
}

[[nodiscard]] BasecurveLimits RisingLimits(const BasecurveParameters& parameters, std::size_t point,
    double BasecurvePoint::* member, BasecurveLimits plain) noexcept
{
    const double current = parameters.curvePoints[point].*member;
    if (!(plain.minimum <= current && current <= plain.maximum)) return {current, current};
    if (!BasecurveCurveRises(parameters)) return plain;
    return {Reach(parameters, point, member, plain.minimum), Reach(parameters, point, member, plain.maximum)};
}

}  // namespace

std::optional<BasecurveSpline> FitBasecurveSpline(const BasecurveParameters& parameters) noexcept
{
    if (!IsValidBasecurveCurve(parameters)) return std::nullopt;
    BasecurveSpline spline;
    spline.count = parameters.curvePointCount;
    for (std::size_t point = 0; point < spline.count; ++point)
    {
        spline.inputs[point] = parameters.curvePoints[point].inputPercent * kPercent;
        spline.outputs[point] = parameters.curvePoints[point].outputPercent * kPercent;
    }
    SetNaturalSlopes(spline);
    FitPower(spline);
    return spline;
}

double EvaluateBasecurveSpline(const BasecurveSpline& spline, double input) noexcept
{
    if (input >= 1.0) return std::min(spline.top * std::pow(input, spline.power), kMaximumCurveValue);
    return ClampedValue(spline, std::max(input, 0.0));
}

bool IsStraightBasecurveCurve(const BasecurveParameters& parameters) noexcept
{
    const auto count = std::min(parameters.curvePointCount, kMaximumBasecurvePoints);
    return std::ranges::all_of(std::span(parameters.curvePoints).first(count), [](const BasecurvePoint& point) noexcept {
        return std::abs(point.outputPercent - point.inputPercent) <= kStraightTolerancePercent;
    });
}

bool BasecurveCurveRises(const BasecurveParameters& parameters) noexcept
{
    const auto spline = FitBasecurveSpline(parameters);
    if (!spline) return false;
    for (std::size_t segment = 0; segment + 1U < spline->count; ++segment)
        if (SegmentFalls(*spline, segment)) return false;
    return true;
}

BasecurveLimits BasecurveInputLimits(const BasecurveParameters& parameters, std::size_t point) noexcept
{
    const auto count = parameters.curvePointCount;
    if (point == 0U || point >= count) return {0.0, 0.0};
    if (point + 1U == count) return {100.0, 100.0};
    const auto& points = parameters.curvePoints;
    return RisingLimits(parameters, point, &BasecurvePoint::inputPercent,
        {points[point - 1U].inputPercent + kMinimumBasecurveInputGapPercent,
            points[point + 1U].inputPercent - kMinimumBasecurveInputGapPercent});
}

BasecurveLimits BasecurveOutputLimits(const BasecurveParameters& parameters, std::size_t point) noexcept
{
    if (point >= parameters.curvePointCount) return {0.0, 0.0};
    return RisingLimits(parameters, point, &BasecurvePoint::outputPercent, {0.0, 100.0});
}

std::optional<std::size_t> AddBasecurvePoint(BasecurveParameters& parameters, std::size_t point) noexcept
{
    const auto count = parameters.curvePointCount;
    const auto spline = FitBasecurveSpline(parameters);
    if (!spline) return std::nullopt;
    if (!HasRoomAfter(count, point)) return std::nullopt;
    // The gap after the point, or before it for the last point.
    const std::size_t left = point + 1U < count ? point : point - 1U;
    auto& points = parameters.curvePoints;
    const double input = 0.5 * (points[left].inputPercent + points[left + 1U].inputPercent);
    const double output = SplineValue(*spline, input * kPercent) / kPercent;
    const bool fits = input - points[left].inputPercent > kAddGapPercent && IsInCurveRange(output);
    if (!fits) return std::nullopt;
    const auto at = points.begin() + static_cast<std::ptrdiff_t>(left + 1U);
    std::move_backward(at, points.begin() + static_cast<std::ptrdiff_t>(count),
        points.begin() + static_cast<std::ptrdiff_t>(count + 1U));
    *at = {input, output};
    ++parameters.curvePointCount;
    return left + 1U;
}

std::optional<std::size_t> RemoveBasecurvePoint(BasecurveParameters& parameters, std::size_t point) noexcept
{
    const auto count = std::min(parameters.curvePointCount, kMaximumBasecurvePoints);
    if (!IsInnerPoint(count, point)) return std::nullopt;
    auto removed = parameters;
    auto& points = removed.curvePoints;
    std::move(points.begin() + static_cast<std::ptrdiff_t>(point + 1U),
        points.begin() + static_cast<std::ptrdiff_t>(count), points.begin() + static_cast<std::ptrdiff_t>(point));
    points[count - 1U] = {};
    --removed.curvePointCount;
    // The refitted spline can fall where the old one rose; a rising curve stays rising, as the
    // menu's limits keep it.
    if (BasecurveCurveRises(parameters) && !BasecurveCurveRises(removed)) return std::nullopt;
    parameters = removed;
    return point;
}

}  // namespace fo4hdr
