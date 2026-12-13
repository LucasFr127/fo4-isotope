// SPDX-License-Identifier: Apache-2.0
// SPDX-FileCopyrightText: Copyright (C) 2020 The Android Open Source Project
//
// Upstream: google/filament@95f846f183181632922ebd81d78c853d46ffa649/filament/src/details/ColorGrading.cpp
// Source SHA-256:
// 4f59b2deb66deb8d63f4cab04e46da15db11e3618f5bdae79f6d43b83f17d488.
// luminanceScaling, lines 591-618, after Troy Sobotka, 2021, "EVILS - Exposure Value
// Invariant Luminance Scaling".
// Modified by FO4Isotope: ported from C++ to HLSL. The tone mapper's luminance is the
// luminance of the operator's response to gray at the color's luminance, in units of the
// display peak, and the result returns to the peak and to that response's neutral tint.
#ifndef FO4ISOTOPE_COLOR_PROCESSING_EVILS_HLSLI
#define FO4ISOTOPE_COLOR_PROCESSING_EVILS_HLSLI

// FLT_MIN, which the upstream divisions are bounded by.
static const float kFo4HdrEvilsFloatMinimum = 1.17549435e-38f;

// Keeps the color's chromaticity at the tone-mapped luminance; what the color cannot carry
// at full saturation goes to the channels' reserves, toward white.
float3 Fo4HdrColorProcessingEvils(float3 color, float3 gray, float peak, float3 luminanceWeights)
{
    const float grayLuminance = dot(gray, luminanceWeights);
    const float luminanceOut = saturate(grayLuminance / peak);

    const float maximum = max(color.r, max(color.g, color.b));
    const float3 chromaRatio = max(color / maximum, 0.0f);
    const float chromaRatioLuminance = dot(chromaRatio, luminanceWeights);

    const float3 maxReserves = 1.0f - chromaRatio;
    const float maxReservesLuminance = dot(maxReserves, luminanceWeights);

    const float luminanceDifference = max(luminanceOut - chromaRatioLuminance, 0.0f);
    const float scaledLuminanceDifference =
        luminanceDifference / max(maxReservesLuminance, kFo4HdrEvilsFloatMinimum);

    const float chromaScale = (luminanceOut - luminanceDifference) /
        max(chromaRatioLuminance, kFo4HdrEvilsFloatMinimum);

    const float3 scaled = chromaScale * chromaRatio + scaledLuminanceDifference * maxReserves;
    return scaled * peak * (gray / max(grayLuminance, kFo4HdrEvilsFloatMinimum));
}

#endif
