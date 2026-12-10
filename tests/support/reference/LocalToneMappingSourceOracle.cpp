// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass
// Modification: Slang shaders restated as C++ functions in double precision.
// See THIRD_PARTY_NOTICES.md for the retained MIT permission text.

#include "LocalToneMappingSourceOracle.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace fo4hdr::tests::gpu {

double RemixAcesApproximation(double x)
{
    constexpr double a = 2.51;
    constexpr double b = 0.03;
    constexpr double c = 2.43;
    constexpr double d = 0.59;
    constexpr double e = 0.14;
    return std::clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

double RemixExposureDisplayLuma(double sceneValue)
{
    // calcBt709Luminance(linearToGamma(ACESFilm(c))) for c = (v, v, v) is the curve itself.
    return std::pow(RemixAcesApproximation(sceneValue), 1.0 / 2.2);
}

RemixExposureTriple RemixExposureWeights(const RemixExposureTriple &lumas, double sigma, double offset)
{
    RemixExposureTriple weights{};
    double sum = 0.0;
    for (std::size_t k = 0; k < weights.size(); ++k) {
        const double difference = lumas[k] - (0.50 + offset);
        weights[k] = std::exp(-0.5 * difference * difference * sigma * sigma);
        sum += weights[k];
    }
    for (auto &weight : weights)
        weight /= sum + 0.00001;
    return weights;
}

double RemixBlend(const RemixExposureTriple &lumas, const RemixExposureTriple &weights)
{
    const double sum = weights[0] + weights[1] + weights[2] + 0.0001;
    return (lumas[0] * weights[0] + lumas[1] * weights[1] + lumas[2] * weights[2]) / sum;
}

double RemixLaplacianBlend(double accumulated, const RemixExposureTriple &lumas,
                           const RemixExposureTriple &coarserLumas, const RemixExposureTriple &weights)
{
    const double sum = weights[0] + weights[1] + weights[2] + 0.00001;
    double laplacian = 0.0;
    for (std::size_t k = 0; k < lumas.size(); ++k)
        laplacian += (lumas[k] - coarserLumas[k]) * weights[k] / sum;
    return accumulated + laplacian;
}

double RemixBoostedLaplacianBlend(double accumulated, const RemixExposureTriple &lumas,
                                  const RemixExposureTriple &coarserLumas, const RemixExposureTriple &weights)
{
    RemixExposureTriple boosted{};
    for (std::size_t k = 0; k < lumas.size(); ++k)
        boosted[k] = weights[k] * (std::abs(lumas[k] - coarserLumas[k]) + 0.00001);
    return RemixLaplacianBlend(accumulated, lumas, coarserLumas, boosted);
}

double RemixGuidedTapWeight(int dx, int dy)
{
    return std::exp(-0.5 * static_cast<double>(dx * dx + dy * dy) / (0.7 * 0.7));
}

double RemixDarkFade(double multiplier, double luminance)
{
    constexpr double lerpToUnityThreshold = 0.007;
    if (luminance > lerpToUnityThreshold)
        return multiplier;
    const double t = (luminance / lerpToUnityThreshold) * (luminance / lerpToUnityThreshold);
    return 1.0 + (multiplier - 1.0) * t;
}

}  // namespace fo4hdr::tests::gpu
