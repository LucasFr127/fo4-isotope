// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass
// Source oracle for Local Tone Mapping: the per-texel formulas of RTX Remix's local
// tonemapper in double precision, for comparison with the project's own model.
// Modification: Slang shaders restated as C++ functions; resources and dispatch omitted.
// See THIRD_PARTY_NOTICES.md for the retained MIT permission text.
#pragma once

#include <array>

namespace fo4hdr::tests::gpu {

using RemixExposureTriple = std::array<double, 3>;

// src/dxvk/shaders/rtx/pass/tonemap/tonemapping.slangh ACESFilmApproximation, saturated.
[[nodiscard]] double RemixAcesApproximation(double x);

// luminance.comp.slang: one synthetic exposure's display luma for a grey input.
[[nodiscard]] double RemixExposureDisplayLuma(double sceneValue);

// exposure_weight.comp.slang, with sigmaSq = sigma * sigma.
[[nodiscard]] RemixExposureTriple RemixExposureWeights(const RemixExposureTriple &lumas, double sigma,
                                                       double offset);

// blend.comp.slang at the coarsest level.
[[nodiscard]] double RemixBlend(const RemixExposureTriple &lumas, const RemixExposureTriple &weights);

// blend_laplacian.comp.slang without boostLocalContrast.
[[nodiscard]] double RemixLaplacianBlend(double accumulated, const RemixExposureTriple &lumas,
                                         const RemixExposureTriple &coarserLumas,
                                         const RemixExposureTriple &weights);

// blend_laplacian.comp.slang with boostLocalContrast.
[[nodiscard]] double RemixBoostedLaplacianBlend(double accumulated, const RemixExposureTriple &lumas,
                                                const RemixExposureTriple &coarserLumas,
                                                const RemixExposureTriple &weights);

// final_combine.comp.slang's Gaussian weight of a guided-upsampling tap.
[[nodiscard]] double RemixGuidedTapWeight(int dx, int dy);

// final_combine.comp.slang's fade of the multiplier toward 1 below luma 0.007.
[[nodiscard]] double RemixDarkFade(double multiplier, double luminance);

}  // namespace fo4hdr::tests::gpu
