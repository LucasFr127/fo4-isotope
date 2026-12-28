// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the programs of Neon Surface Light share.

#ifndef FO4HDR_NEON_LIGHT_HLSLI
#define FO4HDR_NEON_LIGHT_HLSLI

#include "NeonTubeConstants.hlsli"

// NeonLightResources.hpp's NeonLightConstants.
cbuffer NeonLightConstants : register(b0)
{
    // The picture the neon was drawn to in pixels, and the finished scene's pixels for each of them.
    float2 NeonLightPicture;
    float2 NeonLightScenePerPixel;
    // For each pixel of the scene, the texels of the depth and of the other surfaces, and the way in the cast light.
    float2 NeonLightDepthScale;
    float2 NeonLightSurfaceScale;
    float2 NeonLightPlace;
    // Neon Surface Light as a fraction.
    float NeonLightStrength;
    float NeonLightUnused;
    // The first cell with tubes, then the first one that their light reaches.
    uint2 NeonLightTubes;
    uint2 NeonLightFirst;
    // How much of its light each draw casts, by its number. Below zero a name tells that any color of it is neon.
    float4 NeonLightShares[64];
};

static const float3 kNeonLuminance = float3(0.2126f, 0.7152f, 0.0722f);
// Distances in the levels are in this many units, which keeps them and their light in the range of 16 bits.
static const float kNeonFarUnits = 256.0f;

// How far ahead the game's depth is, in units. The first hundredth of its range is the first person's, which comes out
// nearer than anything else.
float NeonSurfaceAhead(float depth)
{
    const float4 place = float4(0.0f, 0.0f, depth * 1.01f - 0.01f, 1.0f);
    return dot(ClipToView[2], place) / dot(ClipToView[3], place);
}

#endif
