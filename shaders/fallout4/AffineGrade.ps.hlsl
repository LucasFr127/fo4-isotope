// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../tonemap/ColorProcessing.hlsli"
#include "LiveSettingsConstants.hlsli"
#include "ImageControls.hlsli"
#include "PerHue.hlsli"
#include "GradeTransfer.hlsli"
#include "AffineGrade.hlsli"
#include "../output/Dithering.hlsli"

Texture2D<float4> SceneTexture : register(t0);
Texture3D<float4> OperatorLut : register(t7);
SamplerState SceneSampler : register(s0);
SamplerState OperatorLutSampler : register(s7);

cbuffer Fallout4LutConstants : register(b2)
{
    float4 cb2[2];
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    const float4 source = SceneTexture.Sample(SceneSampler, uv);
    const float3 hdrLinear = Fo4HdrGradeCleanScene(source.rgb);
    // Branch once with a literal curve per arm. Passing the uniform curve into
    // the decode helpers compiles every decode to both curves and a select.
    float3 result;
    [branch] if (Fo4HdrColorGradingCurve == Fo4HdrGradeCurveSrgb)
        result = Fo4HdrAffineGrade(
            hdrLinear, Fo4HdrVanillaGradeStrength, Fo4HdrGradeCurveSrgb);
    else
        result = Fo4HdrAffineGrade(
            hdrLinear, Fo4HdrVanillaGradeStrength, Fo4HdrGradeCurveGamma22);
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
    // Grading retains scene-linear BT.709; the complete display operator owns
    // highlight convergence and the conversion to absolute linear BT.2020.
    if (Fo4HdrProductionMode >= 1u && Fo4HdrProductionMode <= 11u)
    {
        result = Fo4HdrApplyColorProcessing(OperatorLut, OperatorLutSampler,
            result, Fo4HdrProductionMode, Fo4HdrOperatorShaperAngleGain,
            Fo4HdrOperatorShaperBias, Fo4HdrDisplayPeakNits,
            Fo4HdrOperatorShaperParameters, Fo4HdrSigmoid, Fo4HdrFlim, Fo4HdrBasecurve, Fo4HdrDcf,
            Fo4HdrGt7, Fo4HdrColorProcessing, true, Fo4HdrGamutExpansion, Fo4HdrToneCurve) /
            Fo4HdrUiTransportWhiteNits;
    }
    return float4(Fo4HdrDitherStore(result, position.xy, Fo4HdrDitherTarget), source.a);
}
