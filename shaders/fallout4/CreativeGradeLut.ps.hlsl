// SPDX-License-Identifier: MIT
// Copyright (c) 2024 Carlos Lopez Jr.
// Copyright (c) 2025 Carlos Lopez Jr.
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/games/fallout4/12_luts_0x80802E60.ps_5_0.hlsl
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/shaders/draw.hlsl
// Adapted for FO4Isotope from that shader and
// src/shaders/tonemap.hlsl. Modification: retain Fallout 4's four weighted LUT
// look through a project-owned RGB Ratio HDR extension read with a selectable
// gamma-2.2 or sRGB grading curve, and insert the selected
// production operator, through its Color Processing, exactly once before TAA. Apply a project-authored
// grade-strength blend and BT.709 image controls
// before that operator and the Tone Curve and Gamut Expansion after it. ACES 2.0, AgX, OpenDRT and spektrafilm use a device-scoped
// immutable FP16 operator LUT generated outside the hot path; GT7 and the others
// evaluate per pixel from b13 constants. Every operator
// publishes absolute linear BT.2020 and uses UI-white-relative BT.2020
// transport so later native backbuffer UI may retain its own
// paper white while temporal history keeps fixed scene units. The stored color is
// dithered for its target's precision. FO4HDR_FILM_GRAIN builds of the hosted entry
// points add film grain to it first.
// See THIRD_PARTY_NOTICES.md.
// Direct Academy ACES 2.0 remains an internal component of the adapted ACES 2.0
// source response and is not a selectable operator.

#include "../tonemap/ColorProcessing.hlsli"
#include "../output/DisplayMath.hlsli"
#include "../output/Dithering.hlsli"
#include "LiveSettingsConstants.hlsli"
#include "PerHue.hlsli"
#include "ImageControls.hlsli"
#include "GradeTransfer.hlsli"
#ifdef FO4HDR_FILM_GRAIN
#include "FilmGrain.hlsli"

Texture2D<float4> Fo4HdrFilmGrainSheet : register(t17);
#endif

Texture2D<float4> SceneTexture : register(t0);
Texture3D<float4> Lut0 : register(t3);
Texture3D<float4> Lut1 : register(t4);
Texture3D<float4> Lut2 : register(t5);
Texture3D<float4> Lut3 : register(t6);
Texture3D<float4> OperatorLut : register(t7);

SamplerState SceneSampler : register(s0);
SamplerState Lut0Sampler : register(s3);
SamplerState Lut1Sampler : register(s4);
SamplerState Lut2Sampler : register(s5);
SamplerState Lut3Sampler : register(s6);
SamplerState OperatorLutSampler : register(s7);

cbuffer Fallout4LutConstants : register(b2)
{
    float4 cb2[2];
}

float3 Fo4HdrSampleWeightedGrade(float3 scene)
{
    const float3 coordinate = (15.0f * Fo4HdrRgbRatioCoordinates(scene) + 0.5f) / 16.0f;
    const float4x3 samples = float4x3(
        Lut0.SampleLevel(Lut0Sampler, coordinate, 0).rgb,
        Lut1.SampleLevel(Lut1Sampler, coordinate, 0).rgb,
        Lut2.SampleLevel(Lut2Sampler, coordinate, 0).rgb,
        Lut3.SampleLevel(Lut3Sampler, coordinate, 0).rgb);
    return mul(cb2[1], samples);
}

float3 Fo4HdrSampleWeightedBlack()
{
    // Texel (0,0,0) is the code every look returns at exact black.
    const float4x3 samples = float4x3(
        Lut0.Load(int4(0, 0, 0, 0)).rgb,
        Lut1.Load(int4(0, 0, 0, 0)).rgb,
        Lut2.Load(int4(0, 0, 0, 0)).rgb,
        Lut3.Load(int4(0, 0, 0, 0)).rgb);
    return mul(cb2[1], samples);
}

float4 Fo4HdrGradeAndMapScene(float4 sceneSample)
{
    // Scene exposure was already applied by the qualified tone-map-family
    // replacement, before Fallout 4's later native HUD draws. Keeping this
    // seam exposure-neutral prevents the LUT/operator from dimming those UI
    // pixels a second time. The RGB Ratio guide bounds only the LUT lookup.
    const float3 hdrLinear = Fo4HdrGradeCleanScene(sceneSample.rgb);
    float3 result = hdrLinear;
    if (Fo4HdrVanillaGradeStrength > 0.0f)
    {
        [branch] if (Fo4HdrColorGradingCurve == Fo4HdrGradeCurveSrgb)
            result = Fo4HdrTransferRgbRatioGradeSrgb(hdrLinear,
                Fo4HdrSampleWeightedGrade(hdrLinear), Fo4HdrSampleWeightedBlack(),
                Fo4HdrVanillaGradeStrength);
        else
            result = Fo4HdrTransferRgbRatioGrade(hdrLinear,
                Fo4HdrSampleWeightedGrade(hdrLinear), Fo4HdrVanillaGradeStrength);
    }
    float luminanceRemoval;
    float colorRemoval;
    Fo4HdrResolveVanillaGradeRemoval(cb2[1], Fo4HdrLutProfilesActive,
        Fo4HdrFallbackGradeLuminanceRemoval,
        Fo4HdrFallbackGradeColorRemoval,
        Fo4HdrLutProfileLuminanceRemoval,
        Fo4HdrLutProfileColorRemoval, luminanceRemoval, colorRemoval);
    Fo4HdrApplyGradeMaster(Fo4HdrGradeLuminanceRemoval, Fo4HdrGradeColorRemoval,
        luminanceRemoval, colorRemoval);
    result = Fo4HdrApplyVanillaGradeRemoval(
        hdrLinear, result, luminanceRemoval, colorRemoval);
    result = Fo4HdrApplyImageControls(result);
    result = Fo4HdrApplyPerHue(result);
    // Modes 1..11 are ACES2, AgX, GT7, OpenDRT, spektrafilm, sigmoid, flim,
    // Basecurve's three workflows and 3DCF. ACES2, AgX, OpenDRT and spektrafilm share the
    // t7/s7 LUT seam; the rest run per pixel.
    if (Fo4HdrProductionMode >= 1u && Fo4HdrProductionMode <= 11u)
    {
        const float3 absoluteBt2020Nits = Fo4HdrApplyColorProcessing(
            OperatorLut, OperatorLutSampler, result,
            Fo4HdrProductionMode,
            Fo4HdrOperatorShaperAngleGain,
            Fo4HdrOperatorShaperBias, Fo4HdrDisplayPeakNits,
            Fo4HdrOperatorShaperParameters, Fo4HdrSigmoid, Fo4HdrFlim, Fo4HdrBasecurve, Fo4HdrDcf,
            Fo4HdrGt7, Fo4HdrColorProcessing, true, Fo4HdrGamutExpansion, Fo4HdrToneCurve);
        // Match RenoDX's UI-relative intermediate. The temporal replacements
        // locally undo this scale before using their fixed scene-white history.
        result = absoluteBt2020Nits / Fo4HdrUiTransportWhiteNits;
    }
    return float4(result, sceneSample.a);
}

void main(
    float4 position : SV_POSITION0,
    float2 texcoord : TEXCOORD0,
    out float4 output : SV_Target0)
{
    output = Fo4HdrGradeAndMapScene(SceneTexture.Sample(SceneSampler, texcoord));
    output.rgb = Fo4HdrDitherStore(output.rgb, position.xy, Fo4HdrDitherTarget);
}

// Hosted presentation: the transport white is the host's paper white, and the
// result leaves in the host's scene format. Every later pass is the host's.
float4 Fo4HdrHostedOutput(float2 position, float2 texcoord, bool contained)
{
    float4 scene = Fo4HdrGradeAndMapScene(SceneTexture.Sample(SceneSampler, texcoord));
#ifdef FO4HDR_FILM_GRAIN
    scene.rgb = Fo4HdrGrainLight(Fo4HdrFilmGrainSheet, scene.rgb,
        Fo4HdrDisplayPeakNits / Fo4HdrUiTransportWhiteNits, uint2(position),
        Fo4HdrFilmGrainOffset, Fo4HdrFilmGrainScale);
#endif
    return float4(Fo4HdrDitherStore(Fo4HdrEncodeHostedScene(scene.rgb, contained), position,
        Fo4HdrDitherTarget), scene.a);
}

void mainHosted(
    float4 position : SV_POSITION0,
    float2 texcoord : TEXCOORD0,
    out float4 output : SV_Target0)
{
    output = Fo4HdrHostedOutput(position.xy, texcoord, false);
}

// For a target that stores no negative values.
void mainHostedContained(
    float4 position : SV_POSITION0,
    float2 texcoord : TEXCOORD0,
    out float4 output : SV_Target0)
{
    output = Fo4HdrHostedOutput(position.xy, texcoord, true);
}
