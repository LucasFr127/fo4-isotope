// SPDX-License-Identifier: AGPL-3.0-only
// SPDX-FileCopyrightText: Hadi Farid
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/flim.py
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/utils.py
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/super_sigmoid.py
// Modified by FO4Isotope on 2026-12-07: an HLSL adaptation of flim's transform_rgb per
// pixel, in float, from the constants src/tonemap/Flim.cpp folds, with the three dye
// layers of rgb_develop as one transmittance per channel and the black offset at
// every luminance above 0, and the HDR gain read from the family A table Flim.cpp
// builds.
// The CommonLib exceptions do not apply to this file.
#ifndef FO4ISOTOPE_FLIM_HLSLI
#define FO4ISOTOPE_FLIM_HLSLI

#include "FlimConstants.hlsli"

// super_sigmoid for each channel. Both bases are never negative: max only shows FXC
// pow's domain.
float3 Fo4HdrFlimSuperSigmoid(float3 value, Fo4HdrFlimConstants flim)
{
    const float3 x = saturate(value);
    const bool3 toe = x < flim.toe.w;
    const bool3 shoulder = x >= flim.shoulder.w;
    const float3 base = max(toe ? x * flim.toe.x : (1.0f - x) * flim.shoulder.x, 0.0f);
    const float3 power = pow(base, toe ? flim.toe.z : flim.shoulder.z);
    const float3 curve = toe ? flim.toe.y * power : 1.0f - flim.shoulder.y * power;
    return (toe || shoulder) ? curve : flim.straight.x * x + flim.straight.y;
}

// rgb_develop: each channel's transmittance at a film's exposure gain and density.
float3 Fo4HdrFlimDevelop(float3 value, float exposureGain, float density, Fo4HdrFlimConstants flim)
{
    const float3 normalized = saturate((log2(value * exposureGain + flim.range.x) - flim.range.y) * flim.range.z);
    return saturate(exp2(-Fo4HdrFlimSuperSigmoid(normalized, flim) * density));
}

float3 Fo4HdrFlimApplyRows(float4 rows[3], float3 value)
{
    return float3(dot(rows[0].xyz, value), dot(rows[1].xyz, value), dot(rows[2].xyz, value));
}

// rgb_uniform_offset with the black point, at any luminance above 0.
float3 Fo4HdrFlimOffsetBlack(float3 value, Fo4HdrFlimConstants flim)
{
    const float mono = dot(value, flim.weights.xyz);
    const float black = flim.weights.w;
    return mono > 0.0f ? value * (saturate((mono - black) / (1.0f - black)) / mono) : value;
}

// rgb_adjust_hsv's saturation at the same hue and value, faded in by the luminance's
// distance from mid-tones.
float3 Fo4HdrFlimSaturateMidtones(float3 value, Fo4HdrFlimConstants flim)
{
    const float fade = max(1.0f - abs(dot(value, flim.weights.xyz) - 0.5f) / 0.45f, 0.0f);
    const float maximum = max(value.r, max(value.g, value.b));
    const float minimum = min(value.r, min(value.g, value.b));
    const float saturation = maximum > 0.0f ? (maximum - minimum) / maximum : 0.0f;
    const float ratio = saturation > 0.0f ? saturate(saturation * flim.range.w) / saturation : 0.0f;
    return saturate(lerp(value, maximum - (maximum - value) * ratio, fade));
}

// transform_rgb after pre-exposure, for sanitized linear Rec.709 scene RGB:
// display-linear BT.709 within [0, 1].
float3 Fo4HdrEvaluateFlim(float3 scene, Fo4HdrFlimConstants flim)
{
    const float3 extended = Fo4HdrFlimApplyRows(flim.inset, scene * flim.preGain.xyz);
    const float3 negative = Fo4HdrFlimDevelop(extended, flim.stages.x, flim.stages.y, flim) * flim.backlight.xyz;
    const float3 printed =
        Fo4HdrFlimDevelop(negative, flim.stages.z, flim.stages.w, flim) * flim.whiteInverse.xyz;
    const float3 picture = max(Fo4HdrFlimApplyRows(flim.outset, Fo4HdrFlimOffsetBlack(printed, flim)), 0.0f);
    return Fo4HdrFlimSaturateMidtones(saturate(picture * flim.postFilter.xyz), flim);
}

// The HDR gain in stops at the picture's BT.709 luminance, read linearly in log2 Y as
// HdrGain reads its table, times the display's weight.
float Fo4HdrFlimGainStops(float3 picture, Fo4HdrFlimConstants flim)
{
    const float luminance = dot(picture, float3(0.2126390059f, 0.7151686788f, 0.0721923154f));
    const float position = saturate((log2(max(luminance, 1.0e-30f)) + 12.0f) / 12.0f) * 255.0f;
    const uint low = min((uint)position, 254u);
    const uint high = low + 1u;
    const float lowGain = flim.gain[low >> 2u][low & 3u];
    const float highGain = flim.gain[high >> 2u][high & 3u];
    return lerp(lowGain, highGain, position - (float)low) * flim.straight.z;
}

#endif
