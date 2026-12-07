// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_SIGMOID_CONSTANTS_HLSLI
#define FO4ISOTOPE_SIGMOID_CONSTANTS_HLSLI

// Sigmoid's per-pixel constants as the CPU fits them (SigmoidShaderConstants in
// include/FO4Isotope/tonemap/Sigmoid.hpp), eight registers.
struct Fo4HdrSigmoidConstants
{
    // The white and black targets, the paper exposure and the film fog.
    float4 curve0;
    // The film and paper powers, hue preservation and 1 for RGB Ratio.
    float4 curve1;
    // The rows of the base-to-rendering and rendering-to-base matrices, acting on a
    // column of linear Rec.2020 RGB; Per Channel only.
    float4 baseToRendering[3];
    float4 renderingToBase[3];
};

#endif
