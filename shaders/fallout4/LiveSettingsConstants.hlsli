// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_LIVE_SETTINGS_CONSTANTS_HLSLI
#define FO4HDR_LIVE_SETTINGS_CONSTANTS_HLSLI

#include "../tonemap/BasecurveConstants.hlsli"
#include "../tonemap/ColorProcessingConstants.hlsli"
#include "../tonemap/DcfConstants.hlsli"
#include "../tonemap/FlimConstants.hlsli"
#include "../tonemap/Gt7Constants.hlsli"
#include "../tonemap/SigmoidConstants.hlsli"
#include "../tonemap/ToneCurveConstants.hlsli"

// Slot b13 is absent from the matched Fallout 4 shader family. This buffer
// starts with a fixed 32-byte operator prefix followed by Image/Effects controls.
// The native renderer owns validation,
// publication, and preservation/restoration of this complete 4960-byte buffer.
cbuffer Fo4HdrToneMapConstants : register(b13)
{
    // c0: operator/transport prefix.
    uint Fo4HdrProductionMode;
    float Fo4HdrDisplayPeakNits;
    float Fo4HdrSceneReferenceWhiteNits;
    float Fo4HdrUiTransportWhiteNits;

    // c1: operator/transport prefix.
    float Fo4HdrSceneExposureMultiplier;
    float Fo4HdrVideoWhiteNits;
    float Fo4HdrOperatorShaperAngleGain;
    float Fo4HdrOperatorShaperBias;

    // c2: Effects and upper-luminance Image controls.
    float Fo4HdrBloomStrength;
    float Fo4HdrVanillaGradeStrength;
    float Fo4HdrContrastSlope;
    float Fo4HdrHighlightsEv;

    // c3: remaining Image controls and developer exposure-lock state.
    float Fo4HdrShadowsEv;
    float Fo4HdrSaturation;
    // Session-only developer snapshot. Normal/persisted settings keep this zero.
    uint Fo4HdrDeveloperExposureLocked;
    float Fo4HdrBlacksStrength;

    // c4-c6: White Balance's matrix, as rows so CPU/HLSL layout does not depend on matrix
    // packing. The first w lane carries Film Saturation, the second Neon Colors and the last Soft
    // Glow, 0 to 1.
    float3 Fo4HdrColorAdaptationRow0;
    float Fo4HdrFilmSaturation;
    float3 Fo4HdrColorAdaptationRow1;
    float Fo4HdrNeonColors;
    float3 Fo4HdrColorAdaptationRow2;
    float Fo4HdrSoftGlow;

    // c7: activity, grading curve and prepared shaper center/logarithmic gain.
    uint Fo4HdrPerHueActive;
    // 0 reads native LUT codes as gamma 2.2 (default), 1 as sRGB.
    uint Fo4HdrColorGradingCurve;
    float2 Fo4HdrOperatorShaperParameters;

    // c8-c14: hue radians, saturation multiplier, gain stops, padding.
    float4 Fo4HdrPerHueRed;
    float4 Fo4HdrPerHueOrange;
    float4 Fo4HdrPerHueYellow;
    float4 Fo4HdrPerHueGreen;
    float4 Fo4HdrPerHueCyan;
    float4 Fo4HdrPerHueBlue;
    float4 Fo4HdrPerHueMagenta;

    // c15-c16: precomputed origin-constrained neutral planes and grade-removal
    // amounts. The scalar lanes sit in the planes' padding.
    float3 Fo4HdrPerHuePlaneA;
    float Fo4HdrFallbackGradeLuminanceRemoval;
    float3 Fo4HdrPerHuePlaneB;
    float Fo4HdrFallbackGradeColorRemoval;

    // c17-c18: per-native-LUT grade-removal profiles in native slot order.
    float4 Fo4HdrLutProfileLuminanceRemoval;
    float4 Fo4HdrLutProfileColorRemoval;

    // c19: profile activity, highlight saturation and the Grade Luminance and
    // Grade Color removal amounts, 1 - value, so zero is the 100% default.
    uint Fo4HdrLutProfilesActive;
    float Fo4HdrHighlightSaturation;
    float Fo4HdrGradeLuminanceRemoval;
    float Fo4HdrGradeColorRemoval;

    // c20: Contrast Midpoint's pivot, the Shadow and Highlight Contrast slopes and
    // the Saturation method (0 Luminance, 1 Perceptual).
    float Fo4HdrContrastPivot;
    float Fo4HdrShadowContrastSlope;
    float Fo4HdrHighlightContrastSlope;
    uint Fo4HdrSaturationMethod;

    // c21: Color Boost, Density's exponent and range, and the Split Tone pivot.
    float Fo4HdrColorBoost;
    float Fo4HdrDensityExponent;
    float Fo4HdrDensityRange;
    float Fo4HdrSplitTonePivot;

    // c22-c26: the Split Tone gains of the shadows and the highlights, the second with
    // Preserve Luminance (1 when on) in its spare lane, the midtones' being at c218, and
    // Color Balance's slope, offset and power,
    // whose spare lanes carry Shadow Saturation - 1 (zero for the 100% default),
    // Contrast per channel (1 while Preserve Color is off) and Density's Preserve
    // Luminance (1 when on).
    float3 Fo4HdrSplitToneShadowGain;
    float Fo4HdrSplitTonePadding;
    float3 Fo4HdrSplitToneHighlightGain;
    float Fo4HdrSplitTonePreserveLuminance;
    float3 Fo4HdrColorBalanceSlope;
    float Fo4HdrShadowSaturationChange;
    float3 Fo4HdrColorBalanceOffset;
    float Fo4HdrContrastPerChannel;
    float3 Fo4HdrColorBalancePower;
    float Fo4HdrDensityPreserveLuminance;

    // c27: Per Hue's Polar Smoothness from Hue Range, its Saturation and Value Masks,
    // -1 to 1, and the store the draw's target rounds to: 0 none, 1 R11G11B10_FLOAT,
    // 2 8-bit UNORM, which Dithering.hlsli sizes its noise for, and 3 the presented image, which
    // only temporal AA writes: in HDR in the encoding the UI blends in, in SDR exactly.
    float Fo4HdrPerHuePolarSmoothness;
    float Fo4HdrPerHueSaturationMask;
    float Fo4HdrPerHueValueMask;
    uint Fo4HdrDitherTarget;

    // c28-c35: sigmoid's per-pixel constants while it is the operator.
    Fo4HdrSigmoidConstants Fo4HdrSigmoid;

    // c36-c115: flim's per-pixel constants and HDR gain table while it is the
    // operator.
    Fo4HdrFlimConstants Fo4HdrFlim;

    // c116-c123: 3DCF's per-pixel constants while it is the operator.
    Fo4HdrDcfConstants Fo4HdrDcf;

    // c124-c211: the base curve workflows' per-pixel constants while one is the
    // operator, with Kinematic's and Dynamic's HDR tone scale and Cinematic DRT's HDR gain
    // table.
    Fo4HdrBasecurveConstants Fo4HdrBasecurve;

    // c212-c213: Color Processing, its Amount, MaxRGB's Path to White and Cross Saturation, and
    // LPM's crosstalk.
    Fo4HdrColorProcessingConstants Fo4HdrColorProcessing;

    // c214: Distance Blur Strength less 100%, as a fraction; 0 keeps the game's blend. Then
    // the image controls at their neutral values, one bit each, worked out on the CPU
    // (NeutralImageControls in src/graphics/OperatorConstants.hpp), Gamut Expansion, 0 to 1, and
    // the game's 0.2 thin-line threshold in TAA2's codes for the display peak.
    float Fo4HdrDistanceBlurChange;
    uint Fo4HdrNeutralImageControls;
    float Fo4HdrGamutExpansion;
    float Fo4HdrThinLineThreshold;

    // c215-c217: GT7's per-pixel constants while it is the operator.
    Fo4HdrGt7Constants Fo4HdrGt7;

    // c218-c219: the Split Tone gain of the midtones, with Colorize (1 when on) in its spare
    // lane, and how the tints fade over the stops s from the pivot, prepared on the CPU: each
    // weight is a smoothstep, the shadows' of x - s * w, the midtones' of 1 - |s| * y and the
    // highlights' of z + s * w.
    float3 Fo4HdrSplitToneMidtoneGain;
    float Fo4HdrSplitToneColorize;
    float4 Fo4HdrSplitToneFades;

    // c220: where the film grain's tile starts in this film frame, and the grain's scale. Only
    // the copies with a dither target and the LUT pass's per-draw constants set them. Then what
    // the tone maps read the game's surface textures for, one bit each (SurfaceControls in
    // src/graphics/OperatorConstants.hpp); 0 for nothing.
    uint2 Fo4HdrFilmGrainOffset;
    float Fo4HdrFilmGrainScale;
    uint Fo4HdrSurfaceControls;

    // c221-c224: Halation's film while it is on: what its red and green layers see of a color, 1
    // for white, and the color that light returning to each layer adds. The w lanes are padding.
    float4 Fo4HdrHalationRedLayer;
    float4 Fo4HdrHalationGreenLayer;
    float4 Fo4HdrHalationRedReturn;
    float4 Fo4HdrHalationGreenReturn;

    // c225: the Lighting page's Lamp Brightness and Highlight Strength less 100%, Light Contrast,
    // then Pip-Boy Brightness less 100%, as fractions; 0 keeps the game's.
    float Fo4HdrLampBrightnessChange;
    float Fo4HdrHighlightStrengthChange;
    float Fo4HdrLightContrast;
    float Fo4HdrPipBoyBrightnessChange;

    // c226: Auto Exposure's Dark Places and Bright Places, then Bloom Threshold and Bloom Saturation, all less 100%, as
    // fractions; 0 keeps the game's.
    float2 Fo4HdrAutoExposurePlaces;
    float Fo4HdrBloomThresholdChange;
    float Fo4HdrBloomSaturationChange;

    // c227: the stops that Split Tone's shadow, midtone and highlight tints add to a color; 0 for none.
    float3 Fo4HdrSplitToneBrightness;
    float Fo4HdrSplitToneBrightnessPadding;

    // c228-c309: the Tone Curve.
    Fo4HdrToneCurveConstants Fo4HdrToneCurve;
}

#endif
