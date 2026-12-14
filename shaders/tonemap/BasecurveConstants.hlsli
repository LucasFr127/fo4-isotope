// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_BASECURVE_CONSTANTS_HLSLI
#define FO4ISOTOPE_BASECURVE_CONSTANTS_HLSLI

// A base curve workflow's constants as the CPU folds them (BasecurveShaderConstants in
// include/FO4Isotope/tonemap/Basecurve.hpp), 88 registers.
struct Fo4HdrBasecurveConstants
{
    // The look's rows, blended by Look Intensity, from linear Rec.709 scene RGB to the
    // looked BT.2020 working values, the input gain included, or from the curve's output
    // while it applies. The first row's w is 1 while a look applies.
    float4 look[3];
    // Saturation Balance, and Cinematic DRT's Contrast power, Highlight Gain plus 1.189 and
    // saturation gate power.
    float4 stage;
    // Highlight Hue/Sat, Highlight Roll-off, Cinematic DRT's HDR gain weight, 0 in SDR,
    // and Kinematic's and Dynamic's Shadow Correction exponent.
    float4 highlights;
    // Kinematic's and Dynamic's curve: the final step's ceiling over SDR white, the fit's
    // input scale, the tone scale's input over the fit's, 0 while the fit runs (SDR), and 1
    // for Hill's fit; then, while the fitted ACES 1.1 tone scale replaces the fit (HDR), its
    // log10 nits and slope at each of its 11 knots, two knots to a register.
    float4 toneScale[7];
    // Cinematic DRT's HDR gain in stops over scene stops 0 to 16 above 0.18, 256 samples,
    // four to a register.
    float4 gain[64];
    // Saturation Boost, then 1 while Preserve Color ends Kinematic or Dynamic with Ottosson's
    // projection, else 0; the other lanes are free.
    float4 saturation;
    // Gamut Compression's distance thresholds for red, green and blue and its strength,
    // then its curve's scales for the same channels.
    float4 gamut[2];
    // The base curve's own curve before the look: each point's input, output and slope, one to
    // a register, the registers past the last point at an input of 2; then 1 while the curve
    // applies, else 0, its value at 1 and the power that continues it above 1.
    float4 curvePoints[8];
    float4 curveTail;
};

#endif
