// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Color Processing: tone maps a color's brightness through the operator's response to
// gray and keeps its chromaticity, then blends that with the operator's own result by
// Amount. MaxRGB follows ITU-R BT.2408-5 Annex 5 and SMPTE ST 2094-40 Annex B.4, with the
// direct and indirect paths to white of T. Lottes, "Advanced Techniques and Optimization of
// HDR Color Pipelines", GDC 2016; EVILS and LPM keep their upstreams' files and licences.
#ifndef FO4ISOTOPE_COLOR_PROCESSING_HLSLI
#define FO4ISOTOPE_COLOR_PROCESSING_HLSLI

#include "OperatorLut.hlsli"
#include "ColorProcessingConstants.hlsli"
#include "ColorProcessingEvils.hlsli"
#include "ColorProcessingLpm.hlsli"

static const float3 kFo4HdrColorProcessingBt2020Luminance = float3(0.2627f, 0.6780f, 0.0593f);
static const float3 kFo4HdrColorProcessingBt709Luminance = float3(0.2126f, 0.7152f, 0.0722f);

// The gray response at the color's largest channel, times the color's ratio to it, which
// keeps every channel at or under that response. Toward the peak the ratio fades to white
// by Lottes' crosstalk on the mapped maximum; above a Cross Saturation of 1 the fade runs on
// ratio^(1 / Cross Saturation), his indirect path, so brighter channels reach white first.
float3 Fo4HdrColorProcessingMaxRgb(float3 color, float3 gray, float peak, Fo4HdrColorProcessingConstants constants)
{
    const float maximum = max(color.r, max(color.g, color.b));
    const float3 ratio = saturate(color / maximum);
    const float mapped = saturate(max(gray.r, max(gray.g, gray.b)) / peak);
    const float white = constants.pathToWhiteOff != 0u ? 0.0f : pow(mapped, constants.crosstalk);
    const float crossSaturation = constants.crossSaturation;
    float3 faded = lerp(ratio, 1.0f, white);
    [branch] if (crossSaturation > 1.0f)
        faded = pow(saturate(lerp(pow(ratio, 1.0f / crossSaturation), 1.0f, white)), crossSaturation);
    return faded * gray;
}

// The operator's result for scene-linear BT.709, in its own units, with the selected color
// mode. wideGamut marks an HDR result in BT.2020 nits, where the modes keep BT.2020
// chromaticity; SDR keeps BT.709. Black, non-finite colors, Tone Mapper and a zero Amount
// take the operator alone, and a gray maps to the operator's own gray.
float3 Fo4HdrApplyColorProcessing(
    Texture3D<float4> operatorLut,
    SamplerState operatorSampler,
    float3 sceneLinear,
    uint productionMode,
    float shaperAngleGain,
    float shaperBias,
    float displayPeakNits, float2 shaperParameters,
    Fo4HdrSigmoidConstants sigmoid, Fo4HdrFlimConstants flim,
    Fo4HdrBasecurveConstants basecurve, Fo4HdrDcfConstants dcf, Fo4HdrGt7Constants gt7,
    Fo4HdrColorProcessingConstants colorProcessing, bool wideGamut)
{
    const float3 color = wideGamut ? Fo4HdrExpandPrimaries(sceneLinear) : sceneLinear;
    const float3 weights = wideGamut ? kFo4HdrColorProcessingBt2020Luminance : kFo4HdrColorProcessingBt709Luminance;
    const float maximum = max(color.r, max(color.g, color.b));
    const float luminance = dot(color, weights);
    const bool selected = colorProcessing.method >= 1u && colorProcessing.method <= 3u && colorProcessing.amount > 0.0f;
    const bool usable = selected && isfinite(maximum) && maximum > 0.0f && luminance > 0.0f;
    const float3 level = (colorProcessing.method == 1u ? maximum : luminance).xxx;
    const bool mapColor = !usable || colorProcessing.amount < 1.0f;
    // Keep these calls out of a loop: FXC hoists every operator's constant setup out of one
    // and keeps it live across the body, which more than doubles the pass's register count
    // and slows most operators, table ones included.
    float3 result = 0.0f;
    float3 gray = 0.0f;
    [branch] if (mapColor)
        result = Fo4HdrApplyOperator(operatorLut, operatorSampler, sceneLinear, productionMode,
            shaperAngleGain, shaperBias, displayPeakNits, shaperParameters, sigmoid, flim,
            basecurve, dcf, gt7);
    // The gray keeps a branch of its own: called inside the block below, it makes FXC mark
    // nearly all of CreativeGradeLutHosted precise.
    [branch] if (usable)
        gray = Fo4HdrApplyOperator(operatorLut, operatorSampler, level, productionMode,
            shaperAngleGain, shaperBias, displayPeakNits, shaperParameters, sigmoid, flim,
            basecurve, dcf, gt7);
    [branch] if (usable)
    {
        float3 mapped;
        [branch] if (colorProcessing.method == 1u)
            mapped = Fo4HdrColorProcessingMaxRgb(color, gray, displayPeakNits, colorProcessing);
        else if (colorProcessing.method == 2u)
            mapped = Fo4HdrColorProcessingEvils(color, gray, displayPeakNits, weights);
        else
            mapped = Fo4HdrColorProcessingLpm(color, gray, displayPeakNits, weights, colorProcessing.lpmCrosstalk);
        result = colorProcessing.amount < 1.0f ? lerp(result, mapped, colorProcessing.amount) : mapped;
    }
    return result;
}

#endif
