// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once


#include "FO4Isotope/config/BasecurveSettings.hpp"
#include "FO4Isotope/config/ColorProcessingSettings.hpp"
#include "FO4Isotope/config/DcfSettings.hpp"
#include "FO4Isotope/config/FlimSettings.hpp"
#include "FO4Isotope/config/FogSettings.hpp"
#include "FO4Isotope/config/LightingSettings.hpp"
#include "FO4Isotope/config/LocalToneMappingSettings.hpp"
#include "FO4Isotope/config/SkySettings.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"
#include "FO4Isotope/config/ToneCurveSettings.hpp"
#include "FO4Isotope/output/PerHue.hpp"
#include "FO4Isotope/output/WeatherGradeResponse.hpp"

#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <string_view>

namespace fo4hdr {

inline constexpr std::size_t kMaximumLutGradePathLength{259};

[[nodiscard]] bool NormalizeLutGradePath(
    std::string_view path,
    std::array<char, kMaximumLutGradePathLength + 1>& normalized) noexcept;

[[nodiscard]] bool NormalizeImageSpaceGradeKey(
    std::string_view key,
    std::array<char, kMaximumLutGradePathLength + 1>& normalized) noexcept;

enum class ProductionToneMapperAlgorithm : std::uint8_t
{
    aces2,
    agX,
    gt7,
    // SDR profile only: the game's own tone curve.
    native,
    // OpenDRT, in the look its settings select.
    openDrt,
    // spektrafilm's Kodak Portra 400 printed on Kodak Portra Endura.
    spektrafilm,
    // darktable's sigmoid.
    sigmoid,
    // Hadi Farid's flim, in the look its settings select.
    flim,
    // Basecurve, libre-dt-lab's base curve, in the workflow its Workflow setting
    // selects: Narkowicz's and Hill's ACES 1 fits, then Cinematic DRT.
    kinematic,
    dynamic,
    cinematicDrt,
    // libre-dt-lab's 3D Colorimetric Film.
    dcf
};
inline constexpr std::size_t kProductionToneMapperAlgorithmCount{
    static_cast<std::size_t>(ProductionToneMapperAlgorithm::dcf) + 1};

// SDR profile choices: the game's curve and every operator, each of whose SDR
// configurations qualified.
[[nodiscard]] constexpr bool IsSelectableSdrToneMapper(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    return static_cast<std::size_t>(algorithm) < kProductionToneMapperAlgorithmCount;
}

// AgX looks. The standard look, "Standard" in the menu and INI, is
// the CustomToneMappingURP AgX; each other look keeps its own settings and table.
enum class AgxLook : std::uint8_t
{
    standard,
    punchy
};
inline constexpr std::size_t kAgxLookCount{2};

// Looks the menu and INI offer. A look joins once its tables qualify on CPU,
// WARP and hardware and its recommendation sweep is recorded; tests and
// qualification build every look.
[[nodiscard]] constexpr bool IsSelectableAgxLook(
    AgxLook look, [[maybe_unused]] bool sdrProfile) noexcept
{
    return static_cast<std::size_t>(look) < kAgxLookCount;
}

// OpenDRT's looks, upstream's presets in its order without Base. The standard
// look, "Standard" in the menu and INI, is the OpenDRT the openDrt* settings
// tune; each other look keeps its own settings and table.
enum class OpenDrtLook : std::uint8_t
{
    standard,
    arriba,
    sylvan,
    colorful,
    aery,
    dystopic,
    umbra
};
inline constexpr std::size_t kOpenDrtLookCount{7};

// Looks the menu and INI offer, by the AgX looks' rule; every look's tables
// qualify.
[[nodiscard]] constexpr bool IsSelectableOpenDrtLook(
    OpenDrtLook look, [[maybe_unused]] bool sdrProfile) noexcept
{
    return static_cast<std::size_t>(look) < kOpenDrtLookCount;
}

// spektrafilm's color negatives, by maker and speed; the INI names each by its
// spektrafilm profile.
enum class SpektrafilmFilm : std::uint8_t
{
    fujifilmC200,
    fujifilmPro400h,
    fujifilmXtra400,
    kodakEktar100,
    kodakGold200,
    kodakUltramax400,
    kodakPortra160,
    kodakPortra400,
    kodakPortra800,
    kodakPortra800Push1,
    kodakPortra800Push2,
    kodakVerita200d,
    kodakVision3_50d,
    kodakVision3_200t,
    kodakVision3_250d,
    kodakVision3_500t
};
inline constexpr std::size_t kSpektrafilmFilmCount{16};

// spektrafilm's print papers, in its neutral print filters' order.
enum class SpektrafilmPrint : std::uint8_t
{
    kodakUltraEndura,
    kodakEnduraPremier,
    kodakEktacolorEdge,
    kodakSupraEndura,
    kodakPortraEndura,
    fujifilmCrystalArchiveTypeII,
    kodak2383,
    kodak2393
};
inline constexpr std::size_t kSpektrafilmPrintCount{8};

// The stocks' spektrafilm profile ids, in the enums' order.
inline constexpr std::array<std::string_view, kSpektrafilmFilmCount> kSpektrafilmFilmIds{
    "fujifilm_c200", "fujifilm_pro_400h", "fujifilm_xtra_400", "kodak_ektar_100",
    "kodak_gold_200", "kodak_ultramax_400", "kodak_portra_160", "kodak_portra_400",
    "kodak_portra_800", "kodak_portra_800_push1", "kodak_portra_800_push2", "kodak_verita_200d",
    "kodak_vision3_50d", "kodak_vision3_200t", "kodak_vision3_250d", "kodak_vision3_500t"};
inline constexpr std::array<std::string_view, kSpektrafilmPrintCount> kSpektrafilmPrintIds{
    "kodak_ultra_endura", "kodak_endura_premier", "kodak_ektacolor_edge", "kodak_supra_endura",
    "kodak_portra_endura", "fujifilm_crystal_archive_typeii", "kodak_2383", "kodak_2393"};

enum class ColorGradingMethod : std::uint8_t
{
    rgbRatio,
    affine
};

// Display curve both grading methods use to read native LUT codes.
enum class ColorGradingCurve : std::uint8_t
{
    gamma22,
    srgb
};

// How Saturation, Highlight Saturation and Color Boost change color: Luminance
// keeps BT.709 luminance; Perceptual keeps Oklab lightness and hue.
enum class SaturationMethod : std::uint8_t
{
    luminance,
    perceptual
};

inline constexpr double kMinimumSceneExposureEv{-4.0};
inline constexpr double kMaximumSceneExposureEv{4.0};
inline constexpr double kDefaultProductionSceneExposureEv{0.0};
inline constexpr double kMaximumAutoExposurePlacesPercent{200.0};
inline constexpr double kMinimumAutoExposureSpeedPercent{5.0};
inline constexpr double kMaximumAutoExposureSpeedPercent{400.0};
inline constexpr double kMinimumAcesLookIntensity{0.0};
inline constexpr double kMaximumAcesLookIntensity{1.0};
inline constexpr double kMinimumAcesShadowLift{0.0};
inline constexpr double kMaximumAcesShadowLift{1.0};
// 70% of ACES 2.0's shadow lift in EV, in HDR and SDR, as tuned in game.
inline constexpr double kDefaultAcesShadowLift{0.7};
inline constexpr double kMinimumAgxMiddleGrayEv{-0.5};
inline constexpr double kMaximumAgxMiddleGrayEv{0.5};
// At the SDR white AgX can only lower middle gray: raising it leaves the
// darkening sigmoid without a valid toe.
inline constexpr double kMaximumSdrAgxMiddleGrayEv{0.0};
inline constexpr double kMinimumAgxContrast{2.2};
inline constexpr double kMaximumAgxContrast{3.0};
inline constexpr double kMinimumAgxHdrPurity{0.0};
inline constexpr double kMaximumAgxHdrPurity{1.0};
inline constexpr double kMinimumAgxHdrShoulderPower{1.75};
inline constexpr double kMaximumAgxHdrShoulderPower{2.25};
inline constexpr double kMinimumAgxLookIntensity{0.0};
inline constexpr double kMaximumAgxLookIntensity{1.0};
inline constexpr double kMinimumAgxShadowLift{0.0};
inline constexpr double kMaximumAgxShadowLift{1.0};
inline constexpr double kMinimumGt7ToeStrength{1.0};
inline constexpr double kMaximumGt7ToeStrength{1.5};
inline constexpr double kMinimumGt7ShoulderStart{0.35};
inline constexpr double kMaximumGt7ShoulderStart{0.60};
// In SDR, GT7's shoulder may start where its toe ends: the default Toe End's 0.538
// is 21.52% of the 250-nit SDR white, rounded up to the saved 0.001 precision.
inline constexpr double kMinimumSdrGt7ShoulderStart{0.216};
inline constexpr double kMinimumGt7ColorBlend{0.0};
inline constexpr double kMaximumGt7ColorBlend{1.0};
// The values GT7's sample fixes: Shoulder Hardness is its alpha and Toe End its
// mid point. Shoulder Hardness stays below 1, where the shoulder's constants divide by
// zero; at 0 the shoulder approaches the peak without reaching it. SDR's 0.01 is
// CustomToneMappingURP 1.3.0's default for that argument: at 250 nits the
// sample's 0.25 reaches white at scene 1.8 and clips everything above it, while 0.01
// settles onto white.
inline constexpr double kMinimumGt7ShoulderHardness{0.0};
inline constexpr double kMaximumGt7ShoulderHardness{0.9};
inline constexpr double kDefaultGt7ShoulderHardness{0.25};
inline constexpr double kDefaultSdrGt7ShoulderHardness{0.01};
// The toe's end in GT7's 100-nit framebuffer units, where the curve turns linear.
inline constexpr double kMinimumGt7ToeEnd{0.1};
inline constexpr double kMaximumGt7ToeEnd{1.0};
inline constexpr double kDefaultGt7ToeEnd{0.538};
// Fade Start and End share these limits, as shares of the peak's ICtCp intensity.
inline constexpr double kMinimumGt7Fade{0.5};
inline constexpr double kMaximumGt7Fade{2.0};
inline constexpr double kDefaultGt7FadeStart{0.98};
inline constexpr double kDefaultGt7FadeEnd{1.16};
// OpenDRT's Display Grey Luminance, Contrast, Toe and HDR Purity, at upstream's
// slider ranges.
inline constexpr double kMinimumOpenDrtMiddleGrayNits{3.0};
inline constexpr double kMaximumOpenDrtMiddleGrayNits{25.0};
inline constexpr double kMinimumOpenDrtContrast{1.0};
inline constexpr double kMaximumOpenDrtContrast{2.0};
inline constexpr double kMinimumOpenDrtShadowToe{0.0};
inline constexpr double kMaximumOpenDrtShadowToe{0.1};
inline constexpr double kMinimumOpenDrtHdrPurity{0.0};
inline constexpr double kMaximumOpenDrtHdrPurity{1.0};
inline constexpr double kMinimumOpenDrtLookIntensity{0.0};
inline constexpr double kMaximumOpenDrtLookIntensity{1.0};
// spektrafilm's controls: its GUI's ranges where it bounds them, SpektraLab's
// for the filters, otherwise this project's own. Five stop short of
// spektrafilm's own: Couplers Amount and Inter-Layer Inhibition
// while the coupler inverse's exposure axis still rises for every film (past
// them Portra 800 Push 2's folds, where interpolation returns nonsense; SpektraLab
// stops its Couplers slider short of the same fold), Print Exposure before the
// blacks clip to 0, and Gamma Factor and Gamma Factor Slow before the print's
// contrast outruns every table up to the size cap.
// White Level stops below 1, where the HDR expansion needs the print's white.
// Preflash is in upstream's absolute paper exposure: 0.05 already lowers
// mid-grey 1.6 stops, and 0.2 prints black.
inline constexpr double kMaximumSpektrafilmFilmExposureEv{4.0};
inline constexpr double kMaximumSpektrafilmCouplersAmount{1.25};
inline constexpr double kMaximumSpektrafilmSameLayerInhibition{2.0};
inline constexpr double kMaximumSpektrafilmInterLayerInhibition{1.5};
inline constexpr double kMinimumSpektrafilmPrintExposure{0.5};
inline constexpr double kMaximumSpektrafilmPrintExposure{1.8};
inline constexpr double kMaximumSpektrafilmPrintFilterCc{40.0};
inline constexpr double kMaximumSpektrafilmPreflashExposure{0.05};
inline constexpr double kMaximumSpektrafilmPreflashFilterCc{20.0};
inline constexpr double kMinimumSpektrafilmGammaFactor{0.5};
// Gamma Factor and Gamma Factor Slow; Gamma Factor Fast and the R, G and B
// factors keep spektrafilm's 2.
inline constexpr double kMaximumSpektrafilmGammaFactor{1.25};
inline constexpr double kMaximumSpektrafilmFastAndChannelGammaFactor{2.0};
inline constexpr double kMaximumSpektrafilmDeveloperExhaustion{1.0};
inline constexpr double kMinimumSpektrafilmWhiteLevel{0.9};
inline constexpr double kMaximumSpektrafilmWhiteLevel{0.995};
inline constexpr double kMaximumSpektrafilmBlackLevel{0.05};
// HDR Headroom, SpektraLab's HDR Peak Brightness: stops over SDR white.
inline constexpr double kMinimumSpektrafilmHdrHeadroomEv{0.5};
inline constexpr double kMaximumSpektrafilmHdrHeadroomEv{4.0};
// darktable sigmoid's controls, at its sliders' soft ranges. Target Black is in
// hundredths of a percent of white, upstream's 0.0152% being 1.52, since INI
// numbers keep 0.001 steps.
inline constexpr double kMinimumSigmoidContrast{0.7};
inline constexpr double kMaximumSigmoidContrast{3.0};
inline constexpr double kMaximumSigmoidSkew{1.0};
inline constexpr double kMaximumSigmoidPreserveHuePercent{100.0};
inline constexpr double kMaximumSigmoidTargetBlack{100.0};
// The primaries: attenuation and recovered purity in percent, rotation in degrees,
// where 22.918 is upstream's 0.4 radian at the INI's three decimals.
inline constexpr double kMaximumSigmoidAttenuationPercent{50.0};
inline constexpr double kMaximumSigmoidRotationDegrees{22.918};
inline constexpr double kMaximumSigmoidRecoverPurityPercent{100.0};
inline constexpr double kMinimumImageAdjustment{-100.0};
inline constexpr double kMaximumImageAdjustment{100.0};
// White Balance's light, from candlelight to a clear blue sky. The default is D65, which the
// scene already treats as white.
inline constexpr double kMinimumLightTemperatureKelvin{1800.0};
inline constexpr double kMaximumLightTemperatureKelvin{20000.0};
inline constexpr double kDefaultLightTemperatureKelvin{6500.0};
// Shadow and Highlight Contrast: slopes 2^(value/100), from 0.5 to 2. Their blended
// slopes keep the tone curve rising across the whole range.
inline constexpr double kMinimumRangeContrast{-100.0};
inline constexpr double kMaximumRangeContrast{100.0};
inline constexpr double kMinimumContrastMidpointEv{-3.0};
inline constexpr double kMaximumContrastMidpointEv{3.0};
// Color Boost, Film Saturation, Neon Colors, Density and the Split Tone strengths.
inline constexpr double kMinimumColorPercent{0.0};
inline constexpr double kMaximumColorPercent{100.0};
inline constexpr double kMaximumHueDegrees{360.0};
inline constexpr double kDefaultSplitToneShadowHueDegrees{210.0};
inline constexpr double kDefaultSplitToneMidtoneHueDegrees{40.0};
inline constexpr double kDefaultSplitToneHighlightHueDegrees{40.0};
// A Split Tone tint's Range, in stops.
inline constexpr double kMinimumSplitToneRangeEv{-2.0};
inline constexpr double kMaximumSplitToneRangeEv{4.0};
inline constexpr double kMaximumSplitToneBrightnessEv{1.0};
// At 100% Split Tone tints middle gray to Oklab chroma 0.061 to 0.146 across hues,
// close to the 0.063 to 0.126 of Unity's strongest split tone, and 0.066 to 0.069 at
// its default hues.
inline constexpr double kSplitToneSaturationAt100{0.75};
// Smoothness 50% keeps the four-stop crossover; each end halves or doubles it.
inline constexpr double kDefaultSplitToneSmoothnessPercent{50.0};
// Offset adds linear light, so small values already crush or lift the darks: -0.02
// turns everything below 0.02, about 4 nits, black.
inline constexpr double kMinimumColorBalanceOffset{-0.02};
inline constexpr double kMaximumColorBalanceOffset{0.02};
// Color Balance's Power and Slope.
inline constexpr double kMinimumColorBalanceScale{0.5};
inline constexpr double kMaximumColorBalanceScale{2.0};
inline constexpr double kMinimumSaturationPercent{0.0};
inline constexpr double kMaximumSaturationPercent{200.0};
inline constexpr double kMinimumVanillaColorGradingPercent{0.0};
inline constexpr double kMaximumVanillaColorGradingPercent{100.0};
inline constexpr double kMinimumBloomStrengthPercent{0.0};
inline constexpr double kMaximumBloomStrengthPercent{100.0};
// In both, 100% is the game's own bloom.
inline constexpr double kMaximumBloomThresholdPercent{400.0};
inline constexpr double kMaximumBloomSaturationPercent{200.0};
// 200% spreads Soft Glow twice as wide.
inline constexpr double kMinimumSoftGlowSizePercent{25.0};
inline constexpr double kMaximumSoftGlowSizePercent{400.0};
// Distance Blur Strength scales the game's distance blur blend: 100% is vanilla, 0% removes it.
inline constexpr double kMinimumDistanceBlurStrengthPercent{0.0};
inline constexpr double kMaximumDistanceBlurStrengthPercent{100.0};
// 100% is the film's own halation, and 400% brings a strong layer's near a weak one's.
inline constexpr double kMaximumHalationAmountPercent{400.0};
// In each of these, 100% is the film's own grain.
inline constexpr double kMaximumFilmGrainAmountPercent{200.0};
inline constexpr double kMinimumFilmGrainSizePercent{50.0};
inline constexpr double kMaximumFilmGrainSizePercent{300.0};
inline constexpr double kMaximumFilmGrainColorPercent{100.0};
inline constexpr double kDefaultUiPaperWhiteNits{203.0};
inline constexpr double kDefaultVideoWhiteNits{203.0};
// A dimmer Pip-Boy screen than this cannot be read.
inline constexpr double kMinimumPipBoyBrightnessPercent{25.0};
inline constexpr double kMaximumPipBoyBrightnessPercent{400.0};
// SDR has nothing above the game's own screen, whose text is already at white.
inline constexpr double kMaximumSdrPipBoyBrightnessPercent{100.0};
inline constexpr double kMaximumSelectiveExposureEv{2.0};

// A settings publication is safe when every qualified draw for the current
// frame used one thread and that thread is also presenting the frame. Frames
// without a qualified draw do not establish an incompatibility.
[[nodiscard]] constexpr bool LiveSettingsFrameThreadsCompatible(
    std::uint32_t qualifiedDrawThread,
    bool qualifiedDrawThreadConflict,
    std::uint32_t presentThread) noexcept
{
    return !qualifiedDrawThreadConflict &&
        (qualifiedDrawThread == 0 ||
         qualifiedDrawThread == presentThread);
}

// One AgX look's own settings, at the standard look's ranges and defaults.
struct AgxLookParameters
{
    double middleGrayEv{};
    double contrast{2.4};
    double hdrPurity{0.5};
    double hdrShoulderPower{2.0};
    // How much of the look applies; the standard look has none, so ignores it.
    double lookIntensity{1.0};
    // How much of the look's shadow lift applies; only Punchy has one.
    double shadowLift{};
    bool operator==(const AgxLookParameters&) const = default;
};

// Each look after the standard one, in look order, as tuned in game: Punchy with
// part of its shadow lift, and in SDR at three quarters of the look.
inline constexpr std::array<AgxLookParameters, kAgxLookCount - 1> kDefaultAgxLooks{{
    {.shadowLift = 0.44}}};
inline constexpr std::array<AgxLookParameters, kAgxLookCount - 1> kDefaultSdrAgxLooks{{
    {.lookIntensity = 0.75, .shadowLift = 0.33}}};

// A non-standard look's place in ToneMapperParameters::agxLooks.
[[nodiscard]] constexpr bool IsAgxLookSlot(AgxLook look) noexcept
{
    return look != AgxLook::standard && static_cast<std::size_t>(look) < kAgxLookCount;
}

[[nodiscard]] constexpr std::size_t AgxLookSlot(AgxLook look) noexcept
{
    return static_cast<std::size_t>(look) - 1U;
}

// One OpenDRT look's own settings, at the standard look's ranges and HDR defaults.
struct OpenDrtLookParameters
{
    double middleGrayNits{16.5};
    double contrast{1.75};
    double shadowToe{0.003};
    double hdrPurity{0.5};
    // How much of the look applies; the standard look has none, so ignores it.
    double lookIntensity{1.0};
    bool operator==(const OpenDrtLookParameters&) const = default;
};

// Each look after the standard one, in look order: Arriba, Sylvan, Colorful,
// Aery, Dystopic and Umbra. At Standard's Middle Gray, each Contrast and Toe keeps
// the look as far from Standard as upstream's preset is from upstream's Standard,
// with Dystopic's and Umbra's shadows a little lighter.
inline constexpr std::array<OpenDrtLookParameters, kOpenDrtLookCount - 1> kDefaultOpenDrtLooks{{
    {.contrast = 1.09, .shadowToe = 0.099},
    {.contrast = 1.7, .shadowToe = 0.011},
    {.contrast = 1.56, .shadowToe = 0.003},
    {.contrast = 1.15, .shadowToe = 0.08},
    {.contrast = 1.77, .shadowToe = 0.003},
    {.contrast = 1.8, .shadowToe = 0.002}}};
// The same for SDR, at SDR Standard's Middle Gray.
inline constexpr std::array<OpenDrtLookParameters, kOpenDrtLookCount - 1> kDefaultSdrOpenDrtLooks{{
    {.middleGrayNits = 13.1, .contrast = 1.53, .shadowToe = 0.057},
    {.middleGrayNits = 13.1, .contrast = 1.81, .shadowToe = 0.081},
    {.middleGrayNits = 13.1, .contrast = 1.91, .shadowToe = 0.011},
    {.middleGrayNits = 13.1, .contrast = 1.46, .shadowToe = 0.1},
    {.middleGrayNits = 13.1, .contrast = 1.84, .shadowToe = 0.053},
    {.middleGrayNits = 13.1, .contrast = 1.6, .shadowToe = 0.086}}};

// A non-standard look's place in ToneMapperParameters::openDrtLooks.
[[nodiscard]] constexpr bool IsOpenDrtLookSlot(OpenDrtLook look) noexcept
{
    return look != OpenDrtLook::standard && static_cast<std::size_t>(look) < kOpenDrtLookCount;
}

[[nodiscard]] constexpr std::size_t OpenDrtLookSlot(OpenDrtLook look) noexcept
{
    return static_cast<std::size_t>(look) - 1U;
}

// spektrafilm's per-pixel controls, one set per profile for every film and print.
// The defaults are spektrafilm's own, except that both scanner corrections are on,
// as its GUI's "Scan for print" sets them, and that Film Exposure, Couplers Amount,
// Print Exposure, Preflash Exposure, Gamma Factor Fast and Black Level are tuned in
// game, the same in both profiles, with Black Level 0.002 rather than the tuned
// 0.001, further from the black correction's clip.
// The tables are qualified at spektrafilm's own settings, both corrections off.
struct SpektrafilmParameters
{
    SpektrafilmFilm film{SpektrafilmFilm::kodakPortra400};
    SpektrafilmPrint print{SpektrafilmPrint::kodakPortraEndura};
    // Auto Print: a table request replaces print, the manual choice, with the film's
    // recommended paper. The tone mapper itself reads print alone.
    bool printAuto{true};
    double filmExposureEv{1.0};
    bool couplersEnabled{true};
    double couplersAmount{0.9};
    double sameLayerInhibition{1.0};
    double interLayerInhibition{1.0};
    bool printAutoCompensation{true};
    double printExposure{1.05};
    double printYFilterCc{};
    double printMFilterCc{};
    double preflashExposure{0.01};
    double preflashYFilterCc{};
    double preflashMFilterCc{};
    double gammaFactor{1.0};
    double gammaFactorFast{0.9};
    double gammaFactorSlow{1.0};
    double gammaFactorRed{1.0};
    double gammaFactorGreen{1.0};
    double gammaFactorBlue{1.0};
    double developerExhaustion{};
    bool whiteCorrection{true};
    double whiteLevel{0.98};
    bool blackCorrection{true};
    double blackLevel{0.002};
    // The HDR expansion's headroom, HDR only: hdrHeadroomEv, SpektraLab's
    // default 2 stops until moved, or with hdrHeadroomAuto the display's own.
    bool hdrHeadroomAuto{};
    double hdrHeadroomEv{2.0};
    bool operator==(const SpektrafilmParameters&) const = default;
};

// darktable sigmoid's color processing, the menu's Channel Mode: a curve per channel with
// hue preservation, or one curve on the channel mean with hyperbolic chroma compression.
enum class SigmoidChannelMode : std::uint8_t
{
    perChannel,
    rgbRatio
};
inline constexpr std::size_t kSigmoidChannelModeCount{2};

// darktable sigmoid's settings, at upstream's defaults. Target Black is in
// hundredths of a percent of white. The primaries act only per channel: each
// red, green and blue primary's attenuation toward white and rotation before the
// curve, and the share of the attenuation recovered after it.
struct SigmoidParameters
{
    SigmoidChannelMode channelMode{SigmoidChannelMode::perChannel};
    double contrast{1.5};
    double skew{};
    double preserveHuePercent{100.0};
    double targetBlack{1.52};
    std::array<double, 3> attenuationPercent{};
    std::array<double, 3> rotationDegrees{};
    double recoverPurityPercent{};
    bool operator==(const SigmoidParameters&) const = default;
};

// sigmoid's looks, upstream's presets: Standard, the scene-referred default, then
// the others alphabetically.
enum class SigmoidLook : std::uint8_t
{
    standard,
    aces100NitLike,
    neutralGray,
    reinhard,
    smooth
};
inline constexpr std::size_t kSigmoidLookCount{5};

// Every look is offered in both profiles.
[[nodiscard]] constexpr bool IsSelectableSigmoidLook(
    SigmoidLook look, [[maybe_unused]] bool sdrProfile) noexcept
{
    return static_cast<std::size_t>(look) < kSigmoidLookCount;
}

// Each look after Standard, in look order, at the settings upstream's preset
// assigns; Reinhard keeps the 0% Preserve Hue upstream carries into it.
inline constexpr std::array<SigmoidParameters, kSigmoidLookCount - 1> kDefaultSigmoidLooks{{
    {.contrast = 1.6, .skew = -0.2, .preserveHuePercent = 0.0},
    {.contrast = 1.22, .skew = 0.65},
    {.channelMode = SigmoidChannelMode::rgbRatio, .contrast = 1.0, .preserveHuePercent = 0.0},
    {.skew = -0.2, .preserveHuePercent = 0.0, .attenuationPercent = {10.0, 10.0, 15.0},
        .rotationDegrees = {2.0, -1.0, -3.0}}}};

// A non-standard look's place in ToneMapperParameters::sigmoidLooks.
[[nodiscard]] constexpr bool IsSigmoidLookSlot(SigmoidLook look) noexcept
{
    return look != SigmoidLook::standard && static_cast<std::size_t>(look) < kSigmoidLookCount;
}

[[nodiscard]] constexpr std::size_t SigmoidLookSlot(SigmoidLook look) noexcept
{
    return static_cast<std::size_t>(look) - 1U;
}

// Plain persisted/live values only. D3D resources and publication state do not
// belong here.
struct ToneMapperParameters
{
    double acesLookIntensity{1.0};
    double agxMiddleGrayEv{};
    double agxContrast{2.4};
    double agxHdrPurity{0.5};
    double agxHdrShoulderPower{2.0};
    double gt7ToeStrength{1.28};
    double gt7ShoulderStart{0.444};
    double gt7ColorBlend{0.6};
    // The selected AgX look; the agx* values above are the standard look's.
    AgxLook agxLook{AgxLook::standard};
    std::array<AgxLookParameters, kAgxLookCount - 1> agxLooks{kDefaultAgxLooks};
    // Later settings come last so positional initializers keep their fields.
    double acesShadowLift{kDefaultAcesShadowLift};
    // OpenDRT's Standard look's: middle gray in nits at a 100-nit peak, which HDR
    // raises with the peak, and HDR Purity, which has no effect at the SDR white.
    // The defaults bring its levels and contrast near ACES 2.0's defaults.
    double openDrtMiddleGrayNits{16.5};
    double openDrtContrast{1.75};
    double openDrtShadowToe{0.003};
    double openDrtHdrPurity{0.5};
    // The selected OpenDRT look; the openDrt* values above are the standard look's.
    OpenDrtLook openDrtLook{OpenDrtLook::standard};
    std::array<OpenDrtLookParameters, kOpenDrtLookCount - 1> openDrtLooks{kDefaultOpenDrtLooks};
    SpektrafilmParameters spektrafilm{};
    // sigmoid's Standard look; the selected look and the other looks' own settings.
    SigmoidParameters sigmoid{};
    SigmoidLook sigmoidLook{SigmoidLook::standard};
    std::array<SigmoidParameters, kSigmoidLookCount - 1> sigmoidLooks{kDefaultSigmoidLooks};
    // flim's Standard look; the selected look and the other looks' own settings.
    FlimParameters flim{};
    FlimLook flimLook{FlimLook::standard};
    std::array<FlimParameters, kFlimLookCount - 1> flimLooks{kDefaultFlimLooks};
    // libre-dt-lab's base curve, whose settings its three workflows share, and 3DCF.
    BasecurveParameters baseCurve{};
    DcfParameters dcf{};
    double gt7ShoulderHardness{kDefaultGt7ShoulderHardness};
    double gt7ToeEnd{kDefaultGt7ToeEnd};
    double gt7FadeStart{kDefaultGt7FadeStart};
    double gt7FadeEnd{kDefaultGt7FadeEnd};
    bool operator==(const ToneMapperParameters&) const = default;
};

[[nodiscard]] constexpr bool IsBasecurveWorkflow(ProductionToneMapperAlgorithm algorithm) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    return algorithm == kinematic || algorithm == dynamic || algorithm == cinematicDrt;
}

// The algorithm that runs a base curve workflow, and the workflow of one; any other
// algorithm reads as Cinematic DRT.
[[nodiscard]] constexpr ProductionToneMapperAlgorithm BasecurveAlgorithm(BasecurveWorkflow workflow) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    if (workflow == BasecurveWorkflow::kinematic) return kinematic;
    return workflow == BasecurveWorkflow::dynamic ? dynamic : cinematicDrt;
}

[[nodiscard]] constexpr BasecurveWorkflow BasecurveWorkflowOf(ProductionToneMapperAlgorithm algorithm) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    if (algorithm == kinematic) return BasecurveWorkflow::kinematic;
    return algorithm == dynamic ? BasecurveWorkflow::dynamic : BasecurveWorkflow::cinematicDrt;
}

// Copies a libre-dt-lab tone mapper's settings, the base curve's or 3DCF's; any other
// algorithm copies nothing.
constexpr void CopyLibreDtLabParameters(ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    if (IsBasecurveWorkflow(algorithm))
        destination.baseCurve = source.baseCurve;
    else if (algorithm == ProductionToneMapperAlgorithm::dcf)
        destination.dcf = source.dcf;
}

[[nodiscard]] constexpr AgxLookParameters StandardAgxParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return {parameters.agxMiddleGrayEv, parameters.agxContrast,
        parameters.agxHdrPurity, parameters.agxHdrShoulderPower};
}

// The selected look's settings. Validation rejects a look outside the
// enumeration before anything reads them.
[[nodiscard]] constexpr AgxLookParameters SelectedAgxParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return IsAgxLookSlot(parameters.agxLook) ?
        parameters.agxLooks[AgxLookSlot(parameters.agxLook)] :
        StandardAgxParameters(parameters);
}

// Copies the selected look and only its settings, so an AgX table's key ignores
// every other look.
constexpr void CopySelectedAgxParameters(
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    destination.agxLook = source.agxLook;
    if (IsAgxLookSlot(source.agxLook))
    {
        const auto slot = AgxLookSlot(source.agxLook);
        destination.agxLooks[slot] = source.agxLooks[slot];
        return;
    }
    destination.agxMiddleGrayEv = source.agxMiddleGrayEv;
    destination.agxContrast = source.agxContrast;
    destination.agxHdrPurity = source.agxHdrPurity;
    destination.agxHdrShoulderPower = source.agxHdrShoulderPower;
}

[[nodiscard]] constexpr OpenDrtLookParameters StandardOpenDrtParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return {parameters.openDrtMiddleGrayNits, parameters.openDrtContrast,
        parameters.openDrtShadowToe, parameters.openDrtHdrPurity};
}

// The selected look's settings. Validation rejects a look outside the
// enumeration before anything reads them.
[[nodiscard]] constexpr OpenDrtLookParameters SelectedOpenDrtParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return IsOpenDrtLookSlot(parameters.openDrtLook) ?
        parameters.openDrtLooks[OpenDrtLookSlot(parameters.openDrtLook)] :
        StandardOpenDrtParameters(parameters);
}

// Copies the selected look and only its settings, so an OpenDRT table's key
// ignores every other look.
constexpr void CopySelectedOpenDrtParameters(
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    destination.openDrtLook = source.openDrtLook;
    if (IsOpenDrtLookSlot(source.openDrtLook))
    {
        const auto slot = OpenDrtLookSlot(source.openDrtLook);
        destination.openDrtLooks[slot] = source.openDrtLooks[slot];
        return;
    }
    destination.openDrtMiddleGrayNits = source.openDrtMiddleGrayNits;
    destination.openDrtContrast = source.openDrtContrast;
    destination.openDrtShadowToe = source.openDrtShadowToe;
    destination.openDrtHdrPurity = source.openDrtHdrPurity;
}

// A sigmoid look's own settings; Standard's are the flat ones. Validation rejects a
// look outside the enumeration before anything reads them.
template <class Parameters>
[[nodiscard]] constexpr auto& SigmoidLookParameters(Parameters& parameters, SigmoidLook look) noexcept
{
    return IsSigmoidLookSlot(look) ? parameters.sigmoidLooks[SigmoidLookSlot(look)] : parameters.sigmoid;
}

// The selected sigmoid look's settings.
[[nodiscard]] constexpr const SigmoidParameters& SelectedSigmoidParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return SigmoidLookParameters(parameters, parameters.sigmoidLook);
}

// Copies the selected sigmoid look and only its settings.
constexpr void CopySelectedSigmoidParameters(
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    destination.sigmoidLook = source.sigmoidLook;
    SigmoidLookParameters(destination, source.sigmoidLook) = SelectedSigmoidParameters(source);
}

// A flim look's own settings; Standard's are the flat ones. Validation rejects a look
// outside the enumeration before anything reads them.
template <class Parameters>
[[nodiscard]] constexpr auto& FlimLookParameters(Parameters& parameters, FlimLook look) noexcept
{
    return IsFlimLookSlot(look) ? parameters.flimLooks[FlimLookSlot(look)] : parameters.flim;
}

// The selected flim look's settings.
[[nodiscard]] constexpr const FlimParameters& SelectedFlimParameters(
    const ToneMapperParameters& parameters) noexcept
{
    return FlimLookParameters(parameters, parameters.flimLook);
}

// Copies the selected flim look and only its settings.
constexpr void CopySelectedFlimParameters(
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    destination.flimLook = source.flimLook;
    FlimLookParameters(destination, source.flimLook) = SelectedFlimParameters(source);
}

// SDR operator defaults, tuned in game separately from the HDR defaults;
// OpenDRT's bring it near ACES 2.0's SDR defaults.
inline constexpr ToneMapperParameters kDefaultSdrToneMapperParameters{
    .agxLooks = kDefaultSdrAgxLooks,
    .openDrtMiddleGrayNits = 13.1,
    .openDrtContrast = 1.67,
    .openDrtShadowToe = 0.1,
    .openDrtLooks = kDefaultSdrOpenDrtLooks,
    .dcf = kDefaultSdrDcfParameters,
    .gt7ShoulderHardness = kDefaultSdrGt7ShoulderHardness};

// Copies the selected look of a tone mapper with looks, and only its settings.
constexpr void CopySelectedLookParameters(ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& source, ToneMapperParameters& destination) noexcept
{
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::agX:
        CopySelectedAgxParameters(source, destination);
        break;
    case ProductionToneMapperAlgorithm::openDrt:
        CopySelectedOpenDrtParameters(source, destination);
        break;
    case ProductionToneMapperAlgorithm::sigmoid:
        CopySelectedSigmoidParameters(source, destination);
        break;
    case ProductionToneMapperAlgorithm::flim:
        CopySelectedFlimParameters(source, destination);
        break;
    default:
        break;
    }
}

[[nodiscard]] constexpr ToneMapperParameters ActiveToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    ToneMapperParameters active{};
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::aces2:
        active.acesLookIntensity = parameters.acesLookIntensity;
        active.acesShadowLift = parameters.acesShadowLift;
        break;
    case ProductionToneMapperAlgorithm::gt7:
        active.gt7ToeStrength = parameters.gt7ToeStrength;
        active.gt7ShoulderStart = parameters.gt7ShoulderStart;
        active.gt7ColorBlend = parameters.gt7ColorBlend;
        active.gt7ShoulderHardness = parameters.gt7ShoulderHardness;
        active.gt7ToeEnd = parameters.gt7ToeEnd;
        active.gt7FadeStart = parameters.gt7FadeStart;
        active.gt7FadeEnd = parameters.gt7FadeEnd;
        break;
    case ProductionToneMapperAlgorithm::spektrafilm:
        active.spektrafilm = parameters.spektrafilm;
        break;
    default:
        CopySelectedLookParameters(algorithm, parameters, active);
        CopyLibreDtLabParameters(algorithm, parameters, active);
        break;
    }
    return active;
}

// One Split Tone tint. Range moves where it fades out, away from its tone at positive values.
struct SplitToneTintSettings
{
    double hueDegrees{};
    double strengthPercent{};
    double rangeEv{};
    // Brightens its tone, whether or not it also tints it.
    double brightnessEv{};
    bool operator==(const SplitToneTintSettings&) const = default;
};

// Shadows, midtones and highlights.
inline constexpr std::size_t kSplitToneTintCount{3};

struct SplitToneSettings
{
    std::array<SplitToneTintSettings, kSplitToneTintCount> tints{{
        {kDefaultSplitToneShadowHueDegrees}, {kDefaultSplitToneMidtoneHueDegrees},
        {kDefaultSplitToneHighlightHueDegrees}}};
    // Scales every strength and brightness; below 0 the shadow and highlight tints also trade places.
    double amountPercent{100.0};
    double balance{};
    double smoothnessPercent{kDefaultSplitToneSmoothnessPercent};
    bool preserveLuminance{};
    // On, colors move toward the tint at their own luminance instead of multiplying by it.
    bool colorize{};
    bool operator==(const SplitToneSettings&) const = default;
};

// One Color Balance channel: the ASC CDL without its saturation step.
struct ColorBalanceChannelSettings
{
    double offset{};
    double power{1.0};
    double slope{1.0};
    bool operator==(const ColorBalanceChannelSettings&) const = default;
};

// Red, green and blue.
inline constexpr std::size_t kColorBalanceChannelCount{3};

struct HdrSettings
{
    ProductionToneMapperAlgorithm productionAlgorithm{
        ProductionToneMapperAlgorithm::gt7};
    ToneMapperParameters toneMapperParameters{};
    double displayPeakNits{1000.0};
    // On, the peak the display reports renders in place of displayPeakNits.
    bool displayPeakAuto{true};
    double uiPaperWhiteNits{kDefaultUiPaperWhiteNits};
    double videoWhiteNits{kDefaultVideoWhiteNits};
    // The Pip-Boy's screen while the player holds it up. The game draws the one inside power armor
    // and the full-screen one some mods add after its tone map, where this cannot reach.
    double pipBoyBrightnessPercent{100.0};
    double exposureEv{kDefaultProductionSceneExposureEv};
    // How far the game's auto exposure goes from the middle of its limits, over it in dark places and
    // under it in bright ones, and how fast it follows a change. 100 is the game's own.
    double autoExposureDarkPlacesPercent{100.0};
    double autoExposureBrightPlacesPercent{100.0};
    double autoExposureSpeedPercent{50.0};
    // On, bright spots count for less, and flashes hardly darken the picture.
    bool steadyExposure{};
    double contrast{};
    // Off applies Contrast to each color channel instead of to luminance.
    bool contrastPreserveColor{true};
    double shadowContrast{};
    double highlightContrast{};
    double contrastMidpointEv{};
    double blacks{};
    double highlights{};
    double shadows{};
    double saturationPercent{100.0};
    // Saturation of bright highlights and of dark detail; both share Saturation's range.
    double highlightSaturationPercent{100.0};
    double shadowSaturationPercent{100.0};
    // The light White Balance makes neutral, its tint positive toward green.
    double lightTemperatureKelvin{kDefaultLightTemperatureKelvin};
    double lightTint{};
    double temperature{};
    double tint{};
    SaturationMethod saturationMethod{SaturationMethod::luminance};
    double colorBoostPercent{};
    // How much of any raise in saturation deepens the color as Density does.
    double filmSaturationPercent{};
    // Turns and dims saturated colors above diffuse white.
    double neonColorsPercent{};
    // How far the measured color of the scene's light is brought to white.
    double autoWhiteBalancePercent{};
    double densityPercent{};
    // -100 limits Density to the darks, 100 to the brights.
    double densityRange{};
    // On, Density gives each deepened color its input's luminance back.
    bool densityPreserveLuminance{};
    SplitToneSettings splitTone{};
    std::array<ColorBalanceChannelSettings, kColorBalanceChannelCount> colorBalance{};
    PerHueSettings perHue{};
    ColorGradingMethod colorGradingMethod{ColorGradingMethod::rgbRatio};
    ColorGradingCurve colorGradingCurve{ColorGradingCurve::gamma22};
    double vanillaColorGradingLuminancePercent{100.0};
    double vanillaColorGradingColorPercent{100.0};
    double fallbackGradeLuminancePercent{87.0};
    double fallbackGradeColorPercent{87.0};
    WeatherGradeResponseSettings weatherGradeResponse{};
    double bloomStrengthPercent{100.0};
    double bloomThresholdPercent{100.0};
    double bloomSaturationPercent{100.0};
    // The share of the bloom that spreads wide; 0 keeps the game's.
    double softGlowPercent{};
    double softGlowSizePercent{100.0};
    double distanceBlurStrengthPercent{100.0};
    bool halation{};
    double halationAmountPercent{100.0};
    // The film without the layer that keeps its halation down.
    bool antiHalationLayerRemoved{};
    bool filmGrain{};
    double filmGrainAmountPercent{100.0};
    double filmGrainSizePercent{100.0};
    double filmGrainColorPercent{100.0};
    // SDR profile only; the HDR profile keeps them off. Each operator's own switch,
    // by algorithm, turns the weather response on while that operator replaces
    // the SDR curve. Vanilla's is unused: Vanilla follows Enabled. The base curve's
    // workflows share Kinematic's, so Dynamic's and Cinematic DRT's are unused too.
    std::array<bool, kProductionToneMapperAlgorithmCount> sdrOperatorWeatherResponse{};
    // Grade Share, in each profile: the share of Grade Luminance and Grade Color kept
    // while spektrafilm is selected. Outside toneMapperParameters, so moving it never
    // rebuilds the tone mapper's table.
    double spektrafilmGradeSharePercent{50.0};
    LocalToneMappingSettings localToneMapping{};
    LightingSettings lighting{};
    FogSettings fog{};
    SkySettings sky{};
    // The Tone Mapper group's Color Processing, in each profile. Outside toneMapperParameters,
    // so changing it never rebuilds the tone mapper's table.
    ColorProcessingSettings colorProcessing{};
    // Outside them for the same reason.
    ToneCurveSettings toneCurve{};
    bool operator==(const HdrSettings&) const = default;
};

// Soft Glow shows nothing while Bloom Strength removes the bloom it spreads.
[[nodiscard]] constexpr bool SoftGlowActive(const HdrSettings& settings) noexcept
{
    return settings.softGlowPercent > 0.0 && settings.bloomStrengthPercent > 0.0;
}

// The settings change the light that the game's bright pass gives to bloom.
[[nodiscard]] constexpr bool BrightPassChanged(const HdrSettings& settings) noexcept
{
    const bool changed = settings.bloomThresholdPercent != 100.0 || settings.bloomSaturationPercent != 100.0;
    return SoftGlowActive(settings) || (changed && settings.bloomStrengthPercent > 0.0);
}

// Halation changes the image only while it is on and stronger than 0%.
[[nodiscard]] constexpr bool HalationActive(const HdrSettings& settings) noexcept
{
    return settings.halation && settings.halationAmountPercent > 0.0;
}

// A selected base curve workflow follows the base curve's Workflow setting, which the INI
// and the menu store.
constexpr void FollowBasecurveWorkflow(HdrSettings& settings) noexcept
{
    if (IsBasecurveWorkflow(settings.productionAlgorithm))
        settings.productionAlgorithm = BasecurveAlgorithm(settings.toneMapperParameters.baseCurve.workflow);
}

// Where an operator's SDR Weather Response switch sits: the base curve's three workflows
// share Kinematic's, as they share their settings.
[[nodiscard]] constexpr std::size_t WeatherResponseSlot(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return static_cast<std::size_t>(
        IsBasecurveWorkflow(algorithm) ? ProductionToneMapperAlgorithm::kinematic : algorithm);
}

// One operator's SDR Weather Response switch.
[[nodiscard]] constexpr bool& OperatorWeatherResponse(
    HdrSettings& settings, ProductionToneMapperAlgorithm algorithm) noexcept
{
    return settings.sdrOperatorWeatherResponse[WeatherResponseSlot(algorithm)];
}

// The selected SDR operator's switch turns the weather response on regardless of Enabled.
[[nodiscard]] constexpr bool OperatorForcesWeatherResponse(const HdrSettings& settings) noexcept
{
    const auto& switches = settings.sdrOperatorWeatherResponse;
    const auto slot = WeatherResponseSlot(settings.productionAlgorithm);
    return settings.productionAlgorithm != ProductionToneMapperAlgorithm::native &&
        slot < switches.size() && switches[slot];
}

// The weather response the renderer applies. The operator switch leaves the saved
// Enabled value alone, so Vanilla keeps following it.
[[nodiscard]] constexpr WeatherGradeResponseSettings EffectiveWeatherGradeResponse(
    const HdrSettings& settings) noexcept
{
    auto response = settings.weatherGradeResponse;
    response.enabled = response.enabled || OperatorForcesWeatherResponse(settings);
    return response;
}

// The Fallback Grade covers the sources the response does not, so it counts only
// while the response is on; off leaves only Grade Luminance and Grade Color.
[[nodiscard]] constexpr ResolvedLutGrade EffectiveFallbackGrade(const HdrSettings& settings) noexcept
{
    if (!EffectiveWeatherGradeResponse(settings).enabled) return {};
    return {settings.fallbackGradeLuminancePercent, settings.fallbackGradeColorPercent};
}

// The share of Grade Luminance and Grade Color that applies: spektrafilm's Grade
// Share while it is selected, else all of them.
[[nodiscard]] constexpr double GradeShare(const HdrSettings& settings) noexcept
{
    return settings.productionAlgorithm == ProductionToneMapperAlgorithm::spektrafilm ?
        settings.spektrafilmGradeSharePercent / 100.0 : 1.0;
}

// Grade Luminance and Grade Color as they apply. The shader multiplies them by each
// scene's weather response or Fallback Grade, so their share is every scene's share.
[[nodiscard]] constexpr ResolvedLutGrade EffectiveGrade(const HdrSettings& settings) noexcept
{
    const auto share = GradeShare(settings);
    return {settings.vanillaColorGradingLuminancePercent * share,
        settings.vanillaColorGradingColorPercent * share};
}

// Interface policy is intentionally separate from HdrSettings: it rebuilds no
// operator LUT and keeps temporal history, and only Dithering reaches a shader.
struct HdrInterfaceSettings
{
    // [General] HdrEnabled; it applies at the next game start.
    bool hdrEnabled{true};
    // [General] HostedPresentation; it applies at the next game start.
    bool hostedPresentation{};
    // [Precision] HighPrecision; it applies at the next game start.
    bool highPrecision{};
    // [Precision] Dithering; unlike those above, it applies at once.
    bool dithering{true};
    // [General] NightAndInterior; it applies at once too. Off, scenes change nothing and keep their settings.
    bool nightAndInterior{true};
    bool operator==(const HdrInterfaceSettings&) const = default;
};

enum class HdrSettingsValidationError : std::uint8_t
{
    none,
    unsupportedAlgorithm,
    unsupportedAgxLook,
    unsupportedOpenDrtLook,
    unsupportedSigmoidLook,
    unsupportedFlimLook,
    unsupportedColorGradingMethod,
    unsupportedColorGradingCurve,
    displayPeakOutOfRange,
    uiPaperWhiteOutOfRange,
    videoWhiteOutOfRange,
    pipBoyBrightnessOutOfRange,
    exposureOutOfRange,
    autoExposureOutOfRange,
    contrastOutOfRange,
    shadowContrastOutOfRange,
    highlightContrastOutOfRange,
    contrastMidpointOutOfRange,
    blacksOutOfRange,
    highlightsOutOfRange,
    shadowsOutOfRange,
    saturationOutOfRange,
    highlightSaturationOutOfRange,
    shadowSaturationOutOfRange,
    lightTemperatureOutOfRange,
    lightTintOutOfRange,
    temperatureOutOfRange,
    tintOutOfRange,
    unsupportedSaturationMethod,
    colorBoostOutOfRange,
    filmSaturationOutOfRange,
    neonColorsOutOfRange,
    autoWhiteBalanceOutOfRange,
    densityOutOfRange,
    densityRangeOutOfRange,
    splitToneOutOfRange,
    colorBalanceOutOfRange,
    toneMapperParametersOutOfRange,
    perHueOutOfRange,
    vanillaColorGradingOutOfRange,
    weatherGradeResponseInvalid,
    bloomStrengthOutOfRange,
    bloomThresholdOutOfRange,
    bloomSaturationOutOfRange,
    softGlowOutOfRange,
    softGlowSizeOutOfRange,
    localToneMappingOutOfRange,
    colorProcessingOutOfRange,
    toneCurveOutOfRange,
    distanceBlurStrengthOutOfRange,
    halationOutOfRange,
    filmGrainOutOfRange,
    lightingOutOfRange,
    skyOutOfRange,
    fogOutOfRange
};

struct HdrSettingsMath
{
    double sceneExposureMultiplier{1.0};
    double contrastSlope{1.0};
    // Contrast applies to each color channel: Preserve Color is off.
    bool contrastPerChannel{};
    double shadowContrastSlope{1.0};
    double highlightContrastSlope{1.0};
    // Contrast Midpoint's pivot for Contrast and both range contrasts.
    double contrastPivot{0.18};
    double blacksStrength{};
    double highlightsEv{};
    double shadowsEv{};
    double saturationScale{1.0};
    double highlightSaturationScale{1.0};
    double shadowSaturationScale{1.0};
    // 1 while Grade Luminance or Grade Color is above 0: the grade methods then
    // run at full strength, and the removals below share the grade out.
    double vanillaColorGradingBlend{1.0};
    double gradeLuminanceRemoval{};
    double gradeColorRemoval{};
    double fallbackGradeLuminanceRemoval{};
    double fallbackGradeColorRemoval{};
    double bloomMultiplier{1.0};
    // Distance Blur Strength less 100%, as a fraction: 0 keeps the game's own blend.
    double distanceBlurChange{};
    // Row-major linear BT.709 RGB transform, the exact identity matrix while White
    // Balance is neutral.
    std::array<double, 9> colorAdaptationBt709{
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0,
        0.0, 0.0, 1.0};
    SaturationMethod saturationMethod{SaturationMethod::luminance};
    double colorBoost{};
    double filmSaturation{};
    double neonColors{};
    double densityExponent{1.0};
    // -1 to 1: how far Density Range limits Density to the darks or the brights.
    double densityRange{};
    // The deepened color takes back its input's luminance.
    bool densityPreserveLuminance{};
    // Where the shadow tint gives way to the highlight tint.
    double splitTonePivot{0.18};
    // The toned color takes back its input's luminance.
    bool splitTonePreserveLuminance{};
    bool splitToneColorize{};
    // The tints' gains, of luminance 1, or with Colorize that gain at full strength times the
    // tint's strength, which its luminance then is.
    std::array<double, 3> splitToneShadowGain{1.0, 1.0, 1.0};
    std::array<double, 3> splitToneMidtoneGain{1.0, 1.0, 1.0};
    std::array<double, 3> splitToneHighlightGain{1.0, 1.0, 1.0};
    // The tints' weights as smoothsteps of the stops s from the pivot, so a pixel divides by no
    // width: the shadows' of [0] - s * [3], the midtones' of 1 - |s| * [1] and the highlights'
    // of [2] + s * [3].
    std::array<double, 4> splitToneFades{0.5, 0.5, 0.5, 0.25};
    // The stops that each tint's weight adds to a color, shadows first, held so that no tone passes a brighter one.
    std::array<double, 3> splitToneBrightness{};
    std::array<double, 3> colorBalanceSlope{1.0, 1.0, 1.0};
    std::array<double, 3> colorBalanceOffset{};
    std::array<double, 3> colorBalancePower{1.0, 1.0, 1.0};
};

[[nodiscard]] HdrSettingsValidationError ValidateHdrSettings(
    const HdrSettings& settings) noexcept;
// The SDR profile follows the HDR rules but chooses among the SDR tone curves.
[[nodiscard]] HdrSettingsValidationError ValidateProfileSettings(
    const HdrSettings& settings, bool sdrProfile) noexcept;
// spektrafilm's HDR headroom in stops over SDR white: the display's own at the
// peak, within HDR Headroom's range, or the manual setting.
[[nodiscard]] double SpektrafilmHdrHeadroomEv(
    const SpektrafilmParameters& parameters, double displayPeakNits) noexcept;
// flim's, by the same rule.
[[nodiscard]] double FlimHdrHeadroomEv(const FlimParameters& parameters, double displayPeakNits) noexcept;
// Cinematic DRT's, over its 100-nit SDR white rather than 203 nits, so Auto puts its
// white at the peak.
[[nodiscard]] double CinematicHdrHeadroomEv(const BasecurveParameters& parameters, double displayPeakNits) noexcept;
// The base curve's points as the port takes them: 2 to 8, inputs strictly rising
// from 0% to 100%, outputs 0% to 100%.
[[nodiscard]] bool IsValidBasecurveCurve(const BasecurveParameters& parameters) noexcept;

[[nodiscard]] bool ValidateToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept;
// The HDR ranges with the SDR AgX Middle Gray and GT7 Shoulder Start limits.
[[nodiscard]] bool ValidateSdrToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept;
[[nodiscard]] HdrSettingsMath DeriveHdrSettingsMath(
    const HdrSettings& settings) noexcept;
// What a tint alone makes of a gray, as gains of luminance 1.
[[nodiscard]] std::array<double, 3> SplitToneGain(double hueDegrees, double strengthPercent) noexcept;
// The share of the tints' brightness that applies, 1 unless more would turn a tone brighter than one above it.
[[nodiscard]] double SplitToneBrightnessShare(const SplitToneSettings& split) noexcept;
// SDR profile: vanilla-neutral defaults for the creative controls, the Vanilla
// tone curve and kDefaultSdrToneMapperParameters. Its output and grading-method
// fields keep HDR defaults and are unused.
[[nodiscard]] HdrSettings DefaultSdrSettings() noexcept;
// A neutral SDR pass reproduces vanilla, so its original shader draws unless ours has to dither.
[[nodiscard]] bool SdrSceneControlsNeutral(const HdrSettings& settings) noexcept;
[[nodiscard]] bool SdrGradeControlsNeutral(const HdrSettings& settings) noexcept;
// Lowers Menu & HUD White and Video White to this peak where they exceed it.
void LimitWhiteLevelsToPeak(HdrSettings& settings, double peakNits) noexcept;
// The peak Auto takes from what an HDR10 display reports, rounded and within the supported
// range. None for a value that is no brightness, or for 1,499 nits over a full frame of 799,
// which Windows fills in for a panel that sends no luminance data.
[[nodiscard]] std::optional<double> UsableDisplayPeakNits(double peakNits, double fullFrameNits) noexcept;
// Peak Brightness as it renders: the display's peak on Auto, while it has a usable one.
[[nodiscard]] double PeakNitsInUse(const HdrSettings& settings, std::optional<double> usablePeakNits) noexcept;

// Both persisted creative profiles and what scenes change in them; Interface settings stay shared.
struct HdrSettingsProfiles
{
    HdrSettings hdr{};
    HdrSettings sdr{DefaultSdrSettings()};
    SceneSettings scenes{};
    bool operator==(const HdrSettingsProfiles&) const = default;
};

}  // namespace fo4hdr
