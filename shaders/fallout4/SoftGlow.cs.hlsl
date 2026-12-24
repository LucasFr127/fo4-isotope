// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Soft Glow: part of the game's finished bloom, spread over five ever wider levels, whose
// sizes follow the picture's height rather than its pixels. The levels are made with Jimenez' filters
// (Next Generation Post Processing in Call of Duty: Advanced Warfare, SIGGRAPH 2014): 13 bilinear reads
// down, which keep small lights from shimmering, and a 3 by 3 tent up.

Texture2D<float4> Fo4HdrSource : register(t0);
Texture2D<float4> Fo4HdrCoarser : register(t1);
SamplerState Fo4HdrLinearClamp : register(s0);
RWTexture2D<float4> Fo4HdrResult : register(u0);

cbuffer Fo4HdrSoftGlowConstants : register(b0)
{
    // What this level adds to the glow, then the share the wider ones have in what it passes on.
    float Fo4HdrSoftGlowWeight;
    float Fo4HdrSoftGlowCoarserWeight;
    // Soft Glow as a fraction.
    float Fo4HdrSoftGlowAmount;
    // 1 where the tone map keeps the bloom's scale in cb2[4].xy, 0 where it is in zw.
    uint Fo4HdrSoftGlowScaleFirst;
}

// The tone map's own constants, bound at b2 as it reads them.
cbuffer Fallout4ImageSpaceConstants : register(b2)
{
    float4 cb2[5];
}

// The share of its bloom that the light in the levels adds up to.
static const float kFo4HdrSoftGlowShare = 0.65f;

uint2 ResultSize()
{
    uint2 size;
    Fo4HdrResult.GetDimensions(size.x, size.y);
    return size;
}

// The part of the bloom texture the picture covers.
float2 BloomScale()
{
    return Fo4HdrSoftGlowScaleFirst != 0u ? cb2[4].xy : cb2[4].zw;
}

float3 Read(Texture2D<float4> image, float2 uv)
{
    return image.SampleLevel(Fo4HdrLinearClamp, uv, 0.0f).rgb;
}

// A texel of a level from the finer image. `scale` is the part of that image the picture covers, and no
// read leaves it.
float3 Down(uint2 texel, float2 scale)
{
    float2 finer;
    Fo4HdrSource.GetDimensions(finer.x, finer.y);
    const float2 size = ResultSize();
    const float2 center = (float2(texel) + 0.5f) / size * scale;
    const float2 reach = scale / size;
    const float2 last = scale - 0.5f / finer;
    float3 inner = 0.0f, edges = 0.0f, corners = 0.0f;
    [unroll]
    for (int index = 0; index < 4; ++index)
    {
        const float2 corner = float2(index % 2, index / 2) * 2.0f - 1.0f;
        const float2 edge = index < 2 ? float2(corner.x, 0.0f) : float2(0.0f, index == 2 ? -1.0f : 1.0f);
        inner += Read(Fo4HdrSource, min(center + 0.5f * corner * reach, last));
        corners += Read(Fo4HdrSource, min(center + corner * reach, last));
        edges += Read(Fo4HdrSource, min(center + edge * reach, last));
    }
    return 0.125f * (Read(Fo4HdrSource, center) + inner) + 0.0625f * edges + 0.03125f * corners;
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

// The first level, from the bloom.
[numthreads(8, 8, 1)]
void mainFirst(uint3 id : SV_DispatchThreadID)
{
    Fo4HdrResult[id.xy] = float4(Down(id.xy, BloomScale()), 1.0f);
}

[numthreads(8, 8, 1)]
void mainDown(uint3 id : SV_DispatchThreadID)
{
    Fo4HdrResult[id.xy] = float4(Down(id.xy, 1.0f), 1.0f);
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
    const float2 uv = (float2(id.xy) + 0.5f) / (float2(ResultSize()) * BloomScale());
    const float3 bloom = Fo4HdrSource.Load(int3(id.xy, 0)).rgb;
    Fo4HdrResult[id.xy] = float4((1.0f - kFo4HdrSoftGlowShare * Fo4HdrSoftGlowAmount) * bloom +
        Fo4HdrSoftGlowAmount * Up(Fo4HdrCoarser, uv), 1.0f);
}
