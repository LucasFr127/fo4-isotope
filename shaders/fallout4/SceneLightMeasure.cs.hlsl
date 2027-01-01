// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Measures the light on the scene's surfaces once a frame, before the tone map reads it. Light
// Contrast turns around the level this finds, the mean in stops over every lit surface alike, so
// that neither a lamp nor a dark corner decides it alone. Auto White Balance takes the mean color of
// the light, which the paint of a brown street or a blue room cannot mislead.
#include "SurfacePaint.hlsli"

Texture2D<float4> Fo4HdrSurfaceDiffuse : register(t0);
// The light of the game's lamp pass, null in a frame without it.
Texture2D<float4> Fo4HdrTiledDiffuse : register(t1);
Texture2D<float4> Fo4HdrSurfaceAlbedo : register(t2);
// Its alpha is the material tag.
Texture2D<float4> Fo4HdrSurfaceMaterial : register(t3);
RWStructuredBuffer<float4> Fo4HdrSceneLight : register(u0);

cbuffer Fo4HdrSceneLightConstants : register(b0)
{
    // The pixels the game's composites drew, from the textures' top-left corner, and how many of
    // them there are per pixel the tone map draws.
    uint2 Fo4HdrSceneLightRegion;
    float2 Fo4HdrSceneLightScale;
    // How far this frame moves the measured level, then the color; 1 replaces it.
    float Fo4HdrSceneLightBlend;
    float Fo4HdrSceneLightColorBlend;
    // Auto White Balance as a fraction.
    float Fo4HdrWhiteBalanceStrength;
    // 1, or 2 where the game drew its fog apart from its composites. Below zero where that fog had a limit on
    // what bright surfaces resist it by.
    float Fo4HdrFogDrawn;
    // How many texels of the depth there are per pixel the tone map draws.
    float2 Fo4HdrDepthScale;
    // 1 in a frame with the lamp pass's light, else 0.
    float Fo4HdrLampPass;
    // 1 where the material tags have a texel for each pixel the tone map draws, as an upscaler leaves them, else 0.
    float Fo4HdrTagsFill;
}

// One group of 32 by 32 threads takes 3 by 3 pixels a thread, spread evenly over the picture.
static const uint kSide = 32u;
static const uint kTaps = 3u;
// The sky and unlit surfaces get less light than this.
static const float kUnlit = 0.003f;
// With fewer lit pixels, a hundredth of all, the last measurement stays.
static const float kEnough = 92.0f;

// A pixel counts for the color as at most this much brighter than the usual light, so that the ground
// beside one fire or lamp does not decide it.
static const float kBrightest = 8.0f;

// The sum of the lit pixels' log2 light, then their number.
groupshared float2 gs_light[kSide * kSide];
groupshared float3 gs_color[kSide * kSide];

// The light on a surface, or none where its paint is too dark in a channel to tell it.
float3 LightAt(uint2 position)
{
    const int3 texel = int3(position, 0);
    const int3 tagTexel = Fo4HdrTagsFill != 0.0f ? int3((float2(position) + 0.5f) / Fo4HdrSceneLightScale, 0) : texel;
    float3 light = 3.0f * (Fo4HdrSurfaceDiffuse.Load(texel).rgb + Fo4HdrTiledDiffuse.Load(texel).rgb);
    [branch]
    if (Fo4HdrLightHoldsPaint(Fo4HdrSurfaceMaterial.Load(tagTexel).a))
    {
        const float3 paint = Fo4HdrSurfaceAlbedo.Load(texel).rgb;
        light = all(paint > kFo4HdrDarkestPaint) ? light / paint : 0.0f;
    }
    return light;
}

// Stores the gains that bring light of this color, at luminance 1, toward white by the strength, then
// the color. The game multiplies a surface by its light per channel, so dividing by the light gives the
// surface its own color back. Each gain bends toward one stop at most: eyes do not take strongly colored
// light for white either, so a red-lit room stays red. Gray in that light keeps its luminance. The last
// lanes take a pixel's width and height as shares of the picture, for the tone maps' fog.
void WriteWhiteBalance(float3 color)
{
    const float3 gains = exp2(-tanh(log2(max(color, 1.0e-4f)) * Fo4HdrWhiteBalanceStrength));
    const float2 pixel = 1.0f / Fo4HdrSceneLightRegion;
    Fo4HdrSceneLight[1] = float4(gains / dot(color * gains, kFo4HdrPaintLuminance), pixel.x);
    Fo4HdrSceneLight[2] = float4(color, pixel.y);
}

[numthreads(kSide, kSide, 1)]
void main(uint3 id : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    const float4 last = Fo4HdrSceneLight[0];
    const float brightest = last.w != 0.0f ? kBrightest * exp2(last.x) : 65504.0f;
    float2 sum = 0.0f;
    float3 color = 0.0f;
    [unroll]
    for (uint tap = 0u; tap < kTaps * kTaps; ++tap)
    {
        const uint2 cell = id.xy * kTaps + uint2(tap % kTaps, tap / kTaps);
        const uint2 texel = (2u * cell + 1u) * Fo4HdrSceneLightRegion / (2u * kSide * kTaps);
        const float3 light = LightAt(texel);
        const float level = dot(light, kFo4HdrPaintLuminance);
        // Infinity and NaN fail the second test.
        const bool lit = level > kUnlit && level < 65504.0f;
        sum += lit ? float2(log2(level), 1.0f) : 0.0f;
        color += lit ? max(light, 0.0f) * min(1.0f, brightest / level) : 0.0f;
    }
    gs_light[index] = sum;
    gs_color[index] = color;
    GroupMemoryBarrierWithGroupSync();

    [branch]
    if (id.x == 0u)
    {
        for (uint column = 1u; column < kSide; ++column)
        {
            sum += gs_light[index + column];
            color += gs_color[index + column];
        }
        gs_light[index] = sum;
        gs_color[index] = color;
    }
    GroupMemoryBarrierWithGroupSync();

    [branch]
    if (index == 0u)
    {
        for (uint row = 1u; row < kSide; ++row)
        {
            sum += gs_light[row * kSide];
            color += gs_color[row * kSide];
        }
        const bool measured = last.w != 0.0f;
        const bool enough = sum.y >= kEnough;
        const float held = measured ? last.x : log2(0.18f);
        const float level = enough ? sum.x / sum.y : held;
        const float3 heldColor = measured ? Fo4HdrSceneLight[2].rgb : 1.0f;
        const float3 lightColor = enough ? color / dot(color, kFo4HdrPaintLuminance) : heldColor;
        Fo4HdrSceneLight[0] = float4(measured ? lerp(held, level, Fo4HdrSceneLightBlend) : level,
            Fo4HdrSceneLightScale, Fo4HdrFogDrawn);
        WriteWhiteBalance(measured ? lerp(heldColor, lightColor, Fo4HdrSceneLightColorBlend) : lightColor);
        Fo4HdrSceneLight[3] = float4(Fo4HdrDepthScale, Fo4HdrLampPass, 0.0f);
    }
}
