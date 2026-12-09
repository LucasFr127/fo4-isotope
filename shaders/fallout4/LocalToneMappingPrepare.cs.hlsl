// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/luminance.comp.slang
// and exposure_weight.comp.slang, MIT.
// Modification: one pass takes the quarter-resolution mean luminance of the game's exposed
// scene, skipping pixels the tone map leaves unexposed unless a block holds nothing else,
// and makes the three exposures and their weights from it. See THIRD_PARTY_NOTICES.md for
// the retained MIT permission text.
#include "LocalToneMappingPass.hlsli"

Texture2D<float4> Fo4HdrScene : register(t0);
Texture2D<float4> Fo4HdrMeasuredExposure : register(t1);
Texture2D<float4> Fo4HdrSceneTag : register(t2);
RWTexture2D<float> Fo4HdrBaseLuminance : register(u0);
RWTexture2D<float4> Fo4HdrExposures : register(u1);
RWTexture2D<float4> Fo4HdrWeights : register(u2);

cbuffer Fo4HdrGameExposureConstants : register(b2)
{
    float4 Fo4HdrUnusedGameConstants;
    float4 Fo4HdrExposureBounds;
}

// The tone map's bounded exposure, or 0 when the game's inputs are not usable.
float GameExposure()
{
    const float measured = Fo4HdrMeasuredExposure.Load(int3(0, 0, 0)).x;
    const float exposure = clamp(Fo4HdrExposureBounds.z / (0.00100000005f + measured),
        Fo4HdrExposureBounds.y, Fo4HdrExposureBounds.x) * Fo4HdrLocalToneMappingSceneExposure;
    return Fo4HdrLocalToneMappingFinite(exposure) && exposure > 0.0f ? exposure : 0.0f;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint baseWidth, baseHeight;
    Fo4HdrBaseLuminance.GetDimensions(baseWidth, baseHeight);
    if (id.x >= baseWidth || id.y >= baseHeight)
        return;
    uint width, height, tagWidth, tagHeight;
    Fo4HdrScene.GetDimensions(width, height);
    Fo4HdrSceneTag.GetDimensions(tagWidth, tagHeight);

    float sum = 0.0f;
    float taggedSum = 0.0f;
    uint count = 0u;
    uint taggedCount = 0u;
    [unroll]
    for (uint dy = 0u; dy < 4u; ++dy)
    {
        [unroll]
        for (uint dx = 0u; dx < 4u; ++dx)
        {
            const uint2 pixel = id.xy * 4u + uint2(dx, dy);
            if (pixel.x >= width || pixel.y >= height)
                continue;
            const uint2 tagPixel = min(pixel * uint2(tagWidth, tagHeight) / uint2(width, height),
                uint2(tagWidth, tagHeight) - 1u);
            const float luminance = Fo4HdrLocalToneMappingLuminance(Fo4HdrScene.Load(int3(pixel, 0)).rgb);
            if (!Fo4HdrLocalToneMappingFinite(luminance))
                continue;
            if (Fo4HdrLocalToneMappingTagged(Fo4HdrSceneTag.Load(int3(tagPixel, 0)).w))
            {
                taggedSum += max(luminance, 0.0f);
                ++taggedCount;
                continue;
            }
            sum += max(luminance, 0.0f);
            ++count;
        }
    }
    // The tone map leaves tagged pixels unexposed, so a block of nothing else reads at their
    // own luminance rather than as black.
    float base = taggedCount > 0u ? taggedSum / float(taggedCount) : 0.0f;
    if (count > 0u)
        base = sum / float(count) * GameExposure();
    const float proxyBase = base * Fo4HdrLocalToneMappingProxyExposure;
    const float3 lumas = float3(
        Fo4HdrLocalToneMappingProxy(proxyBase * Fo4HdrLocalToneMappingHighlightFactor),
        Fo4HdrLocalToneMappingProxy(proxyBase),
        Fo4HdrLocalToneMappingProxy(proxyBase * Fo4HdrLocalToneMappingShadowFactor));
    Fo4HdrBaseLuminance[id.xy] = base;
    Fo4HdrExposures[id.xy] = float4(lumas, 1.0f);
    Fo4HdrWeights[id.xy] = float4(Fo4HdrLocalToneMappingWeights(lumas), 1.0f);
}
