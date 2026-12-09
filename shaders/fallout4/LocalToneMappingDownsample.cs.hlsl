// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/image_utils/generate_mipmap.comp.slang, MIT.
// Modification: the 4x4 box that Remix's four bilinear taps produce, read with Load from
// clamped texels onto a half-size grid rounded up, for exposures and weights together.
// See THIRD_PARTY_NOTICES.md for the retained MIT permission text.
Texture2D<float4> Fo4HdrFineExposures : register(t0);
Texture2D<float4> Fo4HdrFineWeights : register(t1);
RWTexture2D<float4> Fo4HdrExposures : register(u0);
RWTexture2D<float4> Fo4HdrWeights : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height, fineWidth, fineHeight;
    Fo4HdrExposures.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    Fo4HdrFineExposures.GetDimensions(fineWidth, fineHeight);
    const int2 maximum = int2(fineWidth, fineHeight) - 1;
    float4 exposures = 0.0f;
    float4 weights = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 2; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 2; ++dx)
        {
            const int3 texel = int3(clamp(int2(id.xy) * 2 + int2(dx, dy), 0, maximum), 0);
            exposures += Fo4HdrFineExposures.Load(texel);
            weights += Fo4HdrFineWeights.Load(texel);
        }
    }
    Fo4HdrExposures[id.xy] = exposures / 16.0f;
    Fo4HdrWeights[id.xy] = weights / 16.0f;
}
