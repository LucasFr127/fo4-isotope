// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_SCENE_LIGHTING_HLSLI
#define FO4HDR_SCENE_LIGHTING_HLSLI

#include "LiveSettingsConstants.hlsli"

// Lamp Brightness, Highlight Strength or Light Contrast is off its default.
static const uint kFo4HdrSurfaceLights = 1u;
// Auto White Balance is above 0%.
static const uint kFo4HdrSurfaceWhiteBalance = 2u;

// SceneLightMeasure.cs.hlsl's results: the log2 of the scene's usual light, the surface texels per
// pixel each way, then 1; and Auto White Balance's gains. Every view here is null, and so reads 0, where
// the renderer did not find this frame's surfaces.
StructuredBuffer<float4> Fo4HdrSceneLight : register(t8);
// What the game's deferred composites make the lit surfaces from. The diffuse light is a third of
// what the paint gets.
Texture2D<float> Fo4HdrSurfaceDepth : register(t9);
Texture2D<float4> Fo4HdrSurfaceAlbedo : register(t12);
Texture2D<float4> Fo4HdrSurfaceDiffuse : register(t13);
Texture2D<float4> Fo4HdrSurfaceSpecular : register(t14);
Texture2D<float4> Fo4HdrSurfaceEmissive : register(t15);

float Fo4HdrMaximumChannel(float3 color)
{
    return max(color.r, max(color.g, color.b));
}

// What Lamp Brightness, Highlight Strength and Light Contrast change. The game draws fog, glass, smoke
// and effects over the lit surfaces, so each control adds only what it changes in the surface, by the
// share of the surface that still shows.
float3 Fo4HdrLightChange(float3 scene, float3 paint, float3 specular, int3 texel, float stopsFromUsual)
{
    // The game never clears what surfaces emit, so in the sky the texture still holds the lamps of
    // earlier frames.
    const float3 emitted = Fo4HdrSurfaceDepth.Load(texel) < 1.0f ? Fo4HdrSurfaceEmissive.Load(texel).rgb : 0.0f;
    const float share = saturate(Fo4HdrMaximumChannel(scene) /
        max(Fo4HdrMaximumChannel(paint + specular + emitted), 1.0e-6f));
    // Two stops at most, so that a lamp's own surroundings and a pitch-dark corner stay in range.
    const float level = clamp(exp2(Fo4HdrLightContrast * stopsFromUsual), 0.25f, 4.0f);
    return share * (Fo4HdrLampBrightnessChange * emitted +
        (level * (1.0f + Fo4HdrHighlightStrengthChange) - 1.0f) * specular + (level - 1.0f) * paint);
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
        const int3 texel = int3(pixel * measured.yz, 0);
        // The bound keeps an overflowed light finite where its control is at the default.
        const float3 light = 3.0f * min(Fo4HdrSurfaceDiffuse.Load(texel).rgb, 65504.0f);
        const float3 specular = min(Fo4HdrSurfaceSpecular.Load(texel).rgb, 65504.0f);
        const float3 paint = Fo4HdrSurfaceAlbedo.Load(texel).rgb * light;
        const float level = dot(light, float3(0.2126f, 0.7152f, 0.0722f));
        // One share stands for all channels, so behind smoke of another color a lamp can lose more of one
        // than the scene holds. The game's curve breaks on negative light.
        const float3 change =
            Fo4HdrLightChange(scene, paint, specular, texel, log2(max(level, 1.0e-4f)) - measured.x);
        result = max(scene + change, 0.0f);
    }
    return result;
}

// Auto White Balance, over everything the scene holds by now.
float3 Fo4HdrApplyAutoWhiteBalance(float3 color)
{
    float3 balanced = color;
    [branch]
    if (Fo4HdrSceneLight[0].w != 0.0f)
        balanced = min(color * Fo4HdrSceneLight[1].rgb, 65504.0f);
    return balanced;
}

#endif
