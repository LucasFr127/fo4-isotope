// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>

namespace fo4hdr::tests {

// The curve through these points, in percent.
[[nodiscard]] inline ToneCurve CurveOf(std::initializer_list<ToneCurvePoint> points)
{
    ToneCurve curve{.points = {}, .count = 0};
    for (const auto& point : points) curve.points[curve.count++] = point;
    return curve;
}

// One of the four curves at a level, at dusk between the day's and the night's, read from the constants as the shaders
// read it.
[[nodiscard]] inline double LaneCurve(const ToneCurveShaderConstants& constants, std::size_t curve, double level)
{
    const auto at = [&](std::size_t place) {
        const auto input = [&](std::size_t point) {
            const auto lane = place * kMaximumToneCurvePoints + point;
            return static_cast<double>(constants.inputs[lane / 4U][lane % 4U]);
        };
        std::size_t point = 0;
        while (point + 1U < kMaximumToneCurvePoints && input(point + 1U) <= level) ++point;
        const auto& cubic = constants.cubics[place * kMaximumToneCurvePoints + point];
        const double along = std::max(level - input(point), 0.0);
        return cubic[0] + along * (cubic[1] + along * (cubic[2] + along * cubic[3]));
    };
    return std::lerp(at(curve), at(curve + kToneCurveCount), static_cast<double>(constants.nightShare));
}

}  // namespace fo4hdr::tests
