// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SplitTone.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace fo4hdr {
namespace {

using Tints = std::array<SplitToneTintSettings, kSplitToneTintCount>;

// The tints as Amount applies them. Below 0 the shadows and the highlights trade hue, strength and
// brightness, while each Range stays with its tone.
[[nodiscard]] Tints AppliedTints(const SplitToneSettings& split) noexcept
{
    auto tints = split.tints;
    if (split.amountPercent < 0.0)
    {
        std::swap(tints[0], tints[2]);
        std::swap(tints[0].rangeEv, tints[2].rangeEv);
    }
    const double amount = std::abs(split.amountPercent) / 100.0;
    for (auto& tint : tints)
    {
        tint.strengthPercent *= amount;
        tint.brightnessEv *= amount;
    }
    return tints;
}

// HdrSettingsMath's splitToneFades for these tints.
[[nodiscard]] std::array<double, 4> TintFades(const Tints& tints, double smoothnessPercent) noexcept
{
    // The midtone tint covers half the crossover to each side, and never less than half a
    // stop, where it would draw an outline instead of a tone.
    constexpr double minimumMidtoneReach{0.5};
    const auto crossover = 4.0 * std::exp2(smoothnessPercent / 50.0 - 1.0);
    return {0.5 + tints[0].rangeEv / crossover,
        1.0 / std::max(crossover / 2.0 + tints[1].rangeEv, minimumMidtoneReach),
        0.5 + tints[2].rangeEv / crossover, 1.0 / crossover};
}

// The stops that the tints add to a gray this many stops from the pivot, by the shader's weights.
[[nodiscard]] double AddedStops(const Tints& tints, const std::array<double, 4>& fades, double stops) noexcept
{
    const auto smoothstep = [](double share) {
        const auto t = std::clamp(share, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    const double shadows = smoothstep(fades[0] - stops * fades[3]);
    const double midtones = smoothstep(1.0 - std::abs(stops) * fades[1]);
    const double highlights = smoothstep(fades[2] + stops * fades[3]);
    return (shadows * tints[0].brightnessEv + highlights * tints[2].brightnessEv) / std::max(1.0, shadows + highlights) +
        midtones * tints[1].brightnessEv;
}

[[nodiscard]] double BrightnessShare(const Tints& tints, const std::array<double, 4>& fades) noexcept
{
    if (std::ranges::all_of(tints, [](const auto& tint) { return tint.brightnessEv == 0.0; })) return 1.0;
    // No weight changes further than half the widest crossover and the longest Range from the pivot.
    constexpr double reach{4.0 + kMaximumSplitToneRangeEv};
    constexpr double step{1.0 / 64.0};
    // A tenth of the contrast stays where the brightness takes most of it.
    constexpr double steepestFall{0.9};
    double fall{};
    double before = AddedStops(tints, fades, -reach);
    for (double stops = -reach + step; stops <= reach; stops += step)
    {
        const double after = AddedStops(tints, fades, stops);
        fall = std::max(fall, (before - after) / step);
        before = after;
    }
    return fall > steepestFall ? steepestFall / fall : 1.0;
}

[[nodiscard]] std::array<double, 3> TintGain(const SplitToneTintSettings& tint, bool colorize) noexcept
{
    if (!colorize) return SplitToneGain(tint.hueDegrees, tint.strengthPercent);
    auto gain = SplitToneGain(tint.hueDegrees, 100.0);
    for (auto& channel : gain) channel *= tint.strengthPercent / 100.0;
    return gain;
}

}  // namespace

bool SplitToneNeutral(const SplitToneSettings& split) noexcept
{
    return split.amountPercent == 0.0 || std::ranges::all_of(split.tints, [](const SplitToneTintSettings& tint) {
        return tint.strengthPercent == 0.0 && tint.brightnessEv == 0.0;
    });
}

void DeriveSplitTone(const SplitToneSettings& split, HdrSettingsMath& result) noexcept
{
    const auto tints = AppliedTints(split);
    result.splitTonePivot = 0.18 * std::exp2(2.0 * split.balance / 100.0);
    result.splitTonePreserveLuminance = split.preserveLuminance;
    result.splitToneFades = TintFades(tints, split.smoothnessPercent);
    // Colorize without a tint would hold gains of 0, which are not the neutral ones.
    if (SplitToneNeutral(split)) return;
    const double share = BrightnessShare(tints, result.splitToneFades);
    std::ranges::transform(tints, result.splitToneBrightness.begin(),
        [share](const SplitToneTintSettings& tint) { return tint.brightnessEv * share; });
    result.splitToneColorize = split.colorize;
    result.splitToneShadowGain = TintGain(tints[0], split.colorize);
    result.splitToneMidtoneGain = TintGain(tints[1], split.colorize);
    result.splitToneHighlightGain = TintGain(tints[2], split.colorize);
}

double SplitToneBrightnessShare(const SplitToneSettings& split) noexcept
{
    const auto tints = AppliedTints(split);
    return BrightnessShare(tints, TintFades(tints, split.smoothnessPercent));
}

}  // namespace fo4hdr
