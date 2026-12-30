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
// NeonTubeDepth.ps.hlsl's result, then NeonTubeMask.ps.hlsl's.
Texture2D<uint> NeonDepth : register(t8);
Texture2D<float2> NeonSpans : register(t9);
SamplerState EffectSampler : register(s0);

// What a deeper place loses for each pixel of the way to it, once its depth decides a pixel's own shading.
static const float kPath = 0.35f;
// How far along a tube its bends are smoothed each way, in half widths, and in how many steps.
static const float kBend = 1.5f;
static const uint kBendSteps = 3u;
// How far to the side a bend leads for each step along the tube at most: the tangent of 40 degrees.
static const float kBendAside = 0.84f;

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

// Where a place along the tube lies across it, below zero past the middle line, whose nearest edge is the other one,
// and how far it counts: not outside the shape or the picture, nor by an edge that turns away by 40 degrees or more, as
// at a square end and where another tube meets this one. In the last pixel before an edge that turn cannot be told.
float2 AcrossAt(float2 at, float2 away, float halfWidth)
{
    const uint texel = TexelAt(at);
    const float depth = DepthOf(texel);
    const float side = dot(AwayFromEdge(texel), away);
    const float across = (1.0f - saturate(depth / halfWidth)) * (side >= 0.0f ? 1.0f : -1.0f);
    const bool drawn = all(abs(at / NeonPicture - 0.5f) < 0.5f);
    return float2(across, drawn ? saturate(depth - 1.0f) * saturate((abs(side) - 0.75f) / 0.1f) : 0.0f);
}

// A bend is a corner in the mesh. Averaged along the tube over both sides, the place across it runs through the corner
// in a curve. Only what the average changes counts, which is nothing where the tube is straight. A place that lies
// farther to the side than a bend leads is in the next stroke, which can begin right beside this one. Past a place that
// does not count, the way can go on in another tube, so nothing farther counts, either.
float SmoothedAcross(float2 here, float2 away, float own, float halfWidth, float offCenter)
{
    const float2 along = float2(-away.y, away.x) * (kBend / kBendSteps * halfWidth);
    const float place = 1.0f - saturate(own / halfWidth);
    float2 total = float2(0.0f, 1.0f);
    float counts = 1.0f;
    [unroll]
    for (uint index = 1u; index <= kBendSteps; ++index)
    {
        const float2 before = AcrossAt(here - index * along, away, halfWidth);
        const float2 after = AcrossAt(here + index * along, away, halfWidth);
        const float aside = max(abs(before.x - place), abs(after.x - place));
        const float most = kBendAside * kBend / kBendSteps * index + 1.0f / halfWidth;
        counts = min(min(counts, saturate(1.0f - 5.0f * (aside - most))), min(before.y, after.y));
        total += counts * float2(before.x + after.x - 2.0f * place, 2.0f);
    }
    return abs(offCenter + total.x / total.y);
}

// How much brighter than flat a place in a round tube is: bright in the middle, deep at the edge, and 1 on
// average across it. It fades to 1 where the shape is too wide for a tube, or so thin on screen that nobody
// would see it.
float RoundShading(float offCenter, float halfWidth, float reach)
{
    const float facing = sqrt(saturate(1.0f - offCenter * offCenter));
    const float shading = 0.27f + 1.24f * facing * facing * facing;
    const float tube = saturate(4.0f * (1.0f - halfWidth / reach));
    const float visible = saturate((2.0f * halfWidth - 2.5f) / 2.5f);
    return 1.0f + NeonRoundness * tube * visible * (shading - 1.0f);
}

// Whether a nearer part of the draw lies over this one. The sides of a letter are behind its front, just as bright, and
// the game adds both. While an effect fades in, the nearer part may leave this very pixel out.
bool IsCovered(float4 position)
{
    bool covered = false;
    [branch]
    if (NeonHidesOverlaps != 0u && AlphaTest.y >= 1.0f)
        covered = IsBehind(position.w, NeonSpans.Load(int3(PixelAt(position.xy), 0)).x);
    return covered;
}

float TubeShading(float4 position, uint here, float reach)
{
    const float own = DepthOf(here);
    // Straight from the edge to the tube's middle line.
    const float2 away = AwayFromEdge(here);
    float2 deepest = DeepestOn(position.xy, away, own, 1.0f, reach);
    const float2 middle = position.xy + away * deepest.x;
    float best = deepest.y - kPath * deepest.x;
    // There the nearest edges lie opposite each other, unless this is only the line that halves a corner. That
    // one leads on to the tube's middle.
    const uint beyond = TexelAt(middle + away * (1.0f + 0.15f * deepest.y));
    // Outside the shape lies what an earlier draw left.
    const float2 across = DepthOf(beyond) > 0.0f ? AwayFromEdge(beyond) : -away;
    const float2 on = 0.5f * (away + across);
    const float rate = length(on);
    const bool corner = rate > kPath;
    [branch]
    if (corner)
    {
        deepest = DeepestOn(middle, on / rate, DepthOf(TexelAt(middle)), rate, reach);
        const float2 end = middle + on / rate * deepest.x;
        best = max(best, deepest.y - kPath * length(end - position.xy));
    }
    float offCenter = (best - own) / max(best - kPath * own, 1.0e-6f);
    [branch]
    if (NeonSmoothsBends != 0u && !corner)
        offCenter = SmoothedAcross(position.xy, away, own, max(deepest.y, 1.0f), offCenter);
    // A pixel that only the game's own depth test lets through has no depth here.
    return own > 0.0f ? RoundShading(offCenter, deepest.y, reach) : 1.0f;
}

// What the light of a neon color is multiplied by. A covered part goes dark however wide the shape is, and not where
// even the widest tube is so thin that the game's own shader draws from there on.
float NeonShading(float4 position)
{
    const uint here = TexelAt(position.xy);
    const float reach = NeonReach(position.w);
    float shading = 1.0f - NeonRoundness * saturate((2.0f * reach - 2.5f) / 2.5f);
    [branch]
    if (!IsCovered(position)) shading = TubeShading(position, here, reach);
    return shading;
}

// How much brighter or darker this neon is drawn. The limit goes by its color where the vertices and the texture show it
// in full. By each pixel's own light the brighter ones of a tube would all come out the same.
float Gain(float3 color)
{
    const float shown = Brightest(color / max(BaseColor.rgb, 1.0e-6f));
    const float luminance = BaseColor.a * dot(color, kNeonLuminance) / max(shown, 1.0e-6f);
    return min(NeonBrightness, max(NeonBrightest / max(luminance, 1.0e-6f), 1.0f));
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
    float gain = Gain(color.rgb);
    // Without roundness there may be no images.
    [branch]
    if (shine * NeonRoundness > 0.0f) gain *= lerp(1.0f, NeonShading(position), shine);
    return float4(light * (1.0f - fog.a) * gain, alpha);
}
