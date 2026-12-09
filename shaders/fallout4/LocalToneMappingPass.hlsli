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
    // 2^-Highlight Exposure and 2^Shadow Exposure.
    float Fo4HdrLocalToneMappingHighlightFactor;
    float Fo4HdrLocalToneMappingShadowFactor;
    // Strength as a fraction.
    float Fo4HdrLocalToneMappingStrength;
    // Weight of this frame in the running average; 1 restarts it.
    float Fo4HdrLocalToneMappingHistoryBlend;
    float3 Fo4HdrLocalToneMappingReserved;
}

#endif
