// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_SCENE_LIGHTING_HLSLI
#define FO4HDR_SCENE_LIGHTING_HLSLI

#include "LiveSettingsConstants.hlsli"
#include "SurfacePaint.hlsli"

// Lamp Brightness, Highlight Strength or Light Contrast is off its default.
static const uint kFo4HdrSurfaceLights = 1u;
// Auto White Balance is above 0%.
static const uint kFo4HdrSurfaceWhiteBalance = 2u;

// SceneLightMeasure.cs.hlsl's results: the log2 of the scene's usual light, the surface texels per
// pixel each way, then 1, or 2 where the game drew its fog apart from its composites, below zero where that
// fog was limited (Fo4HdrFogMean); Auto White Balance's gains; the light's color. The last two end in a
// surface texel's width and height as shares of the picture. Then the depth's texels per pixel each way, and 1 in
// a frame with the lamp pass's textures. Every view here is null, and so reads 0, where the renderer did not find
// this frame's surfaces.
StructuredBuffer<float4> Fo4HdrSceneLight : register(t8);
// What the game's deferred composites make the lit surfaces from. The diffuse light is a third of
// what the paint gets.
Texture2D<float> Fo4HdrSurfaceDepth : register(t9);
Texture2D<float4> Fo4HdrSurfaceAlbedo : register(t12);
Texture2D<float4> Fo4HdrSurfaceDiffuse : register(t13);
Texture2D<float4> Fo4HdrSurfaceSpecular : register(t14);
Texture2D<float4> Fo4HdrSurfaceEmissive : register(t15);
// More diffuse light and highlights, of plain lamps, in a frame where the game lights those in a compute
// pass; else null.
Texture2D<float4> Fo4HdrTiledDiffuse : register(t18);
Texture2D<float4> Fo4HdrTiledSpecular : register(t19);

// The game's frame constants, which it leaves bound after its composites.
cbuffer Fallout4FrameConstants : register(b12)
{
    float4 FrameUnused0[14];
    // From view space to the height over the camera.
    float4 FrameViewToHeight;
    float4 FrameUnused1[5];
    row_major float4x4 FrameClipToView;
    float4 FrameUnused2[11];
    // z is the camera's height.
    float4 FrameCamera;
    float4 FrameUnused3[5];
    // A distance times x less z runs from 0 at the fog's near end to 1 at its far end.
    float4 FrameFogRange;
    // The fog's colors. The w lanes: the exponent of its rise, the most it hides over the first three
    // quarters of the range, and how much of it is left up high.
    float4 FrameLowFogNear;
    float4 FrameHighFogNear;
    float4 FrameLowFogFar;
    float4 FrameHighFogFar;
    // Heights times x less z, or at the far end y less w, run from 0 in the low fog to 1 in the high fog.
    float4 FrameFogHeight;
}

// The game's distance fog at a pixel, without the sun's tint, whose color the frame constants lack.
struct Fo4HdrFog
{
    float3 color;
    // The share of the surface it hides.
    float amount;
    // The same where bright surfaces resist it, and 0 where it hides them like any other.
    float resisted;
};

// The depth at a pixel, whose texture an upscaler may have redrawn at another size than the other surfaces.
float Fo4HdrDepthAt(float2 pixel)
{
    return Fo4HdrSurfaceDepth.Load(int3(pixel * Fo4HdrSceneLight[3].xy, 0));
}

Fo4HdrFog Fo4HdrFogAt(float depth, float2 surfacePixel)
{
    const float2 clip = surfacePixel * float2(Fo4HdrSceneLight[1].w, Fo4HdrSceneLight[2].w) * float2(2.0f, -2.0f) +
        float2(-1.0f, 1.0f);
    // The nearest hundredth of the depth range is the first person's, which no fog reaches.
    const float4 projected = mul(FrameClipToView, float4(clip, depth * 1.01f - 0.01f, 1.0f));
    const float3 view = projected.xyz / projected.w;
    const float way = saturate(length(view) * FrameFogRange.x - FrameFogRange.z);
    const float height = dot(FrameViewToHeight, float4(view, 1.0f)) + FrameCamera.z;
    const float2 layers = saturate(height * FrameFogHeight.xy - FrameFogHeight.zw);
    const float high = lerp(layers.x, layers.y, way);
    const float most = lerp(FrameHighFogNear.w, 1.0f, saturate(way * 4.0f - 3.0f));
    const float rise = min(most, pow(way, FrameLowFogNear.w));
    Fo4HdrFog fog;
    fog.color = lerp(lerp(FrameLowFogNear.rgb, FrameLowFogFar.rgb, rise),
        lerp(FrameHighFogNear.rgb, FrameHighFogFar.rgb, rise), high);
    fog.amount = saturate(rise * lerp(1.0f, FrameLowFogFar.w, high) * min(way * 66.666672f, 1.0f));
    fog.resisted = fog.amount < FrameHighFogNear.w ? fog.amount : 0.0f;
    return fog;
}

float Fo4HdrMean(float3 color)
{
    return dot(color, 0.333333f);
}

// What a surface's mean counts for where it resists the fog: at most 2 where the composites drew with that
// limit. Another mod's have none.
float Fo4HdrFogMean(float mean, bool limited)
{
    return limited ? min(mean, 2.0f) : mean;
}

// A surface of this color as the game draws it in the fog. The higher its mean, the more it resists, and past
// a mean of 1 it brightens with distance.
float3 Fo4HdrInFog(Fo4HdrFog fog, float3 color, float mean, float limit)
{
    return (1.0f - fog.amount) * color + fog.amount * fog.color +
        fog.resisted * min(mean, limit) * (mean - fog.color);
}

float Fo4HdrMaximumChannel(float3 color)
{
    return max(color.r, max(color.g, color.b));
}

// What the light controls change in the picture where a surface shows. The game draws glass, smoke and effects over
// the surfaces without a trace of how much they hide, so they are taken to hide as much as the scene falls short of
// the surface in fog.
float3 Fo4HdrSurfaceChange(
    float3 scene, float2 surfacePixel, float depth, float3 emitted, float4 measured, bool holdsPaint)
{
    const int3 texel = int3(surfacePixel, 0);
    float3 diffuse = Fo4HdrSurfaceDiffuse.Load(texel).rgb;
    float3 specular = Fo4HdrSurfaceSpecular.Load(texel).rgb;
    [branch]
    if (Fo4HdrSceneLight[3].z != 0.0f)
    {
        diffuse += Fo4HdrTiledDiffuse.Load(texel).rgb;
        specular += Fo4HdrTiledSpecular.Load(texel).rgb;
    }
    // The bounds keep an overflowed light finite where its control is at the default.
    const float3 light = 3.0f * min(diffuse, 65504.0f);
    specular = min(specular, 65504.0f);
    const float3 albedo = Fo4HdrSurfaceAlbedo.Load(texel).rgb;
    const float received = Fo4HdrLightOnPaint(dot(light, kFo4HdrPaintLuminance), albedo, holdsPaint);
    // Metal keeps its highlights, since nothing tells how much light falls on it.
    const float known = holdsPaint ? saturate(dot(albedo, kFo4HdrPaintLuminance) / kFo4HdrDarkestPaint) : 1.0f;
    // Two stops at most, so that a lamp's own surroundings and a pitch-dark corner stay in range.
    const float level = clamp(
        exp2(Fo4HdrLightContrast * known * (log2(max(received, 1.0e-4f)) - measured.x)), 0.25f, 4.0f);
    const float shine = level * (1.0f + Fo4HdrHighlightStrengthChange);
    const float3 paint = holdsPaint ? light : albedo * light;
    float3 surface = paint + specular + emitted;
    float3 change = (level - 1.0f) * paint + (shine - 1.0f) * specular + Fo4HdrLampBrightnessChange * emitted;
    [branch]
    if (FrameFogRange.x > 0.0f)
    {
        const Fo4HdrFog fog = Fo4HdrFogAt(depth, surfacePixel);
        // The fog that the game draws apart from its composites does not read the highlights.
        const float unread = abs(measured.w) > 1.5f ? Fo4HdrMean(specular) : 0.0f;
        const bool limited = measured.w < 0.0f;
        const float mean = Fo4HdrFogMean(Fo4HdrMean(surface) - unread, limited);
        // More light may not brighten with distance beyond what the game's own does here.
        const float limit = max(mean, 1.0f);
        const float3 changed = Fo4HdrInFog(fog, surface + change,
            Fo4HdrFogMean(Fo4HdrMean(surface + change) - shine * unread, limited), limit);
        surface = Fo4HdrInFog(fog, surface, mean, limit);
        change = changed - surface;
    }
    return saturate(Fo4HdrMaximumChannel(scene) / max(Fo4HdrMaximumChannel(surface), 1.0e-6f)) * change;
}

// What Lamp Brightness, Highlight Strength and Light Contrast change in the picture at a pixel.
float3 Fo4HdrLightChange(float3 scene, float2 pixel, float tag, float4 measured)
{
    const float2 surfacePixel = pixel * measured.yz;
    const float depth = Fo4HdrDepthAt(pixel);
    float3 change = 0.0f;
    // No light falls on the sky, and the game never clears what surfaces emit, so there the texture still holds
    // the lamps of earlier frames.
    [branch]
    if (depth < 1.0f)
    {
        const float3 emitted = min(Fo4HdrSurfaceEmissive.Load(int3(surfacePixel, 0)).rgb, 65504.0f);
        // Lamp Brightness alone leaves whatever emits nothing as it is, which is nearly all of most pictures.
        [branch]
        if (any(emitted != 0.0f) || Fo4HdrLightContrast != 0.0f || Fo4HdrHighlightStrengthChange != 0.0f)
            change = Fo4HdrSurfaceChange(
                scene, surfacePixel, depth, emitted, measured, Fo4HdrLightHoldsPaint(tag));
    }
    return change;
}

// The scene with the light controls. `tag` is the pixel's material tag, 0 to 1.
float3 Fo4HdrApplyLightControls(float3 scene, float2 pixel, float tag)
{
    const float4 measured = Fo4HdrSceneLight[0];
    float3 result = scene;
    // Tags 2 and 3 are water, which hides the surface under it.
    [branch]
    if (measured.w != 0.0f && abs(tag * 255.0f - 2.5f) > 0.75f)
    {
        // One share stands for all channels, so behind smoke of another color a lamp can lose more of one
        // than the scene holds. The game's curve breaks on negative light.
        result = max(scene + Fo4HdrLightChange(scene, pixel, tag, measured), 0.0f);
    }
    return result;
}

// Auto White Balance, over everything the scene holds by now. Not capped: the game's mist leaves a pixel
// here and there that is no number, which min() would turn into the cap, the brightest white.
float3 Fo4HdrApplyAutoWhiteBalance(float3 color)
{
    float3 balanced = color;
    [branch]
    if (Fo4HdrSceneLight[0].w != 0.0f)
        balanced = color * Fo4HdrSceneLight[1].rgb;
    return balanced;
}

#endif
