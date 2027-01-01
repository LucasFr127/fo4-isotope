// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace fo4hdr::tests {

// What one of the four curves makes of light, where 1 is white, at dusk between the day's and the night's.
[[nodiscard]] inline double CurvedLight(
    const ToneCurveSettings& settings, const ToneCurveScale& scale, std::size_t curve, double light)
{
    const auto at = [&](const ToneCurves& curves) {
        return EvaluateToneCurve(FitToneCurve(curves[curve], scale), ToneCurveLevel(light));
    };
    return ToneCurveLight(std::lerp(at(settings.curves), at(settings.nightCurves), settings.nightShare));
}

// The curves on a BT.709 color in double precision. The main curve maps the largest and the smallest channel, and the
// third keeps its place between them; at a Curve Saturation of 0 all three keep their ratios instead. Each channel's own
// curve follows. A negative channel keeps its share of the color.
[[nodiscard]] inline std::array<double, 3> CurvedColor(
    const std::array<double, 3>& light, const ToneCurveSettings& settings, const ToneCurveScale& scale)
{
    const auto curved = [&](std::size_t curve, double value) { return CurvedLight(settings, scale, curve, value); };
    const double highest = std::max(std::ranges::max(light), 0.0);
    const double lowest = std::max(std::ranges::min(light), 0.0);
    const double black = curved(0, 0.0);
    std::array<double, 3> result{};
    double risen{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const double inside = std::max(light[channel], 0.0);
        const double place = highest > lowest ? (inside - lowest) / (highest - lowest) : 0.0;
        const double kept = black + inside * (curved(0, highest) - black) / std::max(highest, 1.0e-12);
        const double full = std::lerp(curved(0, lowest), curved(0, highest), place);
        result[channel] = curved(channel + 1U, std::lerp(kept, full, settings.saturationPercent / 100.0));
        risen = std::max(risen, result[channel] - curved(channel + 1U, black));
    }
    for (std::size_t channel = 0; channel < 3U; ++channel)
        result[channel] += std::min(light[channel], 0.0) * risen / std::max(highest, 1.0e-12);
    return result;
}

}  // namespace fo4hdr::tests
