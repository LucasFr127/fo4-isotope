// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the Tone Curve reads of b13, as ToneCurveShaderConstants in
// include/FO4Isotope/tonemap/ToneCurve.hpp fills it.
#ifndef FO4ISOTOPE_TONE_CURVE_CONSTANTS_HLSLI
#define FO4ISOTOPE_TONE_CURVE_CONSTANTS_HLSLI

struct Fo4HdrToneCurveConstants
{
    // 1 for the main curve and 2 for red's, green's and blue's; 0 for none.
    uint active;
    // How much the main curve also changes saturation, 0 to 1.
    float saturation;
    // How far the night's curves have come in; 0 by day.
    float nightShare;
    // How far the game has faded the picture to black, 0 to 1. SDR's curve comes before the fade.
    float fadeToBlack;
    // What all curves together and, in w, the main one alone make of black, as light.
    float4 black;
    // The inputs of eight points for each of the day's four curves and then of the night's, unused
    // ones out of reach, and from each point the cubic x + d(y + d(z + dw)) of the distance d from it.
    float4 inputs[16];
    float4 cubics[64];
};

#endif
