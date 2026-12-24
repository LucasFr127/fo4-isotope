// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's untextured, unlit, additive effect with its bindings and arithmetic, shaded across like a lit
// glass tube. The game gives a neon tube one flat color, and its tubes have four to eight sides,
// half of them without smooth normals. The tube's edges come from a mask of this draw instead, so any shape
// comes out round.

#include "NeonTubeConstants.hlsli"

cbuffer EffectMaterial : register(b1)
{
    float4 BaseColor;
    float4 EffectMaterialUnused;
    // x is how far the property's color applies.
    float4 LightingInfluence;
};

cbuffer EffectGeometry : register(b2)
{
    float4 EffectGeometryUnused[13];
    float4 PropertyColor;
    // x is the alpha test's level, y the share of the object that shows while it fades in.
    float4 AlphaTest;
};

cbuffer FrameConstants : register(b12)
{
    float4 FrameUnused[20];
    // The first row of the inverse projection: x is half the view's width at a depth of 1.
    float4 ClipToView;
};

Texture2D<float4> FadeNoise : register(t0);
Texture2D<uint> NeonMask : register(t8);
SamplerState FadeNoiseSampler : register(s0);

// In game units of 1.4 cm. The game's own tubes are 0.5 to 2 wide; anything wider is a panel or a letter,
// which stays flat. Distances in the mask count in twelfths of it.
static const float kWidestTube = 2.6f;
static const uint kWidestSteps = 12u;
static const uint kRaySteps = 8u;
// Half a circle; the other half is its mirror image.
static const uint kAxes = 8u;
static const float2 kAxis[kAxes] = {
    float2(1.0f, 0.0f), float2(0.9238795f, 0.3826834f), float2(0.7071068f, 0.7071068f), float2(0.3826834f, 0.9238795f),
    float2(0.0f, 1.0f), float2(-0.3826834f, 0.9238795f), float2(-0.7071068f, 0.7071068f), float2(-0.9238795f, 0.3826834f)};

// A tube that leaves the picture goes on beside it the way it crosses the border.
bool InTube(float2 at)
{
    return NeonMask.Load(int3(clamp(at, 0.0f, NeonPicture - 1.0f), 0)) == NeonDraw;
}

// The whole steps that stay inside the tube on this way, at most limit.
uint StepsInside(float2 here, float2 stride, uint limit)
{
    uint steps = 0u;
    [loop]
    while (steps < limit && InTube(here + stride * (steps + 1u))) ++steps;
    return steps;
}

// Where the tube ends on this way, in steps, or past the widest tube.
float EdgeDistance(float2 here, float2 stride)
{
    const uint inside = StepsInside(here, stride, kWidestSteps);
    if (inside == kWidestSteps) return float(kWidestSteps) + 1.0f;
    float2 range = float2(inside, inside + 1u);
    [unroll]
    for (uint index = 0u; index < 5u; ++index)
    {
        const float middle = 0.5f * (range.x + range.y);
        range = InTube(here + stride * middle) ? float2(middle, range.y) : float2(range.x, middle);
    }
    return 0.5f * (range.x + range.y);
}

// How much brighter than flat a place in a round shape is: bright in the middle, deep at the edge, and 1 on
// average across a tube. It fades to 1 where the shape is too wide for a tube, or so thin on screen that
// it would only flicker.
float RoundShading(float offCenter, float width, float stepPixels)
{
    const float facing = sqrt(saturate(1.0f - offCenter * offCenter));
    const float shading = 0.27f + 1.24f * facing * facing * facing;
    const float tube = saturate((float(kWidestSteps) - width) / (0.25f * float(kWidestSteps)));
    const float visible = saturate((width * stepPixels - 2.5f) / 2.5f);
    return 1.0f + NeonRoundness * tube * visible * (shading - 1.0f);
}

float TubeShading(float4 position)
{
    const float unitsPerPixel = position.w * ClipToView.x * 2.0f / NeonPicture.x;
    const float stepPixels = kWidestTube / (float(kWidestSteps) * max(unitsPerPixel, 1.0e-6f));

    // What rays from here see of the shape: its area, its middle and its spread, as xx, xy and yy.
    float area = 0.0f;
    float2 middle = 0.0f;
    float3 spread = 0.0f;
    uint open = 0u;
    [loop]
    for (uint ray = 0u; ray < 2u * kAxes; ++ray)
    {
        const float2 way = kAxis[ray % kAxes] * (ray < kAxes ? 1.0f : -1.0f);
        const uint steps = StepsInside(position.xy, way * stepPixels, kRaySteps);
        open += steps == kRaySteps ? 1u : 0u;
        const float reach = float(steps) + 0.5f;
        area += reach * reach / 2.0f;
        middle += way * (reach * reach * reach / 3.0f);
        spread += float3(way.x * way.x, way.x * way.y, way.y * way.y) * (reach * reach * reach * reach / 4.0f);
    }
    middle /= area;
    spread = spread / area - float3(middle.x * middle.x, middle.x * middle.y, middle.y * middle.y);

    // Across the tube is where the shape spreads least: the smaller eigenvalue's direction.
    const float difference = 0.5f * (spread.x - spread.z);
    const float lean = length(float2(difference, spread.y));
    const float2 narrow =
        difference > 0.0f ? float2(-spread.y, difference + lean) : float2(lean - difference, -spread.y);
    const float2 across = (dot(narrow, narrow) > 0.0f ? normalize(narrow) : float2(1.0f, 0.0f)) * stepPixels;
    const float ahead = EdgeDistance(position.xy, across);
    const float behind = EdgeDistance(position.xy, -across);
    const float tube = RoundShading((ahead - behind) / (ahead + behind), ahead + behind, stepPixels);

    // A lamp is as wide every way, so its own middle and size say where this is in it. That holds only
    // when the rays saw all of it.
    const float radius = sqrt(area / float(kAxes));
    const float lamp = RoundShading(length(middle) / radius, 2.0f * radius, stepPixels);
    const float evenness = 1.0f - smoothstep(0.15f, 0.45f, lean / max(0.5f * (spread.x + spread.z), 1.0e-6f));
    return lerp(tube, lamp, evenness * saturate(1.0f - 0.5f * float(open)));
}

// Neon and colored lamps, which are bright and all but one or two of whose channels are nearly dark. White
// light strips are flat in the game too.
bool ShinesInColor(float3 color)
{
    const float brightest = max(max(color.r, color.g), color.b);
    return brightest > 0.9f && min(min(color.r, color.g), color.b) <= 0.12f * brightest;
}

float4 main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0,
#ifdef FO4HDR_VERTEX_COLOR
    float4 vertexColor : COLOR0,
#endif
    float4 fog : COLOR1) : SV_Target0
{
    float4 color = BaseColor;
#ifdef FO4HDR_VERTEX_COLOR
    color *= exp2(2.2f * log2(vertexColor));
#endif
    const float alpha = color.a * PropertyColor.a;
    if (alpha - AlphaTest.x < 0.0f) discard;
    if (AlphaTest.y < 1.0f)
    {
        if (AlphaTest.y - FadeNoise.Sample(FadeNoiseSampler, texcoord.xy).a < 0.0f) discard;
    }

    const float3 light = LightingInfluence.x * (PropertyColor.rgb * color.rgb - color.rgb) + color.rgb;
    const float shading = ShinesInColor(color.rgb) ? TubeShading(position) : 1.0f;
    return float4(light * (1.0f - fog.a) * shading, alpha);
}
