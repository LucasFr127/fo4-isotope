// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_HALATION_HLSLI
#define FO4HDR_HALATION_HLSLI

#include "LiveSettingsConstants.hlsli"

// The light coming back from the film's base, in the red and green layers, with a point at every
// corner of Local Tone Mapping's guide blocks. Null where Halation did not run.
Texture2D<float2> Fo4HdrHalationLight : register(t11);

// Each film layer gives up as much of the pixel's own light as the returned light brings, so an
// even area keeps its color. `lit` is the pixel's scene light times the local gain, as the grid
// holds it: without bloom, which is so wide that this blur would leave it as it is.
void Fo4HdrApplyHalation(
    inout float3 color, float2 pixel, uint sceneWidth, float3 lit, float exposure, SamplerState bilinear)
{
    uint pointsWide, pointsHigh;
    Fo4HdrHalationLight.GetDimensions(pointsWide, pointsHigh);
    [branch]
    if (pointsWide > 1u)
    {
        const uint blocksWide = pointsWide - 1u;
        // In integers, for Fo4HdrLocalToneMappingGainAt's reason.
        const uint block = (sceneWidth + blocksWide - 1u) / blocksWide;
        const float2 light = Fo4HdrHalationLight.SampleLevel(
            bilinear, (pixel / float(block) + 0.5f) / float2(pointsWide, pointsHigh), 0.0f);
        const float2 returned = exposure *
            (light - float2(dot(lit, Fo4HdrHalationRedLayer.rgb), dot(lit, Fo4HdrHalationGreenLayer.rgb)));
        color = max(color + returned.x * Fo4HdrHalationRedReturn.rgb + returned.y * Fo4HdrHalationGreenReturn.rgb,
            0.0f);
    }
}

#endif
