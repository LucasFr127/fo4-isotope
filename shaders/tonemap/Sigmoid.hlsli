// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: darktable developers
// Upstream: darktable-org/darktable@71da58bafcb96a4309f6d40055c706daf8af0560/src/iop/sigmoid.c
// Modified by FO4Isotope on 2026-12-07: an HLSL adaptation of the sigmoid module's
// per-pixel path, process_loglogistic_per_channel and process_loglogistic_rgb_ratio,
// in float on linear Rec.2020 with darktable's working space as the base primaries,
// from the curve and primaries matrices src/tonemap/Sigmoid.cpp fits.
// The CommonLib exceptions do not apply to this file.
#ifndef FO4ISOTOPE_SIGMOID_HLSLI
#define FO4ISOTOPE_SIGMOID_HLSLI

#include "SigmoidConstants.hlsli"

// DT_ONE_THIRD, the float nearest to 1/3.
static const float kFo4HdrSigmoidOneThird = 0.3333333432674407958984375f;

bool Fo4HdrSigmoidIsNan(float value)
{
    // A bit test keeps the NaN check under FXC's optimized arithmetic.
    return (asuint(value) & 0x7fffffffu) > 0x7f800000u;
}

// _generalized_loglogistic_sigmoid; a NaN takes the white target. The film response
// stops at 1e30, where its ratio already rounds to 1: D3D11 lets a GPU divide through
// a reciprocal and flushes denormals, so past a divisor of 2^126 the reciprocal
// becomes zero and white turns black. Both bases are never negative: abs only shows
// FXC pow's domain.
float Fo4HdrSigmoidCurve(float value, Fo4HdrSigmoidConstants sigmoid)
{
    const float filmResponse = min(pow(abs(sigmoid.curve0.w + max(value, 0.0f)), sigmoid.curve1.x), 1e30f);
    const float paperResponse = sigmoid.curve0.x *
        pow(abs(filmResponse / (sigmoid.curve0.z + filmResponse)), sigmoid.curve1.y);
    return Fo4HdrSigmoidIsNan(paperResponse) ? sigmoid.curve0.x : paperResponse;
}

float3 Fo4HdrSigmoidDesaturateNegatives(float3 value)
{
    const float average = max(kFo4HdrSigmoidOneThird * (value.r + value.g + value.b), 0.0f);
    const float minimum = min(value.r, min(value.g, value.b));
    const float saturation = minimum < 0.0f ? -average / (minimum - average) : 1.0f;
    return average + saturation * (value - average);
}

// _pixel_channel_order, case for case: the minimum, middle and maximum channels.
uint3 Fo4HdrSigmoidChannelOrder(float3 value)
{
    if (value.r >= value.g)
    {
        if (value.g > value.b) return uint3(2u, 1u, 0u);
        if (value.b > value.r) return uint3(1u, 0u, 2u);
        if (value.b > value.g) return uint3(1u, 2u, 0u);
        return uint3(2u, 1u, 0u);
    }
    if (value.r >= value.b) return uint3(2u, 0u, 1u);
    if (value.b > value.g) return uint3(0u, 1u, 2u);
    return uint3(0u, 2u, 1u);
}

float Fo4HdrSigmoidChannel(float3 value, uint index)
{
    return index == 0u ? value.r : (index == 1u ? value.g : value.b);
}

float3 Fo4HdrSigmoidPlace(uint3 order, float minimum, float middle, float maximum)
{
    float3 result;
    [unroll]
    for (uint channel = 0u; channel < 3u; ++channel)
        result[channel] = channel == order.x ? minimum : (channel == order.y ? middle : maximum);
    return result;
}

// _preserve_hue_and_energy: the naive mid-channel hue correction, constrained to the
// per-channel result's energy.
float3 Fo4HdrSigmoidPreserveHue(float3 value, float3 perChannel, uint3 order, float huePreservation)
{
    const float inMin = Fo4HdrSigmoidChannel(value, order.x);
    const float inMid = Fo4HdrSigmoidChannel(value, order.y);
    const float inMax = Fo4HdrSigmoidChannel(value, order.z);
    const float outMin = Fo4HdrSigmoidChannel(perChannel, order.x);
    const float outMid = Fo4HdrSigmoidChannel(perChannel, order.y);
    const float outMax = Fo4HdrSigmoidChannel(perChannel, order.z);
    const float chroma = inMax - inMin;
    const float midscale = chroma != 0.0f ? (inMid - inMin) / chroma : 0.0f;
    const float fullHueCorrection = outMin + (outMax - outMin) * midscale;
    const float naiveHueMid = (1.0f - huePreservation) * outMid + huePreservation * fullHueCorrection;

    const float perChannelEnergy = perChannel.r + perChannel.g + perChannel.b;
    const float naiveHueEnergy = outMin + naiveHueMid + outMax;
    const float inMinPlusMid = inMin + inMid;
    const float blendFactor = inMinPlusMid != 0.0f ? 2.0f * inMin / inMinPlusMid : 0.0f;
    const float energyTarget = blendFactor * perChannelEnergy + (1.0f - blendFactor) * naiveHueEnergy;

    if (naiveHueMid <= outMid)
    {
        const float correctedMid = ((1.0f - huePreservation) * outMid +
            huePreservation * (midscale * outMax + (1.0f - midscale) * (energyTarget - outMax))) /
            (1.0f + huePreservation * (1.0f - midscale));
        return Fo4HdrSigmoidPlace(order, energyTarget - outMax - correctedMid, correctedMid, outMax);
    }
    const float correctedMid = ((1.0f - huePreservation) * outMid +
        huePreservation * (outMin * (1.0f - midscale) + midscale * (energyTarget - outMin))) /
        (1.0f + huePreservation * midscale);
    return Fo4HdrSigmoidPlace(order, outMin, correctedMid, energyTarget - outMin - correctedMid);
}

float3 Fo4HdrSigmoidApplyRows(float4 rows[3], float3 value)
{
    return float3(dot(rows[0].xyz, value), dot(rows[1].xyz, value), dot(rows[2].xyz, value));
}

// process_loglogistic_per_channel: the curve on each channel of the inset primaries,
// hue restored, then back through the outset.
float3 Fo4HdrSigmoidPerChannel(float3 working, Fo4HdrSigmoidConstants sigmoid)
{
    const float3 rendering = Fo4HdrSigmoidApplyRows(
        sigmoid.baseToRendering, Fo4HdrSigmoidDesaturateNegatives(working));
    const float3 perChannel = float3(Fo4HdrSigmoidCurve(rendering.r, sigmoid),
        Fo4HdrSigmoidCurve(rendering.g, sigmoid), Fo4HdrSigmoidCurve(rendering.b, sigmoid));
    return Fo4HdrSigmoidApplyRows(sigmoid.renderingToBase, Fo4HdrSigmoidPreserveHue(
        rendering, perChannel, Fo4HdrSigmoidChannelOrder(rendering), sigmoid.curve1.z));
}

// process_loglogistic_rgb_ratio: the curve on the channel mean, then hyperbolic chroma
// compression toward the display's white and black targets.
float3 Fo4HdrSigmoidRgbRatio(float3 working, Fo4HdrSigmoidConstants sigmoid)
{
    const float epsilon = 1e-6f;
    const float3 positive = Fo4HdrSigmoidDesaturateNegatives(working);
    const float luma = kFo4HdrSigmoidOneThird * (positive.r + positive.g + positive.b);
    const float mappedLuma = Fo4HdrSigmoidCurve(luma, sigmoid);
    const float3 preOut = luma > 1e-9f ? mappedLuma / luma * positive : mappedLuma.xxx;
    const float pixelMin = min(preOut.r, min(preOut.g, preOut.b));
    const float pixelMax = max(preOut.r, max(preOut.g, preOut.b));
    const float borderWhite = (sigmoid.curve0.x - mappedLuma) / (pixelMax - mappedLuma + epsilon);
    const float borderBlack = (sigmoid.curve0.y - mappedLuma) / (pixelMin - mappedLuma - epsilon);
    const float displayBorderVsChroma = min(borderWhite, borderBlack);
    const float chromaVsMappingBorder = (mappedLuma - pixelMin) / (mappedLuma + epsilon);
    const float pixelChromaAdjustment = 1.0f / (chromaVsMappingBorder * displayBorderVsChroma + epsilon);
    const float hyperbolicChroma = 2.0f * chromaVsMappingBorder /
        (1.0f - chromaVsMappingBorder * chromaVsMappingBorder + epsilon) * pixelChromaAdjustment;
    const float hyperbolicZ = sqrt(hyperbolicChroma * hyperbolicChroma + 1.0f);
    const float chromaFactor = hyperbolicChroma / (1.0f + hyperbolicZ) * displayBorderVsChroma;
    return mappedLuma + chromaFactor * (preOut - mappedLuma);
}

// Sigmoid on linear Rec.2020: relative output, the target white at 1 times the
// headroom the curve was fitted for.
float3 Fo4HdrEvaluateSigmoid(float3 working, Fo4HdrSigmoidConstants sigmoid)
{
    float3 result;
    [branch] if (sigmoid.curve1.w > 0.5f)
        result = Fo4HdrSigmoidRgbRatio(working, sigmoid);
    else
        result = Fo4HdrSigmoidPerChannel(working, sigmoid);
    return result;
}

#endif
