// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_GT7_CONSTANTS_HLSLI
#define FO4ISOTOPE_GT7_CONSTANTS_HLSLI

// GT7's per-pixel constants as the CPU prepares them (Gt7ShaderConstants in
// include/FO4Isotope/tonemap/Gt7.hpp), three registers in GT7's 100-nit framebuffer
// units.
struct Fo4HdrGt7Constants
{
    // Toe strength, the shoulder's start, and the shoulder's A and B.
    float4 curve;
    // The shoulder's C, the toe's end (the sample's mid point), its reciprocal, and the peak.
    float4 shoulder;
    // The fade's gain and offset on ICtCp intensity, the blend ratio, and padding.
    float4 color;
};

#endif
