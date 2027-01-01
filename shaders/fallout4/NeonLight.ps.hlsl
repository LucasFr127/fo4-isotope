// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Adds the light that neon tubes cast (NeonLight.cs.hlsl) to the surfaces behind them, in their own paint.

#include "NeonLight.hlsli"
#include "SurfacePaint.hlsli"

// The light, then its luminance times the distance of the surface it is for; the game's depth, paint,
// light and, in alpha, material tag; the light of the game's lamp pass, null in a frame without it.
Texture2D<float4> NeonCast : register(t0);
Texture2D<float> NeonSurfaceDepth : register(t1);
Texture2D<float4> NeonSurfacePaint : register(t2);
Texture2D<float4> NeonSurfaceLight : register(t3);
Texture2D<float4> NeonSurfaceMaterial : register(t4);
Texture2D<float4> NeonSurfaceLampLight : register(t5);
SamplerState NeonLinearClamp : register(s0);

// In units, how far a surface may lie before or behind the one the light is for; at twice that it gets none.
static const float kSurfaceReach = 14.0f;
// The light on white paper that halves what neon adds. The game's daylight is some twenty times too dark next to its
// neon, which would drown a sign's letters in their own light by day.
static const float kDaylight = 0.5f;
// Light too weak to see, which all light loses, so that it ends without an edge.
static const float kFaintest = 2.0e-4f;

// The share of the light that a surface gets, for as little as possible where it is none: most of the picture is
// farther or nearer than the wall behind a sign.
float ShareAt(float2 position, float4 cast)
{
    const float luminance = dot(cast.rgb, kNeonLuminance);
    float share = 0.0f;
    [branch]
    if (luminance > kFaintest)
    {
        const float ahead = NeonSurfaceAhead(NeonSurfaceDepth.Load(int3(position * NeonLightDepthScale, 0)));
        const float off = abs(ahead - cast.a / luminance * kNeonFarUnits);
        share = saturate(2.0f - off / kSurfaceReach) * (1.0f - kFaintest / luminance);
    }
    return share;
}

float4 main(float4 position : SV_POSITION0) : SV_Target0
{
    const float4 cast = NeonCast.SampleLevel(NeonLinearClamp, position.xy * NeonLightPlace, 0.0f);
    const float share = ShareAt(position.xy, cast);
    float3 light = 0.0f;
    [branch]
    if (share > 0.0f)
    {
        const int3 texel = int3(position.xy * NeonLightSurfaceScale, 0);
        // The game stores a third of the light that the paint gets.
        const float3 paint = NeonSurfacePaint.Load(texel).rgb;
        const float3 stored = NeonSurfaceLight.Load(texel).rgb + NeonSurfaceLampLight.Load(texel).rgb;
        const float lit = Fo4HdrLightOnPaint(3.0f * dot(stored, kNeonLuminance), paint,
            Fo4HdrLightHoldsPaint(NeonSurfaceMaterial.Load(texel).a));
        light = share / (1.0f + lit / kDaylight) * paint * cast.rgb;
    }
    else
        discard;
    return float4(light, 0.0f);
}
