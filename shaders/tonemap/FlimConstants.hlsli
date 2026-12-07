// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_FLIM_CONSTANTS_HLSLI
#define FO4ISOTOPE_FLIM_CONSTANTS_HLSLI

// flim's per-pixel constants as the CPU folds them (FlimShaderConstants in
// include/FO4Isotope/tonemap/Flim.hpp), 80 registers.
struct Fo4HdrFlimConstants
{
    // The rows of the matrix into the extended gamut and of its inverse, acting on a
    // column of linear Rec.709 RGB.
    float4 inset[3];
    float4 outset[3];
    // xyz: the pre-exposure gain times the pre-formation filter.
    float4 preGain;
    // xyz: the print's backlight in the extended gamut.
    float4 backlight;
    // xyz: the reciprocal of the print's white.
    float4 whiteInverse;
    // xyz: the post-formation filter.
    float4 postFilter;
    // xyz: the normalized luminance weights; w: the black point.
    float4 weights;
    // The negative's exposure gain and density, then the print's.
    float4 stages;
    // 2^log2 minimum, log2 minimum, 1 / (log2 maximum - log2 minimum) and Midtone
    // Saturation's factor.
    float4 range;
    // The curve's toe: 1 / toe x, toe y, its power and toe x.
    float4 toe;
    // Its shoulder: 1 / (1 - shoulder x), 1 - shoulder y, its power and shoulder x.
    float4 shoulder;
    // Its straight part's slope and intercept, and the HDR gain's display weight, 0 in
    // SDR.
    float4 straight;
    // The HDR gain in stops over log2 Y from -12 to 0, 256 samples, four to a register.
    float4 gain[64];
};

#endif
