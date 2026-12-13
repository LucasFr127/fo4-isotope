// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_COLOR_PROCESSING_CONSTANTS_HLSLI
#define FO4ISOTOPE_COLOR_PROCESSING_CONSTANTS_HLSLI

// Color Processing's lanes as the CPU fills them (SetColorProcessingLanes), two registers.
struct Fo4HdrColorProcessingConstants
{
    // 0 keeps the tone mapper's own color; 1 MaxRGB, 2 EVILS, 3 LPM.
    uint method;
    // How much of the tone mapper's color the method replaces, 0 to 1.
    float amount;
    // MaxRGB's Path to White: Lottes' crosstalk exponent, and 1 while it fades nothing.
    float crosstalk;
    uint pathToWhiteOff;
    // MaxRGB's Cross Saturation, 1 for Lottes' direct path to white.
    float crossSaturation;
    // LPM's crosstalk per channel; only their ratios matter.
    float3 lpmCrosstalk;
};

#endif
