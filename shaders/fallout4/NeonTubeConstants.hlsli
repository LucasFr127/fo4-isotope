// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The constants of one neon draw, in NeonTubeResources.hpp's NeonTubeConstants.

#ifndef FO4HDR_NEON_TUBE_CONSTANTS_HLSLI
#define FO4HDR_NEON_TUBE_CONSTANTS_HLSLI

cbuffer NeonTubeConstants : register(b13)
{
    // This draw's number in the mask, never 0.
    uint NeonDraw;
    // Neon Roundness, 0 to 1.
    float NeonRoundness;
    // The drawn picture's size in pixels.
    float2 NeonPicture;
};

#endif
