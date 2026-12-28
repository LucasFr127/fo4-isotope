// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The per-frame constants that Local Tone Mapping's compute passes and Halation's share, which
// mirror LocalToneMappingConstants in src/graphics/resources/LocalToneMappingResources.hpp, and
// the game's exposure, from which Local Tone Mapping takes its mid grey.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_PASS_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_PASS_HLSLI

#include "AutoExposure.hlsli"
#include "LocalToneMapping.hlsli"

cbuffer Fo4HdrLocalToneMappingConstants : register(b0)
{
    // The Exposure EV multiplier the tone map applies, from the published b13.
    float Fo4HdrLocalToneMappingSceneExposure;
    // Highlight Exposure and Shadow Exposure in stops: the most each exposure may reach.
    float Fo4HdrLocalToneMappingHighlightExposureEv;
    float Fo4HdrLocalToneMappingShadowExposureEv;
    // Middle Gray as a factor on the stage's mid grey: 2 to the power of its stops.
    float Fo4HdrLocalToneMappingMiddleGrayScale;
    // How far this frame's measured reach moves the one the next frame uses; 1 replaces it.
    float Fo4HdrLocalToneMappingReachBlend;
    // The share of each pull-down that applies: 1 in SDR, less as an HDR display's headroom grows.
    float Fo4HdrLocalToneMappingHighlightWeight;
    // Shadow Threshold and Highlight Threshold: how far under and over mid grey, in stops, a
    // region must sit before the shadow or the highlight exposure opens for it.
    float Fo4HdrLocalToneMappingShadowThresholdEv;
    float Fo4HdrLocalToneMappingHighlightThresholdEv;
    // Regional Contrast: the share of the coarser reconstruction at a level that takes only
    // part of it, and the exponent on RTX Remix's local contrast boost.
    float Fo4HdrLocalToneMappingRegionalShare;
    float Fo4HdrLocalToneMappingContrastBoost;
    // The pixels the tone map draws from the scene's top-left corner: the whole scene, or the
    // render size under dynamic resolution.
    uint2 Fo4HdrLocalToneMappingRegion;
    // Halation's film: what its red and green layers see of a scene color.
    float3 Fo4HdrHalationRedLayer;
    // The side of a guide block in pixels.
    uint Fo4HdrHalationBlock;
    float3 Fo4HdrHalationGreenLayer;
    // Pip-Boy Brightness as a factor.
    float Fo4HdrPipBoyBrightness;
    // Half of Halation's blur from its middle outward, two readings to a register: an offset in
    // grid points, then a weight.
    float4 Fo4HdrHalationReadings[3];
    // The grid point at the far corner of the last guide block the tone map draws.
    uint2 Fo4HdrHalationLastPoint;
    // Dark Places and Bright Places, as the tone map has them in b13.
    float2 Fo4HdrLocalToneMappingPlaces;
}

#define FO4HDR_HALATION_READINGS 6u

float2 Fo4HdrHalationReading(uint index)
{
    const float4 pair = Fo4HdrHalationReadings[index / 2u];
    return index % 2u == 0u ? pair.xy : pair.zw;
}

// The tone map's own constants, bound at b2 as the game's tone map reads them.
cbuffer Fo4HdrGameExposureConstants : register(b2)
{
    float4 Fo4HdrUnusedGameConstants;
    // The ImageSpace's Auto Exposure Max, Auto Exposure Min and Middle Gray, then Tonemap E.
    float4 Fo4HdrExposureBounds;
}

// What the tone map divides Middle Gray by: its 1x1 measured luminance plus 0.001.
float Fo4HdrLocalToneMappingMeasured(Texture2D<float4> measuredExposure)
{
    return 0.00100000005f + measuredExposure.Load(int3(0, 0, 0)).x;
}

// The exposure for that luminance without our settings: Middle Gray over it, within Auto
// Exposure Min and Max. HLSL's clamp lets the Max win over a larger Min, as the game's does.
float Fo4HdrLocalToneMappingPlainExposure(float measured)
{
    return clamp(Fo4HdrExposureBounds.z / measured, Fo4HdrExposureBounds.y, Fo4HdrExposureBounds.x);
}

// The tone map's exposure: the same as Dark Places and Bright Places change it.
float Fo4HdrLocalToneMappingGameExposure(float measured)
{
    return Fo4HdrAutoExposure(
        Fo4HdrLocalToneMappingPlainExposure(measured), Fo4HdrExposureBounds.xy, Fo4HdrLocalToneMappingPlaces);
}

// The scene level the stage leaves as it is: the key, which is where an exposure
// puts the luminance measured, kept between 0.18 and the ImageSpace's Middle Gray, then moved
// by Middle Gray. The game's own exposure puts it at that Middle Gray while inside its bounds.
// So a frame the game keys brighter or darker than 0.18 keeps its key, and one a bound holds
// past 0.18 is judged as at 0.18. A Middle Gray or key that is not a positive finite number
// gives 0.18.
float Fo4HdrLocalToneMappingGreyForKey(float key)
{
    const float middleGray = Fo4HdrExposureBounds.z;
    const float aim = Fo4HdrLocalToneMappingFinite(middleGray) && middleGray > 0.0f ? middleGray : 0.18f;
    const float grey = Fo4HdrLocalToneMappingFinite(key) ? clamp(key, min(aim, 0.18f), max(aim, 0.18f)) : 0.18f;
    return grey * Fo4HdrLocalToneMappingMiddleGrayScale;
}

float Fo4HdrLocalToneMappingMidGrey(float measured)
{
    return Fo4HdrLocalToneMappingGreyForKey(Fo4HdrLocalToneMappingGameExposure(measured) * measured);
}

// The proxy exposure the fusion judges exposures at: Remix's, which puts a 0.18 scene grey
// near display 0.47, scaled so the stage's mid grey lands there instead.
float Fo4HdrLocalToneMappingAnchoredExposure(float midGrey)
{
    return Fo4HdrLocalToneMappingProxyExposure * 0.18f / midGrey;
}

#endif
