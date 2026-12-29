// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass
// Local Tone Mapping's double-precision model: the shaders' exposure fusion, step by step.
// Modification: luminance-only fusion at quarter resolution, a blend depth between whole
// levels with boostLocalContrast's factor raised to a power, the exact inverse of the proxy
// curve, a gain that keeps mid grey and stays within each exposure's reach, log2 coefficients,
// a lift that fades out on bright pixels, and a pull-down that leaves dark ones alone and is
// weighted by an HDR display's headroom; see THIRD_PARTY_NOTICES.md.
#pragma once

#include <array>
#include <span>
#include <vector>

namespace fo4hdr::tests::gpu {

struct LocalToneMappingSize {
    int width = 0;
    int height = 0;
};

struct LocalToneMappingTexel {
    int x = 0;
    int y = 0;
};

struct LocalToneMappingPlane {
    int width = 0;
    int height = 0;
    std::vector<double> values;

    LocalToneMappingPlane() = default;
    explicit LocalToneMappingPlane(LocalToneMappingSize size, double value = 0.0);

    [[nodiscard]] LocalToneMappingSize Size() const { return {width, height}; }
    // Reads clamp to the edge, as the shaders' loads do.
    [[nodiscard]] double At(LocalToneMappingTexel texel) const;
    double &operator[](LocalToneMappingTexel texel);
};

using LocalToneMappingTriple = std::array<LocalToneMappingPlane, 3>;

struct LocalToneMappingInputPixel {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double tag = 1.0;
};

// A scene's pixels, row by row, and the side of a guide block in pixels.
struct LocalToneMappingScene {
    std::span<const LocalToneMappingInputPixel> pixels;
    LocalToneMappingSize size;
    int block = 4;
};

struct LocalToneMappingSettings {
    double shadowExposureEv = 1.7;
    double highlightExposureEv = 1.3;
    // The share of each pull-down that applies: 1 in SDR, less as an HDR display's headroom grows.
    double highlightWeight = 1.0;
    // The stage's middle gray in stops from 0.18: the fusion judges exposures at a proxy
    // exposure that puts it where 0.18 was, while the fades stay where they are.
    double middleGrayEv = 0.0;
    // How far under and over mid grey a region must sit before each exposure opens for it.
    double shadowThresholdEv = 1.0;
    double highlightThresholdEv = 1.25;
    // Regional Contrast: the blend's depth and boostLocalContrast's share (LocalToneMappingBlendDepth).
    double regionalContrastPercent = 0.0;
};

// Where the exposures blend: `levels` below the base, the share of the coarsest level's
// reconstruction at the level above it, whose own blend has the rest, and the exponent on
// boostLocalContrast's factor.
struct LocalToneMappingDepth {
    int levels = 1;
    double share = 1.0;
    double boost = 0.0;
};

// Regional Contrast's depth: 1 + 2 * contrast levels, contrast running from 0 to 1, and the
// boost's exponent the same contrast.
[[nodiscard]] LocalToneMappingDepth LocalToneMappingBlendDepth(double regionalContrastPercent);

struct LocalToneMappingConstants {
    double proxyExposure = 0.75;
    double sigma = 4.0;
    double coefficientEpsilon = 0.1;
    double maxEv = 4.0;
    double darkThreshold = 0.007;
    // The proxy display values over which a lift fades out on bright pixels.
    double brightFadeStart = 0.5;
    double brightFadeEnd = 0.9;
    // The scene luminance from which down no pixel is pulled down.
    double darkestPulled = 0.045;
};

// The proxy exposure the fusion judges a setting's exposures at.
[[nodiscard]] double LocalToneMappingAnchoredExposure(const LocalToneMappingSettings &settings,
                                                      const LocalToneMappingConstants &constants);

// One texel's fit: log2 gain = a * log2(luminance) + b.
struct LocalToneMappingCoefficient {
    double a = 0.0;
    double b = 0.0;
};

struct LocalToneMappingCoefficients {
    LocalToneMappingPlane a;
    LocalToneMappingPlane b;
};

struct LocalToneMappingFrame {
    LocalToneMappingPlane fused;
    LocalToneMappingPlane logGain;
    LocalToneMappingCoefficients coefficients;
};

[[nodiscard]] double LocalToneMappingLuminance(const LocalToneMappingInputPixel &pixel);
[[nodiscard]] bool LocalToneMappingTagged(double tag);

// The fixed SDR proxy: RTX Remix's legacy ACES approximation, then gamma 2.2.
[[nodiscard]] double LocalToneMappingProxy(double sceneValue);
[[nodiscard]] double LocalToneMappingInverseProxy(double displayValue);

// Mean luminance of the exposed scene per guide block, ignoring tagged pixels unless a
// block holds nothing else.
[[nodiscard]] LocalToneMappingPlane LocalToneMappingBase(const LocalToneMappingScene &scene, double exposure);

// Highlight, mid and shadow exposures' display values, and their normalised weights. With a
// highlight reach per base texel, the highlight exposure reaches no further than it.
[[nodiscard]] LocalToneMappingTriple LocalToneMappingExposures(const LocalToneMappingPlane &base,
                                                               const LocalToneMappingSettings &settings,
                                                               const LocalToneMappingConstants &constants,
                                                               const LocalToneMappingPlane *highlightReach = nullptr);
[[nodiscard]] LocalToneMappingTriple LocalToneMappingWeights(const LocalToneMappingTriple &exposures,
                                                             const LocalToneMappingConstants &constants);

// The 4x4 box of RTX Remix's mip kernel, on a half-size grid rounded up.
[[nodiscard]] LocalToneMappingPlane LocalToneMappingDownsample(const LocalToneMappingPlane &plane);

// One texel of a Laplacian level: the coarser fused value upsampled to it, its three
// exposures, theirs upsampled from the coarser level, and their weights.
struct LocalToneMappingLaplacianTexelInputs {
    double accumulated = 0.0;
    std::array<double, 3> lumas{};
    std::array<double, 3> coarser{};
    std::array<double, 3> weights{};
};
// One texel's Laplacian blend: RTX Remix's, with boostLocalContrast's factor, the size of each
// exposure's detail, raised to the power `boost` (0 leaves Remix's default, 1 is its boost).
[[nodiscard]] double LocalToneMappingLaplacianTexel(const LocalToneMappingLaplacianTexelInputs &texel, double boost);
// Exposure fusion: weighted blend at the coarsest level, then Laplacians back to the base,
// the first of them taking the depth's share of the level's own blend.
[[nodiscard]] LocalToneMappingPlane LocalToneMappingFuse(const LocalToneMappingTriple &exposures,
                                                         const LocalToneMappingTriple &weights,
                                                         const LocalToneMappingDepth &depth);

// How far the exposures reach: the settings' own, and the highlight's per texel where given.
struct LocalToneMappingReach
{
    const LocalToneMappingSettings &settings;
    const LocalToneMappingPlane *highlight{};
};

// The fused display value inverted through the proxy, against the base, in stops, less the stops
// a flat area at mid grey moves: a lift the shadow exposure's own, a pull-down both exposures'.
// The rest goes no further than the exposures reach.
[[nodiscard]] LocalToneMappingPlane LocalToneMappingLogGain(const LocalToneMappingPlane &base,
                                                            const LocalToneMappingPlane &fused,
                                                            const LocalToneMappingReach &reach,
                                                            const LocalToneMappingConstants &constants);

// Local linear model logGain = a * log2(base) + b over RTX Remix's 3x3 Gaussian window.
[[nodiscard]] LocalToneMappingCoefficients LocalToneMappingFit(const LocalToneMappingPlane &base,
                                                               const LocalToneMappingPlane &logGain,
                                                               const LocalToneMappingConstants &constants);

// One frame on its own: like RTX Remix, the stage keeps no history.
[[nodiscard]] LocalToneMappingFrame EvaluateLocalToneMapping(const LocalToneMappingPlane &base,
                                                             const LocalToneMappingSettings &settings,
                                                             const LocalToneMappingConstants &constants,
                                                             const LocalToneMappingPlane *highlightReach = nullptr);

// The scalar gain one pixel receives: a lift fades out on bright pixels, a pull-down takes at most
// half the stops a pixel stands over the darkest that is pulled down, and the gain fades toward 1
// near black as RTX Remix fades it.
[[nodiscard]] double LocalToneMappingPixelGain(double pixelLuminance, LocalToneMappingCoefficient coefficient,
                                               const LocalToneMappingConstants &constants);

}  // namespace fo4hdr::tests::gpu
