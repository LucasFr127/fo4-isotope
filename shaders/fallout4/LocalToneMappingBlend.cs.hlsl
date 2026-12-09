// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/blend.comp.slang, MIT.
// Modification: bounds-checked; writes one channel.
// See THIRD_PARTY_NOTICES.md for the retained MIT permission text.
Texture2D<float4> Fo4HdrExposures : register(t0);
Texture2D<float4> Fo4HdrWeights : register(t1);
RWTexture2D<float> Fo4HdrFused : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrFused.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    const float3 exposures = Fo4HdrExposures.Load(int3(id.xy, 0)).rgb;
    const float3 weights = Fo4HdrWeights.Load(int3(id.xy, 0)).rgb;
    Fo4HdrFused[id.xy] = dot(exposures, weights) / (dot(weights, 1.0f) + 0.0001f);
}
