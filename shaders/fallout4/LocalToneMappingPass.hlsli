// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The per-frame constants Local Tone Mapping's compute passes share; mirrors
// LocalToneMappingConstants in src/graphics/resources/LocalToneMappingResources.hpp.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_PASS_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_PASS_HLSLI

#include "LocalToneMapping.hlsli"

cbuffer Fo4HdrLocalToneMappingConstants : register(b0)
{
    // The Exposure EV multiplier the tone map applies, from the published b13.
    float Fo4HdrLocalToneMappingSceneExposure;
    // Highlight Exposure and Shadow Exposure in stops: the most each exposure may reach.
    float Fo4HdrLocalToneMappingHighlightExposureEv;
    float Fo4HdrLocalToneMappingShadowExposureEv;
    // Strength as a fraction.
    float Fo4HdrLocalToneMappingStrength;
    // How far this frame's measured reach moves the one the next frame uses; 1 replaces it.
    float Fo4HdrLocalToneMappingReachBlend;
    // The share of each pull-down that applies: 1 in SDR, less as an HDR display's headroom grows.
    float Fo4HdrLocalToneMappingHighlightWeight;
}

#endif
