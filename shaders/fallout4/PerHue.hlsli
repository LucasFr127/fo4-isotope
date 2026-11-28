// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Thatcher Freeman
// Copyright Lucas Farias
// Upstream: thatcherfreeman/utility-dctls@a495531de3e4704a0a6e0113daa69be303172ed0/Effects/Smooth Tetra Skin.dctl
// Linear-only bounded adaptation for FO4Isotope. Hue Range sets the Polar
// Smoothness, Brightness weighs its stops by chroma squared without the neutral
// plane, the result keeps the input's luminance times Brightness's gain, and the
// Saturation and Value Masks blend the result with its input. The cylindrical
// conversion is attributed by the upstream source to Juan Pablo Zambrano.
// Upstream: thatcherfreeman/utility-dctls@e78315c3600e23409f0f0cd7e1212af73323cbcb/Operations/Luminance Qualifier.dctl
// Modification: its smoothstep in stops, four stops wide around 0.18, is the Value Mask.
#ifndef FO4HDR_PER_HUE_HLSLI
#define FO4HDR_PER_HUE_HLSLI

#include "ImageControls.hlsli"

static const float kFo4HdrPerHueNeutralWidth = 0.1f;
static const float kFo4HdrPerHueMaximumFp16 = 65504.0f;
// Orange sits at 20 degrees, where orange and skin fall in this hue, rather than the
// upstream 30, which is amber; Smooth Tetra Skin's own skin-hue setting moves it there.
static const float2 kFo4HdrPerHueCenters[7] = {
    float2(1.0f, 0.0f),
    float2(0.9396926208f, 0.3420201433f),
    float2(0.5f, 0.8660254038f),
    float2(-0.5f, 0.8660254038f),
    float2(-1.0f, 0.0f),
    float2(-0.5f, -0.8660254038f),
    float2(0.5f, -0.8660254038f)
};

float4 Fo4HdrPerHueRegion(uint index)
{
    if (index == 0u) return Fo4HdrPerHueRed;
    if (index == 1u) return Fo4HdrPerHueOrange;
    if (index == 2u) return Fo4HdrPerHueYellow;
    if (index == 3u) return Fo4HdrPerHueGreen;
    if (index == 4u) return Fo4HdrPerHueCyan;
    if (index == 5u) return Fo4HdrPerHueBlue;
    return Fo4HdrPerHueMagenta;
}

// Brightness weighs its stops by chroma, (max - min) / max, squared: Jed Smith's
// n6_chroma_value chroma strength at its default. It is full on every pure hue, where the
// upstream saturation weight gave pure secondaries half, and flat at gray, so this lane
// needs no neutral plane.
float3 Fo4HdrPerHueAdjustment(float2 hueDirection, float saturation, float chroma)
{
    float exponents[7];
    float maximumExponent = -3.402823466e+38f;
    [unroll]
    for (uint index = 0u; index < 7u; ++index)
    {
        exponents[index] = Fo4HdrPerHuePolarSmoothness * dot(hueDirection,
            kFo4HdrPerHueCenters[index]);
        maximumExponent = max(maximumExponent, exponents[index]);
    }
    float weightSum = 0.0f;
    float3 adjustment = 0.0f;
    [unroll]
    for (uint regionIndex = 0u; regionIndex < 7u; ++regionIndex)
    {
        const float weight = exp(exponents[regionIndex] - maximumExponent);
        const float4 region = Fo4HdrPerHueRegion(regionIndex);
        adjustment += weight * region.xyz;
        weightSum += weight;
    }
    adjustment /= weightSum;

    // Validated hue limits bound this weighted angle to +/-10 degrees.
    // Small-angle series avoid SM5 sincos approximation error being amplified
    // when a nearly zero RGB channel is reconstructed from opposing terms.
    const float angleSquared = adjustment.x * adjustment.x;
    const float sine = adjustment.x * (1.0f + angleSquared *
        (-1.0f / 6.0f + angleSquared *
            (1.0f / 120.0f - angleSquared / 5040.0f)));
    const float cosine = 1.0f + angleSquared *
        (-1.0f / 2.0f + angleSquared *
            (1.0f / 24.0f - angleSquared / 720.0f));
    const float2 outputDirection = float2(
        hueDirection.x * cosine - hueDirection.y * sine,
        hueDirection.y * cosine + hueDirection.x * sine);
    const float outputSaturation = saturation * adjustment.y;
    return float3(outputDirection * outputSaturation, chroma * chroma * adjustment.z);
}

// How much of one mask's selection applies: none at 0, all of it at 1 or -1.
float Fo4HdrPerHueMaskWeight(float selection, float amount)
{
    return lerp(1.0f, amount > 0.0f ? selection : 1.0f - selection, abs(amount));
}

// Saturation Mask over (max - min) / max and Value Mask over the stops of
// luminance around 0.18: positive selects saturated or bright colors, negative
// dull or dark ones.
float Fo4HdrPerHueSelectionWeight(float3 color)
{
    const float largest = max(color.r, max(color.g, color.b));
    const float smallest = min(color.r, min(color.g, color.b));
    const float saturated = smoothstep(0.0f, 1.0f, (largest - smallest) / largest);
    const float bright = Fo4HdrBrightMask(dot(color, kBt709Luma), kFo4HdrImagePivot);
    return Fo4HdrPerHueMaskWeight(saturated, Fo4HdrPerHueSaturationMask) *
        Fo4HdrPerHueMaskWeight(bright, Fo4HdrPerHueValueMask);
}

float3 Fo4HdrApplyPerHue(float3 inputColor)
{
    // Like the CPU reference, leave grays and colors with a negative channel alone: the
    // SDR path can pass raw scene values through neutral image controls, and a negative
    // luminance target would turn the result black.
    if (Fo4HdrPerHueActive == 0u ||
        min(inputColor.r, min(inputColor.g, inputColor.b)) < 0.0f ||
        (inputColor.r == inputColor.g && inputColor.g == inputColor.b))
        return inputColor;

    const float inputScale = max(inputColor.r,
        max(inputColor.g, inputColor.b));
    if (!(inputScale > 0.0f) || inputScale != inputScale)
        return inputColor;
    const float3 normalized = inputColor / inputScale;
    const float mean = (normalized.r + normalized.g + normalized.b) / 3.0f;
    if (!(mean > 0.0f) || mean != mean) return inputColor;
    const float a = normalized.r - 0.5f * normalized.g -
        0.5f * normalized.b;
    const float b = 0.8660254038f * (normalized.g - normalized.b);
    const float2 chroma = float2(a, b) / mean;
    const float chromaLength = length(chroma);
    if (!(chromaLength > 0.0f)) return inputColor;
    const float2 hueDirection = chroma / chromaLength;
    const float saturation = chromaLength / 3.0f;

    const float3 unsmooth = Fo4HdrPerHueAdjustment(hueDirection, saturation,
        1.0f - min(normalized.r, min(normalized.g, normalized.b)));
    const float2 inputAb = hueDirection * saturation;
    const float2 plane = Fo4HdrPerHuePlaneA.xy * inputAb.x +
        Fo4HdrPerHuePlaneB.xy * inputAb.y;
    const float bump = exp2(-saturation * saturation /
        (kFo4HdrPerHueNeutralWidth * kFo4HdrPerHueNeutralWidth));
    const float3 outputAbz = float3(lerp(unsmooth.xy, plane, bump), unsmooth.z);
    const float outputMean = mean * exp2(outputAbz.z);
    // outputAbz.xy already contains direction times saturation. Retain it
    // directly to avoid a normalize/rescale round trip near zero RGB channels.
    float3 result = float3(
        outputMean * (1.0f + 2.0f * outputAbz.x),
        outputMean * (1.0f - outputAbz.x + 1.7320508076f * outputAbz.y),
        outputMean * (1.0f - outputAbz.x - 1.7320508076f * outputAbz.y));
    if (any(result != result) || any(abs(result) > 3.402823466e+38f))
        return inputColor;
    const float minimum = min(result.r, min(result.g, result.b));
    if (minimum < 0.0f)
    {
        const float safeMean = (result.r + result.g + result.b) / 3.0f;
        const float denominator = safeMean - minimum;
        if (!(safeMean > 0.0f) || !(denominator > 0.0f))
            return inputColor;
        // Algebraically the same neutral-axis contraction; the minimum
        // channel becomes exact zero without subtracting nearly equal terms.
        result = (result - minimum.xxx) * (safeMean / denominator);
    }
    result *= inputScale;
    if (any(result != result) || any(abs(result) > 3.402823466e+38f))
        return inputColor;
    // Hue and Saturation keep luminance, as OpenColorIO's GradingHueCurve does, and
    // Brightness scales it by its gain; the opponent plane alone keeps the RGB mean, which
    // brightened desaturated blues by more than a stop. One positive scale keeps the hue
    // and the nonnegative channels.
    const float resultLuminance = dot(result, kBt709Luma);
    if (resultLuminance > 0.0f)
        result *= dot(inputColor, kBt709Luma) * (outputMean / mean) / resultLuminance;
    const float maximum = max(result.r, max(result.g, result.b));
    if (maximum > kFo4HdrPerHueMaximumFp16)
        result *= kFo4HdrPerHueMaximumFp16 / maximum;
    [branch] if (Fo4HdrPerHueSaturationMask != 0.0f || Fo4HdrPerHueValueMask != 0.0f)
        result = lerp(inputColor, result, Fo4HdrPerHueSelectionWeight(inputColor));
    return max(result, 0.0f);
}

#endif
