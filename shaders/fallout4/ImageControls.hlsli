// SPDX-License-Identifier: MIT
// Copyright (c) 2024 Carlos Lopez Jr.
// Copyright (c) 2025 Carlos Lopez Jr.
// Copyright (c) 2014 CeeJayDK
// Copyright (c) 2023 Thatcher Freeman
// Copyright (c) 2021 Björn Ottosson
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/games/fallout4/12_luts_0x80802E60.ps_5_0.hlsl
// Retains the origin and notices of the containing creative-grade adaptation.
// Modification: extract its project-authored image controls for both grade methods.
// Upstream: the same commit's src/shaders/colorcorrect.hlsl HueOKLab() and src/shaders/tonemap.hlsl
// ExponentialRollOff(). Modification: Neon Colors turns only colors above diffuse white, by
// their brightness and saturation and less the more green leads, toward the hue of a roll-off
// from 1 to 4 of the color scaled to at most 32, brings the result into BT.709 by mixing in the
// gray of its luminance in place of the AP1 clamp, and dims it.
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/shaders/color/oklab.hlsl
// and src/shaders/colorgrade.hlsl Saturation(). Modification: in place of RenoDX's
// AP1 clamp, a Perceptual boost is clipped into BT.709 at constant Oklab lightness
// and hue, and a reduction clamps negative channels.
// Upstream: bottosson/bottosson.github.io@7561fbab5c8b982020ed212aebb0b8620c44b228/posts/gamutclipping/index.html
// compute_max_saturation() and gamut_clip_preserve_chroma(). Modification: the clip
// keeps only the lower limit, since scene-linear values have no upper one, takes
// two Halley steps, and runs only for a Perceptual boost.
// Upstream: CeeJayDK/SweetFX@93ddf39b357f5da534ed6d34ba4ec8cc7dcfa361/Shaders/SweetFX/Vibrance.fx.
// Modification: Color Boost measures saturation relative to the largest channel and
// only boosts.
// Upstream: thatcherfreeman/utility-dctls@e78315c3600e23409f0f0cd7e1212af73323cbcb
// Effects/Subtractive Saturation.dctl and Operations/Luminance Qualifier.dctl.
// Modification: Density uses the largest-channel norm and one exponent; the stop
// masks sit around 0.18, the Contrast Midpoint or the Split Tone pivot, and shape
// Shadows and Highlights.
#ifndef FO4HDR_IMAGE_CONTROLS_HLSLI
#define FO4HDR_IMAGE_CONTROLS_HLSLI

#include "../tonemap/OperatorInput.hlsli"
#include "LiveSettingsConstants.hlsli"

static const float3 kBt709Luma =
    float3(0.212500006f, 0.715399981f, 0.0720999986f);
static const float kFo4HdrImagePivot = 0.18f;
static const float kFo4HdrMaximumFiniteFp16 = 65504.0f;
static const uint kFo4HdrSaturationPerceptual = 1u;
// Fo4HdrNeutralImageControls' bits.
static const uint kFo4HdrColorBalanceControl = 1u;
static const uint kFo4HdrShadowsControl = 2u;
static const uint kFo4HdrHighlightsControl = 4u;
static const uint kFo4HdrContrastControl = 8u;
static const uint kFo4HdrDensityControl = 16u;
static const uint kFo4HdrSaturationControl = 32u;
static const uint kFo4HdrSplitToneControl = 64u;
static const uint kFo4HdrColorAdaptationControl = 128u;
static const uint kFo4HdrNeonColorsControl = 256u;
static const uint kFo4HdrAllImageControls = 511u;
// The Shadows mask in stops of luminance, from 0.18 / 16 to 0.18, the four-stop band of
// RenoDX's Shadows(); as wide as the Highlights band, it keeps Shadows +100 rising at a
// slope of at least 0.25.
static const float kFo4HdrShadowMaskStartStops = -6.47393119f;
static const float kFo4HdrShadowMaskEndStops = -2.47393119f;
// The Highlights mask from luminance 1 to 16. Taking 2 EV out of a band W stops wide
// keeps a smoothstep's curve rising only while W is at least 1.5 times the EV.
static const float kFo4HdrHighlightMaskEndStops = 4.0f;

bool Fo4HdrImageControlChanged(uint control)
{
    return (Fo4HdrNeutralImageControls & control) == 0u;
}

float3 Fo4HdrSanitizeImage(float3 value)
{
    return float3(
        Fo4HdrSanitizeOperatorInput(value.r),
        Fo4HdrSanitizeOperatorInput(value.g),
        Fo4HdrSanitizeOperatorInput(value.b));
}

float3 Fo4HdrScaleLuminance(float3 color, float scale)
{
    // A common scale preserves channel ratios; values are not clipped to the SDR
    // [0,1] range. Past FP16's largest value one more scalar brings the brightest
    // channel down to it, since clamping channels one by one turns the hue toward
    // white. An infinite channel is left to the per-channel containment.
    float3 scaled = color * max(scale, 0.0f);
    const float largest = max(scaled.r, max(scaled.g, scaled.b));
    if (largest > kFo4HdrMaximumFiniteFp16 && largest <= 3.402823466e+38f)
        scaled *= kFo4HdrMaximumFiniteFp16 / largest;
    return Fo4HdrSanitizeImage(scaled);
}

float3 Fo4HdrSetLuminance(float3 color, float targetLuminance)
{
    const float luminance = dot(color, kBt709Luma);
    if (luminance <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    return Fo4HdrScaleLuminance(
        color, max(targetLuminance, 0.0f) / luminance);
}

float3 Fo4HdrApplyBlacks(float3 color)
{
    float3 result = color;
    if (Fo4HdrBlacksStrength != 0.0f)
    {
        const float luminance = dot(color, kBt709Luma);
        if (luminance < 0.02f)
        {
            const float toe = 1.0f - max(luminance, 0.0f) / 0.02f;
            result = Fo4HdrScaleLuminance(color,
                1.0f + Fo4HdrBlacksStrength * toe * toe);
        }
    }
    return result;
}

// Temperature and Tint as the CPU's one matrix. A channel it leaves below zero would make a
// bright, saturated blue count as a shadow in the controls after it.
float3 Fo4HdrApplyColorAdaptation(float3 color)
{
#if FO4HDR_SDR_SCENE_CONTROLS
    // SDR passes the raw scene, where one channel that is not finite would reach all three.
    // The HDR passes contain theirs before the game's grade.
    color = Fo4HdrScaleLuminance(color, 1.0f);
#endif
    return clamp(float3(
        dot(Fo4HdrColorAdaptationRow0, color),
        dot(Fo4HdrColorAdaptationRow1, color),
        dot(Fo4HdrColorAdaptationRow2, color)), 0.0f, kFo4HdrMaximumFiniteFp16);
}

// Color Balance: OpenColorIO's no-clamp ASC CDL per channel, slope and offset,
// then power on positive values. Above 1, reference white, Power continues on its
// tangent at 1, as Natron's Grade does with its gamma: a pure power compounds with
// every stop of an HDR highlight and turns a midtone tint into the opposite tint
// there, while the tangent keeps that reversal below log2(Power) stops.
float3 Fo4HdrApplyColorBalance(float3 color)
{
    float3 result = color * Fo4HdrColorBalanceSlope + Fo4HdrColorBalanceOffset;
    [unroll] for (uint channel = 0; channel < 3; ++channel)
        if (Fo4HdrColorBalancePower[channel] != 1.0f && result[channel] > 0.0f)
            result[channel] = result[channel] > 1.0f ?
                1.0f + Fo4HdrColorBalancePower[channel] * (result[channel] - 1.0f) :
                pow(abs(result[channel]), Fo4HdrColorBalancePower[channel]);
    return Fo4HdrSanitizeImage(result);
}

// The area under smoothstep(1, 3, t) from t = 0 to the given stops: none up to 1,
// the smoothstep's integral to 3, then one more per stop.
float Fo4HdrRangeContrastExtent(float stops)
{
    const float t = saturate((stops - 1.0f) * 0.5f);
    return 2.0f * t * t * t * (1.0f - 0.5f * t) + max(stops - 3.0f, 0.0f);
}

// Shadow and Highlight Contrast set the slope of the luminance curve in stops around
// the pivot: 1 within a stop of it, the range slope beyond 3 stops, mixed between by
// the Luminance Qualifier's smoothstep, as OpenColorIO's GradingTone builds its
// s-contrast from slopes. The curve is that slope's integral, so it rises at every
// positive slope, where three pivoted curves blended by the same weights fold back
// below a slope of 0.54 in the shadows and 0.6 in the highlights.
float Fo4HdrRangeContrastStops(float stops)
{
    return stops + (Fo4HdrHighlightContrastSlope - 1.0f) * Fo4HdrRangeContrastExtent(stops) -
        (Fo4HdrShadowContrastSlope - 1.0f) * Fo4HdrRangeContrastExtent(-stops);
}

// Shadows, Highlights, the range contrasts and Contrast. Shadows changes luminance
// below 0.18, fully below 0.18 / 16, and Highlights from 1 up, fully above 16, with
// smoothsteps in stops: one in linear luminance rises so steeply per stop that the
// EV gain outruns the input and brighter pixels come out darker.
float3 Fo4HdrApplyTonalControls(float3 color)
{
    // Even at 0 EV this contains negative and out-of-range channels, which the controls after
    // it rely on.
    float shadowScale = 1.0f;
    [branch] if (Fo4HdrImageControlChanged(kFo4HdrShadowsControl))
    {
        const float stops = log2(max(dot(color, kBt709Luma), 1.0e-6f));
        const float shadowMask = 1.0f - smoothstep(
            kFo4HdrShadowMaskStartStops, kFo4HdrShadowMaskEndStops, stops);
        shadowScale = exp2(Fo4HdrShadowsEv * shadowMask);
    }
    color = Fo4HdrScaleLuminance(color, shadowScale);

    [branch] if (Fo4HdrImageControlChanged(kFo4HdrHighlightsControl))
    {
        const float stops = log2(max(dot(color, kBt709Luma), 1.0e-6f));
        const float highlightMask = smoothstep(0.0f, kFo4HdrHighlightMaskEndStops, stops);
        color = Fo4HdrScaleLuminance(
            color, exp2(Fo4HdrHighlightsEv * highlightMask));
    }

    const float luminance = dot(color, kBt709Luma);
    [branch] if (Fo4HdrImageControlChanged(kFo4HdrContrastControl) && luminance > 0.0f)
    {
        // Contrast Midpoint moves the pivot; Contrast scales the range contrasts'
        // stops, which neutral slopes leave untouched. The floors sit below every
        // ratio an FP16 scene value reaches, so the darkest pixels keep falling unless
        // Color Balance pushes them further down. At their lowest slopes Shadow
        // Contrast and Contrast each halve the stops below the pivot, so the range
        // step floors at 1e-24, which still ends below a millionth of the pivot.
        const float pivot = Fo4HdrContrastPivot;
        const bool ranged = Fo4HdrShadowContrastSlope != 1.0f ||
            Fo4HdrHighlightContrastSlope != 1.0f;
        // With Preserve Color off, the range contrasts stay on luminance and Contrast
        // takes each channel, as OpenColorIO GradingPrimary's linear contrast does: a
        // gray comes out the same, while a color's channel ratios are raised to the
        // slope, so more Contrast also saturates. A zero channel stays zero.
        const bool perChannel = Fo4HdrContrastPerChannel != 0.0f && Fo4HdrContrastSlope != 1.0f;
        float shaped = log2(max(luminance / pivot, ranged ? 1.0e-24f : 1.0e-12f));
        [branch] if (ranged)
            shaped = Fo4HdrRangeContrastStops(shaped);
        [branch] if (!perChannel)
            color = Fo4HdrSetLuminance(color, pivot * exp2(shaped * Fo4HdrContrastSlope));
        else
        {
            [branch] if (ranged)
                color = Fo4HdrSetLuminance(color, pivot * exp2(shaped));
            color = Fo4HdrScaleLuminance(
                pivot * exp2(Fo4HdrContrastSlope * log2(color / pivot)), 1.0f);
        }
    }
    return color;
}

// Oklab from linear BT.709 and back, with Bjorn Ottosson's matrices as RenoDX
// writes them. Nonnegative input keeps every LMS value nonnegative.
float3 Fo4HdrOklabFromBt709(float3 bt709)
{
    static const float3x3 kToLms = {
        0.4122214708f, 0.5363325363f, 0.0514459929f,
        0.2119034982f, 0.6806995451f, 0.1073969566f,
        0.0883024619f, 0.2817188376f, 0.6299787005f};
    static const float3x3 kToLab = {
        0.2104542553f, 0.7936177850f, -0.0040720468f,
        1.9779984951f, -2.4285922050f, 0.4505937099f,
        0.0259040371f, 0.7827717662f, -0.8086757660f};
    return mul(kToLab, pow(max(mul(kToLms, bt709), 0.0f), 1.0f / 3.0f));
}

float3 Fo4HdrBt709FromOklab(float3 lab)
{
    static const float3x3 kToLms = {
        1.0f, 0.3963377774f, 0.2158037573f,
        1.0f, -0.1055613458f, -0.0638541728f,
        1.0f, -0.0894841775f, -1.2914855480f};
    static const float3x3 kToBt709 = {
        4.0767416621f, -3.3077115913f, 0.2309699292f,
        -1.2684380046f, 2.6097574011f, -0.3413193965f,
        -0.0041960863f, -0.7034186147f, 1.7076147010f};
    const float3 lms = mul(kToLms, lab);
    return mul(kToBt709, lms * lms * lms);
}

float Fo4HdrSmallestChannel(float3 color)
{
    return min(color.r, min(color.g, color.b));
}

// Ottosson's compute_max_saturation(): the largest Oklab C/L at a hue before a BT.709
// channel goes negative, for a normalized a and b. A polynomial picks the channel that
// leaves first and two Halley steps refine it, the second for the blue hues where the
// source notes one step falls short.
float Fo4HdrMaxSaturation(float2 hue)
{
    float k0, k1, k2, k3, k4;
    float3 weights;
    if (-1.88170328f * hue.x - 0.80936493f * hue.y > 1.0f)
    {
        // Red goes below zero first.
        k0 = 1.19086277f; k1 = 1.76576728f; k2 = 0.59662641f; k3 = 0.75515197f; k4 = 0.56771245f;
        weights = float3(4.0767416621f, -3.3077115913f, 0.2309699292f);
    }
    else if (1.81444104f * hue.x - 1.19445276f * hue.y > 1.0f)
    {
        // Green goes below zero first.
        k0 = 0.73956515f; k1 = -0.45954404f; k2 = 0.08285427f; k3 = 0.12541070f; k4 = 0.14503204f;
        weights = float3(-1.2684380046f, 2.6097574011f, -0.3413193965f);
    }
    else
    {
        // Blue goes below zero first.
        k0 = 1.35733652f; k1 = -0.00915799f; k2 = -1.15130210f; k3 = -0.50559606f; k4 = 0.00692167f;
        weights = float3(-0.0041960863f, -0.7034186147f, 1.7076147010f);
    }
    float saturation = k0 + k1 * hue.x + k2 * hue.y + k3 * hue.x * hue.x + k4 * hue.x * hue.y;
    const float3 k = float3(
        0.3963377774f * hue.x + 0.2158037573f * hue.y,
        -0.1055613458f * hue.x - 0.0638541728f * hue.y,
        -0.0894841775f * hue.x - 1.2914855480f * hue.y);
    [unroll] for (uint step = 0; step < 2; ++step)
    {
        const float3 lms = 1.0f + saturation * k;
        const float f = dot(weights, lms * lms * lms);
        const float f1 = dot(weights, 3.0f * k * lms * lms);
        const float f2 = dot(weights, 6.0f * k * k * lms);
        saturation -= f * f1 / (f1 * f1 - 0.5f * f * f2);
    }
    return saturation;
}

// Perceptual saturation scales Oklab a and b at constant lightness, as RenoDX's
// Saturation() does. A boost that leaves BT.709 keeps its lightness and hue and is cut
// to the chroma where a channel reaches zero, Ottosson's constant-lightness gamut clip
// with only the lower limit, so colors at the gamut edge keep their chroma. Lowering
// chroma at the blue edge dips a channel just below zero on the way in, so a reduction
// only clamps.
float3 Fo4HdrPerceptualSaturation(float3 color, float scale)
{
    const float3 lab = Fo4HdrOklabFromBt709(color);
    float3 result = Fo4HdrBt709FromOklab(float3(lab.x, lab.yz * scale));
    [branch] if (scale > 1.0f && Fo4HdrSmallestChannel(result) < 0.0f)
    {
        const float chroma = max(length(lab.yz) * scale, 1.0e-5f);
        const float2 hue = lab.yz * scale / chroma;
        const float limit = lab.x * Fo4HdrMaxSaturation(hue);
        result = Fo4HdrBt709FromOklab(float3(lab.x, hue * min(chroma, limit)));
    }
    return max(result, 0.0f);
}

// Luminance saturation scales chroma around BT.709 luminance, OpenColorIO
// GradingPrimary's saturation, with a bound on boosts it does not have.
float3 Fo4HdrLuminanceSaturation(float3 color, float luminance, float scale)
{
    const float3 chroma = color - luminance.xxx;
    float boundedSaturation = scale;
    if (boundedSaturation > 1.0f)
    {
        // Preserve luminance while preventing an oversaturation request from
        // driving a channel negative and relying on a later luminance-changing
        // clamp. Already gamut-bound primaries therefore remain stable.
        if (chroma.r < 0.0f)
            boundedSaturation = min(
                boundedSaturation, luminance / max(-chroma.r, 1.0e-6f));
        if (chroma.g < 0.0f)
            boundedSaturation = min(
                boundedSaturation, luminance / max(-chroma.g, 1.0e-6f));
        if (chroma.b < 0.0f)
            boundedSaturation = min(
                boundedSaturation, luminance / max(-chroma.b, 1.0e-6f));
    }
    return luminance.xxx + chroma * boundedSaturation;
}

// Color Boost, SweetFX's vibrance: dull colors gain the most. Saturation relative
// to the largest channel holds at any brightness and leaves gamut-edge colors alone.
float Fo4HdrColorBoostFactor(float3 color)
{
    const float largest = max(color.r, max(color.g, color.b));
    const float smallest = min(color.r, min(color.g, color.b));
    const float saturation = largest > 0.0f ? (largest - smallest) / largest : 0.0f;
    return 1.0f + Fo4HdrColorBoost * (1.0f - saturation);
}

// Film dye's law: each channel's share of the largest, which must be above zero, raised to
// a power.
float3 Fo4HdrDeepen(float3 color, float largest, float exponent)
{
    return largest * pow(max(color / largest, 0.0f), exponent);
}

// Saturation, Highlight Saturation, Shadow Saturation and Color Boost make one scale;
// the Saturation method applies it.
float3 Fo4HdrApplySaturation(float3 color)
{
    const float luminance = dot(color, kBt709Luma);
    // Highlight Saturation fades in as the largest channel goes from 1 to 4, as libLMT's
    // zone_extract in Jed Smith's tools measures brightness: by luminance a saturated
    // blue light would enter the band only once its blue channel passed 14.
    const float largest = max(color.r, max(color.g, color.b));
    float scale = Fo4HdrSaturation * lerp(1.0f,
        Fo4HdrHighlightSaturation, smoothstep(1.0f, 4.0f, largest));
    // Shadow Saturation fades in as the largest channel falls through the Shadows band,
    // from 0.18 to 0.18 / 16, measured as Highlight Saturation measures.
    [branch] if (Fo4HdrShadowSaturationChange != 0.0f)
        scale *= 1.0f + Fo4HdrShadowSaturationChange * (1.0f - smoothstep(
            kFo4HdrShadowMaskStartStops, kFo4HdrShadowMaskEndStops, log2(max(largest, 1.0e-6f))));
    [branch] if (Fo4HdrColorBoost != 0.0f)
        scale *= Fo4HdrColorBoostFactor(color);
    float3 result = color;
    [branch] if (Fo4HdrSaturationMethod != kFo4HdrSaturationPerceptual)
        result = Fo4HdrLuminanceSaturation(color, luminance, scale);
    else if (scale != 1.0f)
        result = Fo4HdrPerceptualSaturation(color, scale);
    // Film Saturation blends in the color film gives with the scale as its added dye, which
    // darkens as it deepens. Below 1 the same power would brighten a color instead, so a
    // reduction keeps the method's.
    [branch] if (Fo4HdrFilmSaturation != 0.0f && scale > 1.0f && largest > 0.0f)
        result = lerp(result, Fo4HdrDeepen(color, largest, scale), Fo4HdrFilmSaturation);
    return result;
}

// The highlight side of the Luminance Qualifier: none two stops below the pivot,
// full two stops above, smoothstep in stops between.
float Fo4HdrBrightMask(float luminance, float pivot)
{
    return smoothstep(-2.0f, 2.0f, log2(max(luminance / pivot, 1.0e-6f)));
}

// Density deepens a color as film dye does; Density Range fades it out of the darks or the
// brights.
float3 Fo4HdrApplyDensity(float3 color)
{
    const float largest = max(color.r, max(color.g, color.b));
    float3 result = color;
    [branch] if (largest > 0.0f)
    {
        const float luminance = dot(color, kBt709Luma);
        float exponent = Fo4HdrDensityExponent;
        [branch] if (Fo4HdrDensityRange != 0.0f)
        {
            const float brights = Fo4HdrBrightMask(luminance, kFo4HdrImagePivot);
            const float selected = Fo4HdrDensityRange > 0.0f ? brights : 1.0f - brights;
            exponent = lerp(1.0f, exponent, lerp(1.0f, selected, abs(Fo4HdrDensityRange)));
        }
        result = Fo4HdrDeepen(color, largest, exponent);
        // Preserve Luminance gives the deepened color its input's luminance back, as
        // RenoDX's correct::Luminance() does. The largest channel keeps its value, so
        // the deepened luminance stays above zero.
        [branch] if (Fo4HdrDensityPreserveLuminance != 0.0f)
            result = Fo4HdrSetLuminance(result, luminance);
    }
    return result;
}

// Split Tone tints the shadows below its pivot and the highlights above it, then the midtones
// around it, each faded by a smoothstep in stops. Where Ranges let the shadow and highlight
// tints overlap past one full strength they share it, as adding both could drive a channel
// negative. A tint's brightness fades with it, and the CPU holds it to what lets no tone pass a
// brighter one.
float3 Fo4HdrApplySplitTone(float3 color)
{
    const float luminance = dot(color, kBt709Luma);
    const float stops = log2(max(luminance / Fo4HdrSplitTonePivot, 1.0e-6f));
    const float3 t = saturate(float3(Fo4HdrSplitToneFades.x - stops * Fo4HdrSplitToneFades.w,
        1.0f - abs(stops) * Fo4HdrSplitToneFades.y,
        Fo4HdrSplitToneFades.z + stops * Fo4HdrSplitToneFades.w));
    const float3 weights = t * t * (3.0f - 2.0f * t);
    const float2 ends = weights.xz / max(1.0f, weights.x + weights.z);
    const float midtone = weights.y;
    float3 toned;
    [branch] if (Fo4HdrSplitToneColorize != 0.0f)
    {
        // A gain's luminance is its strength here, so what a tint covers of a color is the
        // luminance it puts back.
        const float3 outer = ends.x * Fo4HdrSplitToneShadowGain + ends.y * Fo4HdrSplitToneHighlightGain;
        const float3 middle = midtone * Fo4HdrSplitToneMidtoneGain;
        toned = color * (1.0f - dot(outer, kBt709Luma)) + luminance * outer;
        toned = toned * (1.0f - dot(middle, kBt709Luma)) + luminance * middle;
    }
    else
    {
        const float3 outer = 1.0f + ends.x * (Fo4HdrSplitToneShadowGain - 1.0f) +
            ends.y * (Fo4HdrSplitToneHighlightGain - 1.0f);
        const float3 gain = outer * (1.0f + midtone * (Fo4HdrSplitToneMidtoneGain - 1.0f));
        toned = color * gain;
        // Two gains of luminance 1 multiply to one that is not, so a gray would brighten:
        // dividing by it keeps a gray's luminance, but not a saturated color's. Preserve
        // Luminance gives every color back its own, as RawTherapee's color toning does.
        [branch] if (Fo4HdrSplitTonePreserveLuminance != 0.0f)
            toned = Fo4HdrSetLuminance(toned, luminance);
        else
            toned /= dot(gain, kBt709Luma);
    }
    [branch] if (any(Fo4HdrSplitToneBrightness != 0.0f))
        toned = Fo4HdrScaleLuminance(toned, exp2(dot(float3(ends.x, midtone, ends.y), Fo4HdrSplitToneBrightness)));
    return toned;
}

// Neon Colors turns a saturated color above diffuse white toward the hue a per-channel curve
// gives it, yellow, cyan or magenta, at its own Oklab lightness and chroma. The largest channel
// fades it in over Highlight Saturation's band. The curve is RenoDX's exponential roll-off,
// from 1 toward 4. A tone mapper takes color out of a light the brighter it is, so the turned
// color also dims, by at most half a stop on a pure one, which is little enough that a
// brightening light never comes out darker.
float3 Fo4HdrApplyNeonColors(float3 color)
{
    const float largest = max(color.r, max(color.g, color.b));
    float3 result = color;
    [branch] if (largest > 1.0f)
    {
        const float saturation = 1.0f - Fo4HdrSmallestChannel(color) / largest;
        const float band = Fo4HdrNeonColors * smoothstep(1.0f, 4.0f, largest);
        // BT.709 holds more color at its green than at the cyan and yellow beside it, so a green
        // light that turned would fade sooner, for all its dimming.
        const float greenLead = saturate((color.g - max(color.r, color.b)) / largest);
        const float turn = band * smoothstep(0.3f, 0.9f, saturation) * (1.0f - greenLead);
        [branch] if (turn > 0.0f)
        {
            const float3 lab = Fo4HdrOklabFromBt709(color);
            // Far above 4 every channel rolls off to the same value and rounding takes the hue, so
            // a brighter light turns toward the one it has at 32.
            const float3 bounded = color * min(1.0f, 32.0f / largest);
            const float3 rolled = bounded < 1.0f ? bounded : 4.0f - 3.0f * exp((1.0f - bounded) / 3.0f);
            const float2 turned = lerp(lab.yz, Fo4HdrOklabFromBt709(rolled).yz, turn);
            result = Fo4HdrBt709FromOklab(
                float3(lab.x, turned * (length(lab.yz) / max(length(turned), 1.0e-6f))));
            // The new hue can hold less chroma, so a channel below zero is mixed out with the
            // gray of equal luminance. Ottosson's clip, which Perceptual uses, has two answers
            // at BT.709's blue, one 15% short of the other, and rounding would pick either as a
            // light brightens.
            const float smallest = Fo4HdrSmallestChannel(result);
            if (smallest < 0.0f)
            {
                const float luminance = dot(result, kBt709Luma);
                result = max(lerp(luminance, result, luminance / (luminance - smallest)), 0.0f);
            }
        }
        result *= exp2(-0.5f * band * saturation * saturation * largest / (largest + 1.0f));
    }
    return result;
}

float3 Fo4HdrApplyImageControls(float3 color)
{
    float3 controlled = color;
    [branch] if (Fo4HdrNeutralImageControls == kFo4HdrAllImageControls)
    {
        // Keep default bypass and above-knee identity exact. Do not send a
        // Blacks-only edit through unrelated contrast/saturation arithmetic.
        controlled = Fo4HdrApplyBlacks(color);
    }
    else
    {
        // White balance runs first: after the others, it would leave whatever Saturation,
        // Color Boost and Density had added to a cast.
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrColorAdaptationControl))
            color = Fo4HdrApplyColorAdaptation(color);
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrColorBalanceControl))
            color = Fo4HdrApplyColorBalance(color);
        color = Fo4HdrApplyTonalControls(color);
        color = Fo4HdrApplyBlacks(color);
        // Density darkens a color most between gray and the gamut edge, so it runs before
        // Highlight Saturation fades bright colors toward gray, or brighter lights dim.
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrDensityControl))
            color = Fo4HdrApplyDensity(color);
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrSaturationControl))
            color = Fo4HdrApplySaturation(color);
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrSplitToneControl))
            color = Fo4HdrApplySplitTone(color);
        // After Highlight Saturation, which would otherwise fade the turned color.
        [branch] if (Fo4HdrImageControlChanged(kFo4HdrNeonColorsControl))
            color = Fo4HdrApplyNeonColors(color);
        controlled = Fo4HdrSanitizeImage(color);
    }
    return controlled;
}

#endif
