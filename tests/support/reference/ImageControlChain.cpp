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

// Past FP16's largest value, one more scalar brings the largest channel down to it.
void BoundChain(NativeGradeRgb &color)
{
    const double largest = std::max({color[0], color[1], color[2]});
    if (largest > 65504.0)
        for (auto &channel : color)
            channel *= 65504.0 / largest;
    ContainChain(color);
}

// White Balance's matrix, contained on both sides as the shaders contain it.
void ApplyChainWhiteBalance(NativeGradeRgb &color, const ImageControlChain &chain)
{
    BoundChain(color);
    const auto source = color;
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto &row = chain.colorAdaptation[channel];
        color[channel] = row[0] * source[0] + row[1] * source[1] + row[2] * source[2];
    }
    ContainChain(color);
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

[[nodiscard]] bool ChainRanged(const ImageControlChain &chain)
{
    return chain.shadowContrastSlope != 1.0 || chain.highlightContrastSlope != 1.0;
}

// The range contrasts' slope blend, then the given contrast slope, as one scale on
// luminance.
void ApplyChainLuminanceContrast(NativeGradeRgb &color, const ImageControlChain &chain,
                                 double slope)
{
    const double luminance = ImageControlLuminance(color);
    if (!(luminance > 0.0))
        return;
    const double floor = ChainRanged(chain) ? 1.0e-24 : 1.0e-12;
    const double stops = std::log2(std::max(luminance / chain.pivot, floor));
    const double shaped = stops + (chain.highlightContrastSlope - 1.0) * ChainRangeExtent(stops) -
                          (chain.shadowContrastSlope - 1.0) * ChainRangeExtent(-stops);
    const double contrasted = chain.pivot * std::exp2(shaped * slope);
    for (auto &channel : color)
        channel *= contrasted / luminance;
    BoundChain(color);
}

// Contrast on luminance, or per channel: the range contrasts stay on luminance and
// Contrast raises each channel's ratio to the pivot to its slope.
void ApplyChainContrast(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const bool perChannel = chain.contrastPerChannel && chain.contrastSlope != 1.0;
    if (!perChannel || ChainRanged(chain))
        ApplyChainLuminanceContrast(color, chain, perChannel ? 1.0 : chain.contrastSlope);
    if (!perChannel)
        return;
    for (auto &channel : color)
        channel = chain.pivot * std::pow(channel / chain.pivot, chain.contrastSlope);
    BoundChain(color);
}

// Saturation around luminance, with Shadow Saturation fading in as the largest channel
// falls from 0.18 to 0.18 / 16, bounded so a boost drives no channel negative. Film
// Saturation blends a boost toward each channel's share of the largest raised to the scale.
void ApplyChainSaturation(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double luminance = ImageControlLuminance(color);
    const double largest = std::max({color[0], color[1], color[2]});
    const double stops = std::log2(std::max(largest, 1.0e-6));
    const double shadows = 1.0 - ChainSmoothStep(std::log2(0.18 / 16.0), std::log2(0.18), stops);
    const double scale = chain.saturation * (1.0 + (chain.shadowSaturation - 1.0) * shadows);
    const double film = scale > 1.0 && largest > 0.0 ? chain.filmSaturation : 0.0;
    double bounded = scale;
    for (const double channel : color)
        if (scale > 1.0 && channel < luminance)
            bounded = std::min(bounded, luminance / std::max(luminance - channel, 1.0e-6));
    for (auto &channel : color)
    {
        const double deepened = film > 0.0 ? largest * std::pow(channel / largest, scale) : 0.0;
        channel = std::lerp(luminance + (channel - luminance) * bounded, deepened, film);
    }
}

// Density, then with Preserve Luminance the input's luminance back.
void ApplyChainDensity(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double largest = std::max({color[0], color[1], color[2]});
    if (!(largest > 0.0))
        return;
    const double luminance = ImageControlLuminance(color);
    for (auto &channel : color)
        channel = largest * std::pow(std::max(channel / largest, 0.0), chain.densityExponent);
    if (!chain.densityPreserveLuminance)
        return;
    const double deepened = ImageControlLuminance(color);
    for (auto &channel : color)
        channel *= luminance / deepened;
    BoundChain(color);
}

// How much of each Split Tone tint a luminance takes.
struct ChainTints
{
    double shadow{};
    double midtone{};
    double highlight{};
};

[[nodiscard]] ChainTints ChainSplitToneWeights(double luminance, const ImageControlChain &chain)
{
    const double stops = std::log2(std::max(luminance / chain.splitTonePivot, 1.0e-6));
    const double halfWidth = 2.0 * std::exp2(chain.splitToneSmoothness);
    const double shadow = 1.0 - ChainSmoothStep(-halfWidth, halfWidth, stops - chain.splitToneReach[0]);
    const double highlight = ChainSmoothStep(-halfWidth, halfWidth, stops + chain.splitToneReach[2]);
    const double shared = std::max(1.0, shadow + highlight);
    return {shadow / shared, 1.0 - ChainSmoothStep(0.0, chain.splitToneReach[1], std::abs(stops)),
            highlight / shared};
}

// Colorize: a tint of strength s covers s of the color with its hue at the color's luminance,
// the midtones over the other two.
void ColorizeChain(NativeGradeRgb &color, const ImageControlChain &chain, const ChainTints &tints)
{
    const double luminance = ImageControlLuminance(color);
    const double outer = tints.shadow * ImageControlLuminance(chain.splitToneShadowGain) +
                         tints.highlight * ImageControlLuminance(chain.splitToneHighlightGain);
    const double middle = tints.midtone * ImageControlLuminance(chain.splitToneMidtoneGain);
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double tint = tints.shadow * chain.splitToneShadowGain[channel] +
                            tints.highlight * chain.splitToneHighlightGain[channel];
        color[channel] = (1.0 - middle) * ((1.0 - outer) * color[channel] + luminance * tint) +
                         luminance * tints.midtone * chain.splitToneMidtoneGain[channel];
    }
}

// The shadow and highlight gains mixed with 1 by their weights, times the midtone gain, at
// luminance 1; Preserve Luminance then gives the color its own back.
void MultiplyChain(NativeGradeRgb &color, const ImageControlChain &chain, const ChainTints &tints)
{
    const double luminance = ImageControlLuminance(color);
    NativeGradeRgb gain{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        gain[channel] = (1.0 + tints.shadow * (chain.splitToneShadowGain[channel] - 1.0) +
                         tints.highlight * (chain.splitToneHighlightGain[channel] - 1.0)) *
                        std::lerp(1.0, chain.splitToneMidtoneGain[channel], tints.midtone);
    for (std::size_t channel = 0; channel < 3; ++channel)
        color[channel] *= gain[channel] / ImageControlLuminance(gain);
    const double toned = ImageControlLuminance(color);
    if (!chain.splitTonePreserveLuminance || !(toned > 0.0))
        return;
    for (auto &channel : color)
        channel *= luminance / toned;
    BoundChain(color);
}

void ApplyChainSplitTone(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const auto tints = ChainSplitToneWeights(ImageControlLuminance(color), chain);
    if (chain.splitToneColorize)
        ColorizeChain(color, chain, tints);
    else
        MultiplyChain(color, chain, tints);
    if (chain.splitToneBrightness == NativeGradeRgb{})
        return;
    const double added = tints.shadow * chain.splitToneBrightness[0] + tints.midtone * chain.splitToneBrightness[1] +
                         tints.highlight * chain.splitToneBrightness[2];
    for (auto &channel : color)
        channel *= std::exp2(added);
    BoundChain(color);
}

// Neon Colors: above diffuse white a color's Oklab hue turns toward the one it has once each
// channel rolls off from 1 toward 4, at its own lightness and chroma, mixed with the gray of
// its luminance until no channel is below zero; then it dims by up to half a stop.
void ApplyChainNeonColors(NativeGradeRgb &color, const ImageControlChain &chain)
{
    const double largest = std::max({color[0], color[1], color[2]});
    if (!(largest > 0.0))
        return;
    const double saturation = 1.0 - std::min({color[0], color[1], color[2]}) / largest;
    const double band = chain.neonColors * ChainSmoothStep(1.0, 4.0, largest);
    const double greenLead = std::max((color[1] - std::max(color[0], color[2])) / largest, 0.0);
    const double turn = band * ChainSmoothStep(0.3, 0.9, saturation) * (1.0 - greenLead);
    if (turn > 0.0)
    {
        const auto lab = OklabFromBt709(color);
        auto rolled = color;
        for (auto &channel : rolled)
        {
            const double bounded = channel * std::min(1.0, 32.0 / largest);
            channel = bounded < 1.0 ? bounded : 4.0 - 3.0 * std::exp((1.0 - bounded) / 3.0);
        }
        const auto goal = OklabFromBt709(rolled);
        const double chroma = std::hypot(lab[1], lab[2]);
        const double a = std::lerp(lab[1], goal[1], turn);
        const double b = std::lerp(lab[2], goal[2], turn);
        color = Bt709FromOklab({lab[0], a * chroma / std::hypot(a, b), b * chroma / std::hypot(a, b)});
        const double luminance = ImageControlLuminance(color);
        const double smallest = std::min({color[0], color[1], color[2]});
        const double share = smallest < 0.0 ? luminance / (luminance - smallest) : 1.0;
        for (auto &channel : color)
            channel = std::lerp(luminance, channel, share);
    }
    for (auto &channel : color)
        channel = std::max(channel, 0.0) *
                  std::exp2(-0.5 * band * saturation * saturation * largest / (largest + 1.0));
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
    // Close to a warm white's; like that one, it takes saturated colors below zero.
    chain.colorAdaptation = {{{1.0625, 0.25, 0.03125}, {-0.03125, 0.9375, 0.03125}, {-0.015625, -0.0625, 0.625}}};
    chain.slope = {1.25, 1.0, 0.8};
    chain.offset = {0.00390625, 0.0, 0.001953125};
    chain.power = {0.875, 1.125, 1.25};
    chain.pivot = LaneValue(0.18 * std::exp2(0.5));
    chain.shadowContrastSlope = LaneValue(std::exp2(0.4));
    chain.highlightContrastSlope = LaneValue(std::exp2(-0.25));
    chain.contrastSlope = LaneValue(std::exp2(0.2));
    chain.saturation = 1.25;
    chain.shadowSaturation = 1.5;
    chain.filmSaturation = 0.25;
    chain.densityExponent = 1.5;
    chain.splitTonePivot = LaneValue(0.18 * std::exp2(0.4));
    chain.splitToneSmoothness = 0.5;
    chain.splitTonePreserveLuminance = true;
    chain.splitToneShadowGain = {1.0625, 1.0, 0.875};
    chain.splitToneMidtoneGain = {1.125, 1.0, 0.75};
    chain.splitToneHighlightGain = {0.9375, 1.0, 1.125};
    chain.splitToneReach = {0.5, 3.0, 1.25};
    chain.splitToneBrightness = {-0.375, 0.25, -0.5};
    chain.neonColors = 0.75;
    return chain;
}

NativeGradeRgb ApplyImageControlChain(NativeGradeRgb color, const ImageControlChain &chain)
{
    ApplyChainWhiteBalance(color, chain);
    ApplyChainColorBalance(color, chain);
    ApplyChainContrast(color, chain);
    ApplyChainDensity(color, chain);
    ApplyChainSaturation(color, chain);
    ApplyChainSplitTone(color, chain);
    ApplyChainNeonColors(color, chain);
    ContainChain(color);
    return color;
}

}  // namespace fo4hdr::tests::gpu
