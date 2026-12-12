// SPDX-License-Identifier: MIT
// Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
//
// Upstream: GPUOpen-Effects/FidelityFX-LPM@ed6ecd5b8963d2ec24603809b90ecfa00a1c3614/ffx-lpm/ffx_lpm.h
// Source SHA-256:
// 7a7c0f376c89bcecd51fe8a5d8ba3b34ec59841e9915cb5b3e16ee87e9448c4d.
// LpmMap, lines 727-811, of LUMA PRESERVING MAPPER 1.20200225.
// Modified by FO4Isotope: ported from the ffx_a.h dialect to HLSL for one color already in
// the output primaries, without LPM's own tone curve, soft gamut fall-off, saturation
// powers or conversions. The target luma is the luminance of the operator's response to
// gray at the color's luminance, in units of the display peak, and the result returns to
// the peak and to that response's neutral tint. The crosstalk is LPM's setup example
// {1, 1/2, 1/32}. The ratio is bounded at zero, and the crosstalk divisor above it, since
// the gray response can reach the peak where LPM's own curve stays below it.
// See THIRD_PARTY_NOTICES.md for the MIT permission text.
#ifndef FO4ISOTOPE_COLOR_HANDLING_LPM_HLSLI
#define FO4ISOTOPE_COLOR_HANDLING_LPM_HLSLI

static const float3 kFo4HdrLpmCrosstalk = float3(1.0f, 1.0f / 2.0f, 1.0f / 32.0f);
static const float kFo4HdrLpmFloatMinimum = 1.17549435e-38f;

// Keeps the color's ratios at the tone-mapped luma; over-exposure shapes toward white
// through the crosstalk, warm before blue.
float3 Fo4HdrColorHandlingLpm(float3 color, float3 gray, float peak, float3 lumaWeights)
{
    const float grayLuminance = dot(gray, lumaWeights);
    const float luma = saturate(grayLuminance / peak);
    // Original RGB ratio, max 1.
    const float maximum = max(color.r, max(color.g, color.b));
    const float3 ratio = max(color / maximum, 0.0f);
    // Ratio scaler required to hit the target luma, limited to not clip.
    const float ratioScale = saturate(luma / dot(ratio, lumaWeights));
    float3 mapped = saturate(ratio * ratioScale);
    // Capability per channel to increase value, with the crosstalk factor.
    const float3 cap = kFo4HdrLpmCrosstalk - kFo4HdrLpmCrosstalk * mapped;
    // Luma to add to the channels that did not clip, keeping the over-exposure ratios.
    float lumaAdd = saturate(luma - dot(mapped, lumaWeights));
    const float t = lumaAdd / max(dot(cap, lumaWeights), kFo4HdrLpmFloatMinimum);
    mapped = saturate(t * cap + mapped);
    // What clipping still left out goes to the last channel.
    lumaAdd = saturate(luma - dot(mapped, lumaWeights));
    mapped = saturate(lumaAdd / lumaWeights + mapped);
    return mapped * peak * (gray / max(grayLuminance, kFo4HdrLpmFloatMinimum));
}

#endif
