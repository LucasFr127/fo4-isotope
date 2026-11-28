// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ImageControlChain.hpp"
#include "ImageControlReference.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace fo4hdr::tests::gpu {
namespace {

[[nodiscard]] double ChainSmoothStep(double edge0, double edge1, double value)
{
    const double t = std::clamp((value - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// The shaders' FP16 containment of a channel.
void ContainChain(NativeGradeRgb &color)
{
    for (auto &channel : color)
        channel = std::clamp(channel, 0.0, 65504.0);
}

// Color Balance's CDL, with Power continuing on its tangent above 1.
void ApplyChainColorBalance(NativeGradeRgb &color, const ImageControlChain &chain)
{
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        double value = color[channel] * chain.slope[channel] + chain.offset[channel];
        if (chain.power[channel] != 1.0 && value > 0.0)
            value = value > 1.0 ? 1.0 + chain.power[channel] * (value - 1.0)
                                : std::pow(value, chain.power[channel]);
        color[channel] = value;
    }
    ContainChain(color);
}

// The integral of smoothstep(1, 3, t) from 0 to the given stops.
[[nodiscard]] double ChainRangeExtent(double stops)
{
    const double t = std::clamp((stops - 1.0) / 2.0, 0.0, 1.0);
    return 2.0 * (t * t * t - t * t * t * t / 2.0) + std::max(stops - 3.0, 0.0);
}

// The range contrasts' slope blend, then Contrast, as one scale on luminance; one more
// scalar keeps the largest channel within FP16.
void ApplyChainContrast(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double luminance = ImageControlLuminance(color);
    if (!(luminance > 0.0))
        return;
    const double pivot = chain.pivot;
    const bool ranged = chain.shadowContrastSlope != 1.0 || chain.highlightContrastSlope != 1.0;
    const double stops = std::log2(std::max(luminance / pivot, ranged ? 1.0e-24 : 1.0e-12));
    const double shaped = stops + (chain.highlightContrastSlope - 1.0) * ChainRangeExtent(stops) -
                          (chain.shadowContrastSlope - 1.0) * ChainRangeExtent(-stops);
    const double contrasted = pivot * std::exp2(shaped * chain.contrastSlope);
    for (auto &channel : color)
        channel *= contrasted / luminance;
    const double largest = std::max({color[0], color[1], color[2]});
    if (largest > 65504.0)
        for (auto &channel : color)
            channel *= 65504.0 / largest;
    ContainChain(color);
}

// Saturation around luminance, bounded so a boost drives no channel negative.
void ApplyChainSaturation(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double luminance = ImageControlLuminance(color);
    double scale = chain.saturation;
    for (const double channel : color)
        if (scale > 1.0 && channel < luminance)
            scale = std::min(scale, luminance / std::max(luminance - channel, 1.0e-6));
    for (auto &channel : color)
        channel = luminance + (channel - luminance) * scale;
}

void ApplyChainDensity(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double largest = std::max({color[0], color[1], color[2]});
    if (!(largest > 0.0))
        return;
    for (auto &channel : color)
        channel = largest * std::pow(std::max(channel / largest, 0.0), chain.densityExponent);
}

void ApplyChainSplitTone(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double luminance = ImageControlLuminance(color);
    const double stops = std::log2(std::max(luminance / chain.splitTonePivot, 1.0e-6));
    const double halfWidth = 2.0 * std::exp2(chain.splitToneSmoothness);
    const double highlight = ChainSmoothStep(-halfWidth, halfWidth, stops);
    for (std::size_t channel = 0; channel < 3; ++channel)
        color[channel] *= std::lerp(chain.splitToneShadowGain[channel], chain.splitToneHighlightGain[channel],
                                    highlight);
    const double toned = ImageControlLuminance(color);
    if (chain.splitTonePreserveLuminance && toned > 0.0)
        for (auto &channel : color)
            channel *= luminance / toned;
}

// A setting as the shaders' float lane holds it.
[[nodiscard]] double LaneValue(double value)
{
    return static_cast<double>(static_cast<float>(value));
}

}  // namespace

ImageControlChain CombinedImageControlChain()
{
    ImageControlChain chain{};
    chain.slope = {1.25, 1.0, 0.8};
    chain.offset = {0.00390625, 0.0, 0.001953125};
    chain.power = {0.875, 1.125, 1.25};
    chain.pivot = LaneValue(0.18 * std::exp2(0.5));
    chain.shadowContrastSlope = LaneValue(std::exp2(0.4));
    chain.highlightContrastSlope = LaneValue(std::exp2(-0.25));
    chain.contrastSlope = LaneValue(std::exp2(0.2));
    chain.saturation = 1.25;
    chain.densityExponent = 1.5;
    chain.splitTonePivot = LaneValue(0.18 * std::exp2(0.4));
    chain.splitToneSmoothness = 0.5;
    chain.splitTonePreserveLuminance = true;
    chain.splitToneShadowGain = {1.0625, 1.0, 0.875};
    chain.splitToneHighlightGain = {0.9375, 1.0, 1.125};
    return chain;
}

NativeGradeRgb ApplyImageControlChain(NativeGradeRgb color, const ImageControlChain &chain)
{
    ApplyChainColorBalance(color, chain);
    ApplyChainContrast(color, chain);
    ApplyChainDensity(color, chain);
    ApplyChainSaturation(color, chain);
    ApplyChainSplitTone(color, chain);
    ContainChain(color);
    return color;
}

}  // namespace fo4hdr::tests::gpu
