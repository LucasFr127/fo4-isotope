// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <span>

namespace fo4hdr {
namespace {

// The root of 1 + kStep * ln((16 + kOffset) / (1 + kOffset)) = 500 / 255, with sRGB's slope at white in kStep.
constexpr double kOffset{-0.29608083};
constexpr double kStep{1.055 / 2.4 * (1.0 + kOffset)};
constexpr double kOutOfReach{1.0e9};

// The display whose slopes a curve has at points up to white.
constexpr double kSlopePeakNits{1000.0};

// From a point to the next: how far right, and how steeply up.
[[nodiscard]] double Width(const ToneCurveFit& fit, std::size_t point) noexcept
{
    return fit.inputs[point + 1U] - fit.inputs[point];
}

[[nodiscard]] double Rise(const ToneCurveFit& fit, std::size_t point) noexcept
{
    return (fit.cubics[point + 1U][0] - fit.cubics[point][0]) / Width(fit, point);
}

// Slopes along which the curve is smooth: at each point that of the parabola through it and its neighbors.
void SetSmoothSlopes(ToneCurveFit& fit) noexcept
{
    const auto last = fit.count - 1U;
    if (last == 1U)
    {
        fit.cubics[0][1] = fit.cubics[1][1] = Rise(fit, 0);
        return;
    }
    const auto end = [&fit](std::size_t outer, std::size_t inner) {
        const double slope = ((2.0 * Width(fit, outer) + Width(fit, inner)) * Rise(fit, outer) -
            Width(fit, outer) * Rise(fit, inner)) / (Width(fit, outer) + Width(fit, inner));
        return std::max(slope, 0.0);
    };
    fit.cubics[0][1] = end(0, 1);
    fit.cubics[last][1] = end(last - 1U, last - 2U);
    for (std::size_t point = 1; point < last; ++point)
        fit.cubics[point][1] = (Width(fit, point) * Rise(fit, point - 1U) + Width(fit, point - 1U) * Rise(fit, point)) /
            (Width(fit, point - 1U) + Width(fit, point));
}

[[nodiscard]] ToneCurveFit SmoothFit(const ToneCurve& curve, const ToneCurveScale& scale) noexcept
{
    ToneCurveFit fit{.count = curve.count};
    for (std::size_t point = 0; point < fit.count; ++point)
    {
        fit.inputs[point] = scale.Level(curve.points[point].inputPercent);
        fit.cubics[point][0] = scale.Level(curve.points[point].outputPercent);
    }
    SetSmoothSlopes(fit);
    return fit;
}

// Between two points a cubic never falls while its slopes, in shares of the rise, stay within a circle of radius 3.
void LimitSlopes(ToneCurveFit& fit) noexcept
{
    for (std::size_t point = 0; point + 1U < fit.count; ++point)
    {
        auto& left = fit.cubics[point][1];
        auto& right = fit.cubics[point + 1U][1];
        const double steepness = std::hypot(left, right);
        const double most = 3.0 * Rise(fit, point);
        if (steepness <= most) continue;
        left *= most / steepness;
        right *= most / steepness;
    }
}

// Completes the cubics of points that have their output and slope.
void JoinPoints(ToneCurveFit& fit) noexcept
{
    for (std::size_t point = 0; point + 1U < fit.count; ++point)
    {
        auto& [output, slope, square, cube] = fit.cubics[point];
        const double next = fit.cubics[point + 1U][1];
        const double width = Width(fit, point);
        const double rise = Rise(fit, point);
        square = (3.0 * rise - 2.0 * slope - next) / width;
        cube = (slope + next - 2.0 * rise) / (width * width);
    }
    fit.cubics[fit.count - 1U] = {fit.cubics[fit.count - 1U][0], 1.0, 0.0, 0.0};
}

// The last point at or below a level.
[[nodiscard]] std::size_t PointAt(const ToneCurveFit& fit, double level) noexcept
{
    const auto inputs = std::span(fit.inputs).first(fit.count);
    return static_cast<std::size_t>(std::max<std::ptrdiff_t>(std::ranges::upper_bound(inputs, level) - inputs.begin(), 1) - 1);
}

// In the INI's steps, so that the menu, the file and the limits of other points agree on an output that is worked out.
[[nodiscard]] double Stored(double percent) noexcept { return std::round(1000.0 * percent) / 1000.0; }

// The day's curves and then the night's, and what they are together.
struct FittedCurves
{
    std::array<ToneCurveFit, kToneCurveFits> fits{};
    double nightShare{};

    FittedCurves(const ToneCurveSettings& settings, const ToneCurveScale& scale) noexcept : nightShare(settings.nightShare)
    {
        const auto fit = [&scale](const ToneCurve& curve) { return FitToneCurve(curve, scale); };
        std::ranges::transform(settings.curves, fits.begin(), fit);
        std::ranges::transform(settings.nightCurves, fits.begin() + kToneCurveCount, fit);
    }
    [[nodiscard]] double At(std::size_t curve, double level) const noexcept
    {
        return std::lerp(
            EvaluateToneCurve(fits[curve], level), EvaluateToneCurve(fits[kToneCurveCount + curve], level), nightShare);
    }
};

void StoreFits(const FittedCurves& curves, ToneCurveShaderConstants& constants) noexcept
{
    std::size_t lane{};
    for (const auto& fit : curves.fits)
        for (std::size_t point = 0; point < kMaximumToneCurvePoints; ++point, ++lane)
        {
            constants.inputs[lane / 4U][lane % 4U] =
                static_cast<float>(point < fit.count ? fit.inputs[point] : kOutOfReach);
            std::ranges::transform(fit.cubics[point], constants.cubics[lane].begin(),
                [](double value) { return static_cast<float>(value); });
        }
}

[[nodiscard]] std::uint32_t ActiveCurves(const ToneCurveSettings& settings) noexcept
{
    std::uint32_t active{};
    for (std::size_t curve = 0; curve < kToneCurveCount; ++curve)
        if (ToneCurveActs(settings, curve)) active |= curve == 0U ? kMainToneCurve : kChannelToneCurves;
    return active;
}

[[nodiscard]] ToneCurveShaderConstants Compute(const ToneCurveSettings& settings, const ToneCurveScale& scale) noexcept
{
    ToneCurveShaderConstants constants{};
    if (!ToneCurveActive(settings)) return constants;
    constants.active = ActiveCurves(settings);
    constants.saturation = static_cast<float>(settings.saturationPercent / 100.0);
    constants.nightShare = static_cast<float>(settings.nightShare);
    const FittedCurves curves(settings, scale);
    StoreFits(curves, constants);
    const double black = curves.At(0, 0.0);
    constants.black[3] = static_cast<float>(ToneCurveLight(black));
    for (std::size_t channel = 0; channel < 3U; ++channel)
        constants.black[channel] = static_cast<float>(ToneCurveLight(curves.At(channel + 1U, black)));
    return constants;
}

}  // namespace

double ToneCurveLevel(double light) noexcept
{
    if (!(light > 0.0)) return 0.0;
    if (light >= 1.0) return 1.0 + kStep * std::log((light + kOffset) / (1.0 + kOffset));
    return light <= 0.0031308 ? 12.92 * light : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055;
}

double ToneCurveLight(double level) noexcept
{
    if (!(level > 0.0)) return 0.0;
    if (level >= 1.0) return (1.0 + kOffset) * std::exp((level - 1.0) / kStep) - kOffset;
    return level <= 0.04045 ? level / 12.92 : std::pow((level + 0.055) / 1.055, 2.4);
}

ToneCurveScale ToneCurveScale::UpTo(double displayPeakNits) noexcept
{
    return {ToneCurveLevel(displayPeakNits / kSceneReferenceWhiteNits)};
}

double ToneCurveScale::Level(double percent) const noexcept
{
    const double place = percent / 100.0;
    return place <= 1.0 ? place : 1.0 + (place - 1.0) * (top - 1.0);
}

double ToneCurveScale::Percent(double level) const noexcept
{
    return 100.0 * (std::min(level, top) <= 1.0 ? level : 1.0 + (level - 1.0) / (top - 1.0));
}

ToneCurveFit FitToneCurve(const ToneCurve& curve, const ToneCurveScale& scale) noexcept
{
    const auto slopeScale = ToneCurveScale::UpTo(kSlopePeakNits);
    // A curve of the other output has points above this picture's end, or ends too early.
    const double end = scale.top > 1.0 ? kToneCurvePeakPercent : kToneCurveWhitePercent;
    const auto fitting = ToneCurveEndingAt(curve, end, slopeScale);
    auto fit = SmoothFit(fitting, scale);
    // White's slope also bends the curve below it, where the picture must not depend on the display. An output above
    // white does, and its slope with it.
    const auto alike = SmoothFit(fitting, slopeScale);
    for (std::size_t point = 0; point < fit.count; ++point)
        if (std::max(fitting.points[point].inputPercent, fitting.points[point].outputPercent) <= kToneCurveWhitePercent)
            fit.cubics[point][1] = alike.cubics[point][1];
    // Black and white alone keep a straight line between them, as in SDR. Else the smallest change above white would move
    // every tone below it.
    const bool straightToWhite = fitting.points[1].inputPercent == kToneCurveWhitePercent;
    if (straightToWhite) fit.cubics[0][1] = fit.cubics[1][1] = Rise(fit, 0);
    LimitSlopes(fit);
    JoinPoints(fit);
    if (straightToWhite) fit.cubics[0] = {fit.cubics[0][0], Rise(fit, 0), 0.0, 0.0};
    return fit;
}

double EvaluateToneCurve(const ToneCurveFit& fit, double level) noexcept
{
    const auto point = PointAt(fit, level);
    const auto& [output, slope, square, cube] = fit.cubics[point];
    const double along = std::max(level - fit.inputs[point], 0.0);
    return output + along * (slope + along * (square + along * cube));
}

ToneCurve ToneCurveEndingAt(const ToneCurve& curve, double endPercent, const ToneCurveScale& hdr) noexcept
{
    const double from = ToneCurveEndPercent(curve);
    if (from == endPercent) return curve;
    const auto points = std::span(curve.points).first(curve.count);
    ToneCurve result{.points = {}, .count = 0};
    const auto add = [&result](const ToneCurvePoint& point) { result.points[result.count++] = point; };
    if (endPercent > from)
    {
        // White's point stays while there is room for the one at the peak.
        std::ranges::for_each(points.first(std::min(curve.count, kMaximumToneCurvePoints - 1U)), add);
        add({endPercent, Stored(endPercent - from + points.back().outputPercent)});
        return result;
    }
    const double white = Stored(hdr.Percent(EvaluateToneCurve(FitToneCurve(curve, hdr), 1.0)));
    for (const auto& point : points)
        if (point.inputPercent <= endPercent - kMinimumToneCurveGapPercent)
            add({point.inputPercent, std::min(point.outputPercent, endPercent)});
    add({endPercent, std::clamp(white, result.points[result.count - 1U].outputPercent, endPercent)});
    return result;
}

ToneCurveShaderConstants ComputeToneCurveShaderConstants(
    const ToneCurveSettings& settings, double displayPeakNits) noexcept
{
    return Compute(settings, ToneCurveScale::UpTo(displayPeakNits));
}

ToneCurveShaderConstants ComputeSdrToneCurveShaderConstants(const ToneCurveSettings& settings) noexcept
{
    return Compute(settings, {});
}

}  // namespace fo4hdr
