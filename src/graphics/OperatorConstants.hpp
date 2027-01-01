// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/Dcf.hpp"
#include "FO4Isotope/tonemap/Flim.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace fo4hdr {

inline constexpr float kDeveloperReferenceNits = 203.0F;
inline constexpr float kVideoWhiteNits = 203.0F;
inline constexpr unsigned kProductionOperatorConstantSlot = 13;
inline constexpr unsigned kProductionOperatorLutSlot = 7;
inline constexpr unsigned kProductionOperatorSamplerSlot = 7;

// The store a draw's color target rounds to: none for FP16 and other formats. sharedUi asks
// temporal AA for the encoding the UI blends in, which FP16 stores without dithering, and SDR's
// for an exact store.
enum class DitherTarget : std::uint32_t
{
    none,
    r11g11b10Float,
    unorm8,
    sharedUi
};

struct alignas(16) OperatorConstants
{
    std::uint32_t mode{};
    float displayPeakNits{1000.0F};
    float sceneReferenceWhiteNits{kDeveloperReferenceNits};
    float uiTransportWhiteNits{kDeveloperReferenceNits};
    float sceneExposureMultiplier{1.0F};
    float videoWhiteNits{kVideoWhiteNits};
    float operatorShaperAngleGain{};
    float operatorShaperBias{};
    float bloomStrength{1.0F};
    // The grade methods' blend: 1 while Grade Luminance or Grade Color is above 0.
    float vanillaColorGradingStrength{1.0F};
    float contrastSlope{1.0F};
    float highlightsEv{};
    float shadowsEv{};
    float saturationScale{1.0F};
    std::uint32_t liveSettingsReserved{}; // Developer exposure lock in diagnostic copy only.
    float blacksStrength{};
    // xyz are White Balance's matrix, by rows. The first w lane carries Film Saturation and the
    // second Neon Colors, 0 to 1; the last Soft Glow.
    std::array<float, 4> colorAdaptationRow0{1.0F, 0.0F, 0.0F, 0.0F};
    std::array<float, 4> colorAdaptationRow1{0.0F, 1.0F, 0.0F, 0.0F};
    std::array<float, 4> colorAdaptationRow2{0.0F, 0.0F, 1.0F, 0.0F};
    std::uint32_t perHueActive{};
    std::uint32_t colorGradingCurve{}; // ColorGradingCurve; 0 is gamma 2.2.
    std::array<float, 2> operatorShaperParameters{};
    std::array<std::array<float, 4>, kPerHueRegionCount>
        perHueRegions{};
    // xyz remain the per-hue plane coefficients. The spare w lanes
    // carry independent vanilla-grade removal controls without changing ABI.
    std::array<float, 4> perHuePlaneA{};
    std::array<float, 4> perHuePlaneB{};
    std::array<float, 4> lutProfileLuminanceRemoval{};
    std::array<float, 4> lutProfileColorRemoval{};
    std::uint32_t lutProfilesActive{};
    float highlightSaturationScale{1.0F};
    // 1 - Grade Luminance and 1 - Grade Color; zero keeps the 100% default.
    float gradeLuminanceRemoval{};
    float gradeColorRemoval{};
    // Contrast Midpoint's pivot and the Shadow and Highlight Contrast slopes.
    float contrastPivot{0.18F};
    float shadowContrastSlope{1.0F};
    float highlightContrastSlope{1.0F};
    std::uint32_t saturationMethod{}; // SaturationMethod; 0 is Luminance.
    float colorBoost{};
    float densityExponent{1.0F};
    float densityRange{};
    float splitTonePivot{0.18F};
    // xyz are gains, and the midtone's is at c218. The shadow gain's w is padding, and the
    // highlight gain's carries Preserve Luminance, 1 when on.
    std::array<float, 4> splitToneShadowGain{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> splitToneHighlightGain{1.0F, 1.0F, 1.0F, 0.0F};
    // xyz are Color Balance's slope, offset and power. Their w lanes carry Shadow
    // Saturation - 1, zero for the 100% default, Contrast per channel, 1 while Preserve
    // Color is off, and Density's Preserve Luminance, 1 when on.
    std::array<float, 4> colorBalanceSlope{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> colorBalanceOffset{};
    std::array<float, 4> colorBalancePower{1.0F, 1.0F, 1.0F, 0.0F};
    // Per Hue's Polar Smoothness from Hue Range, and its Saturation and Value Masks.
    float perHuePolarSmoothness{static_cast<float>(kDefaultPerHuePolarSmoothness)};
    float perHueSaturationMask{};
    float perHueValueMask{};
    // The store the draw's target rounds to (DitherTarget), which dithering sizes its noise
    // for. Set per draw; the published key keeps none.
    std::uint32_t ditherTarget{};
    // Sigmoid's per-pixel constants while it is the operator (SigmoidShaderConstants):
    // its fitted curve and the rows of its base-to-rendering and rendering-to-base
    // matrices.
    std::array<float, 4> sigmoidCurve0{};
    std::array<float, 4> sigmoidCurve1{};
    std::array<std::array<float, 4>, 3> sigmoidBaseToRendering{{
        {1.0F, 0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F, 0.0F}}};
    std::array<std::array<float, 4>, 3> sigmoidRenderingToBase{{
        {1.0F, 0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F, 0.0F}}};
    // flim's per-pixel constants and HDR gain table while it is the operator.
    FlimShaderConstants flim{};
    // 3DCF's per-pixel constants while it is the operator.
    DcfShaderConstants dcf{};
    // The base curve workflows' per-pixel constants, with Kinematic's and Dynamic's HDR
    // tone scale and Cinematic DRT's HDR gain table, while one is the operator.
    BasecurveShaderConstants basecurve{};
    // c212: Color Processing's method, Amount 0 to 1, Path to White's crosstalk exponent, and
    // 1 while Path to White is at 0%, where it fades nothing.
    std::uint32_t colorProcessingMethod{};
    float colorProcessingAmount{1.0F};
    float colorProcessingCrosstalk{1.0F};
    std::uint32_t colorProcessingPathToWhiteOff{};
    // c213: MaxRGB's Cross Saturation, 1 for Lottes' direct path, and LPM's crosstalk.
    float colorProcessingCrossSaturation{1.0F};
    std::array<float, 3> colorProcessingLpmCrosstalk{1.0F, 0.5F, 1.0F / 32.0F};
    // c214: Distance Blur Strength less 100%, as a fraction, which the distance-blur
    // replacement scales its blend by; 0, as in a zero buffer, keeps the game's own.
    float distanceBlurChange{};
    // The image controls a pixel skips, one bit each (NeutralImageControls); 0, as in a zero
    // buffer, runs them all.
    std::uint32_t neutralImageControls{};
    // Gamut Expansion, 0 to 1, which only production HDR sets.
    float gamutExpansion{};
    // TemporalThinLineThreshold for the display peak; the default is the game's own.
    float thinLineThreshold{0.2F};
    // c215-c217: GT7's per-pixel constants while it is the operator.
    Gt7ShaderConstants gt7{};
    // c218-c219: Split Tone's midtone gain with Colorize, 1 when on, in its w lane, then how
    // its tints fade by stops from the pivot (HdrSettingsMath::splitToneFades).
    std::array<float, 4> splitToneMidtoneGain{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> splitToneFades{0.5F, 0.5F, 0.5F, 0.25F};
    // c220: g_filmGrain's offset and scale for the pixel programs with film grain, which only the copies
    // with a DitherTarget and the LUT pass's per-draw constants carry.
    std::array<std::uint32_t, 2> filmGrainOffset{};
    float filmGrainScale{};
    // What the tone maps read the game's surface textures for, one bit each (SurfaceControls).
    std::uint32_t surfaceControls{};
    // c221-c224: Halation's film while it is on. A tone map reads them only where the light that
    // came back is bound at its t11.
    HalationShaderConstants halation{};
    // c225: Lamp Brightness and Highlight Strength less 100%, Light Contrast, then Pip-Boy Brightness
    // less 100%, as fractions; 0, as in a zero buffer, keeps the game's.
    float lampBrightnessChange{};
    float highlightStrengthChange{};
    float lightContrast{};
    float pipBoyBrightnessChange{};
    // c226: Auto Exposure's Dark Places and Bright Places, then Bloom Threshold and Bloom Saturation, all
    // less 100%, as fractions; 0, as in a zero buffer, keeps the game's.
    std::array<float, 2> autoExposurePlaces{};
    float bloomThresholdChange{};
    float bloomSaturationChange{};
    // c227: the stops that Split Tone's shadow, midtone and highlight tints add to a color, then padding.
    std::array<float, 4> splitToneBrightness{};
    // c228-c309: the Tone Curve.
    ToneCurveShaderConstants toneCurve{};
};
static_assert(sizeof(OperatorConstants) == 4960);
static_assert(offsetof(OperatorConstants, toneCurve) == 3648);
static_assert(offsetof(OperatorConstants, splitToneBrightness) == 3632);
static_assert(offsetof(OperatorConstants, autoExposurePlaces) == 3616);
static_assert(offsetof(OperatorConstants, bloomThresholdChange) == 3624);
static_assert(offsetof(OperatorConstants, bloomSaturationChange) == 3628);
static_assert(offsetof(OperatorConstants, surfaceControls) == 3532);
static_assert(offsetof(OperatorConstants, lampBrightnessChange) == 3600);
static_assert(offsetof(OperatorConstants, pipBoyBrightnessChange) == 3612);
static_assert(offsetof(OperatorConstants, halation) == 3536);
static_assert(offsetof(OperatorConstants, filmGrainOffset) == 3520);
static_assert(offsetof(OperatorConstants, filmGrainScale) == 3528);
static_assert(offsetof(OperatorConstants, splitToneMidtoneGain) == 3488);
static_assert(offsetof(OperatorConstants, splitToneFades) == 3504);
static_assert(offsetof(OperatorConstants, gt7) == 3440);
static_assert(offsetof(OperatorConstants, colorProcessingMethod) == 3392);
static_assert(offsetof(OperatorConstants, colorProcessingCrossSaturation) == 3408);
static_assert(offsetof(OperatorConstants, distanceBlurChange) == 3424);
static_assert(offsetof(OperatorConstants, neutralImageControls) == 3428);
static_assert(offsetof(OperatorConstants, gamutExpansion) == 3432);
static_assert(offsetof(OperatorConstants, thinLineThreshold) == 3436);
static_assert(offsetof(OperatorConstants, bloomStrength) == 32);
static_assert(offsetof(OperatorConstants, shadowsEv) == 48);
static_assert(offsetof(OperatorConstants, blacksStrength) == 60);
static_assert(offsetof(OperatorConstants, colorAdaptationRow0) == 64);
static_assert(offsetof(OperatorConstants, colorAdaptationRow1) == 80);
static_assert(offsetof(OperatorConstants, colorAdaptationRow2) == 96);
static_assert(offsetof(OperatorConstants, perHueActive) == 112);
static_assert(offsetof(OperatorConstants, colorGradingCurve) == 116);
static_assert(offsetof(OperatorConstants, operatorShaperParameters) == 120);
static_assert(offsetof(OperatorConstants, perHueRegions) == 128);
static_assert(offsetof(OperatorConstants, perHuePlaneA) == 240);
static_assert(offsetof(OperatorConstants, perHuePlaneB) == 256);
static_assert(offsetof(OperatorConstants, perHuePlaneA) +
    3 * sizeof(float) == 252);
static_assert(offsetof(OperatorConstants, perHuePlaneB) +
    3 * sizeof(float) == 268);
static_assert(offsetof(OperatorConstants, lutProfileLuminanceRemoval) == 272);
static_assert(offsetof(OperatorConstants, lutProfileColorRemoval) == 288);
static_assert(offsetof(OperatorConstants, lutProfilesActive) == 304);
static_assert(offsetof(OperatorConstants, highlightSaturationScale) == 308);
static_assert(offsetof(OperatorConstants, gradeLuminanceRemoval) == 312);
static_assert(offsetof(OperatorConstants, gradeColorRemoval) == 316);
static_assert(offsetof(OperatorConstants, contrastPivot) == 320);
static_assert(offsetof(OperatorConstants, shadowContrastSlope) == 324);
static_assert(offsetof(OperatorConstants, highlightContrastSlope) == 328);
static_assert(offsetof(OperatorConstants, saturationMethod) == 332);
static_assert(offsetof(OperatorConstants, colorBoost) == 336);
static_assert(offsetof(OperatorConstants, densityExponent) == 340);
static_assert(offsetof(OperatorConstants, densityRange) == 344);
static_assert(offsetof(OperatorConstants, splitTonePivot) == 348);
static_assert(offsetof(OperatorConstants, splitToneShadowGain) == 352);
static_assert(offsetof(OperatorConstants, splitToneHighlightGain) == 368);
static_assert(offsetof(OperatorConstants, colorBalanceSlope) == 384);
static_assert(offsetof(OperatorConstants, colorBalanceOffset) == 400);
static_assert(offsetof(OperatorConstants, colorBalancePower) == 416);
static_assert(offsetof(OperatorConstants, perHuePolarSmoothness) == 432);
static_assert(offsetof(OperatorConstants, perHueSaturationMask) == 436);
static_assert(offsetof(OperatorConstants, perHueValueMask) == 440);
static_assert(offsetof(OperatorConstants, ditherTarget) == 444);
static_assert(offsetof(OperatorConstants, sigmoidCurve0) == 448);
static_assert(offsetof(OperatorConstants, sigmoidCurve1) == 464);
static_assert(offsetof(OperatorConstants, sigmoidBaseToRendering) == 480);
static_assert(offsetof(OperatorConstants, sigmoidRenderingToBase) == 528);
static_assert(offsetof(OperatorConstants, flim) == 576);
static_assert(sizeof(FlimShaderConstants) == 1280);
static_assert(offsetof(OperatorConstants, dcf) == 1856);
static_assert(sizeof(DcfShaderConstants) == 128);
static_assert(offsetof(OperatorConstants, basecurve) == 1984);
static_assert(sizeof(BasecurveShaderConstants) == 1408);
static_assert(static_cast<std::uint32_t>(SaturationMethod::perceptual) == 1U);
// b13 publishes ColorGradingCurve directly; GradeTransfer.hlsli uses these values.
static_assert(static_cast<std::uint32_t>(ColorGradingCurve::gamma22) == 0U);
static_assert(static_cast<std::uint32_t>(ColorGradingCurve::srgb) == 1U);

// The bits of neutralImageControls, as ImageControls.hlsli reads them.
inline constexpr std::uint32_t kColorBalanceControl = 1U;
inline constexpr std::uint32_t kShadowsControl = 2U;
inline constexpr std::uint32_t kHighlightsControl = 4U;
inline constexpr std::uint32_t kContrastControl = 8U;
inline constexpr std::uint32_t kDensityControl = 16U;
inline constexpr std::uint32_t kSaturationControl = 32U;
inline constexpr std::uint32_t kSplitToneControl = 64U;
inline constexpr std::uint32_t kColorAdaptationControl = 128U;
inline constexpr std::uint32_t kNeonColorsControl = 256U;
inline constexpr std::uint32_t kAllImageControls = 511U;

// The image controls at their neutral values. Blacks has no bit: a pixel tests it alone.
// The Contrast Midpoint, the Saturation method, Film Saturation, Density Range, the Split Tone
// pivot, fades and Colorize, both Preserve Luminance switches and Preserve Color
// only shape another control, so they are left out. Color Balance's slope carries Shadow
// Saturation in its spare lane, and White Balance's second row Neon Colors.
[[nodiscard]] inline std::uint32_t NeutralImageControls(const OperatorConstants& settings) noexcept
{
    using Lanes = OperatorConstants;
    static constexpr Lanes neutral{};
    const auto same = [&settings](auto... lanes) noexcept {
        return ((settings.*lanes == neutral.*lanes) && ...);
    };
    const auto sameRgb = [&settings](auto... lanes) noexcept {
        return (std::equal((neutral.*lanes).begin(), (neutral.*lanes).begin() + 3, (settings.*lanes).begin()) && ...);
    };
    const std::array controls{
        std::pair{kColorBalanceControl,
            sameRgb(&Lanes::colorBalanceSlope, &Lanes::colorBalanceOffset, &Lanes::colorBalancePower)},
        std::pair{kShadowsControl, same(&Lanes::shadowsEv)},
        std::pair{kHighlightsControl, same(&Lanes::highlightsEv)},
        std::pair{kContrastControl,
            same(&Lanes::contrastSlope, &Lanes::shadowContrastSlope, &Lanes::highlightContrastSlope)},
        std::pair{kDensityControl, same(&Lanes::densityExponent)},
        std::pair{kSaturationControl,
            same(&Lanes::saturationScale, &Lanes::highlightSaturationScale, &Lanes::colorBoost) &&
                settings.colorBalanceSlope[3] == neutral.colorBalanceSlope[3]},
        std::pair{kSplitToneControl,
            sameRgb(&Lanes::splitToneShadowGain, &Lanes::splitToneMidtoneGain, &Lanes::splitToneHighlightGain,
                &Lanes::splitToneBrightness)},
        std::pair{kColorAdaptationControl,
            sameRgb(&Lanes::colorAdaptationRow0, &Lanes::colorAdaptationRow1, &Lanes::colorAdaptationRow2)},
        std::pair{kNeonColorsControl, settings.colorAdaptationRow1[3] == neutral.colorAdaptationRow1[3]}};
    std::uint32_t bits{};
    for (const auto& [control, unchanged] : controls) bits |= unchanged ? control : 0U;
    return bits;
}

// Sigmoid's lanes for its selected look, at the display peak or, in SDR, at a
// headroom of 1; other operators keep them at their defaults. False for settings
// sigmoid rejects.
[[nodiscard]] inline bool ApplySigmoidLanes(
    const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    if (values.productionAlgorithm != ProductionToneMapperAlgorithm::sigmoid) return true;
    const auto constants = sdr ? ComputeSdrSigmoidShaderConstants(values.toneMapperParameters) :
        ComputeSigmoidShaderConstants(values.displayPeakNits, values.toneMapperParameters);
    if (!constants) return false;
    settings.sigmoidCurve0 = constants->curve0;
    settings.sigmoidCurve1 = constants->curve1;
    settings.sigmoidBaseToRendering = constants->baseToRendering;
    settings.sigmoidRenderingToBase = constants->renderingToBase;
    return true;
}

// Stores an operator's prepared constants in its lanes; false for settings it rejects.
template <class Constants>
[[nodiscard]] bool StoreLanes(const std::optional<Constants>& constants, Constants& lanes) noexcept
{
    if (!constants) return false;
    lanes = *constants;
    return true;
}

// flim's lanes for its selected look, at the display peak or, in SDR, without the
// HDR gain; other operators keep them at their defaults. False for settings flim
// rejects.
[[nodiscard]] inline bool ApplyFlimLanes(const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    if (values.productionAlgorithm != ProductionToneMapperAlgorithm::flim) return true;
    return StoreLanes(sdr ? ComputeSdrFlimShaderConstants(values.toneMapperParameters) :
        ComputeFlimShaderConstants(values.displayPeakNits, values.toneMapperParameters),
        settings.flim);
}

// A base curve workflow's lanes, at the display peak or for SDR; other operators keep
// them at their defaults. False for settings the workflow rejects.
[[nodiscard]] inline bool ApplyBasecurveLanes(
    const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    const auto algorithm = values.productionAlgorithm;
    if (!IsBasecurveWorkflow(algorithm)) return true;
    return StoreLanes(sdr ?
        ComputeSdrBasecurveShaderConstants(algorithm, values.toneMapperParameters) :
        ComputeBasecurveShaderConstants(
            algorithm, values.displayPeakNits, values.toneMapperParameters),
        settings.basecurve);
}

// GT7's lanes, at the display peak or at its SDR white; other operators keep them at
// their defaults. False for settings GT7 rejects.
[[nodiscard]] inline bool ApplyGt7Lanes(
    const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    if (values.productionAlgorithm != ProductionToneMapperAlgorithm::gt7) return true;
    return StoreLanes(sdr ? ComputeSdrGt7ShaderConstants(values.toneMapperParameters) :
        ComputeGt7ShaderConstants(values.displayPeakNits, values.toneMapperParameters),
        settings.gt7);
}

// 3DCF's lanes, at the display peak or for SDR; other operators keep them at their
// defaults. False for settings 3DCF rejects.
[[nodiscard]] inline bool ApplyDcfLanes(const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    if (values.productionAlgorithm != ProductionToneMapperAlgorithm::dcf) return true;
    return StoreLanes(sdr ? ComputeSdrDcfShaderConstants(values.toneMapperParameters) :
        ComputeDcfShaderConstants(values.displayPeakNits, values.toneMapperParameters),
        settings.dcf);
}

// Every per-pixel operator's lanes.
[[nodiscard]] inline bool ApplyOperatorLanes(const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    return ApplySigmoidLanes(values, sdr, settings) && ApplyFlimLanes(values, sdr, settings) &&
        ApplyBasecurveLanes(values, sdr, settings) && ApplyDcfLanes(values, sdr, settings) &&
        ApplyGt7Lanes(values, sdr, settings);
}

// Halation's lanes while it is on. False for a film that is not compiled in.
[[nodiscard]] inline bool ApplyHalationLanes(const HdrSettings& values, OperatorConstants& settings) noexcept
{
    return !HalationActive(values) || StoreLanes(ComputeHalationShaderConstants(values), settings.halation);
}

// The Tone Curve's lanes, up to the display peak or, in SDR, to white.
inline void SetToneCurveLanes(const HdrSettings& values, bool sdr, OperatorConstants& settings) noexcept
{
    settings.toneCurve = sdr ? ComputeSdrToneCurveShaderConstants(values.toneCurve) :
        ComputeToneCurveShaderConstants(values.toneCurve, values.displayPeakNits);
}

// Lamp Brightness, Highlight Strength or Light Contrast is off its default.
inline constexpr std::uint32_t kSurfaceLights{1U};
// Auto White Balance is above 0%.
inline constexpr std::uint32_t kSurfaceWhiteBalance{2U};
// Neon Surface Light is above 0%, which a pass of its own applies before the tone map.
inline constexpr std::uint32_t kSurfaceNeonLight{4U};

// What the settings need the game's surface textures for (Fo4HdrSurfaceControls).
[[nodiscard]] inline std::uint32_t SurfaceControls(const HdrSettings& values) noexcept
{
    const auto& lighting = values.lighting;
    const std::array changes{lighting.lampBrightnessPercent != 100.0,
        lighting.highlightStrengthPercent != 100.0, lighting.lightContrastPercent != 0.0};
    return (std::ranges::find(changes, true) != changes.end() ? kSurfaceLights : 0U) |
        (values.autoWhiteBalancePercent > 0.0 ? kSurfaceWhiteBalance : 0U) |
        (lighting.neonSurfaceLightPercent > 0.0 ? kSurfaceNeonLight : 0U);
}

// The Lighting page's lanes.
inline void SetLightingLanes(const HdrSettings& values, OperatorConstants& settings) noexcept
{
    const auto change = [](double percent) { return static_cast<float>(percent / 100.0 - 1.0); };
    settings.surfaceControls = SurfaceControls(values);
    settings.lampBrightnessChange = change(values.lighting.lampBrightnessPercent);
    settings.highlightStrengthChange = change(values.lighting.highlightStrengthPercent);
    settings.lightContrast = static_cast<float>(values.lighting.lightContrastPercent / 100.0);
    settings.pipBoyBrightnessChange = change(values.pipBoyBrightnessPercent);
}

// Dark Places' and Bright Places' lanes.
inline void SetAutoExposureLanes(const HdrSettings& values, OperatorConstants& settings) noexcept
{
    settings.autoExposurePlaces = {static_cast<float>(values.autoExposureDarkPlacesPercent / 100.0 - 1.0),
        static_cast<float>(values.autoExposureBrightPlacesPercent / 100.0 - 1.0)};
}

// Color Processing's lanes; with Tone Mapper or a zero Amount the shaders skip it.
inline void SetColorProcessingLanes(const ColorProcessingSettings& colorProcessing, OperatorConstants& settings) noexcept
{
    settings.colorProcessingMethod = static_cast<std::uint32_t>(
        ColorProcessingActive(colorProcessing) ? colorProcessing.method : ColorProcessingMethod::toneMapper);
    settings.colorProcessingAmount = static_cast<float>(ColorProcessingAmountPercent(colorProcessing) / 100.0);
    settings.colorProcessingCrosstalk = static_cast<float>(PathToWhiteExponent(colorProcessing.pathToWhitePercent));
    settings.colorProcessingPathToWhiteOff = colorProcessing.pathToWhitePercent <= 0.0 ? 1U : 0U;
    settings.colorProcessingCrossSaturation = static_cast<float>(colorProcessing.crossSaturation);
    settings.colorProcessingLpmCrosstalk = {static_cast<float>(colorProcessing.crosstalkRed),
        static_cast<float>(colorProcessing.crosstalkGreen), static_cast<float>(colorProcessing.crosstalkBlue)};
}

} // namespace fo4hdr
