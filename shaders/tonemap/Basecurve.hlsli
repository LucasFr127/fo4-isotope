// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Christian Bouhon
// SPDX-FileCopyrightText: darktable developers
// SPDX-FileCopyrightText: Shawn Freeman, Udi Fuchs
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/iop/basecurve.c
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/common/colorspaces_inline_conversions.h
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/common/curve_tools.c
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/develop/imageop_math.h
// Modified by FO4Isotope on 2026-12-08: an HLSL adaptation, in float and per pixel, of
// basecurve.c's apply_postprocess for its scene workflows, Kinematic, Dynamic and
// Cinematic DRT, from the constants src/tonemap/Basecurve.cpp folds, with FO4Isotope's fit
// of the ACES 1.1 tone scale (Aces1Fit.cpp) in Kinematic's and Dynamic's HDR and Cinematic
// DRT's HDR gain read from the family A table Basecurve.cpp builds. Cinematic DRT's JzAzBz stage runs
// only for Gamut Compression and Highlight Hue/Sat: alone, its fade above Jz 0.95 needs a
// luminance far above white, which the final clip makes white whatever the fade did.
// Modified by FO4Isotope on 2026-12-12: Saturation Boost and the gamut compression without
// its purity boost, as upstream applies them in each workflow.
// Modified by FO4Isotope on 2026-12-13: while Preserve Color is on, Kinematic and Dynamic end
// before upstream's final clip, and OperatorLut.hlsli fits them with Ottosson's gamut clip
// (OklabGamutClip.hlsli) instead.
// Dynamic's fit takes Hill's value at 0 to 0, so its deepest shadows do not clip to black.
// Modified by FO4Isotope on 2026-12-14: while its points leave the straight line, the base
// curve's own spline runs on each channel before the look, as apply_legacy_curve runs it,
// from the values and slopes src/tonemap/BasecurveCurve.cpp fits.
// The CommonLib exceptions do not apply to this file.
#ifndef FO4ISOTOPE_BASECURVE_HLSLI
#define FO4ISOTOPE_BASECURVE_HLSLI

#include "../output/DisplayMath.hlsli"
#include "BasecurveConstants.hlsli"

static const float3 kFo4HdrBasecurveRec2020Luminance = float3(0.2627f, 0.678f, 0.0593f);
// darktable's linear Rec.2020 working profile as lcms2 builds it, D65 adapted to D50 by
// Bradford, and its inverse.
static const float3x3 kFo4HdrBasecurveWorkingToXyz = {
    0.673474789f, 0.165675461f, 0.125049725f,
    0.279040545f, 0.675347328f, 0.0456121005f,
    -0.00193270971f, 0.0299814418f, 0.796851277f
};
static const float3x3 kFo4HdrBasecurveXyzToWorking = {
    1.64725029f, -0.393625885f, -0.235971376f,
    -0.682616651f, 1.64760947f, 0.0128130456f,
    0.0296786707f, -0.0629458427f, 1.25388491f
};

// Upstream's final clip on BT.2020: a color outside [0, ceiling] moves toward its
// luminance, itself clamped to that range, until every channel fits.
float3 Fo4HdrBasecurveClip(float3 rgb, float ceiling)
{
    const float minimum = min(rgb.r, min(rgb.g, rgb.b));
    const float maximum = max(rgb.r, max(rgb.g, rgb.b));
    if (minimum >= 0.0f && maximum <= ceiling) return rgb;
    const float target = clamp(dot(rgb, kFo4HdrBasecurveRec2020Luminance), 0.0f, ceiling);
    float fraction = 1.0f;
    [unroll]
    for (int channel = 0; channel < 3; ++channel)
    {
        const float value = rgb[channel];
        if (value < 0.0f) fraction = min(fraction, target / (target - value));
        if (value > ceiling) fraction = min(fraction, (ceiling - target) / (value - target));
    }
    return target + max(fraction, 0.0f) * (rgb - target);
}

// FO4Isotope's input gain, 0.7 EV under upstream's.
static const float kFo4HdrBasecurveInputGain = 0.615572207f;

// The base curve's own curve on one channel 0 or above: its spline, clamped to 0 to 1, below
// 1, and the power that continues it from 1 up, at most 65504, which keeps a steep power from
// overflowing the float.
float Fo4HdrBasecurveCurve(float value, Fo4HdrBasecurveConstants basecurve)
{
    float result;
    [branch]
    if (value >= 1.0f)
    {
        const float4 tail = basecurve.curveTail;
        result = min(tail.y * pow(max(value, 1.0f), tail.z), 65504.0f);
    }
    else
    {
        // The segment: the points after the first at or below the value. The last point sits
        // at 1 and the unused registers at 2, so none of them counts.
        uint segment = 0u;
        [unroll]
        for (uint index = 1u; index < 8u; ++index) segment += basecurve.curvePoints[index].x <= value ? 1u : 0u;
        const float4 start = basecurve.curvePoints[segment];
        const float4 end = basecurve.curvePoints[segment + 1u];
        const float width = end.x - start.x;
        const float t = (value - start.x) / width;
        const float t2 = t * t;
        const float t3 = t2 * t;
        result = saturate(start.y + (3.0f * t2 - 2.0f * t3) * (end.y - start.y) +
            ((t3 - 2.0f * t2 + t) * start.z + (t3 - t2) * end.z) * width);
    }
    return result;
}

// Scene Rec.709 to the looked BT.2020 working values with the input gain, through the base
// curve's own curve while it applies; a look clamps at 0 as upstream's does.
float3 Fo4HdrBasecurveLook(float3 scene, Fo4HdrBasecurveConstants basecurve)
{
    float3 working = scene;
    [branch]
    if (basecurve.curveTail.x > 0.5f)
    {
        const float3 converted = Fo4HdrExpandPrimaries(scene) * kFo4HdrBasecurveInputGain;
        working = float3(Fo4HdrBasecurveCurve(converted.r, basecurve), Fo4HdrBasecurveCurve(converted.g, basecurve),
            Fo4HdrBasecurveCurve(converted.b, basecurve));
    }
    const float3 rgb = float3(dot(basecurve.look[0].xyz, working), dot(basecurve.look[1].xyz, working),
        dot(basecurve.look[2].xyz, working));
    return basecurve.look[0].w > 0.0f ? max(rgb, 0.0f) : rgb;
}

// The PQ-like nonlinearity of JzAzBz and its inverse.
float Fo4HdrBasecurveJzazbzEncode(float value)
{
    const float power = pow(max(value / 10000.0f, 0.0f), 0.159301758f);
    return pow((0.8359375f + 18.8515625f * power) / (1.0f + 18.6875f * power), 134.034375f);
}

float Fo4HdrBasecurveJzazbzDecode(float value)
{
    const float power = pow(max(value, 0.0f), 1.0f / 134.034375f);
    return 10000.0f * pow(max((0.8359375f - power) / (18.6875f * power - 18.8515625f), 0.0f), 1.0f / 0.159301758f);
}

// dt_XYZ_2_JzAzBz on D65 XYZ in nits.
float3 Fo4HdrBasecurveJzazbz(float3 xyz)
{
    const float3 adjusted = float3(1.15f * xyz.x - 0.15f * xyz.z, 0.66f * xyz.y + 0.34f * xyz.x, xyz.z);
    const float3 lms = float3(
        Fo4HdrBasecurveJzazbzEncode(dot(float3(0.41478972f, 0.579999f, 0.014648f), adjusted)),
        Fo4HdrBasecurveJzazbzEncode(dot(float3(-0.20151f, 1.120649f, 0.0531008f), adjusted)),
        Fo4HdrBasecurveJzazbzEncode(dot(float3(-0.0166008f, 0.2648f, 0.6684799f), adjusted)));
    const float iz = 0.5f * (lms.x + lms.y);
    return float3(max(0.44f * iz / (1.0f - 0.56f * iz) - 1.6295499532821566e-11f, 0.0f),
        dot(float3(3.524f, -4.066708f, 0.542708f), lms), dot(float3(0.199076f, 1.096799f, -1.295875f), lms));
}

// Jz alone, from the L and M cones.
float Fo4HdrBasecurveJz(float3 xyz)
{
    const float3 adjusted = float3(1.15f * xyz.x - 0.15f * xyz.z, 0.66f * xyz.y + 0.34f * xyz.x, xyz.z);
    const float iz = 0.5f * (Fo4HdrBasecurveJzazbzEncode(dot(float3(0.41478972f, 0.579999f, 0.014648f), adjusted)) +
        Fo4HdrBasecurveJzazbzEncode(dot(float3(-0.20151f, 1.120649f, 0.0531008f), adjusted)));
    return max(0.44f * iz / (1.0f - 0.56f * iz) - 1.6295499532821566e-11f, 0.0f);
}

// dt_JzAzBz_2_XYZ.
float3 Fo4HdrBasecurveXyzFromJzazbz(float3 jab)
{
    const float shifted = jab.x + 1.6295499532821566e-11f;
    const float iz = max(shifted / (0.44f + 0.56f * shifted), 0.0f);
    const float3 lms = max(float3(
        iz + 0.1386050432715393f * jab.y + 0.0580473161561189f * jab.z,
        iz - 0.1386050432715393f * jab.y - 0.0580473161561189f * jab.z,
        iz - 0.096019242026319f * jab.y - 0.811891896056039f * jab.z), 0.0f);
    const float3 cones = float3(Fo4HdrBasecurveJzazbzDecode(lms.x), Fo4HdrBasecurveJzazbzDecode(lms.y),
        Fo4HdrBasecurveJzazbzDecode(lms.z));
    const float3 adjusted = float3(
        dot(float3(1.9242264357876067f, -1.0047923125953657f, 0.037651404030618f), cones),
        dot(float3(0.3503167620949991f, 0.7264811939316552f, -0.065384422948085f), cones),
        dot(float3(-0.0909828109828475f, -0.3127282905230739f, 1.5227665613052603f), cones));
    const float x = (adjusted.x + 0.15f * adjusted.z) / 1.15f;
    return float3(x, (adjusted.y - 0.34f * x) / 0.66f, adjusted.z);
}

// rgb_to_oklab_cpu and oklab_to_rgb_cpu, on working Rec.2020 values as upstream feeds them.
float3 Fo4HdrBasecurveOklab(float3 rgb)
{
    const float3x3 toLms = {
        0.4122214708f, 0.5363325363f, 0.0514459929f,
        0.2119034982f, 0.6806995451f, 0.1073969566f,
        0.0883024619f, 0.2817188376f, 0.6299787005f
    };
    const float3x3 toLab = {
        0.2104542553f, 0.7936177850f, -0.0040720403f,
        1.9779984951f, -2.4285922050f, 0.4505937099f,
        0.0259040371f, 0.7827717662f, -0.8086757660f
    };
    return mul(toLab, pow(max(mul(toLms, rgb), 0.0f), 1.0f / 3.0f));
}

float3 Fo4HdrBasecurveOklabToRgb(float3 lab)
{
    const float3x3 toLms = {
        1.0f, 0.3963377774f, 0.2158037573f,
        1.0f, -0.1055613458f, -0.0638541728f,
        1.0f, -0.0894841775f, -1.2914855480f
    };
    const float3x3 toRgb = {
        4.0767416621f, -3.3077115913f, 0.2309699292f,
        -1.2684380046f, 2.6097574011f, -0.3413193965f,
        -0.0041960863f, -0.7034186147f, 1.7076147010f
    };
    const float3 lms = mul(toLms, lab);
    return mul(toRgb, lms * lms * lms);
}

// ACES_RRT_ODT_tonemap before its clamp: Stephen Hill's fit (BakingLab).
float Fo4HdrBasecurveHillRatio(float x)
{
    return (x * (x + 0.0245786f) - 0.000090537f) / (x * (0.983729f * x + 0.4329510f) + 0.238081f);
}

// ACES_RRT_ODT_tonemap: Stephen Hill's fit (BakingLab).
float Fo4HdrBasecurveHillFit(float x)
{
    return saturate(Fo4HdrBasecurveHillRatio(x));
}

// Dynamic's fit: Hill's, shifted so its value at 0 becomes 0 and rescaled so white stays 1.
// The fit goes negative under an input of 0.00325, where ACES 1.0's SDR output has subtracted
// its display black, and the clamp alone would make every shadow there black.
float Fo4HdrBasecurveDynamicFit(float x)
{
    const float black = Fo4HdrBasecurveHillRatio(0.0f);
    return saturate((Fo4HdrBasecurveHillRatio(x) - black) / (1.0f - black));
}

// _aces_tone_map: Narkowicz's 2016 fit.
float Fo4HdrBasecurveNarkowiczFit(float x)
{
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// The fitted ACES 1.1 tone scale (Aces1Fit.cpp): a cubic Hermite in log10 nits over log10
// ACES exposure, its 11 knots every 0.825 from -4.25, flat outside them.
float Fo4HdrBasecurveToneScale(float aces, Fo4HdrBasecurveConstants basecurve)
{
    const float step = 0.825f;
    const float position = clamp((log10(max(aces, 1e-30f)) + 4.25f) / step, 0.0f, 10.0f);
    const uint segment = min((uint)position, 9u);
    const float t = position - (float)segment;
    // Each knot's log10 nits and slope, the odd knots in a register's zw.
    const float4 low = basecurve.toneScale[1u + (segment >> 1u)];
    const float4 high = basecurve.toneScale[1u + ((segment + 1u) >> 1u)];
    const bool odd = (segment & 1u) != 0u;
    const float2 start = odd ? low.zw : low.xy;
    const float2 end = odd ? high.xy : high.zw;
    const float t2 = t * t;
    const float t3 = t2 * t;
    return pow(10.0f, start.x + (3.0f * t2 - 2.0f * t3) * (end.x - start.x) +
        ((t3 - 2.0f * t2 + t) * start.y + (t3 - t2) * end.y) * step);
}

// maskScale takes the pixel's values to those the masks read: its SDR rendering in
// Kinematic's and Dynamic's HDR.
float3 Fo4HdrBasecurveJzazbzStage(float3 rgb, Fo4HdrBasecurveConstants basecurve, float maskScale, bool fit)
{
    const float3 xyz = max(mul(kFo4HdrBasecurveWorkingToXyz, rgb), 0.0f);
    float3 jab = Fo4HdrBasecurveJzazbz(xyz * 400.0f);
    const float maskJz = maskScale == 1.0f ? jab.x : Fo4HdrBasecurveJz(xyz * (400.0f * maskScale));
    const float lightness = sqrt(max(xyz.y * maskScale, 0.0f));
    bool modified = false;
    const float balance = basecurve.stage.x;
    const float boost = basecurve.saturation.x;
    if (fit && (balance != 0.0f || boost != 0.0f))
    {
        const float chroma = (max(rgb.r, max(rgb.g, rgb.b)) - min(rgb.r, min(rgb.g, rgb.b))) * maskScale;
        const float shadowMask = 1.0f / (1.0f + exp((lightness - 0.65f) / 0.65f * 4.0f));
        jab.yz *= (1.0f + balance * min(chroma * 2.0f, 1.0f) * (2.0f * shadowMask - 1.0f) * min(lightness * 4.0f, 1.0f)) *
            (1.0f + boost);
        modified = true;
    }
    const float gamut = basecurve.gamut[0].w;
    if (gamut > 0.0f)
    {
        jab.yz *= 1.0f - gamut * (0.2f + 0.2f * lightness);
        modified = true;
    }
    const float hueSat = basecurve.highlights.x;
    // saturate takes a NaN mask to 0, as upstream's NaN check does.
    const float mask = hueSat != 0.0f ? saturate((maskJz - 0.22f) / 0.68f) : 0.0f;
    if (mask > 0.0f)
    {
        const float desaturate = 1.0f - abs(hueSat) * mask * 0.75f;
        const float angle = hueSat * mask * 1.5f;
        const float2 ab = jab.yz * desaturate;
        const float cosine = cos(angle);
        const float sine = sin(angle);
        jab.yz = float2(ab.x * cosine - ab.y * sine, ab.x * sine + ab.y * cosine);
        modified = true;
    }
    if (maskJz > 0.95f)
    {
        jab.yz *= saturate((1.0f - maskJz) * 20.0f);
        modified = true;
    }
    if (!modified) return rgb;
    rgb = mul(kFo4HdrBasecurveXyzToWorking, Fo4HdrBasecurveXyzFromJzazbz(jab) / 400.0f);
    const float minimum = min(rgb.r, min(rgb.g, rgb.b));
    const float luminance = dot(rgb, kFo4HdrBasecurveRec2020Luminance);
    if (minimum < 0.0f && luminance > 0.0f) rgb = luminance + luminance / (luminance - minimum) * (rgb - luminance);
    return rgb;
}

// Gamut Compression's distance step, in every workflow: each channel's distance from the
// largest, past its threshold, compressed so its limit reaches the gamut's edge, the result
// blended in by the strength. The step scales with the color, so HDR needs no mask.
float3 Fo4HdrBasecurveCompressDistances(float3 rgb, Fo4HdrBasecurveConstants basecurve)
{
    const float strength = basecurve.gamut[0].w;
    const float achromatic = max(rgb.r, max(rgb.g, rgb.b));
    if (!(strength > 0.0f) || !(achromatic > 0.0f)) return rgb;
    const float3 threshold = basecurve.gamut[0].xyz;
    const float3 scale = basecurve.gamut[1].xyz;
    const float3 quarter = scale * scale * 0.25f;
    const float3 distances = (achromatic - rgb) / achromatic;
    // The max keeps the square root finite in lanes below their threshold, which keep their
    // distance.
    const float3 compressed = distances < threshold ? distances :
        scale * sqrt(max(distances - threshold, 0.0f) + quarter) - scale * sqrt(quarter) + threshold;
    return rgb * (1.0f - strength) + (achromatic - compressed * achromatic) * strength;
}

// Saturation Boost's last step, in every workflow: red and blue pushed away from the
// luminance, each spared as it moves 2/3 of white from it, read on the SDR rendering
// through maskScale.
float3 Fo4HdrBasecurveBoostRedAndBlue(float3 rgb, Fo4HdrBasecurveConstants basecurve, float maskScale)
{
    const float boost = basecurve.saturation.x;
    if (boost == 0.0f) return rgb;
    const float2 offset = rgb.rb - dot(rgb, kFo4HdrBasecurveRec2020Luminance);
    const float2 protection = max(1.0f - abs(offset * maskScale) * 1.5f, 0.0f);
    rgb.rb += boost * offset * protection;
    return rgb;
}

// Kinematic and Dynamic on the looked working values: relative BT.2020 with SDR white at 1.
// With Preserve Color it ends before the final clip, which Fo4HdrApplyBasecurveOperator
// then takes. The JzAzBz masks read the SDR rendering.
float3 Fo4HdrEvaluateFitWorkflow(float3 rgb, Fo4HdrBasecurveConstants basecurve)
{
    const float exponent = basecurve.highlights.w;
    // The looked values are never negative.
    if (exponent != 1.0f) rgb = pow(max(rgb, 0.0f), exponent);
    const float3 xyz = mul(kFo4HdrBasecurveWorkingToXyz, rgb);
    const float jz = saturate(Fo4HdrBasecurveJz(max(xyz, 0.0f) * 400.0f));
    const float k = 1.0f + 0.6f * jz * jz;
    const float4 curve = basecurve.toneScale[0];
    const float fitInput = xyz.y / k * curve.y;
    const float sdr = (curve.w > 0.0f ? Fo4HdrBasecurveDynamicFit(fitInput) : Fo4HdrBasecurveNarkowiczFit(fitInput)) * k;
    float luminance = sdr;
    float maskScale = 1.0f;
    [branch]
    if (curve.z > 0.0f)
    {
        luminance = Fo4HdrBasecurveToneScale(fitInput * curve.z, basecurve) / 100.0f * k;
        maskScale = sdr / max(luminance, 1e-12f);
    }
    rgb *= luminance / max(xyz.y, 1e-6f);
    const float rollOff = basecurve.highlights.y;
    const float rollOffMask = luminance * maskScale;
    if (rollOff > 0.0f && rollOffMask > 0.8f)
    {
        const float factor = saturate((rollOffMask - 0.8f) / 0.2f) * rollOff;
        rgb = rgb * (1.0f - factor) + luminance * factor;
    }
    [branch]
    if (basecurve.stage.x != 0.0f || basecurve.gamut[0].w > 0.0f || basecurve.highlights.x != 0.0f)
        rgb = Fo4HdrBasecurveJzazbzStage(rgb, basecurve, maskScale, true);
    rgb = Fo4HdrBasecurveCompressDistances(rgb, basecurve);
    rgb = Fo4HdrBasecurveBoostRedAndBlue(rgb, basecurve, maskScale);
    return basecurve.saturation.y > 0.5f ? rgb : Fo4HdrBasecurveClip(rgb, curve.x);
}

// Cinematic DRT on the looked working values: relative BT.2020 with white at 1, after
// upstream's final clip.
float3 Fo4HdrEvaluateCinematicDrt(float3 rgb, Fo4HdrBasecurveConstants basecurve)
{
    float3 lab = Fo4HdrBasecurveOklab(rgb);
    const float lightness = lab.x;
    const float weight = 2.0f / (1.0f + exp((lightness - 0.5f) * 10.0f)) - 1.0f;
    const float midTones = 1.0f - weight * weight * (0.7f + 0.3f * lightness);
    const float muted = max(1.0f - length(lab.yz) * 2.5f, 0.0f);
    lab.yz *= (1.0f + basecurve.saturation.x * midTones * muted) * (1.0f + basecurve.stage.x * weight * weight * weight);
    const float saturated = length(lab.yz);
    const float knee = min(0.30f, max(0.01f, 0.32f * (1.0f - max(0.0f, lightness - 0.2f))) * 0.75f);
    if (saturated > knee && saturated > 1e-6f)
    {
        const float excess = saturated - knee;
        lab.yz *= (knee + excess / (1.0f + 2.0f * excess)) / saturated;
    }
    const float achromatic = lab.x;
    const float chroma = length(lab.yz);
    const float norm = sqrt(achromatic * achromatic + chroma * chroma);
    const float purity = norm > 1e-6f ? chroma / norm : 0.0f;
    const float compressedPurity = purity > 0.5f ? 0.5f + (purity - 0.5f) / (1.0f + 0.2f * (purity - 0.5f)) : purity;
    const float contrast = basecurve.stage.y;
    float curveInput = contrast != 1.0f && contrast > 0.0f ? pow(max(norm, 0.0f), contrast) : max(norm, 0.0f);
    curveInput *= basecurve.stage.z * (1.0f - 0.5f * purity);
    const float mapped = Fo4HdrBasecurveHillFit(curveInput * curveInput);
    // The saturation gate; pow(0, 0) is 1 upstream.
    const float compression = norm > 1e-4f ? mapped / norm : 1.0f;
    const float gatePower = basecurve.stage.w;
    const float gate = compression > 0.0f ? saturate(pow(max(compression, 0.0f), gatePower)) :
        (gatePower > 0.0f ? 0.0f : 1.0f);
    lab.yz *= mapped * compressedPurity * gate / max(chroma, 1e-6f);
    lab.x = mapped * sqrt(max(0.0f, 1.0f - compressedPurity * compressedPurity)) * 0.75f + achromatic * 0.25f;
    float3 picture = Fo4HdrBasecurveOklabToRgb(lab);
    if (mapped > 0.85f)
    {
        const float t = saturate((mapped - 0.85f) / 0.15f);
        const float fade = t * t * (3.0f - 2.0f * t);
        picture = picture * (1.0f - fade) + fade;
    }
    const float rollOff = basecurve.highlights.y;
    if (rollOff > 0.0f && lab.x > 0.8f)
    {
        const float factor = saturate((lab.x - 0.8f) / 0.2f) * rollOff;
        picture = picture * (1.0f - factor) + factor;
    }
    [branch]
    if (basecurve.gamut[0].w > 0.0f || basecurve.highlights.x != 0.0f)
        picture = Fo4HdrBasecurveJzazbzStage(picture, basecurve, 1.0f, false);
    picture = Fo4HdrBasecurveCompressDistances(picture, basecurve);
    return Fo4HdrBasecurveClip(Fo4HdrBasecurveBoostRedAndBlue(picture, basecurve, 1.0f), 1.0f);
}

// Cinematic DRT's HDR gain in stops at the scene's luminance, read linearly over scene
// stops 0 to 16 above 0.18 as Basecurve.cpp reads its table, times the display's weight.
float Fo4HdrCinematicGainStops(float3 scene, Fo4HdrBasecurveConstants basecurve)
{
    const float luminance = dot(scene, float3(0.2126f, 0.7152f, 0.0722f));
    const float position = saturate(log2(max(luminance, 1.0e-30f) / 0.18f) / 16.0f) * 255.0f;
    const uint low = min((uint)position, 254u);
    const uint high = low + 1u;
    const float lowGain = basecurve.gain[low >> 2u][low & 3u];
    const float highGain = basecurve.gain[high >> 2u][high & 3u];
    return lerp(lowGain, highGain, position - (float)low) * basecurve.highlights.z;
}

#endif
