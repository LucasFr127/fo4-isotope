// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShippingPixelShaderTests.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ImageControlChain.hpp"
#include "reference/ImageControlReference.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>

namespace fo4hdr::tests::gpu {
namespace {

[[nodiscard]] HdrSettingsMath SplitToneMath(const SplitToneSettings& split)
{
    HdrSettings settings{};
    settings.splitTone = split;
    return DeriveHdrSettingsMath(settings);
}

// The double model of Split Tone alone: the gains the CPU derives, over widths and Ranges taken
// from the settings themselves.
[[nodiscard]] ImageControlChain SplitToneChain(const SplitToneSettings& split)
{
    const auto math = SplitToneMath(split);
    ImageControlChain chain{};
    chain.splitTonePivot = math.splitTonePivot;
    chain.splitToneSmoothness = split.smoothnessPercent / 50.0 - 1.0;
    chain.splitTonePreserveLuminance = split.preserveLuminance;
    chain.splitToneColorize = split.colorize;
    chain.splitToneShadowGain = math.splitToneShadowGain;
    chain.splitToneMidtoneGain = math.splitToneMidtoneGain;
    chain.splitToneHighlightGain = math.splitToneHighlightGain;
    chain.splitToneReach = {split.tints[0].rangeEv,
        std::max(2.0 * std::exp2(chain.splitToneSmoothness) + split.tints[1].rangeEv, 0.5), split.tints[2].rangeEv};
    chain.splitToneBrightness = math.splitToneBrightness;
    return chain;
}

// Drawn with the fades the CPU derives rather than the model's.
[[nodiscard]] ColorRow RenderSplitTone(const ColorTarget& target,
    const std::array<Float4, kWidth>& pixels, const SplitToneSettings& split)
{
    auto settings = ImageOnlySettings();
    SetImageControlLanes(settings, SplitToneChain(split));
    const auto fades = SplitToneMath(split).splitToneFades;
    settings.splitToneFades = {static_cast<float>(fades[0]), static_cast<float>(fades[1]),
        static_cast<float>(fades[2]), static_cast<float>(fades[3])};
    return RenderColorRow(target, pixels, settings);
}

// A look of only a shadow and a highlight tint, all the first release had, still multiplies by
// their gains mixed by one mask around the pivot, 4 * 2^smoothness stops wide, here 80% for
// about 6.1. Preserve Luminance then gives each color its input's luminance back.
void CheckReleasedLook(const ColorTarget& target, bool preserveLuminance)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.5F, 0.25F, 0.125F, 1}, {0.125F, 0.3125F, 0.1875F, 1}, {0.1875F, 0.1875F, 0.5F, 1},
        {1, 0.75F, 0.625F, 1}, {0.0625F, 0.046875F, 0.03125F, 1}, {4, 3, 2, 1},
        {0.25F, 0.25F, 0.25F, 1}, {0.375F, 0.125F, 0.3125F, 1}}};
    const SplitToneSettings look{.tints = {{{210.0, 80.0}, {}, {40.0, 60.0}}}, .balance = 25.0,
        .smoothnessPercent = 80.0, .preserveLuminance = preserveLuminance};
    const auto chain = SplitToneChain(look);
    const auto row = RenderSplitTone(target, inputs, look);
    const double width = 4.0 * std::exp2(chain.splitToneSmoothness);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto& source = row.source[i];
        const double stops = std::log2(ImageControlLuminance(source) / chain.splitTonePivot);
        const double t = std::clamp(stops / width + 0.5, 0.0, 1.0);
        const double mix = t * t * (3.0 - 2.0 * t);
        NativeGradeRgb expected{};
        for (std::size_t channel = 0; channel < 3; ++channel)
            expected[channel] = source[channel] *
                std::lerp(chain.splitToneShadowGain[channel], chain.splitToneHighlightGain[channel], mix);
        const double keep = preserveLuminance ?
            ImageControlLuminance(source) / ImageControlLuminance(expected) : 1.0;
        for (auto& channel : expected) channel *= keep;
        CheckPixelNear({"released split tone", i}, row.actual[i], expected, 2.0e-5);
    }
}

// Whether the pixel kept its input's luminance.
[[nodiscard]] bool KeepsLuminance(const NativeGradeRgb& source, const NativeGradeRgb& actual)
{
    const double luminance = ImageControlLuminance(source);
    return std::abs(ImageControlLuminance(actual) - luminance) <= 2.0e-5 * luminance;
}

// Three tints at full strength with their Ranges at both ends, the midtones alone, and a
// negative Amount, multiplied, with Preserve Luminance and colorized, match the double model
// with no channel below zero, and so do tints with a brightness, with a strength and without one.
// Without a brightness grays always keep their luminance, and every color does in the
// last two modes. The last pixel can leave FP16's range, where containment costs luminance.
void CheckTints(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.0078125F, 0.00390625F, 0.001953125F, 1}, {0.03125F, 0.0625F, 0.125F, 1},
        {0.1875F, 0.1875F, 0.1875F, 1}, {0.5F, 0.25F, 0.125F, 1}, {0, 0.25F, 1, 1}, {2, 2, 2, 1},
        {12, 6, 2, 1}, {30000, 20000, 65504, 1}}};
    const std::array looks{
        SplitToneSettings{.tints = {{{210.0, 100.0, 4.0}, {120.0, 100.0, 4.0}, {40.0, 100.0, 4.0}}}},
        SplitToneSettings{.tints = {{{210.0, 100.0, -2.0}, {300.0, 100.0, -2.0}, {40.0, 100.0, -2.0}}},
            .smoothnessPercent = 0.0},
        SplitToneSettings{.tints = {{{}, {120.0, 70.0, 1.0}, {}}}},
        SplitToneSettings{.tints = {{{0.0, 80.0, 1.5}, {240.0, 60.0}, {60.0, 90.0, -1.0}}},
            .amountPercent = -60.0, .balance = 40.0, .smoothnessPercent = 100.0},
        SplitToneSettings{.tints = {{{210.0, 40.0, 1.0, 0.75}, {120.0, 0.0, 0.0, -0.5}, {40.0, 70.0, 0.0, 1.0}}}},
        SplitToneSettings{.tints = {{{.brightnessEv = -1.0}, {.brightnessEv = 1.0}, {.brightnessEv = -1.0}}},
            .smoothnessPercent = 0.0}};
    for (auto split : looks)
        for (const int mode : {0, 1, 2})
        {
            split.preserveLuminance = mode == 1;
            split.colorize = mode == 2;
            const auto chain = SplitToneChain(split);
            const auto row = RenderSplitTone(target, inputs, split);
            for (std::size_t i = 0; i < kWidth; ++i)
            {
                const auto& source = row.source[i];
                CheckPixelNear({"split tone tints", i}, row.actual[i],
                    ApplyImageControlChain(source, chain), 5.0e-5);
                const bool gray = source == NativeGradeRgb{source[0], source[0], source[0]};
                const bool brightens = chain.splitToneBrightness != NativeGradeRgb{};
                const bool keeps = !brightens && (mode != 0 || gray);
                if (keeps && i != kWidth - 1) FO4HDR_WARP_CHECK(KeepsLuminance(source, row.actual[i]));
            }
        }
}

// Over two stops around the pivot, where the tints' brightness pulls hardest against each other, a
// brighter gray and a brighter color stay the brighter ones.
void CheckBrightnessRises(const ColorTarget& target)
{
    constexpr std::size_t kSteps{64};
    for (const double direction : {-1.0, 1.0})
        for (const Float4 color : {Float4{1, 1, 1, 1}, Float4{1, 0.25F, 0.0625F, 1}})
        {
            const SplitToneSettings split{.tints = {{{.rangeEv = -1.0, .brightnessEv = direction},
                {.brightnessEv = -direction}, {.rangeEv = -1.0, .brightnessEv = direction}}},
                .smoothnessPercent = 0.0};
            double darker = 0.0;
            for (std::size_t step = 0; step < kSteps; step += kWidth)
            {
                std::array<Float4, kWidth> inputs{};
                for (std::size_t i = 0; i < kWidth; ++i)
                {
                    const auto level = static_cast<float>(
                        0.045 * std::exp2(4.0 * static_cast<double>(step + i) / static_cast<double>(kSteps)));
                    inputs[i] = {color.red * level, color.green * level, color.blue * level, 1.0F};
                }
                for (const auto& pixel : RenderSplitTone(target, inputs, split).actual)
                {
                    FO4HDR_WARP_CHECK(pixel[0] > darker);
                    darker = pixel[0];
                }
            }
        }
}

// Colorize at full strength paints every color at the pivot with the midtone tint alone, a
// saturated red and blue included, where multiplying would leave them red and blue.
void CheckColorizeCovers(const ColorTarget& target)
{
    std::array<Float4, kWidth> inputs{{{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 1},
        {1, 0.5F, 0, 1}, {0, 0.5F, 1, 1}, {0.5F, 0.25F, 1, 1}, {0.25F, 1, 0.5F, 1}}};
    for (auto& pixel : inputs)
    {
        const auto scale = static_cast<float>(0.18 / ImageControlLuminance({pixel.red, pixel.green, pixel.blue}));
        pixel = {pixel.red * scale, pixel.green * scale, pixel.blue * scale, 1};
    }
    const SplitToneSettings look{.tints = {{{}, {40.0, 100.0}, {}}}, .colorize = true};
    const auto chain = SplitToneChain(look);
    const auto row = RenderSplitTone(target, inputs, look);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const double luminance = ImageControlLuminance(row.source[i]);
        const auto& tint = chain.splitToneMidtoneGain;
        CheckPixelNear({"colorize", i}, row.actual[i],
            {luminance * tint[0], luminance * tint[1], luminance * tint[2]}, 2.0e-3);
    }
}

}  // namespace

void VerifySplitTone(const ColorTarget& target)
{
    CheckReleasedLook(target, false);
    CheckReleasedLook(target, true);
    CheckTints(target);
    CheckBrightnessRises(target);
    CheckColorizeCovers(target);
}

}  // namespace fo4hdr::tests::gpu
