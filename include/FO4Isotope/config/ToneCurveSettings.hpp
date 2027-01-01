// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Tone Curve page's settings.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>

namespace fo4hdr {

// A curve runs from black at 0% over white at 100%, where SDR ends, and in HDR on to the display's
// peak at 200%, so that it fits every display.
inline constexpr double kToneCurveWhitePercent{100.0};
inline constexpr double kToneCurvePeakPercent{200.0};
inline constexpr std::size_t kMaximumToneCurvePoints{8};
// How far apart the inputs of two points stay.
inline constexpr double kMinimumToneCurveGapPercent{1.0};

struct ToneCurvePoint
{
    double inputPercent{};
    double outputPercent{};
    bool operator==(const ToneCurvePoint&) const = default;
};

// Points with rising inputs and outputs that never fall, the first input at 0% and the last at the
// curve's end. The entries after the count stay zero. HDR's straight line has a point at white, so
// that the peak and what a player changes above white leave the tones below it.
struct ToneCurve
{
    std::array<ToneCurvePoint, kMaximumToneCurvePoints> points{{{}, {kToneCurveWhitePercent, kToneCurveWhitePercent},
        {kToneCurvePeakPercent, kToneCurvePeakPercent}}};
    std::size_t count{3};
    bool operator==(const ToneCurve&) const = default;
};

// The main curve, then red's, green's and blue's.
inline constexpr std::size_t kToneCurveCount{4};
using ToneCurves = std::array<ToneCurve, kToneCurveCount>;

struct ToneCurveSettings
{
    ToneCurves curves{};
    // How much the main curve also changes saturation; 0 leaves it to brightness alone.
    double saturationPercent{100.0};
    // At dusk and dawn Night's curves and how far they have come in. They are no settings: a mix of two
    // curves can need more points than one holds.
    ToneCurves nightCurves{};
    double nightShare{};
    bool operator==(const ToneCurveSettings&) const = default;
};

// Whether a point can be the next one after another: far enough to the right and not lower.
[[nodiscard]] constexpr bool ToneCurveRises(const ToneCurvePoint& from, const ToneCurvePoint& to) noexcept
{
    // Less a rounding's worth, so that the menu's own stops pass.
    const bool apart = to.inputPercent - from.inputPercent >= kMinimumToneCurveGapPercent - 1.0e-9;
    return apart && to.outputPercent >= from.outputPercent;
}

// Points as ToneCurve describes them, ending at white or at the peak.
[[nodiscard]] constexpr bool IsValidToneCurve(const ToneCurve& curve) noexcept
{
    if (curve.count < 2U || curve.count > kMaximumToneCurvePoints) return false;
    const auto end = curve.points.begin() + curve.count;
    const auto& first = curve.points.front();
    const auto& last = *(end - 1);
    const std::array holds{last.inputPercent == kToneCurveWhitePercent || last.inputPercent == kToneCurvePeakPercent,
        first.inputPercent == 0.0, first.outputPercent >= 0.0, last.outputPercent <= last.inputPercent,
        std::adjacent_find(curve.points.begin(), end, std::not_fn(ToneCurveRises)) == end,
        std::find_if(end, curve.points.end(), [](const auto& rest) { return rest != ToneCurvePoint{}; }) ==
            curve.points.end()};
    return std::find(holds.begin(), holds.end(), false) == holds.end();
}

[[nodiscard]] constexpr double ToneCurveEndPercent(const ToneCurve& curve) noexcept
{
    return curve.points[curve.count - 1U].inputPercent;
}

// SDR's line that changes nothing, which ends at white.
[[nodiscard]] constexpr ToneCurve SdrStraightToneCurve() noexcept
{
    return {.points = {{{}, {kToneCurveWhitePercent, kToneCurveWhitePercent}}}, .count = 2};
}

// Every point lies on the line that changes nothing.
[[nodiscard]] constexpr bool IsStraightToneCurve(const ToneCurve& curve) noexcept
{
    return std::all_of(curve.points.begin(), curve.points.begin() + curve.count,
        [](const ToneCurvePoint& point) { return point.inputPercent == point.outputPercent; });
}

// Whether this one of the four changes the picture, by day or as far as Night has come in.
[[nodiscard]] constexpr bool ToneCurveActs(const ToneCurveSettings& settings, std::size_t curve) noexcept
{
    const bool day = settings.nightShare < 1.0 && !IsStraightToneCurve(settings.curves[curve]);
    return day || (settings.nightShare > 0.0 && !IsStraightToneCurve(settings.nightCurves[curve]));
}

// Curve Saturation alone changes nothing.
[[nodiscard]] constexpr bool ToneCurveActive(const ToneCurveSettings& settings) noexcept
{
    for (std::size_t curve = 0; curve < kToneCurveCount; ++curve)
        if (ToneCurveActs(settings, curve)) return true;
    return false;
}

}  // namespace fo4hdr
