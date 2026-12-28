// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's unlit, additive effect with its bindings and arithmetic, shaded across like a lit glass tube.
// The game gives a neon tube one flat color, and its tubes have three to eight sides, many of them
// without smooth normals. How deep a pixel lies in the shape this draw covers tells its place in the tube instead,
// so any shape comes out round, also one that only a texture shows.

#include "NeonTubeConstants.hlsli"

cbuffer EffectGeometry : register(b2)
{
    float4 EffectGeometryUnused[13];
    float4 PropertyColor;
    // x is the alpha test's level, y the share of the object that shows while it fades in.
    float4 AlphaTest;
};

// Its alpha also decides which pixels an effect keeps while it fades in.
Texture2D<float4> EffectTexture : register(t0);
// NeonTubeDepth.ps.hlsl's result.
Texture2D<uint> NeonDepth : register(t8);
SamplerState EffectSampler : register(s0);

// What a deeper place loses for each pixel of the way to it, once its depth decides a pixel's own shading.
static const float kPath = 0.35f;

float2 PixelAt(float2 at)
{
    return floor(clamp(at, 0.0f, NeonPicture - 1.0f)) + 0.5f;
}

uint TexelAt(float2 at)
{
    return NeonDepth.Load(int3(PixelAt(at), 0));
}

// Pixels to the shape's nearest edge, or 0 outside this draw.
float DepthOf(uint texel)
{
    return texel >> 24u == NeonDraw ? (texel & 65535u) / 64.0f : 0.0f;
}

// The way straight from the nearest edge, on which the shape gets deeper by a pixel for each pixel.
float2 AwayFromEdge(uint texel)
{
    return -NeonWay((texel >> 16u & 255u) / 256.0f);
}

// How far the deepest place on a way through the shape is, then its depth. The way starts at this depth and
// deepens at this rate, and is followed up to the widest tube's middle. Past its deepest place it gets
// shallower at the same rate, so any place past that tells where it is. At the picture's border it goes on
// along that, as the shape's edge does there.
float2 DeepestOn(float2 start, float2 way, float depth, float rate, float reach)
{
    const float limit = max(reach - depth, 0.0f) / rate;
    const float2 last = clamp(start + way * limit, 0.5f, NeonPicture - 0.5f);
    float2 range = float2(0.0f, limit);
    float deepest = depth + rate * dot(last - start, way);
    [unroll]
    for (uint index = 0u; index < 7u; ++index)
    {
        const float middle = 0.5f * (range.x + range.y);
        const float2 at = PixelAt(start + way * middle);
        const float along = dot(at - start, way);
        const float deeper = depth + rate * along;
        const float found = DepthOf(TexelAt(at));
        // The staircase of a slanted edge's pixels puts depths off by up to a pixel or so.
        const bool past = found < deeper - 0.03f * along - 1.5f;
        deepest = past ? max(0.5f * (deeper + found), depth) : deepest;
        range = past ? float2(range.x, middle) : float2(middle, range.y);
    }
    return float2((deepest - depth) / rate, deepest);
}

// How much brighter than flat a place in a round tube is: bright in the middle, deep at the edge, and 1 on
// average across it. It fades to 1 where the shape is too wide for a tube, or so thin on screen that nobody would
// see it.
float RoundShading(float offCenter, float halfWidth, float reach)
{
    const float facing = sqrt(saturate(1.0f - offCenter * offCenter));
    const float shading = 0.27f + 1.24f * facing * facing * facing;
    const float tube = saturate(4.0f * (1.0f - halfWidth / reach));
    const float visible = saturate((2.0f * halfWidth - 2.5f) / 2.5f);
    return 1.0f + NeonRoundness * tube * visible * (shading - 1.0f);
}

float TubeShading(float4 position)
{
    const uint here = TexelAt(position.xy);
    const float reach = NeonReach(position.w);
    const float own = DepthOf(here);
    // Straight from the edge to the tube's middle line.
    const float2 away = AwayFromEdge(here);
    float2 deepest = DeepestOn(position.xy, away, own, 1.0f, reach);
    const float2 middle = position.xy + away * deepest.x;
    float best = deepest.y - kPath * deepest.x;
    // There the nearest edges lie opposite each other, unless this is only the line that halves a corner. That
    // one leads on to the tube's middle.
    const float2 across = AwayFromEdge(TexelAt(middle + away * (1.0f + 0.15f * deepest.y)));
    const float2 on = 0.5f * (away + across);
    const float rate = length(on);
    [branch]
    if (rate > kPath)
    {
        deepest = DeepestOn(middle, on / rate, DepthOf(TexelAt(middle)), rate, reach);
        const float2 end = middle + on / rate * deepest.x;
        best = max(best, deepest.y - kPath * length(end - position.xy));
    }
    const float offCenter = (best - own) / max(best - kPath * own, 1.0e-6f);
    // A pixel that only the game's own depth test lets through has no depth here.
    return own > 0.0f ? RoundShading(offCenter, deepest.y, reach) : 1.0f;
}

float4 main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0,
#ifdef FO4HDR_VERTEX_COLOR
    float4 vertexColor : COLOR0,
#endif
    float4 fog : COLOR1) : SV_Target0
{
#ifdef FO4HDR_VERTEX_COLOR
    float4 color = NeonColor(vertexColor);
#else
    float4 color = BaseColor;
#endif
#ifdef FO4HDR_TEXTURED
    const float4 texel = EffectTexture.Sample(EffectSampler, texcoord.xy);
    color *= texel;
    // Only neon known by name comes here, so white and pale tubes count, too.
    const float shine = ShowsTube(texel) ? 1.0f : 0.0f;
#else
    const float shine = IsColored(color.rgb) ? Shine(color.rgb) : 0.0f;
#endif
    const float alpha = color.a * PropertyColor.a;
    if (alpha - AlphaTest.x < 0.0f) discard;
    if (AlphaTest.y < 1.0f)
    {
#ifdef FO4HDR_TEXTURED
        const float noise = texel.a;
#else
        const float noise = EffectTexture.Sample(EffectSampler, texcoord.xy).a;
#endif
        if (AlphaTest.y - noise < 0.0f) discard;
    }

    const float3 light = LightingInfluence.x * (PropertyColor.rgb * color.rgb - color.rgb) + color.rgb;
    float shading = 1.0f;
    [branch]
    if (shine > 0.0f) shading = lerp(1.0f, TubeShading(position), shine);
    return float4(light * (1.0f - fog.a) * shading, alpha);
}
