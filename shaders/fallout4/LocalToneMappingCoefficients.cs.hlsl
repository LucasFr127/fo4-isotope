// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/final_combine.comp.slang, MIT.
// Modification: the guided upsampling's local linear model is fitted once per base
// texel, in log2 of the scene luminance, with a larger epsilon that keeps detail; the tone map
// interpolates (a, b), He's fast guided filter. Coefficients past a base smaller than them
// repeat its edge. See THIRD_PARTY_NOTICES.md for the MIT text.
#include "LocalToneMapping.hlsli"

Texture2D<float4> Fo4HdrLogGain : register(t0);
Texture2D<float4> Fo4HdrBaseLuminance : register(t1);
RWTexture2D<float2> Fo4HdrCoefficients : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrCoefficients.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    uint baseWidth, baseHeight;
    Fo4HdrBaseLuminance.GetDimensions(baseWidth, baseHeight);
    const int2 maximum = int2(baseWidth, baseHeight) - 1;
    // A texel past the base takes the fit of the base's edge texel.
    const int2 centre = min(int2(id.xy), maximum);
    float weightSum = 0.0f;
    float meanGuide = 0.0f;
    float meanGain = 0.0f;
    float meanGuideSquare = 0.0f;
    float meanCross = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int3 texel = int3(clamp(centre + int2(dx, dy), 0, maximum), 0);
            const float weight = exp(-0.5f * float(dx * dx + dy * dy) / (0.7f * 0.7f));
            const float guide = log2(max(Fo4HdrBaseLuminance.Load(texel).x, Fo4HdrLocalToneMappingLogFloor));
            const float gain = Fo4HdrLogGain.Load(texel).x;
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
    const float variance = max(meanGuideSquare - meanGuide * meanGuide, 0.0f);
    const float slope = (meanCross - meanGuide * meanGain) / (variance + Fo4HdrLocalToneMappingCoefficientEpsilon);
    const float offset = meanGain - slope * meanGuide;
    const bool finite = Fo4HdrLocalToneMappingFinite(slope) && Fo4HdrLocalToneMappingFinite(offset);
    Fo4HdrCoefficients[id.xy] = finite ? float2(slope, offset) : 0.0f;
}
