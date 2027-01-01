// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Soft Glow: part of the game's finished bloom, spread over ever wider levels, whose sizes follow the
// picture's height rather than its pixels. The levels are made with the filters of HalvedImage.hlsli's source, its 13
// bilinear reads down and a 3 by 3 tent up.
//
// The bloom always covers the whole picture, also where dynamic resolution fills only a part of the scene's textures. The
// tone maps' scale for it in cb2[4] says nothing about that: it makes up for texture coordinates that end at that part.

#include "HalvedImage.hlsli"

Texture2D<float4> Fo4HdrSource : register(t0);
Texture2D<float4> Fo4HdrCoarser : register(t1);
SamplerState Fo4HdrLinearClamp : register(s0);
RWTexture2D<float4> Fo4HdrResult : register(u0);

cbuffer Fo4HdrSoftGlowConstants : register(b0)
{
    // What this level adds to the glow, or for the last pass what all of them add up to, then the share the wider ones
    // have in what a level passes on.
    float Fo4HdrSoftGlowWeight;
    float Fo4HdrSoftGlowCoarserWeight;
    // Soft Glow as a fraction.
    float Fo4HdrSoftGlowAmount;
}

uint2 ResultSize()
{
    uint2 size;
    Fo4HdrResult.GetDimensions(size.x, size.y);
    return size;
}

float3 Read(Texture2D<float4> image, float2 uv)
{
    return image.SampleLevel(Fo4HdrLinearClamp, uv, 0.0f).rgb;
}

// A coarser level read through a tent as wide as three of its texels.
float3 Up(Texture2D<float4> coarser, float2 uv)
{
    float2 size;
    coarser.GetDimensions(size.x, size.y);
    float3 sum = 0.0f;
    [unroll]
    for (int index = 0; index < 9; ++index)
    {
        const int2 step = int2(index % 3, index / 3) - 1;
        const float weight = (2 - abs(step.x)) * (2 - abs(step.y)) / 16.0f;
        sum += weight * Read(coarser, uv + float2(step) / size);
    }
    return sum;
}

// A level from the finer one, the first from the bloom.
[numthreads(8, 8, 1)]
void mainDown(uint3 id : SV_DispatchThreadID)
{
    float2 finer;
    Fo4HdrSource.GetDimensions(finer.x, finer.y);
    const float2 size = ResultSize();
    const float2 center = (float2(id.xy) + 0.5f) / size;
    Fo4HdrResult[id.xy] =
        float4(Fo4HdrHalved(Fo4HdrSource, Fo4HdrLinearClamp, center, 1.0f / size, 1.0f - 0.5f / finer).rgb, 1.0f);
}

// A level with the wider ones under it, each by its weight.
[numthreads(8, 8, 1)]
void mainUp(uint3 id : SV_DispatchThreadID)
{
    const float2 uv = (float2(id.xy) + 0.5f) / float2(ResultSize());
    const float3 own = Fo4HdrSource.Load(int3(id.xy, 0)).rgb;
    Fo4HdrResult[id.xy] =
        float4(Fo4HdrSoftGlowWeight * own + Fo4HdrSoftGlowCoarserWeight * Up(Fo4HdrCoarser, uv), 1.0f);
}

// The bloom with part of its light moved into the levels, in the bloom's own layout.
[numthreads(8, 8, 1)]
void mainCombine(uint3 id : SV_DispatchThreadID)
{
    const float2 uv = (float2(id.xy) + 0.5f) / float2(ResultSize());
    const float3 bloom = Fo4HdrSource.Load(int3(id.xy, 0)).rgb;
    Fo4HdrResult[id.xy] = float4((1.0f - Fo4HdrSoftGlowWeight * Fo4HdrSoftGlowAmount) * bloom +
        Fo4HdrSoftGlowAmount * Up(Fo4HdrCoarser, uv), 1.0f);
}
