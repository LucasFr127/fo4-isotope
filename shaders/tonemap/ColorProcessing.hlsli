// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Color Processing: tone maps a color's brightness through the operator's response to
// gray and keeps its chromaticity, then blends that with the operator's own result by
// Amount. MaxRGB follows ITU-R BT.2408-5 Annex 5 and SMPTE ST 2094-40 Annex B.4, with the
// direct and indirect paths to white of T. Lottes, "Advanced Techniques and Optimization of
// HDR Color Pipelines", GDC 2016; EVILS and LPM keep their upstreams' files and licences.
// HDR's Tone Curve runs next, and Gamut Expansion then moves saturated
// colors toward P3-D65.
#ifndef FO4ISOTOPE_COLOR_PROCESSING_HLSLI
#define FO4ISOTOPE_COLOR_PROCESSING_HLSLI

#include "OperatorLut.hlsli"
#include "ColorProcessingConstants.hlsli"
#include "ColorProcessingEvils.hlsli"
#include "ColorProcessingLpm.hlsli"
#include "ToneCurve.hlsli"

static const float3 kFo4HdrColorProcessingBt2020Luminance = float3(0.2627f, 0.6780f, 0.0593f);
static const float3 kFo4HdrColorProcessingBt709Luminance = float3(0.2126f, 0.7152f, 0.0722f);
// Linear BT.2020 to P3-D65, inverse(RGBP3_to_XYZ) * RGB2020_to_XYZ with P3's primaries at
// (0.680, 0.320), (0.265, 0.690) and (0.150, 0.060).
static const float3x3 kFo4HdrBt2020ToP3 = {
    1.343578252584f, -0.282179670526f, -0.061398582058f,
    -0.065297452789f, 1.075787915849f, -0.010490463059f,
    0.002821787262f, -0.019598494524f, 1.016776707263f};
// The BT.2020 shift that turns BT.709's red and green hues onto P3-D65's, at the P3 primary's
// own chroma and luminance, for each unit by which that channel leads the other two. Cyan,
// which is white without red, takes red's with the opposite sign.
static const float3 kFo4HdrRedTurn = {0.001678774f, -0.001840848f, 0.013609674f};
static const float3 kFo4HdrGreenTurn = {-0.024938856f, 0.003929744f, 0.065547580f};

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

// Moves a saturated color away from the gray of its luminance, from BT.709's edge toward
// P3-D65's, and turns its hue near that edge. These are the chrominance step of ETSI
// TS 103 433-1's inverse gamut mapping (D.4.3) and the hue step of its P3 preset (D.4.5),
// without their tables: along the line from gray a gamut ends where its lowest channel
// reaches zero. The scene color, the operator's input, says how saturated a color is,
// because operators whiten bright ones by different amounts.
float3 Fo4HdrExpandGamut(float3 sceneBt2020, float3 bt2020Nits, float displayPeakNits, float amount)
{
    float3 result = bt2020Nits;
    [branch] if (amount > 0.0f)
    {
        const float3 scene = Fo4HdrReducePrimaries(sceneBt2020);
        const float highest = max(scene.r, max(scene.g, scene.b));
        const float lowest = min(scene.r, min(scene.g, scene.b));
        const float weight = amount * smoothstep(0.7f, 1.0f, (highest - lowest) / max(highest, 1.0e-6f));
        [branch] if (weight > 0.0f)
        {
            const float3 bt709 = Fo4HdrReducePrimaries(bt2020Nits);
            const float3 p3 = mul(kFo4HdrBt2020ToP3, bt2020Nits);
            const float luminance = dot(bt2020Nits, kFo4HdrColorProcessingBt2020Luminance);
            // The floor keeps a near-gray's rounding error out of the ratio.
            const float p3Depth = max(luminance - min(p3.r, min(p3.g, p3.b)), 1.0e-4f * luminance + 1.0e-9f);
            const float bt709Depth = max(luminance - min(bt709.r, min(bt709.g, bt709.b)), p3Depth);
            // Yellow, blue and magenta keep their hue. Past BT.709's edge the turn fades to none at
            // P3's, since a color that an operator took there would turn too far.
            const float redLead = bt709.r - clamp(bt709.r, min(bt709.g, bt709.b), max(bt709.g, bt709.b));
            const float greenLead = max(bt709.g - max(bt709.r, bt709.b), 0.0f);
            const float turnWeight = weight * saturate((luminance - p3Depth) / max(bt709Depth - p3Depth, 1.0e-9f));
            const float3 shift = (redLead * kFo4HdrRedTurn + greenLead * kFo4HdrGreenTurn) * turnWeight;
            const float3 turnedP3 = p3 + mul(kFo4HdrBt2020ToP3, shift);
            const float turnedDepth =
                max(luminance - min(turnedP3.r, min(turnedP3.g, turnedP3.b)), 1.0e-4f * luminance + 1.0e-9f);
            // The stretch that takes BT.709's edge to P3's, and the room left before the edge that
            // the turn brings onto P3's, none for a color the operator already put past it. A hard
            // minimum would flatten the colors that operators take past BT.709 onto that edge; this
            // smooth one lands BT.709's edge 71% of the way for a hue that does not turn.
            const float stretch = weight * (bt709Depth / p3Depth - 1.0f);
            const float room = max(luminance / turnedDepth - 1.0f, 0.0f);
            const float gain = stretch * room / sqrt(stretch * stretch + room * room + 1.0e-12f);
            // The standard turns only colors beyond 7/8 of the way to P3's edge.
            const float turn = saturate(((1.0f + gain) * p3Depth - 0.875f * luminance) /
                ((p3Depth / turnedDepth - 0.875f) * luminance));
            // P3's red primary has a slightly negative BT.2020 blue.
            result = max(bt2020Nits + (bt2020Nits - luminance) * gain + shift * (turn * (1.0f + gain)), 0.0f);
            // A color that would pass the peak dims, since clipping one channel would turn its hue.
            const float ceiling = max(displayPeakNits, max(bt2020Nits.r, max(bt2020Nits.g, bt2020Nits.b)));
            result *= min(1.0f, ceiling / max(max(result.r, max(result.g, result.b)), 1.0e-6f));
        }
    }
    return result;
}

// The operator's result for scene-linear BT.709, in its own units, with the selected color
// mode. wideGamut marks an HDR result in BT.2020 nits, where the modes keep BT.2020
// chromaticity and the Tone Curve and Gamut Expansion follow; SDR keeps BT.709 and takes its
// curve after the game's filter. Black, non-finite colors,
// Tone Mapper and a zero Amount take the operator's own result, and a gray maps to the
// operator's own gray.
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
    Fo4HdrColorProcessingConstants colorProcessing, bool wideGamut, float gamutExpansion,
    Fo4HdrToneCurveConstants toneCurve)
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
    [branch] if (mapColor)
        result = Fo4HdrApplyOperator(operatorLut, operatorSampler, sceneLinear, productionMode,
            shaperAngleGain, shaperBias, displayPeakNits, shaperParameters, sigmoid, flim,
            basecurve, dcf, gt7);
    [branch] if (usable)
    {
        const float3 gray = Fo4HdrApplyOperator(operatorLut, operatorSampler, level, productionMode,
            shaperAngleGain, shaperBias, displayPeakNits, shaperParameters, sigmoid, flim,
            basecurve, dcf, gt7);
        float3 mapped;
        [branch] if (colorProcessing.method == 1u)
            mapped = Fo4HdrColorProcessingMaxRgb(color, gray, displayPeakNits, colorProcessing);
        else if (colorProcessing.method == 2u)
            mapped = Fo4HdrColorProcessingEvils(color, gray, displayPeakNits, weights);
        else
            mapped = Fo4HdrColorProcessingLpm(color, gray, displayPeakNits, weights, colorProcessing.lpmCrosstalk);
        result = colorProcessing.amount < 1.0f ? lerp(result, mapped, colorProcessing.amount) : mapped;
    }
    if (wideGamut)
    {
        [branch] if (toneCurve.active != 0u)
            result = Fo4HdrToneCurveNits(result, displayPeakNits, toneCurve);
        // Pass it color, which the calls above keep anyway: reading sceneLinear here would hold that
        // through the operator too, which costs time even at an amount of 0.
        result = Fo4HdrExpandGamut(color, result, displayPeakNits, gamutExpansion);
    }
    return result;
}

#endif
