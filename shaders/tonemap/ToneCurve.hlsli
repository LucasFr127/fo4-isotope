// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Tone Curve, on the tone-mapped picture. src/tonemap/ToneCurve.cpp has the same
// scale and fits the curves.
#ifndef FO4ISOTOPE_TONE_CURVE_HLSLI
#define FO4ISOTOPE_TONE_CURVE_HLSLI

#include "../output/DisplayMath.hlsli"
#include "ToneCurveConstants.hlsli"

// What counts as white in HDR.
static const float kFo4HdrToneCurveWhiteNits = 203.0f;
static const float kFo4HdrToneCurveOffset = -0.29608083f;
static const float kFo4HdrToneCurveStep = 1.055f / 2.4f * (1.0f + kFo4HdrToneCurveOffset);

// sRGB's codes for light up to white, both 1, and a logarithm above it.
float3 Fo4HdrToneCurveLevel(float3 light)
{
    const float3 code = light <= 0.0031308f ? 12.92f * light : 1.055f * pow(max(light, 0.0f), 1.0f / 2.4f) - 0.055f;
    const float3 above = 1.0f +
        kFo4HdrToneCurveStep * log((max(light, 1.0f) + kFo4HdrToneCurveOffset) / (1.0f + kFo4HdrToneCurveOffset));
    return light < 1.0f ? code : above;
}

float3 Fo4HdrToneCurveLight(float3 level)
{
    const float3 linearLight =
        level <= 0.04045f ? level / 12.92f : pow((max(level, 0.0f) + 0.055f) / 1.055f, 2.4f);
    const float3 above = (1.0f + kFo4HdrToneCurveOffset) * exp((level - 1.0f) / kFo4HdrToneCurveStep) -
        kFo4HdrToneCurveOffset;
    return level < 1.0f ? linearLight : above;
}

// One of the eight curves at a level of at least 0, where each has its first point.
float Fo4HdrToneCurveOf(Fo4HdrToneCurveConstants curves, uint curve, float level)
{
    const float4 later = curves.inputs[curve * 2u + 1u];
    const bool isLater = level >= later.x;
    const float4 inputs = isLater ? later : curves.inputs[curve * 2u];
    const float4 reached = step(inputs, level);
    const float4 starts = reached * inputs;
    const float start = max(max(starts.x, starts.y), max(starts.z, starts.w));
    const float4 cubic = curves.cubics[curve * 8u + (isLater ? 4u : 0u) + (uint)dot(reached, 1.0f) - 1u];
    const float along = level - start;
    return cubic.x + along * (cubic.y + along * (cubic.z + along * cubic.w));
}

// 0 for the main curve, then red's, green's and blue's, at dusk between the day's and the night's.
float Fo4HdrToneCurveAt(Fo4HdrToneCurveConstants curves, uint curve, float level)
{
    float value = Fo4HdrToneCurveOf(curves, curve, level);
    [branch] if (curves.nightShare > 0.0f)
        value = lerp(value, Fo4HdrToneCurveOf(curves, curve + 4u, level), curves.nightShare);
    return value;
}

// The curves on light, where 1 is white. The main one maps the largest and the smallest channel and
// leaves the third where it lies between them, which keeps the hue, or by less saturation scales the
// color as a whole. A channel below black, of a color outside BT.709, keeps its share of the color.
float3 Fo4HdrToneCurveColor(float3 light, Fo4HdrToneCurveConstants curves)
{
    float3 inside = clamp(light, 0.0f, 65504.0f);
    const float highest = max(inside.r, max(inside.g, inside.b));
    [branch] if ((curves.active & 1u) != 0u)
    {
        const float lowest = min(inside.r, min(inside.g, inside.b));
        const float2 levels = Fo4HdrToneCurveLevel(float3(highest, lowest, lowest)).xy;
        const float2 ends = Fo4HdrToneCurveLight(float3(
            Fo4HdrToneCurveAt(curves, 0u, levels.x), Fo4HdrToneCurveAt(curves, 0u, levels.y).xx)).xy;
        const float black = curves.black.w;
        const float3 kept = black + inside * ((ends.x - black) / max(highest, 1.0e-9f));
        const float3 full = ends.y + (inside - lowest) * ((ends.x - ends.y) / max(highest - lowest, 1.0e-9f));
        inside = lerp(kept, full, curves.saturation);
    }
    [branch] if ((curves.active & 2u) != 0u)
    {
        const float3 levels = Fo4HdrToneCurveLevel(inside);
        inside = Fo4HdrToneCurveLight(float3(Fo4HdrToneCurveAt(curves, 1u, levels.r),
            Fo4HdrToneCurveAt(curves, 2u, levels.g), Fo4HdrToneCurveAt(curves, 3u, levels.b)));
    }
    const float3 risen = inside - curves.black.rgb;
    const float gain = max(risen.r, max(risen.g, risen.b)) / max(highest, 1.0e-9f);
    return inside + min(light, 0.0f) * gain;
}

// The curves on HDR's BT.2020 nits. What they make of black goes with the game's fade to black, which
// would end in gray otherwise.
float3 Fo4HdrToneCurveNits(float3 bt2020Nits, float displayPeakNits, Fo4HdrToneCurveConstants curves)
{
    const float3 light = Fo4HdrReducePrimaries(bt2020Nits) / kFo4HdrToneCurveWhiteNits;
    const float3 curved = Fo4HdrToneCurveColor(light, curves) - curves.fadeToBlack * curves.black.rgb;
    const float3 result = max(Fo4HdrExpandPrimaries(curved), 0.0f) * kFo4HdrToneCurveWhiteNits;
    return result * min(1.0f, displayPeakNits / max(max(result.r, max(result.g, result.b)), 1.0e-6f));
}

#endif
