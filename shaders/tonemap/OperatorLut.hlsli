// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_OPERATOR_LUT_HLSLI
#define FO4ISOTOPE_OPERATOR_LUT_HLSLI

// SDR tables hold relative BT.709 with white at 1 instead of BT.2020 nits; 3DCF takes
// its sRGB display target there.
#ifndef FO4HDR_SDR_OPERATOR_OUTPUT
#define FO4HDR_SDR_OPERATOR_OUTPUT 0
#endif

#include "../output/DisplayMath.hlsli"
#include "OperatorInput.hlsli"
#include "Basecurve.hlsli"
#include "Dcf.hlsli"
#include "Flim.hlsli"
#include "Gt7.hlsli"
#include "Gt7Constants.hlsli"
#include "OklabGamutClip.hlsli"
#include "Sigmoid.hlsli"

// The ACES2 shaper width must match the CPU lattice, and so must OpenDRT's and
// spektrafilm's stored-value offset (OperatorLutValueOffset): 0.01 nit, relative
// to their 100-nit SDR white in SDR tables.
#if FO4HDR_SDR_OPERATOR_OUTPUT
static const float kFo4HdrAces2ShaperWidth = 3.0f;
static const float kFo4HdrOperatorLutValueOffset = 1.0e-4f;
#else
static const float kFo4HdrAces2ShaperWidth = 2.0f;
static const float kFo4HdrOperatorLutValueOffset = 0.01f;
#endif


void Fo4HdrGroupedOperatorCoefficient(
    float position, float logicalEdge, float textureEdge,
    out float2 coordinates, out float2 weights)
{
    const float slice = min(floor(position),
        logicalEdge - 2.0f);
    const float t = position - slice;
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float oneMinusT = 1.0f - t;
    const float4 cubic = float4(
        oneMinusT * oneMinusT * oneMinusT / 6.0f,
        (3.0f * t3 - 6.0f * t2 + 4.0f) / 6.0f,
        (-3.0f * t3 + 3.0f * t2 + 3.0f * t + 1.0f) / 6.0f,
        t3 / 6.0f);
    weights = float2(cubic.x + cubic.y, cubic.z + cubic.w);
    const float2 physical = float2(
        slice + cubic.y / weights.x,
        slice + 2.0f + cubic.w / weights.y);
    coordinates = (physical + 0.5f) / textureEdge;
}

float3 Fo4HdrSampleOperatorCoefficientLut(
    Texture3D<float4> lut, SamplerState samplerState, float3 shaped,
    float logicalEdge, float textureEdge)
{
    float2 redCoordinates, redWeights;
    float2 greenCoordinates, greenWeights;
    float2 blueCoordinates, blueWeights;
    Fo4HdrGroupedOperatorCoefficient(
        shaped.r * (logicalEdge - 1.0f), logicalEdge, textureEdge,
        redCoordinates, redWeights);
    Fo4HdrGroupedOperatorCoefficient(
        shaped.g * (logicalEdge - 1.0f), logicalEdge, textureEdge,
        greenCoordinates, greenWeights);
    Fo4HdrGroupedOperatorCoefficient(
        shaped.b * (logicalEdge - 1.0f), logicalEdge, textureEdge,
        blueCoordinates, blueWeights);
    float3 mapped = 0.0f;
    [unroll]
    for (int blueTap = 0; blueTap < 2; ++blueTap)
    {
        [unroll]
        for (int greenTap = 0; greenTap < 2; ++greenTap)
        {
            [unroll]
            for (int redTap = 0; redTap < 2; ++redTap)
                mapped += redWeights[redTap] * greenWeights[greenTap] *
                    blueWeights[blueTap] * lut.SampleLevel(samplerState,
                        float3(redCoordinates[redTap],
                            greenCoordinates[greenTap],
                            blueCoordinates[blueTap]), 0.0f).rgb;
        }
    }
    return mapped;
}

float Fo4HdrGamutScale(float limit, float knee)
{
    if (knee <= 0.0f) return saturate(limit);
    // min-minus-correction avoids cancelling a huge peak/dark-channel ratio.
    const float blend = saturate(1.0f - abs(limit - 1.0f) / knee);
    return saturate(min(limit, 1.0f) - 0.25f * knee * blend * blend);
}

// Match ApplyAgxDisplayGamut after interpolation: preserve luminance while
// removing negative channels, then preserve RGB ratios at the display peak.
float3 Fo4HdrAgxDisplayGamut(float3 value, float peak)
{
    const float luminance = dot(value, float3(0.2627f, 0.6780f, 0.0593f));
    const float center = max(luminance, 0.0f);
    const float3 chroma = value - luminance;
    const float minimumChroma = min(chroma.r, min(chroma.g, chroma.b));
    const float lowerScale = minimumChroma < 0.0f ?
        Fo4HdrGamutScale(center / -minimumChroma, 0.05f) : 1.0f;
    value = center + lowerScale * chroma;
    const float maximum = max(value.r, max(value.g, value.b));
    const float minimum = min(value.r, min(value.g, value.b));
    if (maximum <= 0.0f) return 0.0f;
    const float knee = 0.05f * saturate((maximum - minimum) / maximum);
    return clamp(value * Fo4HdrGamutScale(peak / maximum, knee), 0.0f, peak);
}

#if FO4HDR_SDR_OPERATOR_OUTPUT
// Match WhiteChromaScale: the knee'd chroma scale about the luminance center that
// brings the brightest channel to white.
float Fo4HdrSdrWhiteChromaScale(float center, float3 chroma)
{
    const float maximumChroma = max(chroma.r, max(chroma.g, chroma.b));
    return maximumChroma > 0.0f ?
        Fo4HdrGamutScale((1.0f - center) / maximumChroma, 0.05f) : 1.0f;
}

// Match ContainSdrOperatorOutput for GT7 from relative BT.2020: the official per-channel
// clip at white, then BT.709 chroma contracted toward luminance with the 5% knee until
// it fits, keeping luminance below white. This is the CPU matrix.
float3 Fo4HdrSdrGt7ContainBt2020(float3 value)
{
    const float3x3 toBt709 = {
        1.6604909457791666f, -0.5876410948776531f, -0.0728498646690886f,
        -0.12455046636659303f, 1.1328998802803918f, -0.008349422033247976f,
        -0.01815076427030725f, -0.10057889487266629f, 1.118729662272663f
    };
    const float3 clipped = mul(toBt709, saturate(value));
    const float luminance = dot(clipped, float3(0.2126f, 0.7152f, 0.0722f));
    if (luminance >= 1.0f) return 1.0f;
    const float center = max(luminance, 0.0f);
    const float3 chroma = clipped - luminance;
    const float minimumChroma = min(chroma.r, min(chroma.g, chroma.b));
    const float lowerScale = minimumChroma < 0.0f ?
        Fo4HdrGamutScale(center / -minimumChroma, 0.05f) : 1.0f;
    const float scale = min(lowerScale, Fo4HdrSdrWhiteChromaScale(center, chroma));
    return saturate(center + scale * chroma);
}

// The same from relative BT.709, which the base curve workflows end in. This is the CPU
// matrix.
float3 Fo4HdrSdrGt7Containment(float3 value)
{
    const float3x3 toBt2020 = {
        0.627403895934699f, 0.329283038377884f, 0.043313065687417f,
        0.069097289358232f, 0.919540395075459f, 0.011362315566309f,
        0.016391438875150f, 0.088013307877226f, 0.895595253247624f
    };
    return Fo4HdrSdrGt7ContainBt2020(mul(toBt2020, value));
}

// Match ContainSdrOperatorOutput for AgX: each channel soft-clips at zero, with
// a knee 5% of BT.709 luminance wide, and scales back to that luminance; chroma
// then contracts toward it until the brightest channel fits.
float3 Fo4HdrSdrDisplayGamut(float3 value)
{
    const float3 weights = float3(0.2126f, 0.7152f, 0.0722f);
    const float luminance = dot(value, weights);
    if (luminance <= 0.0f) return 0.0f;
    if (luminance >= 1.0f) return 1.0f;
    const float knee = 0.05f * luminance;
    const float3 blend = saturate(1.0f - abs(value) / knee);
    const float3 lifted = max(value, 0.0f) + 0.25f * knee * blend * blend;
    const float3 chroma = lifted * (luminance / dot(lifted, weights)) - luminance;
    return saturate(luminance + Fo4HdrSdrWhiteChromaScale(luminance, chroma) * chroma);
}
#endif

// The full-FP16-range shaper matches the CPU lattice coordinates.
float3 Fo4HdrSampleOperatorLut(
    Texture3D<float4> operatorLut,
    SamplerState operatorSampler,
    float3 sceneLinear,
    uint productionMode,
    float shaperAngleGain,
    float shaperBias,
    float displayPeakNits, float2 shaperParameters)
{
    const float kInputOffset = 1.0f / 65536.0f;

    sceneLinear = float3(
        Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g),
        Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    // The production black endpoint bypasses the coefficient spline, which
    // otherwise reconstructs black by cancelling quantized coefficients with
    // adapter-dependent residuals. Preserve only exact black, never a dark band
    // or an individual zero channel of a colored input. A table whose black is
    // lifted holds zero alpha and looks its black up like any other input; only
    // exact black reads that alpha.
    bool blackEndpoint = false;
    [branch]
    if (all(sceneLinear == 0.0f))
        blackEndpoint = operatorLut.Load(int4(0, 0, 0, 0)).a > 0.5f;
    if (blackEndpoint) return 0.0f.xxx;
    float3 encoded = log2(sceneLinear + kInputOffset);
    const float center = shaperParameters.x;
    const float width = productionMode == 1u ? kFo4HdrAces2ShaperWidth : 3.0f;
    const float3 shaped = saturate(atan((encoded - center) / width) *
        shaperAngleGain + encoded * shaperParameters.y + shaperBias);
    float3 mapped = 0.0f;
    // GT7, mode 3, runs per pixel and reads no table.
    [branch]
    if (productionMode >= 1u && productionMode <= 5u && productionMode != 3u)
    {
        // The immutable texture is exactly the padded lattice, so its size is
        // the edge and cannot disagree with the table it holds.
        uint textureWidth, textureHeight, textureDepth;
        operatorLut.GetDimensions(textureWidth, textureHeight, textureDepth);
        const float textureEdge = (float)textureWidth;
        // Eight grouped trilinear reads reconstruct the padded coefficient
        // lattice for the complete selected operator.
        mapped = Fo4HdrSampleOperatorCoefficientLut(
            operatorLut, operatorSampler, shaped, textureEdge - 2.0f,
            textureEdge);
        // OpenDRT and spektrafilm store log2(max(value, 0) + offset).
        if (productionMode == 4u || productionMode == 5u)
            mapped = exp2(mapped) - kFo4HdrOperatorLutValueOffset;
    }
    else
    {
        // Unknown production modes fail closed; never alias another operator.
        mapped = 0.0f;
    }
    // The source operators' final display clamp belongs here, not at lattice
    // vertices: clipping first creates artificial interpolation knees.
#if FO4HDR_SDR_OPERATOR_OUTPUT
    // ACES2 and OpenDRT clamp like their Rec.709 presets, spektrafilm like its Rec.709
    // scan.
    if (productionMode == 2u) return Fo4HdrSdrDisplayGamut(mapped);
    return saturate(mapped);
#else
    if (productionMode == 2u)
        return Fo4HdrAgxDisplayGamut(mapped, displayPeakNits);
    return clamp(mapped, 0.0f, displayPeakNits);
#endif
}

// GT7 per pixel: scene BT.709 at 203 nits per unit into its BT.2020
// framebuffer at 100, then absolute BT.2020 nits clipped at the peak, or in SDR relative
// to its 250-nit white, contained as its tables were.
float3 Fo4HdrApplyGt7Operator(float3 sceneLinear, float displayPeakNits, Fo4HdrGt7Constants gt7)
{
    const float3 sanitized = float3(Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g), Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    const float3 framebuffer = mul(kFo4HdrGt7Bt709ToBt2020, sanitized) *
        (203.0f / kFo4HdrGt7ReferenceLuminance);
    const float3 mapped =
        Fo4HdrGt7PreparedColorVolume(framebuffer, gt7.curve, gt7.shoulder, gt7.color);
#if FO4HDR_SDR_OPERATOR_OUTPUT
    return Fo4HdrSdrGt7ContainBt2020(mapped / gt7.shoulder.w);
#else
    return clamp(mapped * kFo4HdrGt7ReferenceLuminance, 0.0f, displayPeakNits);
#endif
}

// Sigmoid per pixel: absolute BT.2020 nits at 203 nits per unit, or in SDR relative
// BT.709 with white at 1, contained as the operator tables are.
float3 Fo4HdrApplySigmoidOperator(float3 sceneLinear, float displayPeakNits,
    Fo4HdrSigmoidConstants sigmoid)
{
    const float3 sanitized = float3(Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g), Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    const float3 relative = Fo4HdrEvaluateSigmoid(Fo4HdrExpandPrimaries(sanitized), sigmoid);
#if FO4HDR_SDR_OPERATOR_OUTPUT
    return saturate(Fo4HdrReducePrimaries(relative));
#else
    return clamp(relative * 203.0f, 0.0f, displayPeakNits);
#endif
}

// flim per pixel: its picture times the HDR gain in absolute BT.2020 nits at 203
// nits per unit, or in SDR the picture alone, relative BT.709 with white at 1,
// contained as the operator tables are.
float3 Fo4HdrApplyFlimOperator(float3 sceneLinear, float displayPeakNits, Fo4HdrFlimConstants flim)
{
    const float3 sanitized = float3(Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g), Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    const float3 picture = Fo4HdrEvaluateFlim(sanitized, flim);
#if FO4HDR_SDR_OPERATOR_OUTPUT
    return picture;
#else
    const float3 nits = picture * (203.0f * exp2(Fo4HdrFlimGainStops(picture, flim)));
    return clamp(Fo4HdrExpandPrimaries(nits), 0.0f, displayPeakNits);
#endif
}

// Kinematic (mode 8), Dynamic (mode 9) and Cinematic DRT (mode 10) per pixel: absolute
// BT.2020 nits with SDR white at 100 nits, Cinematic DRT's SDR picture times its gain by
// scene exposure, or in SDR relative BT.709 with white at 1. Cinematic DRT keeps upstream's
// final clip, fitted to BT.709 in SDR as GT7's output is, and so do Kinematic and Dynamic
// without Preserve Color; with it they end with Ottosson's gamut clip (OklabGamutClip.hlsli),
// into BT.2020 at the peak or into BT.709.
float3 Fo4HdrApplyBasecurveOperator(float3 sceneLinear, uint productionMode, float displayPeakNits,
    Fo4HdrBasecurveConstants basecurve)
{
    const float3 sanitized = float3(Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g), Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    const float3 looked = Fo4HdrBasecurveLook(sanitized, basecurve);
    const bool cinematic = productionMode == 10u;
    // 0 in Cinematic DRT, which keeps upstream's clip.
    const bool preserveColor = basecurve.saturation.y > 0.5f;
    float3 picture;
    [branch]
    if (cinematic)
        picture = Fo4HdrEvaluateCinematicDrt(looked, basecurve);
    else
        picture = Fo4HdrEvaluateFitWorkflow(looked, basecurve);
#if FO4HDR_SDR_OPERATOR_OUTPUT
    [branch]
    if (preserveColor)
        picture = saturate(Fo4HdrOklabProjectToCusp(Fo4HdrReducePrimaries(picture), false));
    else
        picture = Fo4HdrSdrGt7Containment(Fo4HdrReducePrimaries(picture));
    return picture;
#else
    // The final step's ceiling: the peak over SDR white.
    const float ceiling = basecurve.toneScale[0].x;
    [branch]
    if (preserveColor) picture = Fo4HdrOklabProjectToCusp(picture / ceiling, true) * ceiling;
    const float gainStops = cinematic ? Fo4HdrCinematicGainStops(sanitized, basecurve) : 0.0f;
    return clamp(picture * (100.0f * exp2(gainStops)), 0.0f, displayPeakNits);
#endif
}

// 3DCF per pixel: absolute BT.2020 nits with white at the display peak, or in SDR its
// sRGB-target picture as relative BT.709 with white at 1.
float3 Fo4HdrApplyDcfOperator(float3 sceneLinear, float displayPeakNits, Fo4HdrDcfConstants dcf)
{
    const float3 sanitized = float3(Fo4HdrSanitizeOperatorInput(sceneLinear.r),
        Fo4HdrSanitizeOperatorInput(sceneLinear.g), Fo4HdrSanitizeOperatorInput(sceneLinear.b));
    const float3 picture = Fo4HdrEvaluateDcf(sanitized, dcf);
#if FO4HDR_SDR_OPERATOR_OUTPUT
    return saturate(Fo4HdrReducePrimaries(picture));
#else
    return clamp(picture * dcf.output.y, 0.0f, displayPeakNits);
#endif
}

// The selected production operator for scene-linear BT.709 input: GT7 (mode 3), sigmoid
// (mode 6), flim (mode 7), Kinematic (mode 8), Dynamic (mode 9), Cinematic DRT (mode 10)
// and 3DCF (mode 11) run per pixel and read no table; modes 1, 2, 4 and 5 sample theirs.
float3 Fo4HdrApplyOperator(
    Texture3D<float4> operatorLut,
    SamplerState operatorSampler,
    float3 sceneLinear,
    uint productionMode,
    float shaperAngleGain,
    float shaperBias,
    float displayPeakNits, float2 shaperParameters,
    Fo4HdrSigmoidConstants sigmoid, Fo4HdrFlimConstants flim,
    Fo4HdrBasecurveConstants basecurve, Fo4HdrDcfConstants dcf, Fo4HdrGt7Constants gt7)
{
    float3 mapped;
    [branch]
    if (productionMode == 3u)
        mapped = Fo4HdrApplyGt7Operator(sceneLinear, displayPeakNits, gt7);
    else if (productionMode == 6u)
        mapped = Fo4HdrApplySigmoidOperator(sceneLinear, displayPeakNits, sigmoid);
    else if (productionMode == 7u)
        mapped = Fo4HdrApplyFlimOperator(sceneLinear, displayPeakNits, flim);
    else if (productionMode >= 8u && productionMode <= 10u)
        mapped = Fo4HdrApplyBasecurveOperator(sceneLinear, productionMode, displayPeakNits, basecurve);
    else if (productionMode == 11u)
        mapped = Fo4HdrApplyDcfOperator(sceneLinear, displayPeakNits, dcf);
    else
        mapped = Fo4HdrSampleOperatorLut(operatorLut, operatorSampler, sceneLinear,
            productionMode, shaperAngleGain, shaperBias, displayPeakNits, shaperParameters);
    return mapped;
}

#endif
