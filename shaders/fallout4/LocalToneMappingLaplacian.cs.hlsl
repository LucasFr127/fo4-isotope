// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/blend_laplacian.comp.slang, MIT.
// Modification: coarse levels are read with a bilinear Load at the exact 2:1 position of the
// downsample, boostLocalContrast's factor is raised to a power, and with
// FO4HDR_LOCAL_TONE_MAPPING_SHARE the result takes a share of the level's own blend. See
// THIRD_PARTY_NOTICES.md for the MIT text.
#include "LocalToneMappingPass.hlsli"

Texture2D<float4> Fo4HdrCoarseFused : register(t0);
Texture2D<float4> Fo4HdrFineExposures : register(t1);
Texture2D<float4> Fo4HdrCoarseExposures : register(t2);
Texture2D<float4> Fo4HdrFineWeights : register(t3);
RWTexture2D<float> Fo4HdrFused : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrFused.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    const float accumulated = Fo4HdrLocalToneMappingUpsample(Fo4HdrCoarseFused, id.xy).x;
    const float3 fine = Fo4HdrFineExposures.Load(int3(id.xy, 0)).rgb;
    const float3 laplacians = fine - Fo4HdrLocalToneMappingUpsample(Fo4HdrCoarseExposures, id.xy).rgb;
    const float3 own = Fo4HdrFineWeights.Load(int3(id.xy, 0)).rgb;
    // boostLocalContrast also weighs each exposure by the size of its detail, so the one that
    // shows a detail most carries it (Mertens et al.'s contrast measure). Regional Contrast
    // raises that factor to its own share: at 0 it is 1 and the blend is Remix's default.
    const float3 weights = own * pow(abs(laplacians) + 0.00001f, Fo4HdrLocalToneMappingContrastBoost);
    float fused = accumulated + dot(laplacians, weights) / (dot(weights, 1.0f) + 0.00001f);
#ifdef FO4HDR_LOCAL_TONE_MAPPING_SHARE
    // The coarsest level of a depth between whole levels: this level's own blend, as the blend
    // pass makes it, moved toward the coarser reconstruction by its share.
    const float blend = dot(fine, own) / (dot(own, 1.0f) + 0.0001f);
    fused = lerp(blend, fused, Fo4HdrLocalToneMappingRegionalShare);
#endif
    Fo4HdrFused[id.xy] = fused;
}
