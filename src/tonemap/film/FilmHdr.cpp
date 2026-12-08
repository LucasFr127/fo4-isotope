// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/engine/src/core/hdr_curves.cpp
// Modified by FO4Isotope on 2026-11-29: SpektraLab's Enable HDR gain curve
// ("family A", hdr_family_a) and the smoothed table its kernels read
// (hdr_derive_tables' Ks, kept in double where SpektraLab rounds it to float),
// without the clip easing, which only clipped camera frames need, and without
// the grain slope, on a ramp the caller supplies in place of SpektraLab's
// medium probe. The headroom range is the caller's:
// SpektraLab's wire stops at 16. Modified on 2026-12-08: the expanded curve also
// read by scene exposure instead of the pixel's luminance. SpektraLab's code is GPL-3.0-or-later and used
// here as GPL-3.0-only. The CommonLib exceptions do not apply to this file.

#include "FilmModel.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace fo4hdr::film {
namespace {

// hdr_curves.hpp's family A constants.
constexpr double kKneeFraction{0.8};
constexpr double kBlendStops{1.0};
constexpr double kMinimumHeadroom{1.0001};
constexpr double kMinimumGamma{0.1};
constexpr double kSmoothingStops{0.12};
constexpr double kDomainLow{-12.0};
constexpr double kDomainHigh{0.0};

// An np.linspace axis.
struct Axis
{
    double low;
    double high;
    int count;
};

// The table's log2 Y axis and the model's EV grid, 0.025 stop a step.
constexpr Axis kTableAxis{kDomainLow, kDomainHigh, static_cast<int>(kHdrGainSamples)};
constexpr Axis kGridAxis{-6.0, 8.0, 561};

using Samples = std::vector<double>;

// SpektraLab's numeric interp, numpy's np.interp.
[[nodiscard]] double Interpolate(double x, const Samples& xs, const Samples& ys) noexcept
{
    if (x <= xs.front()) return ys.front();
    if (x >= xs.back()) return ys.back();
    const auto high =
        static_cast<std::size_t>(std::upper_bound(xs.begin(), xs.end(), x) - xs.begin());
    const auto low = high - 1U;
    const double step = xs[high] - xs[low];
    if (step == 0.0) return ys[low];
    return ys[low] + (x - xs[low]) / step * (ys[high] - ys[low]);
}

// np.gradient: second order inside on a non-uniform axis, first order at the ends.
[[nodiscard]] Samples Gradient(const Samples& values, const Samples& axis)
{
    const auto count = values.size();
    Samples slope(count, 0.0);
    slope.front() = (values[1] - values[0]) / (axis[1] - axis[0]);
    slope.back() =
        (values[count - 1U] - values[count - 2U]) / (axis[count - 1U] - axis[count - 2U]);
    for (std::size_t index = 1; index + 1U < count; ++index)
    {
        const double before = axis[index] - axis[index - 1U];
        const double after = axis[index + 1U] - axis[index];
        slope[index] = -after / (before * (before + after)) * values[index - 1U] +
            (after - before) / (before * after) * values[index] +
            before / (after * (before + after)) * values[index + 1U];
    }
    return slope;
}

// np.linspace with its last sample exact.
[[nodiscard]] Samples Linspace(const Axis& axis)
{
    Samples values(static_cast<std::size_t>(axis.count));
    const double step = (axis.high - axis.low) / static_cast<double>(axis.count - 1);
    for (int index = 0; index < axis.count; ++index)
        values[static_cast<std::size_t>(index)] = static_cast<double>(index) * step + axis.low;
    values.back() = axis.high;
    return values;
}

[[nodiscard]] double Smoothstep(double t) noexcept
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// model.py's Medium: log2 Y over the ramp's own axis, its white and its gamma at mid-grey.
struct Medium
{
    Samples ev;
    Samples log2Y;
    double white{};
    double gamma{};
    double kneeEv{};
    double kneeLog2Y{};
    // M^-1 on the rising part, up to the first brightest sample.
    Samples inverseX;
    Samples inverseY;

    [[nodiscard]] double At(double ev0) const noexcept { return Interpolate(ev0, ev, log2Y); }
    [[nodiscard]] double Inverse(double value) const noexcept
    {
        return Interpolate(value, inverseX, inverseY);
    }
};

// The ramp family A reads: at least three finite samples on a rising axis.
[[nodiscard]] bool IsReadableRamp(std::span<const double> ev, std::span<const double> y) noexcept
{
    if (ev.size() < 3U || y.size() != ev.size()) return false;
    for (std::size_t index = 0; index < ev.size(); ++index)
    {
        if (!std::isfinite(ev[index]) || !std::isfinite(y[index])) return false;
        if (index > 0U && !(ev[index] > ev[index - 1U])) return false;
    }
    return true;
}

[[nodiscard]] bool ReadMedium(
    std::span<const double> rampEv, std::span<const double> rampY, Medium& medium)
{
    if (!IsReadableRamp(rampEv, rampY)) return false;
    medium.ev.assign(rampEv.begin(), rampEv.end());
    medium.log2Y.resize(rampEv.size());
    for (std::size_t index = 0; index < rampEv.size(); ++index)
    {
        const double y = std::max(rampY[index], 1e-7);
        medium.log2Y[index] = std::log2(y);
        medium.white = std::max(medium.white, y);
    }
    medium.gamma = (medium.At(1.0) - medium.At(-1.0)) / 2.0;
    return medium.ev.front() <= 0.0 && medium.gamma >= kMinimumGamma &&
        std::log2(medium.white) < kDomainHigh;
}

// The knee: the first exposure over mid-grey whose slope falls below 0.8 of
// mid-grey's, the crossing interpolated inside its own sample bracket.
[[nodiscard]] bool FindKnee(Medium& medium)
{
    const auto slope = Gradient(medium.log2Y, medium.ev);
    std::size_t knee = 0;
    for (std::size_t index = 0; index < medium.ev.size() && knee == 0U; ++index)
        if (medium.ev[index] > 0.0 && slope[index] < kKneeFraction * medium.gamma) knee = index;
    if (knee == 0U) return false;
    const double e0 = medium.ev[knee - 1U];
    const double e1 = medium.ev[knee];
    const double s0 = slope[knee - 1U];
    const double s1 = slope[knee];
    const double crossing =
        s1 != s0 ? e0 + (kKneeFraction * medium.gamma - s0) / (s1 - s0) * (e1 - e0) : e1;
    medium.kneeEv = std::clamp(crossing, e0, e1);
    medium.kneeLog2Y = medium.At(medium.kneeEv);
    const auto brightest = static_cast<long>(
        std::max_element(medium.log2Y.begin(), medium.log2Y.end()) - medium.log2Y.begin());
    medium.inverseX.assign(medium.log2Y.begin(), medium.log2Y.begin() + brightest + 1);
    medium.inverseY.assign(medium.ev.begin(), medium.ev.begin() + brightest + 1);
    return true;
}

// The expanded medium on the model's EV grid.
struct Expansion
{
    Samples ev;
    Samples log2Y;
};

// family_A: below the knee the medium; above it, blended over one stop into the
// medium's own shoulder moved right by delta and up by log2 H.
[[nodiscard]] Expansion ExpandMedium(const Medium& medium, double log2Headroom, double delta)
{
    Expansion expansion{Linspace(kGridAxis), {}};
    expansion.log2Y.resize(expansion.ev.size());
    for (std::size_t index = 0; index < expansion.ev.size(); ++index)
    {
        const double ev = expansion.ev[index];
        const double t = ev <= medium.kneeEv ? 0.0 : Smoothstep((ev - medium.kneeEv) / kBlendStops);
        expansion.log2Y[index] =
            (1.0 - t) * medium.At(ev) + t * (log2Headroom + medium.At(ev - delta));
    }
    return expansion;
}

// gain_table: the gain by the pixel's own luminance, exactly 0 below the knee.
void ReadGains(const Medium& medium, const Expansion& expansion, const Samples& table,
    HdrGainCurve& curve)
{
    const double whiteLog2Y = std::log2(medium.white);
    for (std::size_t index = 0; index < table.size(); ++index)
    {
        const double ev = medium.Inverse(std::min(table[index], whiteLog2Y - 1e-6));
        curve.log2Gain[index] = table[index] < medium.kneeLog2Y ?
            0.0 : Interpolate(ev, expansion.ev, expansion.log2Y) - table[index];
    }
}

// finish_table: a straight bridge from the last gain under the white to log2 H
// at Y = 1, then clamped and monotone.
[[nodiscard]] bool FinishGains(const Samples& table, const Medium& medium, double log2Headroom,
    HdrGainCurve& curve)
{
    const double whiteLog2Y = std::log2(medium.white);
    const auto above = std::ranges::lower_bound(table, whiteLog2Y);
    if (above == table.begin()) return false;
    const double whiteGain = curve.log2Gain[static_cast<std::size_t>(above - table.begin()) - 1U];
    const double span = std::max(kDomainHigh - whiteLog2Y, 1e-6);
    double running = 0.0;
    for (std::size_t index = 0; index < table.size(); ++index)
    {
        const double bridge =
            whiteGain + (log2Headroom - whiteGain) * (table[index] - whiteLog2Y) / span;
        const double gain = std::clamp(
            table[index] >= whiteLog2Y ? bridge : curve.log2Gain[index], 0.0, log2Headroom);
        running = index != 0U ? std::max(running, gain) : gain;
        curve.log2Gain[index] = running;
    }
    curve.log2Gain.back() = log2Headroom;
    return true;
}

// hdr_derive_tables' Ks: the table smoothed by 0.12 stop in log2 Y, its ends held.
void SmoothTable(HdrGainCurve& curve)
{
    constexpr auto count = static_cast<int>(kHdrGainSamples);
    const double step = (kDomainHigh - kDomainLow) / static_cast<double>(count - 1);
    const double top = std::log2(std::max(curve.headroom, kMinimumHeadroom));
    const double sigma = kSmoothingStops / step;
    const int radius = static_cast<int>(std::ceil(3.0 * sigma));
    const double twoSigmaSquared = 2.0 * std::max(sigma, 1e-6) * std::max(sigma, 1e-6);
    Samples weights(static_cast<std::size_t>(2 * radius + 1));
    double weightSum = 0.0;
    for (int offset = -radius; offset <= radius; ++offset)
    {
        const double weight = std::exp(-static_cast<double>(offset * offset) / twoSigmaSquared);
        weights[static_cast<std::size_t>(offset + radius)] = weight;
        weightSum += weight;
    }
    for (int index = 0; index < count; ++index)
    {
        double sum = 0.0;
        for (int offset = -radius; offset <= radius; ++offset)
            sum += weights[static_cast<std::size_t>(offset + radius)] *
                curve.log2Gain[static_cast<std::size_t>(std::clamp(index + offset, 0, count - 1))];
        curve.smoothed[static_cast<std::size_t>(index)] = std::clamp(sum / weightSum, 0.0, top);
    }
}

}  // namespace

bool BuildHdrGainCurve(std::span<const double> rampEv, std::span<const double> rampY,
    double headroom, HdrGainCurve& curve) noexcept
{
    curve = {};
    if (!(headroom >= kMinimumHeadroom) || !std::isfinite(headroom)) return false;
    try
    {
        Medium medium;
        if (!ReadMedium(rampEv, rampY, medium) || !FindKnee(medium)) return false;
        const double log2Headroom = std::log2(headroom);
        const double delta = medium.kneeEv - medium.Inverse(medium.kneeLog2Y - log2Headroom);
        const auto table = Linspace(kTableAxis);
        ReadGains(medium, ExpandMedium(medium, log2Headroom, delta), table, curve);
        if (!FinishGains(table, medium, log2Headroom, curve))
        {
            curve = {};
            return false;
        }
        curve.headroom = headroom;
        curve.kneeEv = medium.kneeEv;
        curve.kneeLog2Y = medium.kneeLog2Y;
        curve.delta = delta;
        curve.whiteY = medium.white;
        SmoothTable(curve);
        return std::ranges::all_of(
            curve.smoothed, [](double value) { return std::isfinite(value); });
    }
    catch (...)
    {
        curve = {};
        return false;
    }
}

namespace {

// ExpandMedium's curve at each exposure, over the medium's own, in stops.
void ExpandByExposure(const Medium& medium, double log2Headroom, const ExposureGains& gains)
{
    const double delta = medium.kneeEv - medium.Inverse(medium.kneeLog2Y - log2Headroom);
    for (std::size_t index = 0; index < gains.ev.size(); ++index)
    {
        const double ev = gains.ev[index];
        const double t = ev <= medium.kneeEv ? 0.0 : Smoothstep((ev - medium.kneeEv) / kBlendStops);
        gains.log2Gain[index] = t * (log2Headroom + medium.At(ev - delta) - medium.At(ev));
    }
}

// The expanded curve's gains from a ramp; false where it has no knee or a gain is not
// finite.
[[nodiscard]] bool ExpandRamp(std::span<const double> rampEv, std::span<const double> rampY, double log2Headroom,
    const ExposureGains& gains)
{
    Medium medium;
    if (!ReadMedium(rampEv, rampY, medium) || !FindKnee(medium)) return false;
    ExpandByExposure(medium, log2Headroom, gains);
    return std::ranges::all_of(gains.log2Gain, [](double value) { return std::isfinite(value); });
}

}  // namespace

bool BuildHdrExposureGains(std::span<const double> rampEv, std::span<const double> rampY, double headroom,
    const ExposureGains& gains) noexcept
{
    std::ranges::fill(gains.log2Gain, 0.0);
    const bool usable = headroom >= kMinimumHeadroom && std::isfinite(headroom);
    if (!usable || gains.ev.size() != gains.log2Gain.size()) return false;
    bool built{};
    try
    {
        built = ExpandRamp(rampEv, rampY, std::log2(headroom), gains);
    }
    catch (...)
    {
        built = false;
    }
    // A refused or failed curve keeps a gain of 1.
    if (!built) std::ranges::fill(gains.log2Gain, 0.0);
    return built;
}

double HdrGain(const HdrGainCurve& curve, double y) noexcept
{
    const double unit = (std::log2(std::max(y, 1e-30)) - kDomainLow) / (kDomainHigh - kDomainLow);
    const double position = std::clamp(unit, 0.0, 1.0) * static_cast<double>(kHdrGainSamples - 1U);
    const auto low = std::min(static_cast<std::size_t>(position), kHdrGainSamples - 2U);
    const double fraction = position - static_cast<double>(low);
    const auto& table = curve.smoothed;
    return std::exp2(table[low] + fraction * (table[low + 1U] - table[low]));
}

}  // namespace fo4hdr::film
