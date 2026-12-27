// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_HALATION_HLSLI
#define FO4HDR_HALATION_HLSLI

#include "LiveSettingsConstants.hlsli"
#include "LocalToneMapping.hlsli"
#include "SceneLighting.hlsli"

// The light coming back from the film's base, in the red and green layers, with a point at every
// corner of Local Tone Mapping's guide blocks. Null where Halation did not run.
Texture2D<float2> Fo4HdrHalationLight : register(t11);

// The pixel the light comes back to.
struct Fo4HdrHalationPixel
{
    float2 position;
    float3 scene;
    // The scene with the light controls, which the grid does not know.
    float3 lit;
    float exposure;
    float localGain;
    // Everything the scene was multiplied by in the tone map's color, except the local gain.
    float colorExposure;
};

float2 Fo4HdrHalationLayers(float3 light)
{
    return float2(dot(light, Fo4HdrHalationRedLayer.rgb), dot(light, Fo4HdrHalationGreenLayer.rgb));
}

// Each film layer gives up as much of the pixel's own light as the returned light brings, so an
// even area keeps its color. That light is taken as the grid holds it: without bloom, which is so
// wide that this blur would leave it as it is.
void Fo4HdrApplyHalation(inout float3 color, uint sceneWidth, Fo4HdrHalationPixel pixel, SamplerState bilinear)
{
    uint pointsWide, pointsHigh;
    Fo4HdrHalationLight.GetDimensions(pointsWide, pointsHigh);
    [branch]
    if (pointsWide > 1u)
    {
        const float block = Fo4HdrLocalToneMappingBlockSide(sceneWidth, pointsWide - 1u);
        const float2 light = Fo4HdrHalationLight.SampleLevel(
            bilinear, (pixel.position / block + 0.5f) / float2(pointsWide, pointsHigh), 0.0f);
        const float3 own =
            Fo4HdrHalationLimited(pixel.scene, pixel.exposure * Fo4HdrSceneExposureMultiplier) * pixel.localGain;
        float2 returned = pixel.colorExposure * (light - Fo4HdrHalationLayers(own));
        // A lamp the light controls dim gives up only a share of what it still shows, or it would lose its red.
        [branch]
        if ((Fo4HdrSurfaceControls & kFo4HdrSurfaceLights) != 0u)
            returned = returned < 0.0f ?
                returned * Fo4HdrHalationLayers(pixel.lit) / Fo4HdrHalationLayers(pixel.scene) : returned;
        color = max(color + returned.x * Fo4HdrHalationRedReturn.rgb + returned.y * Fo4HdrHalationGreenReturn.rgb,
            0.0f);
    }
}

#endif
