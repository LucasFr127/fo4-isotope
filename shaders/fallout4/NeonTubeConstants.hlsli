// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the programs of a neon draw share, also with those of the light it casts.

#ifndef FO4HDR_NEON_TUBE_CONSTANTS_HLSLI
#define FO4HDR_NEON_TUBE_CONSTANTS_HLSLI

// NeonTubeResources.hpp's NeonTubeConstants.
cbuffer NeonTubeConstants : register(b13)
{
    // This draw's number in the mask and the depths, never 0.
    uint NeonDraw;
    // Neon Roundness, 0 to 1.
    float NeonRoundness;
    // The drawn picture's size in pixels.
    float2 NeonPicture;
    // In game units of 1.4 cm. Anything wider is a panel or a letter, which stays flat.
    float NeonWidest;
    // Whether this draw may light a pixel only once, and whether bends run in a curve: 0 or 1.
    uint NeonHidesOverlaps;
    uint NeonSmoothsBends;
    // Whether the game draws the front of closed solids alone, so that our own draw can add their far side: 0 or 1.
    uint NeonIsSolid;
    // Neon Brightness as a factor, and the luminance that it raises no neon above.
    float NeonBrightness;
    float NeonBrightest;
    float2 NeonUnused;
};

cbuffer EffectMaterial : register(b1)
{
    float4 BaseColor;
    float4 EffectMaterialUnused;
    // x is how far the property's color applies.
    float4 LightingInfluence;
};

cbuffer FrameConstants : register(b12)
{
    float4 FrameUnused[20];
    // The inverse projection by rows. The first one's x is half the view's width at a depth of 1.
    float4 ClipToView[4];
};

float PixelsPerUnit(float viewDepth)
{
    const float unitsPerPixel = viewDepth * ClipToView[0].x * 2.0f / NeonPicture.x;
    return 1.0f / max(unitsPerPixel, 1.0e-6f);
}

// Half the widest tube, in pixels.
float NeonReach(float viewDepth)
{
    return 0.5f * NeonWidest * PixelsPerUnit(viewDepth);
}

float2 NeonWay(float turn)
{
    float2 way;
    sincos(6.2831853f * turn, way.y, way.x);
    return way;
}

// The game raises vertex colors to 2.2. Between vertices one that ends at zero can come out just below it,
// and its power would be no number.
float4 NeonColor(float4 vertexColor)
{
    return BaseColor * exp2(2.2f * log2(max(vertexColor, 0.0f)));
}

float Brightest(float3 color)
{
    return max(max(color.r, color.g), color.b);
}

static const float3 kNeonLuminance = float3(0.2126f, 0.7152f, 0.0722f);
// A step of NeonNearness, 0.014% of the view depth.
static const float kNeonNearnessStep = 1.0f / 65536.0f;

// The view depth from 8 units out, the nearer the higher and below 1, in steps that a draw's number leaves room for in
// one float.
float NeonNearness(float viewDepth)
{
    return floor(65535.0f * (1.0f - saturate(log2(viewDepth / 8.0f) / 13.0f))) * kNeonNearnessStep;
}

// The view depth of a nearness.
float NeonViewDepth(float nearness)
{
    return 8.0f * exp2(13.0f * (1.0f - nearness));
}

// How much a nearness changes over so many game units at this depth.
float NeonNearnessOf(float units, float viewDepth)
{
    return units / (13.0f * 0.6931472f * viewDepth);
}

// Whether a nearer part of this draw lies over one at this depth, by what NeonTubeMask.ps.hlsl stored there. The number
// and the nearness fill a float, so that adding half a step to both together would round it away.
bool IsBehind(float viewDepth, float nearest)
{
    return uint(nearest) == NeonDraw && frac(nearest) > NeonNearness(viewDepth) + 1.5f * kNeonNearnessStep;
}

// Whether a texture shows a tube here. The darkest spot on one of the game's is at 0.014, and beside its tubes such a
// texture is black but for traces of its compression.
bool ShowsTube(float4 texel)
{
    return Brightest(texel.rgb) * texel.a > 0.008f;
}

// Neon and colored lamps: all but one or two of their channels are nearly dark. White light strips are flat
// in the game too.
bool IsColored(float3 color)
{
    return min(min(color.r, color.g), color.b) <= 0.12f * Brightest(color);
}

// How far a color shines, 0 to 1. A dim one stays flat, and a hard limit would leave a line on lamps whose
// vertex colors fade to black.
float Shine(float3 color)
{
    return saturate(Brightest(color) / 0.45f - 1.0f);
}

#endif
