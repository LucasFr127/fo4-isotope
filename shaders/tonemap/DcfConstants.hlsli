// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_DCF_CONSTANTS_HLSLI
#define FO4ISOTOPE_DCF_CONSTANTS_HLSLI

// 3DCF's per-pixel constants as the CPU folds them (DcfShaderConstants in
// include/FO4Isotope/tonemap/Dcf.hpp), 8 registers.
struct Fo4HdrDcfConstants
{
    // The tone scale's s2, m2, g and t1.
    float4 toneScale;
    // 100 nits over the normalizing luminance, the output scale, 1 for the monochrome
    // look, and 1 while Preserve Color ends with Ottosson's projection, else 0.
    float4 output;
    // The S-curve's contrast and pivot, the toe and shoulder powers.
    float4 curve;
    // Gamma's power, vibrance, chromatic boost and the highlight hue rotation.
    float4 grade;
    // Highlight roll-off, its threshold, the gamut knee and steepness.
    float4 rollOff;
    // The look's rows on working Rec.2020, blended by Look Intensity; the first row's w
    // is 1 while a look applies.
    float4 look[3];
};

#endif
