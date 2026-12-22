// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's sky gradient with its bindings and arithmetic, but without its dither.
// The game takes up to 1/512 off the linear color in an 8x8 pattern sized for an 8-bit picture.
// A clear night sky is no brighter than that, so there the pattern swings each pixel between
// black and its color, and the exposure multiplies the swing. This shader takes the pattern's
// average off instead, so the sky keeps its brightness, and dithers for its target's own steps.

#include "LiveSettingsConstants.hlsli"
#include "../output/Dithering.hlsli"

cbuffer SkyConstants : register(b2)
{
    // y scales the sky's color while it is above zero.
    float4 SkyScale;
};

cbuffer FrameConstants : register(b12)
{
    float4 FrameUnused[31];
    float4 PreviousViewProjection[4];
    float4 FrameUnusedBetween[2];
    float4 ViewProjection[4];
};

#ifdef FO4HDR_SKY_TEXTURE
Texture2D<float4> SkyTexture : register(t0);
SamplerState SkySampler : register(s0);
#endif

static const float kSkyDitherRange = 1.0f / 512.0f;

struct SkyVertex
{
    float4 position : SV_POSITION0;
#ifdef FO4HDR_SKY_TEXTURE
    float2 texcoord : TEXCOORD0;
#endif
    float4 color : COLOR0;
    float4 world : POSITION0;
    float4 previousWorld : POSITION1;
};

struct SkyTargets
{
    float4 color : SV_Target0;
    float4 motion : SV_Target1;
};

// The mean over the pattern of what it left of a color, which later passes hold at or above zero.
float3 WithoutDither(float3 color)
{
    return color < kSkyDitherRange ? color * color / (2.0f * kSkyDitherRange) : color - 0.5f * kSkyDitherRange;
}

SkyTargets main(SkyVertex input)
{
    float3 color = input.color.rgb;
#ifdef FO4HDR_SKY_TEXTURE
    color *= SkyTexture.Sample(SkySampler, input.texcoord).rgb;
#endif
    if (SkyScale.y > 0.0f)
        color *= SkyScale.y;
    const float2 now = float2(dot(ViewProjection[0], input.world), dot(ViewProjection[1], input.world)) /
        dot(ViewProjection[3], input.world);
    const float2 before = float2(dot(PreviousViewProjection[0], input.previousWorld),
        dot(PreviousViewProjection[1], input.previousWorld)) / dot(PreviousViewProjection[3], input.previousWorld);
    SkyTargets output;
    output.color = float4(Fo4HdrDitherStore(WithoutDither(color), input.position.xy, Fo4HdrDitherTarget), 1.0f);
    output.motion = float4((now - before) * float2(-0.5f, 0.5f), 1.0f, 1.0f);
    return output;
}
