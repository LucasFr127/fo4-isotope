// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/blend_laplacian.comp.slang, MIT.
// Modification: coarse levels are read with a bilinear Load at the exact 2:1 position of the
// downsample, without boostLocalContrast. See THIRD_PARTY_NOTICES.md for the MIT text.
#include "LocalToneMapping.hlsli"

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
    const float3 laplacians = Fo4HdrFineExposures.Load(int3(id.xy, 0)).rgb -
        Fo4HdrLocalToneMappingUpsample(Fo4HdrCoarseExposures, id.xy).rgb;
    const float3 weights = Fo4HdrFineWeights.Load(int3(id.xy, 0)).rgb;
    Fo4HdrFused[id.xy] = accumulated + dot(laplacians, weights) / (dot(weights, 1.0f) + 0.00001f);
}
