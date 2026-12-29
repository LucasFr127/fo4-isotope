// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass
// Modification: see LocalToneMappingReference.hpp and THIRD_PARTY_NOTICES.md.

#include "LocalToneMappingReference.hpp"
#include "LocalToneMappingSourceOracle.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace fo4hdr::tests::gpu {
namespace {

constexpr double kLogFloor = 5.9604644775390625e-08;  // 2^-24

double Log2Floored(double value)
{
    return std::log2(std::max(value, kLogFloor));
}

// HLSL's smoothstep.
double Smoothstep(double edge0, double edge1, double value)
{
    const double t = std::clamp((value - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

std::size_t Index(LocalToneMappingSize size, LocalToneMappingTexel texel)
{
    return static_cast<std::size_t>(texel.y) * static_cast<std::size_t>(size.width) +
           static_cast<std::size_t>(texel.x);
}

// Bilinear read of the next coarser level at a fine texel: coarse texel i averages fine
// texels 2i-1..2i+2, so its centre sits at fine index 2i + 0.5.
double Upsample(const LocalToneMappingPlane &coarse, LocalToneMappingTexel fine)
{
    const double cx = 0.5 * fine.x - 0.25;
    const double cy = 0.5 * fine.y - 0.25;
    const int x0 = static_cast<int>(std::floor(cx));
    const int y0 = static_cast<int>(std::floor(cy));
    const double tx = cx - x0;
    const double ty = cy - y0;
    const double top = coarse.At({x0, y0}) + (coarse.At({x0 + 1, y0}) - coarse.At({x0, y0})) * tx;
    const double bottom = coarse.At({x0, y0 + 1}) + (coarse.At({x0 + 1, y0 + 1}) - coarse.At({x0, y0 + 1})) * tx;
    return top + (bottom - top) * ty;
}

RemixExposureTriple TexelTriple(const LocalToneMappingTriple &planes, LocalToneMappingTexel texel)
{
    return {planes[0].At(texel), planes[1].At(texel), planes[2].At(texel)};
}

// How far a texel's highlight exposure reaches: as the setting, and no further than its own reach.
double HighlightEv(const LocalToneMappingSettings &settings, const LocalToneMappingPlane *reach, std::size_t texel)
{
    return reach != nullptr ? std::min(settings.highlightExposureEv, reach->values[texel])
                            : settings.highlightExposureEv;
}

// The three exposures' display values of one proxy input.
RemixExposureTriple Exposures(double proxyValue, double highlightEv, double shadowEv)
{
    return {LocalToneMappingProxy(proxyValue * std::exp2(-highlightEv)), LocalToneMappingProxy(proxyValue),
            LocalToneMappingProxy(proxyValue * std::exp2(shadowEv))};
}

// The stops the exposures move a flat area at mid grey, which the anchored exposure puts where
// the proxy exposure puts 0.18.
double MidGreyStops(double highlightEv, double shadowEv, const LocalToneMappingConstants &constants)
{
    const double grey = constants.proxyExposure * 0.18;
    const RemixExposureTriple lumas = Exposures(grey, highlightEv, shadowEv);
    const double fused = RemixBlend(lumas, RemixExposureWeights(lumas, constants.sigma, 0.0));
    return std::log2(LocalToneMappingInverseProxy(fused) / grey);
}

LocalToneMappingTriple Downsample(const LocalToneMappingTriple &planes)
{
    return {LocalToneMappingDownsample(planes[0]), LocalToneMappingDownsample(planes[1]),
            LocalToneMappingDownsample(planes[2])};
}

// One 4x4 block's luminance sums: the pixels the tone map exposes and the tagged ones it
// leaves unexposed, without non-finite pixels and with negative ones as black.
struct BlockSums {
    double exposed = 0.0;
    int exposedCount = 0;
    double tagged = 0.0;
    int taggedCount = 0;
};

BlockSums SumBlock(const LocalToneMappingScene &scene, LocalToneMappingTexel block)
{
    BlockSums sums;
    const int right = std::min(scene.block * (block.x + 1), scene.size.width);
    const int bottom = std::min(scene.block * (block.y + 1), scene.size.height);
    for (int y = scene.block * block.y; y < bottom; ++y) {
        for (int x = scene.block * block.x; x < right; ++x) {
            const auto &pixel = scene.pixels[Index(scene.size, {x, y})];
            const double luminance = LocalToneMappingLuminance(pixel);
            if (!std::isfinite(luminance))
                continue;
            if (LocalToneMappingTagged(pixel.tag)) {
                sums.tagged += std::max(luminance, 0.0);
                ++sums.taggedCount;
                continue;
            }
            sums.exposed += std::max(luminance, 0.0);
            ++sums.exposedCount;
        }
    }
    return sums;
}

// The exposed pixels' mean times the exposure; a block of tagged pixels alone reads at
// their own mean rather than as black.
double BlockGuide(const BlockSums &sums, double exposure)
{
    if (sums.exposedCount > 0)
        return sums.exposed / sums.exposedCount * exposure;
    return sums.taggedCount > 0 ? sums.tagged / sums.taggedCount : 0.0;
}

// The 4x4 box around a coarse texel's two fine texels in each direction.
double BoxAverage(const LocalToneMappingPlane &plane, LocalToneMappingTexel coarse)
{
    double sum = 0.0;
    for (int dy = -1; dy <= 2; ++dy)
        for (int dx = -1; dx <= 2; ++dx)
            sum += plane.At({2 * coarse.x + dx, 2 * coarse.y + dy});
    return sum / 16.0;
}

// The weighted blend at the coarsest level.
LocalToneMappingPlane BlendCoarsest(const LocalToneMappingTriple &exposures, const LocalToneMappingTriple &weights)
{
    LocalToneMappingPlane fused(exposures[0].Size());
    for (int y = 0; y < fused.height; ++y)
        for (int x = 0; x < fused.width; ++x)
            fused[{x, y}] = RemixBlend(TexelTriple(exposures, {x, y}), TexelTriple(weights, {x, y}));
    return fused;
}

// A Laplacian level's exposures, the next coarser level's, and its own weights.
struct PyramidLevel {
    const LocalToneMappingTriple &fine;
    const LocalToneMappingTriple &coarse;
    const LocalToneMappingTriple &fineWeights;
};

// One level of Laplacian accumulation: the coarser fused value, upsampled, plus the fine
// level's detail blended by its weights, each times the size of its detail to the power
// `boost` (boostLocalContrast at 1).
LocalToneMappingPlane AccumulateLevel(const LocalToneMappingPlane &fused, const PyramidLevel &level, double boost)
{
    const auto &[fine, coarse, fineWeights] = level;
    LocalToneMappingPlane accumulated(fine[0].Size());
    for (int y = 0; y < accumulated.height; ++y) {
        for (int x = 0; x < accumulated.width; ++x) {
            const LocalToneMappingTexel texel{x, y};
            const RemixExposureTriple coarser = {Upsample(coarse[0], texel), Upsample(coarse[1], texel),
                                                 Upsample(coarse[2], texel)};
            accumulated[texel] = LocalToneMappingLaplacianTexel(
                {Upsample(fused, texel), TexelTriple(fine, texel), coarser, TexelTriple(fineWeights, texel)}, boost);
        }
    }
    return accumulated;
}

// One texel's regularised linear fit of the gain against the log2 guide.
LocalToneMappingCoefficient FitTexel(const LocalToneMappingPlane &base, const LocalToneMappingPlane &logGain,
                                     LocalToneMappingTexel texel, const LocalToneMappingConstants &constants)
{
    double weightSum = 0.0;
    double meanGuide = 0.0;
    double meanGain = 0.0;
    double meanGuideSquare = 0.0;
    double meanCross = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const LocalToneMappingTexel tap{texel.x + dx, texel.y + dy};
            const double weight = RemixGuidedTapWeight(dx, dy);
            const double guide = Log2Floored(base.At(tap));
            const double gain = logGain.At(tap);
            weightSum += weight;
            meanGuide += weight * guide;
            meanGain += weight * gain;
            meanGuideSquare += weight * guide * guide;
            meanCross += weight * guide * gain;
        }
    }
    meanGuide /= weightSum;
    meanGain /= weightSum;
    meanGuideSquare /= weightSum;
    meanCross /= weightSum;
    const double variance = std::max(meanGuideSquare - meanGuide * meanGuide, 0.0);
    const double slope = (meanCross - meanGuide * meanGain) / (variance + constants.coefficientEpsilon);
    return {slope, meanGain - slope * meanGuide};
}

}  // namespace

LocalToneMappingPlane::LocalToneMappingPlane(LocalToneMappingSize size, double value)
    : width(size.width), height(size.height),
      values(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height), value)
{
}

double LocalToneMappingPlane::At(LocalToneMappingTexel texel) const
{
    return values[Index(Size(), {std::clamp(texel.x, 0, width - 1), std::clamp(texel.y, 0, height - 1)})];
}

double &LocalToneMappingPlane::operator[](LocalToneMappingTexel texel)
{
    return values[Index(Size(), texel)];
}

double LocalToneMappingLuminance(const LocalToneMappingInputPixel &pixel)
{
    return pixel.r * 0.2126 + pixel.g * 0.7152 + pixel.b * 0.0722;
}

bool LocalToneMappingTagged(double tag)
{
    return std::abs(tag * 255.0 - 4.0) < 0.25;
}

double LocalToneMappingProxy(double sceneValue)
{
    return RemixExposureDisplayLuma(std::max(sceneValue, 0.0));
}

double LocalToneMappingInverseProxy(double displayValue)
{
    // Positive root of (2.51 - 2.43v)x^2 + (0.03 - 0.59v)x - 0.14v = 0 for v = y^2.2, taken
    // in the form that does not cancel near black.
    const double v = std::pow(std::clamp(displayValue, 0.0, 1.0), 2.2);
    const double a = 2.51 - 2.43 * v;
    const double b = 0.03 - 0.59 * v;
    const double root = std::sqrt(std::max(b * b + 0.56 * v * a, 0.0));
    if (b >= 0.0)
        return root + b > 0.0 ? 0.28 * v / (root + b) : 0.0;
    return (root - b) / (2.0 * a);
}

LocalToneMappingPlane LocalToneMappingBase(const LocalToneMappingScene &scene, double exposure)
{
    LocalToneMappingPlane base(
        {(scene.size.width + scene.block - 1) / scene.block, (scene.size.height + scene.block - 1) / scene.block});
    for (int y = 0; y < base.height; ++y)
        for (int x = 0; x < base.width; ++x)
            base[{x, y}] = BlockGuide(SumBlock(scene, {x, y}), exposure);
    return base;
}

LocalToneMappingTriple LocalToneMappingExposures(const LocalToneMappingPlane &base,
                                                 const LocalToneMappingSettings &settings,
                                                 const LocalToneMappingConstants &constants,
                                                 const LocalToneMappingPlane *highlightReach)
{
    LocalToneMappingTriple exposures;
    for (auto &plane : exposures)
        plane = LocalToneMappingPlane(base.Size());
    const double exposure = LocalToneMappingAnchoredExposure(settings, constants);
    for (std::size_t i = 0; i < base.values.size(); ++i) {
        const RemixExposureTriple lumas = Exposures(base.values[i] * exposure, HighlightEv(settings, highlightReach, i),
                                                    settings.shadowExposureEv);
        for (std::size_t k = 0; k < exposures.size(); ++k)
            exposures[k].values[i] = lumas[k];
    }
    return exposures;
}

LocalToneMappingTriple LocalToneMappingWeights(const LocalToneMappingTriple &exposures,
                                               const LocalToneMappingConstants &constants)
{
    LocalToneMappingTriple weights;
    for (auto &plane : weights)
        plane = LocalToneMappingPlane(exposures[0].Size());
    for (std::size_t i = 0; i < exposures[0].values.size(); ++i) {
        const RemixExposureTriple lumas = {exposures[0].values[i], exposures[1].values[i],
                                           exposures[2].values[i]};
        const RemixExposureTriple texel = RemixExposureWeights(lumas, constants.sigma, 0.0);
        for (std::size_t k = 0; k < weights.size(); ++k)
            weights[k].values[i] = texel[k];
    }
    return weights;
}

LocalToneMappingPlane LocalToneMappingDownsample(const LocalToneMappingPlane &plane)
{
    LocalToneMappingPlane coarse({(plane.width + 1) / 2, (plane.height + 1) / 2});
    for (int y = 0; y < coarse.height; ++y)
        for (int x = 0; x < coarse.width; ++x)
            coarse[{x, y}] = BoxAverage(plane, {x, y});
    return coarse;
}


double LocalToneMappingLaplacianTexel(const LocalToneMappingLaplacianTexelInputs &texel, double boost)
{
    auto weights = texel.weights;
    for (std::size_t k = 0; k < weights.size(); ++k)
        weights[k] *= std::pow(std::abs(texel.lumas[k] - texel.coarser[k]) + 0.00001, boost);
    return RemixLaplacianBlend(texel.accumulated, texel.lumas, texel.coarser, weights);
}

LocalToneMappingDepth LocalToneMappingBlendDepth(double regionalContrastPercent)
{
    const double contrast = std::clamp(regionalContrastPercent / 100.0, 0.0, 1.0);
    const double depth = 1.0 + 2.0 * contrast;
    const int levels = static_cast<int>(std::ceil(depth));
    return {levels, depth - (levels - 1), contrast};
}

LocalToneMappingPlane LocalToneMappingFuse(const LocalToneMappingTriple &exposures,
                                           const LocalToneMappingTriple &weights,
                                           const LocalToneMappingDepth &depth)
{
    std::vector<LocalToneMappingTriple> exposurePyramid = {exposures};
    std::vector<LocalToneMappingTriple> weightPyramid = {weights};
    for (int level = 1; level <= depth.levels; ++level) {
        exposurePyramid.push_back(Downsample(exposurePyramid.back()));
        weightPyramid.push_back(Downsample(weightPyramid.back()));
    }
    LocalToneMappingPlane fused = BlendCoarsest(exposurePyramid.back(), weightPyramid.back());
    for (auto level = static_cast<std::size_t>(depth.levels); level > 0; --level) {
        LocalToneMappingPlane rebuilt = AccumulateLevel(
            fused, {exposurePyramid[level - 1], exposurePyramid[level], weightPyramid[level - 1]}, depth.boost);
        if (level == static_cast<std::size_t>(depth.levels) && depth.share < 1.0) {
            // The level's own blend, moved toward the coarser reconstruction by the share.
            const LocalToneMappingPlane own = BlendCoarsest(exposurePyramid[level - 1], weightPyramid[level - 1]);
            for (std::size_t i = 0; i < rebuilt.values.size(); ++i)
                rebuilt.values[i] = own.values[i] + depth.share * (rebuilt.values[i] - own.values[i]);
        }
        fused = std::move(rebuilt);
    }
    return fused;
}

LocalToneMappingPlane LocalToneMappingLogGain(const LocalToneMappingPlane &base, const LocalToneMappingPlane &fused,
                                              const LocalToneMappingReach &reach,
                                              const LocalToneMappingConstants &constants)
{
    const LocalToneMappingSettings &settings = reach.settings;
    LocalToneMappingPlane logGain(base.Size());
    const double exposure = LocalToneMappingAnchoredExposure(settings, constants);
    for (std::size_t i = 0; i < logGain.values.size(); ++i) {
        const double target = LocalToneMappingInverseProxy(fused.values[i]) / exposure;
        const double highlightEv = HighlightEv(settings, reach.highlight, i);
        const double moved = Log2Floored(target) - Log2Floored(base.values[i]);
        // As HLSL's clamp, which takes bounds that rounding has crossed.
        const double shift =
            std::min(std::max(moved, MidGreyStops(highlightEv, settings.shadowExposureEv, constants)),
                     MidGreyStops(0.0, settings.shadowExposureEv, constants));
        const double stops = std::clamp(moved - shift, -highlightEv, settings.shadowExposureEv);
        const double share = stops < 0.0 ? settings.highlightWeight : 1.0;
        logGain.values[i] = std::clamp(share * stops, -constants.maxEv, constants.maxEv);
    }
    return logGain;
}

LocalToneMappingCoefficients LocalToneMappingFit(const LocalToneMappingPlane &base,
                                                 const LocalToneMappingPlane &logGain,
                                                 const LocalToneMappingConstants &constants)
{
    LocalToneMappingCoefficients coefficients{LocalToneMappingPlane(base.Size()), LocalToneMappingPlane(base.Size())};
    for (int y = 0; y < base.height; ++y) {
        for (int x = 0; x < base.width; ++x) {
            const auto fit = FitTexel(base, logGain, {x, y}, constants);
            coefficients.a[{x, y}] = fit.a;
            coefficients.b[{x, y}] = fit.b;
        }
    }
    return coefficients;
}

double LocalToneMappingAnchoredExposure(const LocalToneMappingSettings &settings,
                                        const LocalToneMappingConstants &constants)
{
    return constants.proxyExposure * std::exp2(-settings.middleGrayEv);
}

LocalToneMappingFrame EvaluateLocalToneMapping(const LocalToneMappingPlane &base,
                                               const LocalToneMappingSettings &settings,
                                               const LocalToneMappingConstants &constants,
                                               const LocalToneMappingPlane *highlightReach)
{
    LocalToneMappingFrame frame;
    const LocalToneMappingTriple exposures = LocalToneMappingExposures(base, settings, constants, highlightReach);
    frame.fused = LocalToneMappingFuse(exposures, LocalToneMappingWeights(exposures, constants),
                                       LocalToneMappingBlendDepth(settings.regionalContrastPercent));
    frame.logGain = LocalToneMappingLogGain(base, frame.fused, {settings, highlightReach}, constants);
    frame.coefficients = LocalToneMappingFit(base, frame.logGain, constants);
    return frame;
}

double LocalToneMappingPixelGain(double pixelLuminance, LocalToneMappingCoefficient coefficient,
                                 const LocalToneMappingConstants &constants)
{
    if (coefficient.a == 0.0 && coefficient.b == 0.0)
        return 1.0;
    const double luminance = std::max(pixelLuminance, kLogFloor);
    const double display = LocalToneMappingProxy(luminance * constants.proxyExposure);
    double stops =
        std::clamp(coefficient.a * std::log2(luminance) + coefficient.b, -constants.maxEv, constants.maxEv);
    if (stops > 0.0)
        stops *= 1.0 - Smoothstep(constants.brightFadeStart, constants.brightFadeEnd, display);
    stops = std::max(stops, -0.5 * std::max(std::log2(luminance / constants.darkestPulled), 0.0));
    return RemixDarkFade(std::exp2(stops), display);
}

}  // namespace fo4hdr::tests::gpu
