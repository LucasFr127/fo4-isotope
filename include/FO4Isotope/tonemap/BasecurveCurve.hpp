// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only libre-dt-lab adaptation in src/tonemap/BasecurveCurve.cpp:
// the base curve's own curve, which Kinematic, Dynamic and Cinematic DRT apply to each
// channel before the look.
#pragma once

#include "FO4Isotope/config/BasecurveSettings.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace fo4hdr {

// The curve ready to evaluate, in its own units, 0 to 1: each point's input and output and
// the spline's slope there, then its value at 1 and the power that continues it above 1.
struct BasecurveSpline
{
    std::size_t count{};
    std::array<double, kMaximumBasecurvePoints> inputs{};
    std::array<double, kMaximumBasecurvePoints> outputs{};
    std::array<double, kMaximumBasecurvePoints> slopes{};
    double top{1.0};
    double power{1.0};
};

// Upstream's natural cubic spline through the points, as a value and slope at each, and the
// power its 70% to 100% fits past 1; empty for points IsValidBasecurveCurve rejects.
[[nodiscard]] std::optional<BasecurveSpline> FitBasecurveSpline(const BasecurveParameters& parameters) noexcept;

// The curve at an input: upstream's spline clamped to 0 to 1 below 1, from the first point's
// output under 0, and the power from 1 up, at most 65504.
[[nodiscard]] double EvaluateBasecurveSpline(const BasecurveSpline& spline, double input) noexcept;

// True while every point lies on the straight line from black to white, where the curve
// changes nothing and the workflows skip it.
[[nodiscard]] bool IsStraightBasecurveCurve(const BasecurveParameters& parameters) noexcept;

// True while the curve never falls between 0 and 1; its clamp flattens the rest.
[[nodiscard]] bool BasecurveCurveRises(const BasecurveParameters& parameters) noexcept;

// The menu's limits for a point's input or output, in percent: an input stays between its
// neighbours and an end point's at 0% or 100%, and both stop where the curve would start to
// fall, unless it already falls.
struct BasecurveLimits
{
    double minimum{};
    double maximum{};
};
[[nodiscard]] BasecurveLimits BasecurveInputLimits(const BasecurveParameters& parameters, std::size_t point) noexcept;
[[nodiscard]] BasecurveLimits BasecurveOutputLimits(const BasecurveParameters& parameters, std::size_t point) noexcept;

// Upstream's point editing without its graph. Add puts a point halfway from point to the next
// one, or from the one before for the last point, on the curve, so nothing changes; it refuses
// past kMaximumBasecurvePoints points, and within 2.5% of a neighbour or where the spline leaves
// 0 to 1, as upstream's does. Remove takes out an inner point unless a rising curve would then
// fall. Each returns the point to select, or nullopt when it changed nothing.
[[nodiscard]] std::optional<std::size_t> AddBasecurvePoint(BasecurveParameters& parameters, std::size_t point) noexcept;
[[nodiscard]] std::optional<std::size_t> RemoveBasecurvePoint(BasecurveParameters& parameters, std::size_t point) noexcept;

}  // namespace fo4hdr
