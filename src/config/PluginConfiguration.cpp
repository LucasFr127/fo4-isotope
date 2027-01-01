// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "ConfigurationText.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "ReleasedDefaults.hpp"
#include "SceneConfiguration.hpp"
#include "SceneKeys.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#pragma warning(push, 0)
#include <SimpleIni.h>
#pragma warning(pop)

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

enum class SettingField : std::size_t
{
    enabled,
    developerMode,
    traceRenderPipeline,
    developerHdr10Reference,
    forceHdrSwapChainFailure,
    displayPeakAuto,
    displayPeakNits,
    uiPaperWhiteNits,
    algorithm,
    acesLookIntensity,
    acesShadowLift,
    agxMiddleGrayEv,
    agxContrast,
    agxHdrPurity,
    agxHdrShoulderPower,
    gt7ToeStrength,
    gt7ShoulderStart,
    gt7ColorBlend,
    gt7ShoulderHardness,
    gt7ToeEnd,
    gt7FadeStart,
    gt7FadeEnd,
    exposureEv,
    autoExposureDarkPlaces,
    autoExposureBrightPlaces,
    autoExposureSpeed,
    steadyExposure,
    measurePerformance,
    videoWhiteNits,
    pipBoyBrightness,
    contrast,
    contrastPreserveColor,
    shadowContrast,
    highlightContrast,
    contrastMidpointEv,
    blacks,
    highlights,
    shadows,
    saturation,
    highlightSaturation,
    shadowSaturation,
    lightTemperature,
    lightTint,
    temperature,
    tint,
    saturationMethod,
    colorBoost,
    filmSaturation,
    neonColors,
    autoWhiteBalance,
    density,
    densityRange,
    densityPreserveLuminance,
    splitToneAmount,
    splitToneShadowHue,
    splitToneShadowStrength,
    splitToneShadowRange,
    splitToneShadowBrightness,
    splitToneMidtoneHue,
    splitToneMidtoneStrength,
    splitToneMidtoneRange,
    splitToneMidtoneBrightness,
    splitToneHighlightHue,
    splitToneHighlightStrength,
    splitToneHighlightRange,
    splitToneHighlightBrightness,
    splitToneBalance,
    splitToneSmoothness,
    splitTonePreserveLuminance,
    splitToneColorize,
    colorBalanceOffsetRed,
    colorBalanceOffsetGreen,
    colorBalanceOffsetBlue,
    colorBalancePowerRed,
    colorBalancePowerGreen,
    colorBalancePowerBlue,
    colorBalanceSlopeRed,
    colorBalanceSlopeGreen,
    colorBalanceSlopeBlue,
    perHueEnabled,
    perHueStrength,
    perHueHueRange,
    perHueSaturationMask,
    perHueValueMask,
    perHueRedHue,
    perHueRedSaturation,
    perHueRedBrightness,
    perHueOrangeHue,
    perHueOrangeSaturation,
    perHueOrangeBrightness,
    perHueYellowHue,
    perHueYellowSaturation,
    perHueYellowBrightness,
    perHueGreenHue,
    perHueGreenSaturation,
    perHueGreenBrightness,
    perHueCyanHue,
    perHueCyanSaturation,
    perHueCyanBrightness,
    perHueBlueHue,
    perHueBlueSaturation,
    perHueBlueBrightness,
    perHueMagentaHue,
    perHueMagentaSaturation,
    perHueMagentaBrightness,
    vanillaColorGradingLuminance,
    vanillaColorGradingColor,
    fallbackGradeLuminance,
    fallbackGradeColor,
    colorGradingMethod,
    colorGradingCurve,
    bloomStrength,
    bloomThreshold,
    bloomSaturation,
    softGlow,
    softGlowSize,
    distanceBlurStrength,
    halation,
    halationAmount,
    removeAntiHalationLayer,
    filmGrain,
    filmGrainAmount,
    filmGrainSize,
    filmGrainColor,
    localToneMappingEnabled,
    localToneMappingShadowExposure,
    localToneMappingHighlightExposure,
    localToneMappingMiddleGray,
    localToneMappingShadowThreshold,
    localToneMappingHighlightThreshold,
    localToneMappingRegionalContrast,
    weatherEnabled,
    weatherLuminanceBase,
    weatherLuminanceGain,
    weatherLuminanceMinimum,
    weatherLuminanceMaximum,
    weatherLuminanceIntercept,
    weatherLuminanceSunlight,
    weatherLuminanceGlare,
    weatherLuminanceAmbient,
    weatherLuminanceColorChange,
    weatherColorBase,
    weatherColorGain,
    weatherColorMinimum,
    weatherColorMaximum,
    weatherColorIntercept,
    weatherColorSunlight,
    weatherColorGlare,
    weatherColorAmbient,
    weatherColorColorChange,
    sdrEnabled,
    aces2WeatherResponse,
    agxWeatherResponse,
    gt7WeatherResponse,
    openDrtWeatherResponse,
    spektrafilmWeatherResponse,
    highPrecision,
    hostedPresentation,
    nightAndInterior,
    agxLook,
    punchyLookIntensity,
    punchyShadowLift,
    punchyMiddleGrayEv,
    punchyContrast,
    punchyHdrPurity,
    punchyHdrShoulderPower,
    openDrtMiddleGrayNits,
    openDrtContrast,
    openDrtShadowToe,
    openDrtHdrPurity,
    openDrtLook,
    openDrtLookIntensity,
    spektrafilmFilm,
    spektrafilmPrint,
    spektrafilmPrintAuto,
    spektrafilmHdrHeadroomAuto,
    spektrafilmHdrHeadroomEv,
    spektrafilmFilmExposureEv,
    spektrafilmCouplersEnabled,
    spektrafilmCouplersAmount,
    spektrafilmSameLayerInhibition,
    spektrafilmInterLayerInhibition,
    spektrafilmPrintAutoCompensation,
    spektrafilmPrintExposure,
    spektrafilmPrintYFilterCc,
    spektrafilmPrintMFilterCc,
    spektrafilmPreflashExposure,
    spektrafilmPreflashYFilterCc,
    spektrafilmPreflashMFilterCc,
    spektrafilmGammaFactor,
    spektrafilmGammaFactorFast,
    spektrafilmGammaFactorSlow,
    spektrafilmGammaFactorRed,
    spektrafilmGammaFactorGreen,
    spektrafilmGammaFactorBlue,
    spektrafilmDeveloperExhaustion,
    spektrafilmWhiteCorrection,
    spektrafilmWhiteLevel,
    spektrafilmBlackCorrection,
    spektrafilmBlackLevel,
    spektrafilmGradeShare,
    sigmoidChannelMode,
    sigmoidContrast,
    sigmoidSkew,
    sigmoidPreserveHue,
    sigmoidTargetBlack,
    sigmoidRedAttenuation,
    sigmoidGreenAttenuation,
    sigmoidBlueAttenuation,
    sigmoidRedRotation,
    sigmoidGreenRotation,
    sigmoidBlueRotation,
    sigmoidRecoverPurity,
    sigmoidLook,
    sigmoidWeatherResponse,
    flimContrast,
    flimTargetBlack,
    flimMidtoneSaturation,
    flimHdrHeadroomAuto,
    flimHdrHeadroomEv,
    flimPreExposureEv,
    flimPreFormationFilterRed,
    flimPreFormationFilterGreen,
    flimPreFormationFilterBlue,
    flimPreFormationFilterStrength,
    flimRedAttenuation,
    flimGreenAttenuation,
    flimBlueAttenuation,
    flimRedRotation,
    flimGreenRotation,
    flimBlueRotation,
    flimRedMultiplier,
    flimGreenMultiplier,
    flimBlueMultiplier,
    flimFilmExposureEv,
    flimFilmDensity,
    flimPrintExposureEv,
    flimPrintDensity,
    flimPrintBacklightRed,
    flimPrintBacklightGreen,
    flimPrintBacklightBlue,
    flimToeX,
    flimToeY,
    flimShoulderX,
    flimShoulderY,
    flimLog2Minimum,
    flimLog2Maximum,
    flimPostFormationFilterRed,
    flimPostFormationFilterGreen,
    flimPostFormationFilterBlue,
    flimPostFormationFilterStrength,
    flimLuminanceWeightRed,
    flimLuminanceWeightGreen,
    flimLuminanceWeightBlue,
    flimLook,
    flimWeatherResponse,
    basecurveWorkflow,
    basecurveCurve,
    basecurveLook,
    basecurveNumber,
    basecurvePreserveColor,
    basecurveHdrHeadroomAuto,
    basecurveWeatherResponse,
    dcfLook,
    dcfNumber,
    lightingNumber,
    fogNumber,
    skyNumber,
    neonHidesOverlaps,
    neonSmoothsBends,
    characterLightFade,
    dcfPreserveColor,
    dcfWeatherResponse,
    dithering,
    colorProcessingMethod,
    evilsAmount,
    lpmAmount,
    maxRgbAmount,
    pathToWhite,
    crossSaturation,
    crosstalkRed,
    crosstalkGreen,
    crosstalkBlue,
    gamutExpansion,
    toneCurve,
    toneCurveRed,
    toneCurveGreen,
    toneCurveBlue,
    toneCurveSaturation
};

// Which sections hold a key: a switch or HDR-only section, both an HDR
// section and its Sdr twin, or the Sdr twin alone.
enum class SettingProfile : std::uint8_t
{
    global,
    hdr,
    shared,
    sdr
};

struct SettingKey
{
    std::string_view section;
    std::string_view name;
    SettingField field;
    SettingProfile profile;
    // Names that shipped in a release, newest first; a launch rewrites them as name.
    std::array<std::string_view, 2> formerNames{};
    // In an OpenDRT look's section, the look whose own copy of the field it holds.
    OpenDrtLook openDrtLook{};
    // A released section that held an Sdr-only key, by its full name; a launch
    // moves the key from there.
    std::string_view formerSection{};
    // In a sigmoid look's section, the look whose own copy of the field it holds.
    SigmoidLook sigmoidLook{};
    // In a flim look's section, the look whose own copy of the field it holds.
    FlimLook flimLook{};
    // A base curve or 3DCF number: its member and range.
    double BasecurveParameters::* basecurveNumber{};
    double DcfParameters::* dcfNumber{};
    std::array<double, 2> range{};
    // A [Lighting] number.
    double LightingSettings::* lightingNumber{};
    // A [Fog] number.
    double FogSettings::* fogNumber{};
    // A [Sky] number.
    double SkySettings::* skyNumber{};
};

// The file's keys in order. The Sdr twins follow the HDR sections,
// and [Debug] ends the file.
constexpr SettingKey kSettingKeys[]{
    {"General", "HdrEnabled", SettingField::enabled, SettingProfile::global},
    {"General", "SdrEnabled", SettingField::sdrEnabled, SettingProfile::global},
    {"General", "HostedPresentation", SettingField::hostedPresentation, SettingProfile::global},
    {"General", "NightAndInterior", SettingField::nightAndInterior, SettingProfile::global},
    {"General", "DeveloperMode", SettingField::developerMode, SettingProfile::global},
    {"Output", "DisplayPeakAuto", SettingField::displayPeakAuto, SettingProfile::hdr},
    {"Output", "DisplayPeakNits", SettingField::displayPeakNits, SettingProfile::hdr},
    {"Output", "UiPaperWhiteNits", SettingField::uiPaperWhiteNits, SettingProfile::hdr},
    {"Output", "VideoWhiteNits", SettingField::videoWhiteNits, SettingProfile::hdr},
    {"Output", "PipBoyBrightness", SettingField::pipBoyBrightness, SettingProfile::shared},
    {"GlobalToneMapping", "Algorithm", SettingField::algorithm, SettingProfile::shared},
    {"ACES2", "LookIntensity", SettingField::acesLookIntensity, SettingProfile::shared,
        {"ContrastLookStrength"}},
    {"ACES2", "ShadowLift", SettingField::acesShadowLift, SettingProfile::shared},
    {"ACES2", "AutomaticWeatherResponse", SettingField::aces2WeatherResponse, SettingProfile::sdr,
        {}, {}, "SdrToneMapper"},
    {"AgX", "MiddleGrayOffsetEV", SettingField::agxMiddleGrayEv, SettingProfile::shared},
    {"AgX", "Contrast", SettingField::agxContrast, SettingProfile::shared},
    {"AgX", "Purity", SettingField::agxHdrPurity, SettingProfile::shared,
        {"ColorResponse", "HdrColorResponse"}},
    {"AgX", "ShoulderPower", SettingField::agxHdrShoulderPower, SettingProfile::hdr},
    {"AgX", "Look", SettingField::agxLook, SettingProfile::shared},
    {"AgX", "AutomaticWeatherResponse", SettingField::agxWeatherResponse, SettingProfile::sdr, {},
        {}, "SdrToneMapper"},
    {"AgXPunchy", "LookIntensity", SettingField::punchyLookIntensity, SettingProfile::shared},
    {"AgXPunchy", "ShadowLift", SettingField::punchyShadowLift, SettingProfile::shared},
    {"AgXPunchy", "MiddleGrayOffsetEV", SettingField::punchyMiddleGrayEv, SettingProfile::shared},
    {"AgXPunchy", "Contrast", SettingField::punchyContrast, SettingProfile::shared},
    {"AgXPunchy", "Purity", SettingField::punchyHdrPurity, SettingProfile::shared},
    {"AgXPunchy", "ShoulderPower", SettingField::punchyHdrShoulderPower, SettingProfile::hdr},
    {"GT7", "ToeStrength", SettingField::gt7ToeStrength, SettingProfile::shared},
    {"GT7", "ShoulderStart", SettingField::gt7ShoulderStart, SettingProfile::shared},
    {"GT7", "ColorBlend", SettingField::gt7ColorBlend, SettingProfile::shared},
    {"GT7", "ShoulderHardness", SettingField::gt7ShoulderHardness, SettingProfile::shared},
    {"GT7", "ToeEnd", SettingField::gt7ToeEnd, SettingProfile::shared},
    {"GT7", "FadeStart", SettingField::gt7FadeStart, SettingProfile::shared},
    {"GT7", "FadeEnd", SettingField::gt7FadeEnd, SettingProfile::shared},
    {"GT7", "AutomaticWeatherResponse", SettingField::gt7WeatherResponse, SettingProfile::sdr, {},
        {}, "SdrToneMapper"},
    {"OpenDRT", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared},
    {"OpenDRT", "Contrast", SettingField::openDrtContrast, SettingProfile::shared},
    {"OpenDRT", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared},
    {"OpenDRT", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr},
    {"OpenDRT", "Look", SettingField::openDrtLook, SettingProfile::shared},
    {"OpenDRT", "AutomaticWeatherResponse", SettingField::openDrtWeatherResponse,
        SettingProfile::sdr, {}, {}, "SdrToneMapper"},
    {"OpenDRTAery", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared, {},
        OpenDrtLook::aery},
    {"OpenDRTAery", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        {}, OpenDrtLook::aery},
    {"OpenDRTAery", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::aery},
    {"OpenDRTAery", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::aery},
    {"OpenDRTAery", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::aery},
    {"OpenDRTArriba", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::arriba},
    {"OpenDRTArriba", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::arriba},
    {"OpenDRTArriba", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::arriba},
    {"OpenDRTColorful", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits,
        SettingProfile::shared, {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::colorful},
    {"OpenDRTColorful", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::colorful},
    {"OpenDRTColorful", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::colorful},
    {"OpenDRTDystopic", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits,
        SettingProfile::shared, {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::dystopic},
    {"OpenDRTSylvan", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::sylvan},
    {"OpenDRTUmbra", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "Contrast", SettingField::openDrtContrast, SettingProfile::shared, {},
        OpenDrtLook::umbra},
    {"OpenDRTUmbra", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared, {},
        OpenDrtLook::umbra},
    {"OpenDRTUmbra", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr, {},
        OpenDrtLook::umbra},
    {"spektrafilm", "Film", SettingField::spektrafilmFilm, SettingProfile::shared},
    {"spektrafilm", "PrintAuto", SettingField::spektrafilmPrintAuto, SettingProfile::shared},
    {"spektrafilm", "Print", SettingField::spektrafilmPrint, SettingProfile::shared},
    {"spektrafilm", "HdrHeadroomAuto", SettingField::spektrafilmHdrHeadroomAuto,
        SettingProfile::hdr},
    {"spektrafilm", "HdrHeadroomEV", SettingField::spektrafilmHdrHeadroomEv, SettingProfile::hdr},
    {"spektrafilm", "FilmExposureEV", SettingField::spektrafilmFilmExposureEv,
        SettingProfile::shared},
    {"spektrafilm", "CouplersEnabled", SettingField::spektrafilmCouplersEnabled,
        SettingProfile::shared},
    {"spektrafilm", "CouplersAmount", SettingField::spektrafilmCouplersAmount, SettingProfile::shared},
    {"spektrafilm", "SameLayerInhibition", SettingField::spektrafilmSameLayerInhibition,
        SettingProfile::shared},
    {"spektrafilm", "InterLayerInhibition", SettingField::spektrafilmInterLayerInhibition,
        SettingProfile::shared},
    {"spektrafilm", "PrintAutoCompensation", SettingField::spektrafilmPrintAutoCompensation,
        SettingProfile::shared},
    {"spektrafilm", "PrintExposure", SettingField::spektrafilmPrintExposure, SettingProfile::shared},
    {"spektrafilm", "PrintYFilterCC", SettingField::spektrafilmPrintYFilterCc, SettingProfile::shared},
    {"spektrafilm", "PrintMFilterCC", SettingField::spektrafilmPrintMFilterCc, SettingProfile::shared},
    {"spektrafilm", "PreflashExposure", SettingField::spektrafilmPreflashExposure,
        SettingProfile::shared},
    {"spektrafilm", "PreflashYFilterCC", SettingField::spektrafilmPreflashYFilterCc,
        SettingProfile::shared},
    {"spektrafilm", "PreflashMFilterCC", SettingField::spektrafilmPreflashMFilterCc,
        SettingProfile::shared},
    {"spektrafilm", "GammaFactor", SettingField::spektrafilmGammaFactor, SettingProfile::shared},
    {"spektrafilm", "GammaFactorFast", SettingField::spektrafilmGammaFactorFast, SettingProfile::shared},
    {"spektrafilm", "GammaFactorSlow", SettingField::spektrafilmGammaFactorSlow, SettingProfile::shared},
    {"spektrafilm", "GammaFactorRed", SettingField::spektrafilmGammaFactorRed, SettingProfile::shared},
    {"spektrafilm", "GammaFactorGreen", SettingField::spektrafilmGammaFactorGreen,
        SettingProfile::shared},
    {"spektrafilm", "GammaFactorBlue", SettingField::spektrafilmGammaFactorBlue, SettingProfile::shared},
    {"spektrafilm", "DeveloperExhaustion", SettingField::spektrafilmDeveloperExhaustion,
        SettingProfile::shared},
    {"spektrafilm", "WhiteCorrection", SettingField::spektrafilmWhiteCorrection,
        SettingProfile::shared},
    {"spektrafilm", "WhiteLevel", SettingField::spektrafilmWhiteLevel, SettingProfile::shared},
    {"spektrafilm", "BlackCorrection", SettingField::spektrafilmBlackCorrection, SettingProfile::shared},
    {"spektrafilm", "BlackLevel", SettingField::spektrafilmBlackLevel, SettingProfile::shared},
    {"spektrafilm", "AutomaticWeatherResponse", SettingField::spektrafilmWeatherResponse,
        SettingProfile::sdr, {}, {}, "SdrToneMapper"},
    {"spektrafilm", "GradeShare", SettingField::spektrafilmGradeShare, SettingProfile::shared},
    {"Sigmoid", "ChannelMode", SettingField::sigmoidChannelMode, SettingProfile::shared},
    {"Sigmoid", "Contrast", SettingField::sigmoidContrast, SettingProfile::shared},
    {"Sigmoid", "Skew", SettingField::sigmoidSkew, SettingProfile::shared},
    {"Sigmoid", "PreserveHue", SettingField::sigmoidPreserveHue, SettingProfile::shared},
    {"Sigmoid", "TargetBlack", SettingField::sigmoidTargetBlack, SettingProfile::shared},
    {"Sigmoid", "RedAttenuation", SettingField::sigmoidRedAttenuation, SettingProfile::shared},
    {"Sigmoid", "GreenAttenuation", SettingField::sigmoidGreenAttenuation, SettingProfile::shared},
    {"Sigmoid", "BlueAttenuation", SettingField::sigmoidBlueAttenuation, SettingProfile::shared},
    {"Sigmoid", "RedRotation", SettingField::sigmoidRedRotation, SettingProfile::shared},
    {"Sigmoid", "GreenRotation", SettingField::sigmoidGreenRotation, SettingProfile::shared},
    {"Sigmoid", "BlueRotation", SettingField::sigmoidBlueRotation, SettingProfile::shared},
    {"Sigmoid", "RecoverPurity", SettingField::sigmoidRecoverPurity, SettingProfile::shared},
    {"Sigmoid", "Look", SettingField::sigmoidLook, SettingProfile::shared},
    {"Sigmoid", "AutomaticWeatherResponse", SettingField::sigmoidWeatherResponse,
        SettingProfile::sdr, {}, {}, "SdrToneMapper"},
#define FO4HDR_SIGMOID_LOOK_KEY(section, look, name, field) \
    {section, name, SettingField::field, SettingProfile::shared, {}, {}, {}, look}
#define FO4HDR_SIGMOID_LOOK_KEYS(section, look) \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "ChannelMode", sigmoidChannelMode), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "Contrast", sigmoidContrast), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "Skew", sigmoidSkew), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "PreserveHue", sigmoidPreserveHue), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "TargetBlack", sigmoidTargetBlack), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RedAttenuation", sigmoidRedAttenuation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "GreenAttenuation", sigmoidGreenAttenuation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "BlueAttenuation", sigmoidBlueAttenuation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RedRotation", sigmoidRedRotation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "GreenRotation", sigmoidGreenRotation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "BlueRotation", sigmoidBlueRotation), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RecoverPurity", sigmoidRecoverPurity)
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidAces100NitLike", SigmoidLook::aces100NitLike),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidNeutralGray", SigmoidLook::neutralGray),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidReinhard", SigmoidLook::reinhard),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidSmooth", SigmoidLook::smooth),
#undef FO4HDR_SIGMOID_LOOK_KEYS
#undef FO4HDR_SIGMOID_LOOK_KEY
    {"flim", "Contrast", SettingField::flimContrast, SettingProfile::shared},
    {"flim", "TargetBlack", SettingField::flimTargetBlack, SettingProfile::shared},
    {"flim", "MidtoneSaturation", SettingField::flimMidtoneSaturation, SettingProfile::shared},
    {"flim", "HdrHeadroomAuto", SettingField::flimHdrHeadroomAuto, SettingProfile::hdr},
    {"flim", "HdrHeadroomEV", SettingField::flimHdrHeadroomEv, SettingProfile::hdr},
    {"flim", "PreExposureEV", SettingField::flimPreExposureEv, SettingProfile::shared},
    {"flim", "PreFormationFilterRed", SettingField::flimPreFormationFilterRed, SettingProfile::shared},
    {"flim", "PreFormationFilterGreen", SettingField::flimPreFormationFilterGreen, SettingProfile::shared},
    {"flim", "PreFormationFilterBlue", SettingField::flimPreFormationFilterBlue, SettingProfile::shared},
    {"flim", "PreFormationFilterStrength", SettingField::flimPreFormationFilterStrength, SettingProfile::shared},
    {"flim", "RedAttenuation", SettingField::flimRedAttenuation, SettingProfile::shared},
    {"flim", "GreenAttenuation", SettingField::flimGreenAttenuation, SettingProfile::shared},
    {"flim", "BlueAttenuation", SettingField::flimBlueAttenuation, SettingProfile::shared},
    {"flim", "RedRotation", SettingField::flimRedRotation, SettingProfile::shared},
    {"flim", "GreenRotation", SettingField::flimGreenRotation, SettingProfile::shared},
    {"flim", "BlueRotation", SettingField::flimBlueRotation, SettingProfile::shared},
    {"flim", "RedMultiplier", SettingField::flimRedMultiplier, SettingProfile::shared},
    {"flim", "GreenMultiplier", SettingField::flimGreenMultiplier, SettingProfile::shared},
    {"flim", "BlueMultiplier", SettingField::flimBlueMultiplier, SettingProfile::shared},
    {"flim", "FilmExposureEV", SettingField::flimFilmExposureEv, SettingProfile::shared},
    {"flim", "FilmDensity", SettingField::flimFilmDensity, SettingProfile::shared},
    {"flim", "PrintExposureEV", SettingField::flimPrintExposureEv, SettingProfile::shared},
    {"flim", "PrintDensity", SettingField::flimPrintDensity, SettingProfile::shared},
    {"flim", "PrintBacklightRed", SettingField::flimPrintBacklightRed, SettingProfile::shared},
    {"flim", "PrintBacklightGreen", SettingField::flimPrintBacklightGreen, SettingProfile::shared},
    {"flim", "PrintBacklightBlue", SettingField::flimPrintBacklightBlue, SettingProfile::shared},
    {"flim", "ToeX", SettingField::flimToeX, SettingProfile::shared},
    {"flim", "ToeY", SettingField::flimToeY, SettingProfile::shared},
    {"flim", "ShoulderX", SettingField::flimShoulderX, SettingProfile::shared},
    {"flim", "ShoulderY", SettingField::flimShoulderY, SettingProfile::shared},
    {"flim", "Log2Minimum", SettingField::flimLog2Minimum, SettingProfile::shared},
    {"flim", "Log2Maximum", SettingField::flimLog2Maximum, SettingProfile::shared},
    {"flim", "PostFormationFilterRed", SettingField::flimPostFormationFilterRed,
        SettingProfile::shared},
    {"flim", "PostFormationFilterGreen", SettingField::flimPostFormationFilterGreen, SettingProfile::shared},
    {"flim", "PostFormationFilterBlue", SettingField::flimPostFormationFilterBlue, SettingProfile::shared},
    {"flim", "PostFormationFilterStrength", SettingField::flimPostFormationFilterStrength, SettingProfile::shared},
    {"flim", "LuminanceWeightRed", SettingField::flimLuminanceWeightRed, SettingProfile::shared},
    {"flim", "LuminanceWeightGreen", SettingField::flimLuminanceWeightGreen, SettingProfile::shared},
    {"flim", "LuminanceWeightBlue", SettingField::flimLuminanceWeightBlue, SettingProfile::shared},
    {"flim", "Look", SettingField::flimLook, SettingProfile::shared},
    {"flim", "AutomaticWeatherResponse", SettingField::flimWeatherResponse, SettingProfile::sdr, {},
        {}, "SdrToneMapper"},
#define FO4HDR_FLIM_LOOK_KEY(section, look, name, field, profile) \
    {section, name, SettingField::field, SettingProfile::profile, {}, {}, {}, {}, look}
#define FO4HDR_FLIM_LOOK_KEYS(section, look) \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Contrast", flimContrast, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "TargetBlack", flimTargetBlack, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "MidtoneSaturation", flimMidtoneSaturation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "HdrHeadroomAuto", flimHdrHeadroomAuto, hdr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "HdrHeadroomEV", flimHdrHeadroomEv, hdr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreExposureEV", flimPreExposureEv, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterRed", flimPreFormationFilterRed, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterGreen", flimPreFormationFilterGreen, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterBlue", flimPreFormationFilterBlue, shared), \
    FO4HDR_FLIM_LOOK_KEY( \
        section, look, "PreFormationFilterStrength", flimPreFormationFilterStrength, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedAttenuation", flimRedAttenuation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenAttenuation", flimGreenAttenuation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueAttenuation", flimBlueAttenuation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedRotation", flimRedRotation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenRotation", flimGreenRotation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueRotation", flimBlueRotation, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedMultiplier", flimRedMultiplier, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenMultiplier", flimGreenMultiplier, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueMultiplier", flimBlueMultiplier, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "FilmExposureEV", flimFilmExposureEv, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "FilmDensity", flimFilmDensity, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintExposureEV", flimPrintExposureEv, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintDensity", flimPrintDensity, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightRed", flimPrintBacklightRed, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightGreen", flimPrintBacklightGreen, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightBlue", flimPrintBacklightBlue, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ToeX", flimToeX, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ToeY", flimToeY, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ShoulderX", flimShoulderX, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ShoulderY", flimShoulderY, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Log2Minimum", flimLog2Minimum, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Log2Maximum", flimLog2Maximum, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterRed", flimPostFormationFilterRed, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterGreen", flimPostFormationFilterGreen, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterBlue", flimPostFormationFilterBlue, shared), \
    FO4HDR_FLIM_LOOK_KEY( \
        section, look, "PostFormationFilterStrength", flimPostFormationFilterStrength, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightRed", flimLuminanceWeightRed, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightGreen", flimLuminanceWeightGreen, shared), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightBlue", flimLuminanceWeightBlue, shared)
    FO4HDR_FLIM_LOOK_KEYS("flimNostalgia", FlimLook::nostalgia),
    FO4HDR_FLIM_LOOK_KEYS("flimSilver", FlimLook::silver),
#undef FO4HDR_FLIM_LOOK_KEYS
#undef FO4HDR_FLIM_LOOK_KEY
#define FO4HDR_BASECURVE_NUMBER(name, member, profile, minimum, maximum) \
    {"Basecurve", name, SettingField::basecurveNumber, SettingProfile::profile, {}, {}, {}, {}, {}, \
        &BasecurveParameters::member, {}, {minimum, maximum}}
    {"Basecurve", "Workflow", SettingField::basecurveWorkflow, SettingProfile::shared},
    {"Basecurve", "CurvePoints", SettingField::basecurveCurve, SettingProfile::shared},
    {"Basecurve", "Look", SettingField::basecurveLook, SettingProfile::shared},
    FO4HDR_BASECURVE_NUMBER("LookIntensity", lookIntensityPercent, shared, 0.0, 100.0),
    FO4HDR_BASECURVE_NUMBER("HighlightGain", highlightGainPercent, shared, -kMaximumBasecurveHighlightGainPercent,
        kMaximumBasecurveHighlightGainPercent),
    FO4HDR_BASECURVE_NUMBER("ShadowCorrection", shadowCorrectionPercent, shared,
        -kMaximumBasecurveShadowCorrectionPercent, kMaximumBasecurveShadowCorrectionPercent),
    FO4HDR_BASECURVE_NUMBER("Contrast", contrastPercent, shared, -kMaximumBasecurveContrastPercent,
        kMaximumBasecurveContrastPercent),
    FO4HDR_BASECURVE_NUMBER("SaturationBoost", saturationBoostPercent, shared,
        -kMaximumBasecurveSaturationBoostPercent, kMaximumBasecurveSaturationBoostPercent),
    FO4HDR_BASECURVE_NUMBER("SaturationBalance", saturationBalancePercent, shared,
        -kMaximumBasecurveSaturationBalancePercent, kMaximumBasecurveSaturationBalancePercent),
    FO4HDR_BASECURVE_NUMBER("HighlightHueSat", highlightHueSatPercent, shared,
        -kMaximumBasecurveHighlightHueSatPercent, kMaximumBasecurveHighlightHueSatPercent),
    FO4HDR_BASECURVE_NUMBER("HighlightRollOff", highlightRollOffPercent, shared, 0.0,
        kMaximumBasecurveHighlightRollOffPercent),
    {"Basecurve", "GamutCompression", SettingField::basecurveNumber, SettingProfile::shared,
        {}, {}, {}, {}, {}, &BasecurveParameters::gamutCompressionPercent, {},
        {0.0, kMaximumBasecurveGamutPercent}},
    FO4HDR_BASECURVE_NUMBER("CyanThreshold", cyanThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("MagentaThreshold", magentaThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("YellowThreshold", yellowThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("CyanLimit", cyanLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("MagentaLimit", magentaLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("YellowLimit", yellowLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    {"Basecurve", "PreserveColor", SettingField::basecurvePreserveColor,
        SettingProfile::shared},
    {"Basecurve", "HdrHeadroomAuto", SettingField::basecurveHdrHeadroomAuto,
        SettingProfile::hdr},
    FO4HDR_BASECURVE_NUMBER("HdrHeadroomEV", hdrHeadroomEv, hdr, kMinimumBasecurveHdrHeadroomEv,
        kMaximumBasecurveHdrHeadroomEv),
    {"Basecurve", "AutomaticWeatherResponse", SettingField::basecurveWeatherResponse, SettingProfile::sdr},
#undef FO4HDR_BASECURVE_NUMBER
#define FO4HDR_DCF_NUMBER(name, member, minimum, maximum) \
    {"3DCF", name, SettingField::dcfNumber, SettingProfile::shared, {}, {}, {}, {}, {}, {}, \
        &DcfParameters::member, {minimum, maximum}}
    {"3DCF", "Look", SettingField::dcfLook, SettingProfile::shared},
    FO4HDR_DCF_NUMBER("LookIntensity", lookIntensityPercent, 0.0, 100.0),
    FO4HDR_DCF_NUMBER("Contrast", contrastPercent, -kMaximumDcfContrastPercent, kMaximumDcfContrastPercent),
    FO4HDR_DCF_NUMBER("CurvePeak", curvePeakPercent, kMinimumDcfCurvePeakPercent, kMaximumDcfCurvePeakPercent),
    FO4HDR_DCF_NUMBER("HighlightRollOff", highlightRollOffPercent, 0.0, 100.0),
    FO4HDR_DCF_NUMBER("ToePower", toePowerPercent, kMinimumDcfCurvePowerPercent, kMaximumDcfCurvePowerPercent),
    FO4HDR_DCF_NUMBER("ShoulderPower", shoulderPowerPercent, kMinimumDcfCurvePowerPercent,
        kMaximumDcfCurvePowerPercent),
    FO4HDR_DCF_NUMBER("ContrastPivot", contrastPivotPercent, -kMaximumDcfContrastPivotPercent,
        kMaximumDcfContrastPivotPercent),
    FO4HDR_DCF_NUMBER("Gamma", gammaPercent, -kMaximumDcfSignedPercent, kMaximumDcfSignedPercent),
    FO4HDR_DCF_NUMBER("DesaturationThreshold", desaturationThresholdPercent, 0.0, 100.0),
    FO4HDR_DCF_NUMBER("HighlightHueRotation", highlightHueRotationPercent, -kMaximumDcfSignedPercent,
        kMaximumDcfSignedPercent),
    FO4HDR_DCF_NUMBER("ChromaticBoost", chromaticBoostPercent, 0.0, 100.0),
    FO4HDR_DCF_NUMBER("Vibrance", vibrancePercent, -kMaximumDcfVibrancePercent, kMaximumDcfVibrancePercent),
    FO4HDR_DCF_NUMBER("GamutKnee", gamutKneePercent, 0.0, 100.0),
    FO4HDR_DCF_NUMBER("GamutSteepness", gamutSteepnessPercent, 0.0, 100.0),
#undef FO4HDR_DCF_NUMBER
    {"3DCF", "PreserveColor", SettingField::dcfPreserveColor, SettingProfile::shared},
    {"3DCF", "AutomaticWeatherResponse", SettingField::dcfWeatherResponse, SettingProfile::sdr},
    {"ColorProcessing", "Method", SettingField::colorProcessingMethod, SettingProfile::shared},
    {"ColorProcessing", "GamutExpansion", SettingField::gamutExpansion, SettingProfile::hdr},
    {"ColorProcessingEVILS", "Amount", SettingField::evilsAmount, SettingProfile::shared},
    {"ColorProcessingLPM", "Amount", SettingField::lpmAmount, SettingProfile::shared},
    {"ColorProcessingLPM", "CrosstalkRed", SettingField::crosstalkRed, SettingProfile::shared},
    {"ColorProcessingLPM", "CrosstalkGreen", SettingField::crosstalkGreen, SettingProfile::shared},
    {"ColorProcessingLPM", "CrosstalkBlue", SettingField::crosstalkBlue, SettingProfile::shared},
    {"ColorProcessingMaxRGB", "Amount", SettingField::maxRgbAmount, SettingProfile::shared},
    {"ColorProcessingMaxRGB", "PathToWhite", SettingField::pathToWhite, SettingProfile::shared},
    {"ColorProcessingMaxRGB", "CrossSaturation", SettingField::crossSaturation,
        SettingProfile::shared},
    {"LocalToneMapping", "Enabled", SettingField::localToneMappingEnabled, SettingProfile::shared},
    {"LocalToneMapping", "ShadowExposure", SettingField::localToneMappingShadowExposure, SettingProfile::shared},
    {"LocalToneMapping", "HighlightExposure", SettingField::localToneMappingHighlightExposure, SettingProfile::shared},
    {"LocalToneMapping", "MiddleGrayOffsetEV", SettingField::localToneMappingMiddleGray, SettingProfile::shared},
    {"LocalToneMapping", "ShadowThreshold", SettingField::localToneMappingShadowThreshold, SettingProfile::shared},
    {"LocalToneMapping", "HighlightThreshold", SettingField::localToneMappingHighlightThreshold, SettingProfile::shared},
    {"LocalToneMapping", "RegionalContrast", SettingField::localToneMappingRegionalContrast, SettingProfile::shared},
    // A launch drops its released predecessor RenderPrecision, so that no level of it turns the switch on.
    {"Precision", "HighPrecision", SettingField::highPrecision, SettingProfile::global},
    {"Precision", "Dithering", SettingField::dithering, SettingProfile::global},
    {"Image", "ColorGradingMethod", SettingField::colorGradingMethod, SettingProfile::hdr},
    {"Image", "ColorGradingCurve", SettingField::colorGradingCurve, SettingProfile::hdr},
    {"Image", "ExposureEV", SettingField::exposureEv, SettingProfile::shared},
    {"Image", "Contrast", SettingField::contrast, SettingProfile::shared},
    {"Image", "ContrastPreserveColor", SettingField::contrastPreserveColor, SettingProfile::shared},
    {"Image", "ShadowContrast", SettingField::shadowContrast, SettingProfile::shared},
    {"Image", "HighlightContrast", SettingField::highlightContrast, SettingProfile::shared},
    {"Image", "ContrastMidpointEV", SettingField::contrastMidpointEv, SettingProfile::shared},
    {"Image", "Blacks", SettingField::blacks, SettingProfile::shared},
    {"Image", "Highlights", SettingField::highlights, SettingProfile::shared},
    {"Image", "Shadows", SettingField::shadows, SettingProfile::shared},
    {"Image", "ToneCurve", SettingField::toneCurve, SettingProfile::shared},
    {"Image", "ToneCurveRed", SettingField::toneCurveRed, SettingProfile::shared},
    {"Image", "ToneCurveGreen", SettingField::toneCurveGreen, SettingProfile::shared},
    {"Image", "ToneCurveBlue", SettingField::toneCurveBlue, SettingProfile::shared},
    {"Image", "ToneCurveSaturation", SettingField::toneCurveSaturation, SettingProfile::shared},
    {"Image", "Saturation", SettingField::saturation, SettingProfile::shared},
    {"Image", "HighlightSaturation", SettingField::highlightSaturation, SettingProfile::shared},
    {"Image", "ShadowSaturation", SettingField::shadowSaturation, SettingProfile::shared},
    {"Image", "LightTemperature", SettingField::lightTemperature, SettingProfile::shared},
    {"Image", "LightTint", SettingField::lightTint, SettingProfile::shared},
    {"Image", "Temperature", SettingField::temperature, SettingProfile::shared},
    {"Image", "Tint", SettingField::tint, SettingProfile::shared},
    {"Image", "SaturationMethod", SettingField::saturationMethod, SettingProfile::shared},
    {"Image", "ColorBoost", SettingField::colorBoost, SettingProfile::shared},
    {"Image", "FilmSaturation", SettingField::filmSaturation, SettingProfile::shared},
    {"Image", "NeonColors", SettingField::neonColors, SettingProfile::shared},
    {"Image", "AutoWhiteBalance", SettingField::autoWhiteBalance, SettingProfile::shared},
    {"Image", "Density", SettingField::density, SettingProfile::shared},
    {"Image", "DensityRange", SettingField::densityRange, SettingProfile::shared},
    {"Image", "DensityPreserveLuminance", SettingField::densityPreserveLuminance,
        SettingProfile::shared},
    {"Image", "SplitToneAmount", SettingField::splitToneAmount, SettingProfile::shared},
    {"Image", "SplitToneShadowHue", SettingField::splitToneShadowHue, SettingProfile::shared},
    {"Image", "SplitToneShadowStrength", SettingField::splitToneShadowStrength,
        SettingProfile::shared},
    {"Image", "SplitToneShadowRangeEV", SettingField::splitToneShadowRange,
        SettingProfile::shared},
    {"Image", "SplitToneShadowBrightnessEV", SettingField::splitToneShadowBrightness,
        SettingProfile::shared},
    {"Image", "SplitToneMidtoneHue", SettingField::splitToneMidtoneHue, SettingProfile::shared},
    {"Image", "SplitToneMidtoneStrength", SettingField::splitToneMidtoneStrength,
        SettingProfile::shared},
    {"Image", "SplitToneMidtoneRangeEV", SettingField::splitToneMidtoneRange,
        SettingProfile::shared},
    {"Image", "SplitToneMidtoneBrightnessEV", SettingField::splitToneMidtoneBrightness,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightHue", SettingField::splitToneHighlightHue,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightStrength", SettingField::splitToneHighlightStrength,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightRangeEV", SettingField::splitToneHighlightRange,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightBrightnessEV", SettingField::splitToneHighlightBrightness,
        SettingProfile::shared},
    {"Image", "SplitToneBalance", SettingField::splitToneBalance, SettingProfile::shared},
    {"Image", "SplitToneSmoothness", SettingField::splitToneSmoothness, SettingProfile::shared},
    {"Image", "SplitTonePreserveLuminance", SettingField::splitTonePreserveLuminance,
        SettingProfile::shared},
    {"Image", "SplitToneColorize", SettingField::splitToneColorize, SettingProfile::shared},
    {"Image", "OffsetRed", SettingField::colorBalanceOffsetRed, SettingProfile::shared},
    {"Image", "OffsetGreen", SettingField::colorBalanceOffsetGreen, SettingProfile::shared},
    {"Image", "OffsetBlue", SettingField::colorBalanceOffsetBlue, SettingProfile::shared},
    {"Image", "PowerRed", SettingField::colorBalancePowerRed, SettingProfile::shared},
    {"Image", "PowerGreen", SettingField::colorBalancePowerGreen, SettingProfile::shared},
    {"Image", "PowerBlue", SettingField::colorBalancePowerBlue, SettingProfile::shared},
    {"Image", "SlopeRed", SettingField::colorBalanceSlopeRed, SettingProfile::shared},
    {"Image", "SlopeGreen", SettingField::colorBalanceSlopeGreen, SettingProfile::shared},
    {"Image", "SlopeBlue", SettingField::colorBalanceSlopeBlue, SettingProfile::shared},
    {"PerHue", "Enabled", SettingField::perHueEnabled, SettingProfile::shared},
    {"PerHue", "Strength", SettingField::perHueStrength, SettingProfile::shared, "Amount"},
    {"PerHue", "HueRange", SettingField::perHueHueRange, SettingProfile::shared},
    {"PerHue", "SaturationMask", SettingField::perHueSaturationMask, SettingProfile::shared},
    {"PerHue", "ValueMask", SettingField::perHueValueMask, SettingProfile::shared},
    {"PerHue", "RedHue", SettingField::perHueRedHue, SettingProfile::shared},
    {"PerHue", "RedSaturation", SettingField::perHueRedSaturation, SettingProfile::shared},
    {"PerHue", "RedBrightness", SettingField::perHueRedBrightness, SettingProfile::shared},
    {"PerHue", "OrangeHue", SettingField::perHueOrangeHue, SettingProfile::shared},
    {"PerHue", "OrangeSaturation", SettingField::perHueOrangeSaturation,
        SettingProfile::shared},
    {"PerHue", "OrangeBrightness", SettingField::perHueOrangeBrightness,
        SettingProfile::shared},
    {"PerHue", "YellowHue", SettingField::perHueYellowHue, SettingProfile::shared},
    {"PerHue", "YellowSaturation", SettingField::perHueYellowSaturation,
        SettingProfile::shared},
    {"PerHue", "YellowBrightness", SettingField::perHueYellowBrightness,
        SettingProfile::shared},
    {"PerHue", "GreenHue", SettingField::perHueGreenHue, SettingProfile::shared},
    {"PerHue", "GreenSaturation", SettingField::perHueGreenSaturation,
        SettingProfile::shared},
    {"PerHue", "GreenBrightness", SettingField::perHueGreenBrightness,
        SettingProfile::shared},
    {"PerHue", "CyanHue", SettingField::perHueCyanHue, SettingProfile::shared},
    {"PerHue", "CyanSaturation", SettingField::perHueCyanSaturation,
        SettingProfile::shared},
    {"PerHue", "CyanBrightness", SettingField::perHueCyanBrightness,
        SettingProfile::shared},
    {"PerHue", "BlueHue", SettingField::perHueBlueHue, SettingProfile::shared},
    {"PerHue", "BlueSaturation", SettingField::perHueBlueSaturation,
        SettingProfile::shared},
    {"PerHue", "BlueBrightness", SettingField::perHueBlueBrightness,
        SettingProfile::shared},
    {"PerHue", "MagentaHue", SettingField::perHueMagentaHue, SettingProfile::shared},
    {"PerHue", "MagentaSaturation", SettingField::perHueMagentaSaturation,
        SettingProfile::shared},
    {"PerHue", "MagentaBrightness", SettingField::perHueMagentaBrightness,
        SettingProfile::shared},
#define FO4HDR_LIGHTING_NUMBER(name, member, minimum, maximum) \
    {"Lighting", name, SettingField::lightingNumber, SettingProfile::shared, {}, {}, {}, {}, {}, {}, {}, \
        {minimum, maximum}, &LightingSettings::member}
    FO4HDR_LIGHTING_NUMBER("LampBrightness", lampBrightnessPercent, 0.0, kMaximumLampBrightnessPercent),
    FO4HDR_LIGHTING_NUMBER("HighlightStrength", highlightStrengthPercent, 0.0, kMaximumHighlightStrengthPercent),
    FO4HDR_LIGHTING_NUMBER("LightContrast", lightContrastPercent, kMinimumLightContrastPercent,
        kMaximumLightContrastPercent),
    FO4HDR_LIGHTING_NUMBER("LightEffectsBrightness", lightEffectsPercent, 0.0, kMaximumLightEffectsPercent),
    FO4HDR_LIGHTING_NUMBER("NeonBrightness", neonBrightnessPercent, 0.0, kMaximumNeonBrightnessPercent),
    FO4HDR_LIGHTING_NUMBER("NeonRoundness", neonRoundnessPercent, 0.0, 100.0),
    {"Lighting", "NeonHideOverlaps", SettingField::neonHidesOverlaps, SettingProfile::shared},
    {"Lighting", "NeonSmoothBends", SettingField::neonSmoothsBends, SettingProfile::shared},
    FO4HDR_LIGHTING_NUMBER("NeonSurfaceLight", neonSurfaceLightPercent, 0.0, 100.0),
    FO4HDR_LIGHTING_NUMBER("CharacterRimLight", rimLightPercent, 0.0, kMaximumRimLightPercent),
    FO4HDR_LIGHTING_NUMBER("CharacterFillLight", fillLightPercent, 0.0, kMaximumFillLightPercent),
    {"Lighting", "CharacterLightFade", SettingField::characterLightFade, SettingProfile::shared},
#undef FO4HDR_LIGHTING_NUMBER
#define FO4HDR_FOG_NUMBER(name, member, minimum, maximum) \
    {"Fog", name, SettingField::fogNumber, SettingProfile::shared, {}, {}, {}, {}, {}, {}, {}, {minimum, maximum}, {}, \
        &FogSettings::member}
    FO4HDR_FOG_NUMBER("Fog", fogPercent, 0.0, kMaximumFogPercent),
    FO4HDR_FOG_NUMBER("NearFog", nearFogPercent, 0.0, kMaximumFogPercent),
    FO4HDR_FOG_NUMBER("GroundFog", groundFogPercent, 0.0, kMaximumFogPercent),
    FO4HDR_FOG_NUMBER("GroundFogHeight", groundFogHeightMeters, kMinimumGroundFogHeightMeters,
        kMaximumGroundFogHeightMeters),
    FO4HDR_FOG_NUMBER("FogOnSky", fogOnSkyPercent, 0.0, 100.0),
    FO4HDR_FOG_NUMBER("FogBrightnessEV", brightnessEv, kMinimumSceneExposureEv, kMaximumSceneExposureEv),
    FO4HDR_FOG_NUMBER("FogSaturation", saturationPercent, kMinimumSaturationPercent, kMaximumSaturationPercent),
    FO4HDR_FOG_NUMBER("FogTemperature", temperature, kMinimumImageAdjustment, kMaximumImageAdjustment),
    FO4HDR_FOG_NUMBER("FogTint", tint, kMinimumImageAdjustment, kMaximumImageAdjustment),
    FO4HDR_FOG_NUMBER("SunGlow", sunGlowPercent, 0.0, kMaximumSunGlowPercent),
    FO4HDR_FOG_NUMBER("Mist", mistPercent, 0.0, kMaximumMistPercent),
    FO4HDR_FOG_NUMBER("GodRays", godRaysPercent, 0.0, kMaximumGodRaysPercent),
#undef FO4HDR_FOG_NUMBER
#define FO4HDR_SKY_NUMBER(name, member, minimum, maximum) \
    {"Sky", name, SettingField::skyNumber, SettingProfile::shared, {}, {}, {}, {}, {}, {}, {}, {minimum, maximum}, {}, \
        {}, &SkySettings::member}
    FO4HDR_SKY_NUMBER("SkyBrightnessEV", brightnessEv, kMinimumSceneExposureEv, kMaximumSceneExposureEv),
    FO4HDR_SKY_NUMBER("SkySaturation", saturationPercent, kMinimumSaturationPercent, kMaximumSaturationPercent),
    FO4HDR_SKY_NUMBER("SkyTemperature", temperature, kMinimumImageAdjustment, kMaximumImageAdjustment),
    FO4HDR_SKY_NUMBER("SkyTint", tint, kMinimumImageAdjustment, kMaximumImageAdjustment),
    FO4HDR_SKY_NUMBER("WaterBrightnessEV", waterBrightnessEv, kMinimumSceneExposureEv, kMaximumSceneExposureEv),
    FO4HDR_SKY_NUMBER("WaterTemperature", waterTemperature, kMinimumImageAdjustment, kMaximumImageAdjustment),
    FO4HDR_SKY_NUMBER("WaterTint", waterTint, kMinimumImageAdjustment, kMaximumImageAdjustment),
#undef FO4HDR_SKY_NUMBER
    {"Effects", "VanillaColorGradingLuminance", SettingField::vanillaColorGradingLuminance,
        SettingProfile::shared, "VanillaColorGradingStrength"},
    {"Effects", "VanillaColorGradingColor", SettingField::vanillaColorGradingColor,
        SettingProfile::shared, "VanillaColorGradingStrength"},
    {"Effects", "FallbackGradeLuminance", SettingField::fallbackGradeLuminance,
        SettingProfile::shared, "VanillaGradeLuminanceStrength"},
    {"Effects", "FallbackGradeColor", SettingField::fallbackGradeColor, SettingProfile::shared,
        "VanillaGradeColorStrength"},
    {"Effects", "AutoExposureDarkPlaces", SettingField::autoExposureDarkPlaces, SettingProfile::shared},
    {"Effects", "AutoExposureBrightPlaces", SettingField::autoExposureBrightPlaces, SettingProfile::shared},
    {"Effects", "AutoExposureSpeed", SettingField::autoExposureSpeed, SettingProfile::shared},
    {"Effects", "SteadyExposure", SettingField::steadyExposure, SettingProfile::shared},
    {"Effects", "BloomStrength", SettingField::bloomStrength, SettingProfile::shared},
    {"Effects", "BloomThreshold", SettingField::bloomThreshold, SettingProfile::shared},
    {"Effects", "BloomSaturation", SettingField::bloomSaturation, SettingProfile::shared},
    {"Effects", "SoftGlow", SettingField::softGlow, SettingProfile::shared},
    {"Effects", "SoftGlowSize", SettingField::softGlowSize, SettingProfile::shared},
    {"Effects", "DistanceBlurStrength", SettingField::distanceBlurStrength, SettingProfile::shared},
    {"Effects", "Halation", SettingField::halation, SettingProfile::shared},
    {"Effects", "HalationAmount", SettingField::halationAmount, SettingProfile::shared},
    {"Effects", "RemoveAntiHalationLayer", SettingField::removeAntiHalationLayer, SettingProfile::shared},
    {"Effects", "FilmGrain", SettingField::filmGrain, SettingProfile::shared},
    {"Effects", "FilmGrainAmount", SettingField::filmGrainAmount, SettingProfile::shared},
    {"Effects", "FilmGrainSize", SettingField::filmGrainSize, SettingProfile::shared},
    {"Effects", "FilmGrainColor", SettingField::filmGrainColor, SettingProfile::shared},
    {"WeatherLutResponse", "Enabled", SettingField::weatherEnabled, SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceBase", SettingField::weatherLuminanceBase,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceGain", SettingField::weatherLuminanceGain,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceMinimum", SettingField::weatherLuminanceMinimum,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceMaximum", SettingField::weatherLuminanceMaximum,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceIntercept", SettingField::weatherLuminanceIntercept,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceSunlight", SettingField::weatherLuminanceSunlight,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceGlare", SettingField::weatherLuminanceGlare,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceAmbient", SettingField::weatherLuminanceAmbient,
        SettingProfile::shared},
    {"WeatherLutResponse", "LuminanceColorChange", SettingField::weatherLuminanceColorChange,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorBase", SettingField::weatherColorBase, SettingProfile::shared},
    {"WeatherLutResponse", "ColorGain", SettingField::weatherColorGain, SettingProfile::shared},
    {"WeatherLutResponse", "ColorMinimum", SettingField::weatherColorMinimum,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorMaximum", SettingField::weatherColorMaximum,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorIntercept", SettingField::weatherColorIntercept,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorSunlight", SettingField::weatherColorSunlight,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorGlare", SettingField::weatherColorGlare, SettingProfile::shared},
    {"WeatherLutResponse", "ColorAmbient", SettingField::weatherColorAmbient,
        SettingProfile::shared},
    {"WeatherLutResponse", "ColorColorChange", SettingField::weatherColorColorChange,
        SettingProfile::shared},
    {"Debug", "TraceRenderPipeline", SettingField::traceRenderPipeline, SettingProfile::global},
    {"Debug", "MeasurePerformance", SettingField::measurePerformance, SettingProfile::global},
    {"Debug", "DeveloperHdr10Reference", SettingField::developerHdr10Reference,
        SettingProfile::global},
    {"Debug", "ForceHdrSwapChainFailure", SettingField::forceHdrSwapChainFailure,
        SettingProfile::global},
};

// SDR profile sections reuse their HDR section's key names.
struct SdrProfileSection { std::string_view sdr; std::string_view base; };
constexpr std::array kSdrProfileSections{
    SdrProfileSection{"SdrOutput", "Output"},
    SdrProfileSection{"SdrGlobalToneMapping", "GlobalToneMapping"},
    SdrProfileSection{"SdrACES2", "ACES2"},
    SdrProfileSection{"SdrAgX", "AgX"},
    SdrProfileSection{"SdrAgXPunchy", "AgXPunchy"},
    SdrProfileSection{"SdrGT7", "GT7"},
    SdrProfileSection{"SdrOpenDRT", "OpenDRT"},
    SdrProfileSection{"SdrOpenDRTArriba", "OpenDRTArriba"},
    SdrProfileSection{"SdrOpenDRTSylvan", "OpenDRTSylvan"},
    SdrProfileSection{"SdrOpenDRTColorful", "OpenDRTColorful"},
    SdrProfileSection{"SdrOpenDRTAery", "OpenDRTAery"},
    SdrProfileSection{"SdrOpenDRTDystopic", "OpenDRTDystopic"},
    SdrProfileSection{"SdrOpenDRTUmbra", "OpenDRTUmbra"},
    SdrProfileSection{"SdrSpektrafilm", "spektrafilm"},
    SdrProfileSection{"SdrSigmoid", "Sigmoid"},
    SdrProfileSection{"SdrSigmoidAces100NitLike", "SigmoidAces100NitLike"},
    SdrProfileSection{"SdrSigmoidNeutralGray", "SigmoidNeutralGray"},
    SdrProfileSection{"SdrSigmoidReinhard", "SigmoidReinhard"},
    SdrProfileSection{"SdrSigmoidSmooth", "SigmoidSmooth"},
    SdrProfileSection{"SdrFlim", "flim"},
    SdrProfileSection{"SdrFlimNostalgia", "flimNostalgia"},
    SdrProfileSection{"SdrFlimSilver", "flimSilver"},
    SdrProfileSection{"SdrBasecurve", "Basecurve"},
    SdrProfileSection{"Sdr3DCF", "3DCF"},
    SdrProfileSection{"SdrColorProcessing", "ColorProcessing"},
    SdrProfileSection{"SdrColorProcessingEVILS", "ColorProcessingEVILS"},
    SdrProfileSection{"SdrColorProcessingLPM", "ColorProcessingLPM"},
    SdrProfileSection{"SdrColorProcessingMaxRGB", "ColorProcessingMaxRGB"},
    SdrProfileSection{"SdrLocalToneMapping", "LocalToneMapping"},
    SdrProfileSection{"SdrImage", "Image"},
    SdrProfileSection{"SdrPerHue", "PerHue"},
    SdrProfileSection{"SdrLighting", "Lighting"},
    SdrProfileSection{"SdrFog", "Fog"},
    SdrProfileSection{"SdrSky", "Sky"},
    SdrProfileSection{"SdrEffects", "Effects"},
    SdrProfileSection{"SdrWeatherLutResponse", "WeatherLutResponse"}};

[[nodiscard]] constexpr std::string_view SdrProfileSectionName(std::string_view base) noexcept
{
    const auto found = std::ranges::find(kSdrProfileSections, base, &SdrProfileSection::base);
    return found == std::end(kSdrProfileSections) ? std::string_view{} : found->sdr;
}

// Sections renamed after a release; a launch still reads the released name.
struct FormerSection { std::string_view current; std::string_view former; };
constexpr std::array kFormerSections{
    FormerSection{"GlobalToneMapping", "ToneMapper"},
    FormerSection{"SdrGlobalToneMapping", "SdrToneMapper"},
    FormerSection{"PerHue", "SelectiveColor"},
    FormerSection{"SdrPerHue", "SdrSelectiveColor"},
    FormerSection{"Basecurve", "BouhonBaseCurve"},
    FormerSection{"SdrBasecurve", "SdrBouhonBaseCurve"}};

[[nodiscard]] constexpr std::string_view FormerSectionName(std::string_view current) noexcept
{
    const auto found = std::ranges::find(kFormerSections, current, &FormerSection::current);
    return found == std::end(kFormerSections) ? std::string_view{} : found->former;
}

[[nodiscard]] constexpr bool HasSdrTwin(SettingProfile profile) noexcept
{
    return profile == SettingProfile::shared || profile == SettingProfile::sdr;
}

static_assert(std::ranges::all_of(kSettingKeys, [](const SettingKey& key) {
    return !HasSdrTwin(key.profile) || !SdrProfileSectionName(key.section).empty();
}));

[[nodiscard]] constexpr bool IsDebugKey(const SettingKey& key) noexcept
{
    return key.section == "Debug";
}

[[nodiscard]] constexpr std::string_view SectionOf(const SettingKey& key, bool sdr) noexcept
{
    return sdr ? SdrProfileSectionName(key.section) : key.section;
}

// The render writes the HDR and switch sections, then the Sdr twins, then [Debug].
enum class RenderPass : std::uint8_t
{
    hdr,
    sdr,
    debug
};

[[nodiscard]] constexpr bool InRenderPass(const SettingKey& key, RenderPass pass) noexcept
{
    switch (pass)
    {
    case RenderPass::hdr: return key.profile != SettingProfile::sdr && !IsDebugKey(key);
    case RenderPass::sdr: return HasSdrTwin(key.profile);
    case RenderPass::debug: return IsDebugKey(key);
    }
    return false;
}

[[nodiscard]] double* WeatherNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::weatherLuminanceBase, &configuration.weatherGradeResponse.luminance.base},
        {SettingField::weatherLuminanceGain, &configuration.weatherGradeResponse.luminance.gain},
        {SettingField::weatherLuminanceMinimum, &configuration.weatherGradeResponse.luminance.minimum},
        {SettingField::weatherLuminanceMaximum, &configuration.weatherGradeResponse.luminance.maximum},
        {SettingField::weatherLuminanceIntercept, &configuration.weatherGradeResponse.luminance.intercept},
        {SettingField::weatherLuminanceSunlight, &configuration.weatherGradeResponse.luminance.coefficients[0]},
        {SettingField::weatherLuminanceGlare, &configuration.weatherGradeResponse.luminance.coefficients[1]},
        {SettingField::weatherLuminanceAmbient, &configuration.weatherGradeResponse.luminance.coefficients[2]},
        {SettingField::weatherLuminanceColorChange, &configuration.weatherGradeResponse.luminance.coefficients[3]},
        {SettingField::weatherColorBase, &configuration.weatherGradeResponse.color.base},
        {SettingField::weatherColorGain, &configuration.weatherGradeResponse.color.gain},
        {SettingField::weatherColorMinimum, &configuration.weatherGradeResponse.color.minimum},
        {SettingField::weatherColorMaximum, &configuration.weatherGradeResponse.color.maximum},
        {SettingField::weatherColorIntercept, &configuration.weatherGradeResponse.color.intercept},
        {SettingField::weatherColorSunlight, &configuration.weatherGradeResponse.color.coefficients[0]},
        {SettingField::weatherColorGlare, &configuration.weatherGradeResponse.color.coefficients[1]},
        {SettingField::weatherColorAmbient, &configuration.weatherGradeResponse.color.coefficients[2]},
        {SettingField::weatherColorColorChange, &configuration.weatherGradeResponse.color.coefficients[3]},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

[[nodiscard]] double* AgxLookNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    auto& punchy = configuration.toneMapperParameters.agxLooks[AgxLookSlot(AgxLook::punchy)];
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::punchyLookIntensity, &punchy.lookIntensity},
        {SettingField::punchyShadowLift, &punchy.shadowLift},
        {SettingField::punchyMiddleGrayEv, &punchy.middleGrayEv},
        {SettingField::punchyContrast, &punchy.contrast},
        {SettingField::punchyHdrPurity, &punchy.hdrPurity},
        {SettingField::punchyHdrShoulderPower, &punchy.hdrShoulderPower},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

struct SpektrafilmField { SettingField key; double SpektrafilmParameters::* value; };
constexpr SpektrafilmField kSpektrafilmFields[]{
    {SettingField::spektrafilmHdrHeadroomEv, &SpektrafilmParameters::hdrHeadroomEv},
    {SettingField::spektrafilmFilmExposureEv, &SpektrafilmParameters::filmExposureEv},
    {SettingField::spektrafilmCouplersAmount, &SpektrafilmParameters::couplersAmount},
    {SettingField::spektrafilmSameLayerInhibition, &SpektrafilmParameters::sameLayerInhibition},
    {SettingField::spektrafilmInterLayerInhibition, &SpektrafilmParameters::interLayerInhibition},
    {SettingField::spektrafilmPrintExposure, &SpektrafilmParameters::printExposure},
    {SettingField::spektrafilmPrintYFilterCc, &SpektrafilmParameters::printYFilterCc},
    {SettingField::spektrafilmPrintMFilterCc, &SpektrafilmParameters::printMFilterCc},
    {SettingField::spektrafilmPreflashExposure, &SpektrafilmParameters::preflashExposure},
    {SettingField::spektrafilmPreflashYFilterCc, &SpektrafilmParameters::preflashYFilterCc},
    {SettingField::spektrafilmPreflashMFilterCc, &SpektrafilmParameters::preflashMFilterCc},
    {SettingField::spektrafilmGammaFactor, &SpektrafilmParameters::gammaFactor},
    {SettingField::spektrafilmGammaFactorFast, &SpektrafilmParameters::gammaFactorFast},
    {SettingField::spektrafilmGammaFactorSlow, &SpektrafilmParameters::gammaFactorSlow},
    {SettingField::spektrafilmGammaFactorRed, &SpektrafilmParameters::gammaFactorRed},
    {SettingField::spektrafilmGammaFactorGreen, &SpektrafilmParameters::gammaFactorGreen},
    {SettingField::spektrafilmGammaFactorBlue, &SpektrafilmParameters::gammaFactorBlue},
    {SettingField::spektrafilmDeveloperExhaustion, &SpektrafilmParameters::developerExhaustion},
    {SettingField::spektrafilmWhiteLevel, &SpektrafilmParameters::whiteLevel},
    {SettingField::spektrafilmBlackLevel, &SpektrafilmParameters::blackLevel},
};

[[nodiscard]] double* SpektrafilmNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    const auto found = std::ranges::find(kSpektrafilmFields, key, &SpektrafilmField::key);
    return found == std::end(kSpektrafilmFields) ? nullptr :
        &(configuration.toneMapperParameters.spektrafilm.*found->value);
}

[[nodiscard]] double* SigmoidFieldTarget(SigmoidParameters& sigmoid, SettingField key) noexcept
{
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::sigmoidContrast, &sigmoid.contrast},
        {SettingField::sigmoidSkew, &sigmoid.skew},
        {SettingField::sigmoidPreserveHue, &sigmoid.preserveHuePercent},
        {SettingField::sigmoidTargetBlack, &sigmoid.targetBlack},
        {SettingField::sigmoidRedAttenuation, &sigmoid.attenuationPercent[0]},
        {SettingField::sigmoidGreenAttenuation, &sigmoid.attenuationPercent[1]},
        {SettingField::sigmoidBlueAttenuation, &sigmoid.attenuationPercent[2]},
        {SettingField::sigmoidRedRotation, &sigmoid.rotationDegrees[0]},
        {SettingField::sigmoidGreenRotation, &sigmoid.rotationDegrees[1]},
        {SettingField::sigmoidBlueRotation, &sigmoid.rotationDegrees[2]},
        {SettingField::sigmoidRecoverPurity, &sigmoid.recoverPurityPercent},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

[[nodiscard]] double* FlimFieldTarget(FlimParameters& flim, SettingField key) noexcept
{
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::flimContrast, &flim.curveContrast},
        {SettingField::flimTargetBlack, &flim.targetBlack},
        {SettingField::flimMidtoneSaturation, &flim.midtoneSaturationPercent},
        {SettingField::flimHdrHeadroomEv, &flim.hdrHeadroomEv},
        {SettingField::flimPreExposureEv, &flim.preExposureEv},
        {SettingField::flimPreFormationFilterRed, &flim.preFormationFilter[0]},
        {SettingField::flimPreFormationFilterGreen, &flim.preFormationFilter[1]},
        {SettingField::flimPreFormationFilterBlue, &flim.preFormationFilter[2]},
        {SettingField::flimPreFormationFilterStrength, &flim.preFormationFilterStrengthPercent},
        {SettingField::flimRedAttenuation, &flim.attenuationPercent[0]},
        {SettingField::flimGreenAttenuation, &flim.attenuationPercent[1]},
        {SettingField::flimBlueAttenuation, &flim.attenuationPercent[2]},
        {SettingField::flimRedRotation, &flim.rotationDegrees[0]},
        {SettingField::flimGreenRotation, &flim.rotationDegrees[1]},
        {SettingField::flimBlueRotation, &flim.rotationDegrees[2]},
        {SettingField::flimRedMultiplier, &flim.multiplier[0]},
        {SettingField::flimGreenMultiplier, &flim.multiplier[1]},
        {SettingField::flimBlueMultiplier, &flim.multiplier[2]},
        {SettingField::flimFilmExposureEv, &flim.filmExposureEv},
        {SettingField::flimFilmDensity, &flim.filmDensity},
        {SettingField::flimPrintExposureEv, &flim.printExposureEv},
        {SettingField::flimPrintDensity, &flim.printDensity},
        {SettingField::flimPrintBacklightRed, &flim.printBacklight[0]},
        {SettingField::flimPrintBacklightGreen, &flim.printBacklight[1]},
        {SettingField::flimPrintBacklightBlue, &flim.printBacklight[2]},
        {SettingField::flimToeX, &flim.toeX},
        {SettingField::flimToeY, &flim.toeY},
        {SettingField::flimShoulderX, &flim.shoulderX},
        {SettingField::flimShoulderY, &flim.shoulderY},
        {SettingField::flimLog2Minimum, &flim.log2Minimum},
        {SettingField::flimLog2Maximum, &flim.log2Maximum},
        {SettingField::flimPostFormationFilterRed, &flim.postFormationFilter[0]},
        {SettingField::flimPostFormationFilterGreen, &flim.postFormationFilter[1]},
        {SettingField::flimPostFormationFilterBlue, &flim.postFormationFilter[2]},
        {SettingField::flimPostFormationFilterStrength, &flim.postFormationFilterStrengthPercent},
        {SettingField::flimLuminanceWeightRed, &flim.luminanceWeights[0]},
        {SettingField::flimLuminanceWeightGreen, &flim.luminanceWeights[1]},
        {SettingField::flimLuminanceWeightBlue, &flim.luminanceWeights[2]},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

struct LocalToneMappingField { SettingField key; double LocalToneMappingSettings::* value; };
constexpr LocalToneMappingField kLocalToneMappingFields[]{
    {SettingField::localToneMappingShadowExposure, &LocalToneMappingSettings::shadowExposureEv},
    {SettingField::localToneMappingHighlightExposure, &LocalToneMappingSettings::highlightExposureEv},
    {SettingField::localToneMappingMiddleGray, &LocalToneMappingSettings::middleGrayEv},
    {SettingField::localToneMappingShadowThreshold, &LocalToneMappingSettings::shadowThresholdEv},
    {SettingField::localToneMappingHighlightThreshold, &LocalToneMappingSettings::highlightThresholdEv},
    {SettingField::localToneMappingRegionalContrast, &LocalToneMappingSettings::regionalContrastPercent},
};

struct ProfileSwitch { SettingField key; bool HdrSettings::* value; };
constexpr ProfileSwitch kProfileSwitches[]{
    {SettingField::steadyExposure, &HdrSettings::steadyExposure},
    {SettingField::contrastPreserveColor, &HdrSettings::contrastPreserveColor},
    {SettingField::densityPreserveLuminance, &HdrSettings::densityPreserveLuminance},
    {SettingField::halation, &HdrSettings::halation},
    {SettingField::removeAntiHalationLayer, &HdrSettings::antiHalationLayerRemoved},
    {SettingField::filmGrain, &HdrSettings::filmGrain},
};

struct ProfileField { SettingField key; double HdrSettings::* value; };
constexpr ProfileField kProfileFields[]{
    {SettingField::autoExposureDarkPlaces, &HdrSettings::autoExposureDarkPlacesPercent},
    {SettingField::autoExposureBrightPlaces, &HdrSettings::autoExposureBrightPlacesPercent},
    {SettingField::autoExposureSpeed, &HdrSettings::autoExposureSpeedPercent},
    {SettingField::spektrafilmGradeShare, &HdrSettings::spektrafilmGradeSharePercent},
    {SettingField::lightTemperature, &HdrSettings::lightTemperatureKelvin},
    {SettingField::lightTint, &HdrSettings::lightTint},
    {SettingField::filmSaturation, &HdrSettings::filmSaturationPercent},
    {SettingField::neonColors, &HdrSettings::neonColorsPercent},
    {SettingField::autoWhiteBalance, &HdrSettings::autoWhiteBalancePercent},
    {SettingField::vanillaColorGradingLuminance, &HdrSettings::vanillaColorGradingLuminancePercent},
    {SettingField::vanillaColorGradingColor, &HdrSettings::vanillaColorGradingColorPercent},
    {SettingField::fallbackGradeLuminance, &HdrSettings::fallbackGradeLuminancePercent},
    {SettingField::fallbackGradeColor, &HdrSettings::fallbackGradeColorPercent},
    {SettingField::bloomStrength, &HdrSettings::bloomStrengthPercent},
    {SettingField::bloomThreshold, &HdrSettings::bloomThresholdPercent},
    {SettingField::bloomSaturation, &HdrSettings::bloomSaturationPercent},
    {SettingField::softGlow, &HdrSettings::softGlowPercent},
    {SettingField::softGlowSize, &HdrSettings::softGlowSizePercent},
    {SettingField::distanceBlurStrength, &HdrSettings::distanceBlurStrengthPercent},
    {SettingField::halationAmount, &HdrSettings::halationAmountPercent},
    {SettingField::filmGrainAmount, &HdrSettings::filmGrainAmountPercent},
    {SettingField::filmGrainSize, &HdrSettings::filmGrainSizePercent},
    {SettingField::filmGrainColor, &HdrSettings::filmGrainColorPercent},
};

struct ColorProcessingField { SettingField key; double ColorProcessingSettings::* value; };
constexpr ColorProcessingField kColorProcessingFields[]{
    {SettingField::evilsAmount, &ColorProcessingSettings::evilsAmountPercent},
    {SettingField::lpmAmount, &ColorProcessingSettings::lpmAmountPercent},
    {SettingField::maxRgbAmount, &ColorProcessingSettings::maxRgbAmountPercent},
    {SettingField::pathToWhite, &ColorProcessingSettings::pathToWhitePercent},
    {SettingField::crossSaturation, &ColorProcessingSettings::crossSaturation},
    {SettingField::crosstalkRed, &ColorProcessingSettings::crosstalkRed},
    {SettingField::crosstalkGreen, &ColorProcessingSettings::crosstalkGreen},
    {SettingField::crosstalkBlue, &ColorProcessingSettings::crosstalkBlue},
    {SettingField::gamutExpansion, &ColorProcessingSettings::gamutExpansionPercent},
};

struct SplitToneField { SettingField key; std::size_t tint; double SplitToneTintSettings::* value; };
constexpr SplitToneField kSplitToneFields[]{
    {SettingField::splitToneShadowHue, 0, &SplitToneTintSettings::hueDegrees},
    {SettingField::splitToneShadowStrength, 0, &SplitToneTintSettings::strengthPercent},
    {SettingField::splitToneShadowRange, 0, &SplitToneTintSettings::rangeEv},
    {SettingField::splitToneShadowBrightness, 0, &SplitToneTintSettings::brightnessEv},
    {SettingField::splitToneMidtoneHue, 1, &SplitToneTintSettings::hueDegrees},
    {SettingField::splitToneMidtoneStrength, 1, &SplitToneTintSettings::strengthPercent},
    {SettingField::splitToneMidtoneRange, 1, &SplitToneTintSettings::rangeEv},
    {SettingField::splitToneMidtoneBrightness, 1, &SplitToneTintSettings::brightnessEv},
    {SettingField::splitToneHighlightHue, 2, &SplitToneTintSettings::hueDegrees},
    {SettingField::splitToneHighlightStrength, 2, &SplitToneTintSettings::strengthPercent},
    {SettingField::splitToneHighlightRange, 2, &SplitToneTintSettings::rangeEv},
    {SettingField::splitToneHighlightBrightness, 2, &SplitToneTintSettings::brightnessEv},
};

// The Colors and Split Tone pages' sliders, Local Tone Mapping's and Color Processing's, and the
// [Effects] section's.
[[nodiscard]] double* ColorNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    auto& split = configuration.splitTone;
    auto& [red, green, blue] = configuration.colorBalance;
    struct Target { SettingField key; double* value; };
    const auto handling = std::ranges::find(kColorProcessingFields, key, &ColorProcessingField::key);
    if (handling != std::end(kColorProcessingFields)) return &(configuration.colorProcessing.*handling->value);
    const auto local = std::ranges::find(kLocalToneMappingFields, key, &LocalToneMappingField::key);
    if (local != std::end(kLocalToneMappingFields)) return &(configuration.localToneMapping.*local->value);
    const auto profile = std::ranges::find(kProfileFields, key, &ProfileField::key);
    if (profile != std::end(kProfileFields)) return &(configuration.*profile->value);
    const auto tint = std::ranges::find(kSplitToneFields, key, &SplitToneField::key);
    if (tint != std::end(kSplitToneFields)) return &(split.tints[tint->tint].*tint->value);
    const Target targets[]{
        {SettingField::saturation, &configuration.saturationPercent},
        {SettingField::highlightSaturation, &configuration.highlightSaturationPercent},
        {SettingField::shadowSaturation, &configuration.shadowSaturationPercent},
        {SettingField::colorBoost, &configuration.colorBoostPercent},
        {SettingField::density, &configuration.densityPercent},
        {SettingField::densityRange, &configuration.densityRange},
        {SettingField::splitToneAmount, &split.amountPercent},
        {SettingField::splitToneBalance, &split.balance},
        {SettingField::splitToneSmoothness, &split.smoothnessPercent},
        {SettingField::toneCurveSaturation, &configuration.toneCurve.saturationPercent},
        {SettingField::colorBalanceOffsetRed, &red.offset},
        {SettingField::colorBalanceOffsetGreen, &green.offset},
        {SettingField::colorBalanceOffsetBlue, &blue.offset},
        {SettingField::colorBalancePowerRed, &red.power},
        {SettingField::colorBalancePowerGreen, &green.power},
        {SettingField::colorBalancePowerBlue, &blue.power},
        {SettingField::colorBalanceSlopeRed, &red.slope},
        {SettingField::colorBalanceSlopeGreen, &green.slope},
        {SettingField::colorBalanceSlopeBlue, &blue.slope},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

// Creative controls shared by the HDR settings and the SDR profile.
[[nodiscard]] double* ProfileNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    if (auto* weather = WeatherNumericTarget(configuration, key)) return weather;
    if (auto* look = AgxLookNumericTarget(configuration, key)) return look;
    if (auto* film = SpektrafilmNumericTarget(configuration, key)) return film;
    if (auto* curve = SigmoidFieldTarget(configuration.toneMapperParameters.sigmoid, key)) return curve;
    if (auto* flim = FlimFieldTarget(configuration.toneMapperParameters.flim, key)) return flim;
    if (auto* color = ColorNumericTarget(configuration, key)) return color;
    auto& regions = configuration.perHue.regions;
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::pipBoyBrightness, &configuration.pipBoyBrightnessPercent},
        {SettingField::exposureEv, &configuration.exposureEv},
        {SettingField::contrast, &configuration.contrast},
        {SettingField::shadowContrast, &configuration.shadowContrast},
        {SettingField::highlightContrast, &configuration.highlightContrast},
        {SettingField::contrastMidpointEv, &configuration.contrastMidpointEv},
        {SettingField::blacks, &configuration.blacks},
        {SettingField::highlights, &configuration.highlights},
        {SettingField::shadows, &configuration.shadows},
        {SettingField::temperature, &configuration.temperature},
        {SettingField::tint, &configuration.tint},
        {SettingField::perHueStrength, &configuration.perHue.strengthPercent},
        {SettingField::perHueHueRange, &configuration.perHue.hueRangePercent},
        {SettingField::perHueSaturationMask, &configuration.perHue.saturationMask},
        {SettingField::perHueValueMask, &configuration.perHue.valueMask},
        {SettingField::perHueRedHue, &regions[0].hueDegrees},
        {SettingField::perHueRedSaturation, &regions[0].saturationPercent},
        {SettingField::perHueRedBrightness, &regions[0].brightness},
        {SettingField::perHueOrangeHue, &regions[1].hueDegrees},
        {SettingField::perHueOrangeSaturation, &regions[1].saturationPercent},
        {SettingField::perHueOrangeBrightness, &regions[1].brightness},
        {SettingField::perHueYellowHue, &regions[2].hueDegrees},
        {SettingField::perHueYellowSaturation, &regions[2].saturationPercent},
        {SettingField::perHueYellowBrightness, &regions[2].brightness},
        {SettingField::perHueGreenHue, &regions[3].hueDegrees},
        {SettingField::perHueGreenSaturation, &regions[3].saturationPercent},
        {SettingField::perHueGreenBrightness, &regions[3].brightness},
        {SettingField::perHueCyanHue, &regions[4].hueDegrees},
        {SettingField::perHueCyanSaturation, &regions[4].saturationPercent},
        {SettingField::perHueCyanBrightness, &regions[4].brightness},
        {SettingField::perHueBlueHue, &regions[5].hueDegrees},
        {SettingField::perHueBlueSaturation, &regions[5].saturationPercent},
        {SettingField::perHueBlueBrightness, &regions[5].brightness},
        {SettingField::perHueMagentaHue, &regions[6].hueDegrees},
        {SettingField::perHueMagentaSaturation, &regions[6].saturationPercent},
        {SettingField::perHueMagentaBrightness, &regions[6].brightness},
        {SettingField::acesLookIntensity, &configuration.toneMapperParameters.acesLookIntensity},
        {SettingField::acesShadowLift, &configuration.toneMapperParameters.acesShadowLift},
        {SettingField::agxMiddleGrayEv, &configuration.toneMapperParameters.agxMiddleGrayEv},
        {SettingField::agxContrast, &configuration.toneMapperParameters.agxContrast},
        {SettingField::agxHdrPurity, &configuration.toneMapperParameters.agxHdrPurity},
        {SettingField::agxHdrShoulderPower, &configuration.toneMapperParameters.agxHdrShoulderPower},
        {SettingField::gt7ToeStrength, &configuration.toneMapperParameters.gt7ToeStrength},
        {SettingField::gt7ShoulderStart, &configuration.toneMapperParameters.gt7ShoulderStart},
        {SettingField::gt7ColorBlend, &configuration.toneMapperParameters.gt7ColorBlend},
        {SettingField::gt7ShoulderHardness, &configuration.toneMapperParameters.gt7ShoulderHardness},
        {SettingField::gt7ToeEnd, &configuration.toneMapperParameters.gt7ToeEnd},
        {SettingField::gt7FadeStart, &configuration.toneMapperParameters.gt7FadeStart},
        {SettingField::gt7FadeEnd, &configuration.toneMapperParameters.gt7FadeEnd},
        {SettingField::openDrtMiddleGrayNits, &configuration.toneMapperParameters.openDrtMiddleGrayNits},
        {SettingField::openDrtContrast, &configuration.toneMapperParameters.openDrtContrast},
        {SettingField::openDrtShadowToe, &configuration.toneMapperParameters.openDrtShadowToe},
        {SettingField::openDrtHdrPurity, &configuration.toneMapperParameters.openDrtHdrPurity},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

[[nodiscard]] double* NumericTarget(PluginConfiguration& configuration, SettingField key) noexcept
{
    if (auto* profile = ProfileNumericTarget(configuration, key)) return profile;
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::displayPeakNits, &configuration.displayPeakNits},
        {SettingField::uiPaperWhiteNits, &configuration.uiPaperWhiteNits},
        {SettingField::videoWhiteNits, &configuration.videoWhiteNits},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

struct ConfigurationRange { SettingField key; std::array<double, 2> range; };
constexpr ConfigurationRange kConfigurationRanges[]{
    {SettingField::weatherLuminanceBase, {0.0, 100.0}},
    {SettingField::weatherLuminanceGain, {0.0, kMaximumWeatherGradeGain}},
    {SettingField::weatherLuminanceMinimum, {0.0, 100.0}},
    {SettingField::weatherLuminanceMaximum, {0.0, 100.0}},
    {SettingField::weatherLuminanceIntercept, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherLuminanceSunlight, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherLuminanceGlare, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherLuminanceAmbient, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherLuminanceColorChange, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherColorBase, {0.0, 100.0}},
    {SettingField::weatherColorGain, {0.0, kMaximumWeatherGradeGain}},
    {SettingField::weatherColorMinimum, {0.0, 100.0}},
    {SettingField::weatherColorMaximum, {0.0, 100.0}},
    {SettingField::weatherColorIntercept, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherColorSunlight, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherColorGlare, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherColorAmbient, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},
    {SettingField::weatherColorColorChange, {-kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient}},

    {SettingField::displayPeakNits, {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits}},
    {SettingField::uiPaperWhiteNits, {kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits}},
    {SettingField::videoWhiteNits, {kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits}},
    {SettingField::pipBoyBrightness, {kMinimumPipBoyBrightnessPercent, kMaximumPipBoyBrightnessPercent}},
    {SettingField::exposureEv, {kMinimumSceneExposureEv, kMaximumSceneExposureEv}},
    {SettingField::autoExposureDarkPlaces, {0.0, kMaximumAutoExposurePlacesPercent}},
    {SettingField::autoExposureBrightPlaces, {0.0, kMaximumAutoExposurePlacesPercent}},
    {SettingField::autoExposureSpeed, {kMinimumAutoExposureSpeedPercent, kMaximumAutoExposureSpeedPercent}},
    {SettingField::shadowContrast, {kMinimumRangeContrast, kMaximumRangeContrast}},
    {SettingField::highlightContrast, {kMinimumRangeContrast, kMaximumRangeContrast}},
    {SettingField::contrastMidpointEv, {kMinimumContrastMidpointEv, kMaximumContrastMidpointEv}},
    {SettingField::acesLookIntensity, {kMinimumAcesLookIntensity, kMaximumAcesLookIntensity}},
    {SettingField::acesShadowLift, {kMinimumAcesShadowLift, kMaximumAcesShadowLift}},
    {SettingField::agxMiddleGrayEv, {kMinimumAgxMiddleGrayEv, kMaximumAgxMiddleGrayEv}},
    {SettingField::agxContrast, {kMinimumAgxContrast, kMaximumAgxContrast}},
    {SettingField::agxHdrPurity, {kMinimumAgxHdrPurity, kMaximumAgxHdrPurity}},
    {SettingField::agxHdrShoulderPower, {kMinimumAgxHdrShoulderPower, kMaximumAgxHdrShoulderPower}},
    {SettingField::punchyLookIntensity, {kMinimumAgxLookIntensity, kMaximumAgxLookIntensity}},
    {SettingField::punchyShadowLift, {kMinimumAgxShadowLift, kMaximumAgxShadowLift}},
    {SettingField::punchyMiddleGrayEv, {kMinimumAgxMiddleGrayEv, kMaximumAgxMiddleGrayEv}},
    {SettingField::punchyContrast, {kMinimumAgxContrast, kMaximumAgxContrast}},
    {SettingField::punchyHdrPurity, {kMinimumAgxHdrPurity, kMaximumAgxHdrPurity}},
    {SettingField::punchyHdrShoulderPower, {kMinimumAgxHdrShoulderPower, kMaximumAgxHdrShoulderPower}},
    {SettingField::gt7ToeStrength, {kMinimumGt7ToeStrength, kMaximumGt7ToeStrength}},
    {SettingField::gt7ShoulderStart, {kMinimumGt7ShoulderStart, kMaximumGt7ShoulderStart}},
    {SettingField::gt7ColorBlend, {kMinimumGt7ColorBlend, kMaximumGt7ColorBlend}},
    {SettingField::gt7ShoulderHardness, {kMinimumGt7ShoulderHardness, kMaximumGt7ShoulderHardness}},
    {SettingField::gt7ToeEnd, {kMinimumGt7ToeEnd, kMaximumGt7ToeEnd}},
    {SettingField::gt7FadeStart, {kMinimumGt7Fade, kMaximumGt7Fade}},
    {SettingField::gt7FadeEnd, {kMinimumGt7Fade, kMaximumGt7Fade}},
    {SettingField::openDrtMiddleGrayNits, {kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits}},
    {SettingField::openDrtContrast, {kMinimumOpenDrtContrast, kMaximumOpenDrtContrast}},
    {SettingField::openDrtShadowToe, {kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe}},
    {SettingField::openDrtHdrPurity, {kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity}},
    {SettingField::openDrtLookIntensity, {kMinimumOpenDrtLookIntensity, kMaximumOpenDrtLookIntensity}},
    {SettingField::spektrafilmHdrHeadroomEv, {kMinimumSpektrafilmHdrHeadroomEv, kMaximumSpektrafilmHdrHeadroomEv}},
    {SettingField::spektrafilmFilmExposureEv, {-kMaximumSpektrafilmFilmExposureEv, kMaximumSpektrafilmFilmExposureEv}},
    {SettingField::spektrafilmCouplersAmount, {0.0, kMaximumSpektrafilmCouplersAmount}},
    {SettingField::spektrafilmSameLayerInhibition, {0.0, kMaximumSpektrafilmSameLayerInhibition}},
    {SettingField::spektrafilmInterLayerInhibition, {0.0, kMaximumSpektrafilmInterLayerInhibition}},
    {SettingField::spektrafilmPrintExposure, {kMinimumSpektrafilmPrintExposure, kMaximumSpektrafilmPrintExposure}},
    {SettingField::spektrafilmPrintYFilterCc, {-kMaximumSpektrafilmPrintFilterCc, kMaximumSpektrafilmPrintFilterCc}},
    {SettingField::spektrafilmPrintMFilterCc, {-kMaximumSpektrafilmPrintFilterCc, kMaximumSpektrafilmPrintFilterCc}},
    {SettingField::spektrafilmPreflashExposure, {0.0, kMaximumSpektrafilmPreflashExposure}},
    {SettingField::spektrafilmPreflashYFilterCc, {-kMaximumSpektrafilmPreflashFilterCc, kMaximumSpektrafilmPreflashFilterCc}},
    {SettingField::spektrafilmPreflashMFilterCc, {-kMaximumSpektrafilmPreflashFilterCc, kMaximumSpektrafilmPreflashFilterCc}},
    {SettingField::spektrafilmGammaFactor, {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmGammaFactor}},
    {SettingField::spektrafilmGammaFactorFast,
        {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmFastAndChannelGammaFactor}},
    {SettingField::spektrafilmGammaFactorSlow, {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmGammaFactor}},
    {SettingField::spektrafilmGammaFactorRed,
        {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmFastAndChannelGammaFactor}},
    {SettingField::spektrafilmGammaFactorGreen,
        {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmFastAndChannelGammaFactor}},
    {SettingField::spektrafilmGammaFactorBlue,
        {kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmFastAndChannelGammaFactor}},
    {SettingField::spektrafilmDeveloperExhaustion, {0.0, kMaximumSpektrafilmDeveloperExhaustion}},
    {SettingField::sigmoidContrast, {kMinimumSigmoidContrast, kMaximumSigmoidContrast}},
    {SettingField::sigmoidSkew, {-kMaximumSigmoidSkew, kMaximumSigmoidSkew}},
    {SettingField::sigmoidPreserveHue, {0.0, kMaximumSigmoidPreserveHuePercent}},
    {SettingField::sigmoidTargetBlack, {0.0, kMaximumSigmoidTargetBlack}},
    {SettingField::sigmoidRedAttenuation, {0.0, kMaximumSigmoidAttenuationPercent}},
    {SettingField::sigmoidGreenAttenuation, {0.0, kMaximumSigmoidAttenuationPercent}},
    {SettingField::sigmoidBlueAttenuation, {0.0, kMaximumSigmoidAttenuationPercent}},
    {SettingField::sigmoidRedRotation, {-kMaximumSigmoidRotationDegrees, kMaximumSigmoidRotationDegrees}},
    {SettingField::sigmoidGreenRotation, {-kMaximumSigmoidRotationDegrees, kMaximumSigmoidRotationDegrees}},
    {SettingField::sigmoidBlueRotation, {-kMaximumSigmoidRotationDegrees, kMaximumSigmoidRotationDegrees}},
    {SettingField::sigmoidRecoverPurity, {0.0, kMaximumSigmoidRecoverPurityPercent}},
    {SettingField::flimContrast, {kMinimumFlimCurveContrast, kMaximumFlimCurveContrast}},
    {SettingField::flimTargetBlack, {0.0, kMaximumFlimTargetBlack}},
    {SettingField::flimMidtoneSaturation, {0.0, kMaximumFlimMidtoneSaturationPercent}},
    {SettingField::flimHdrHeadroomEv, {kMinimumFlimHdrHeadroomEv, kMaximumFlimHdrHeadroomEv}},
    {SettingField::flimPreExposureEv, {0.0, kMaximumFlimPreExposureEv}},
    {SettingField::flimPreFormationFilterRed, {0.0, 1.0}},
    {SettingField::flimPreFormationFilterGreen, {0.0, 1.0}},
    {SettingField::flimPreFormationFilterBlue, {0.0, 1.0}},
    {SettingField::flimPreFormationFilterStrength, {0.0, kMaximumFlimFilterStrengthPercent}},
    {SettingField::flimRedAttenuation, {0.0, kMaximumFlimAttenuationPercent}},
    {SettingField::flimGreenAttenuation, {0.0, kMaximumFlimAttenuationPercent}},
    {SettingField::flimBlueAttenuation, {0.0, kMaximumFlimAttenuationPercent}},
    {SettingField::flimRedRotation, {-kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees}},
    {SettingField::flimGreenRotation, {-kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees}},
    {SettingField::flimBlueRotation, {-kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees}},
    {SettingField::flimRedMultiplier, {kMinimumFlimMultiplier, kMaximumFlimMultiplier}},
    {SettingField::flimGreenMultiplier, {kMinimumFlimMultiplier, kMaximumFlimMultiplier}},
    {SettingField::flimBlueMultiplier, {kMinimumFlimMultiplier, kMaximumFlimMultiplier}},
    {SettingField::flimFilmExposureEv, {kMinimumFlimFilmExposureEv, kMaximumFlimFilmExposureEv}},
    {SettingField::flimFilmDensity, {kMinimumFlimFilmDensity, kMaximumFlimFilmDensity}},
    {SettingField::flimPrintExposureEv, {kMinimumFlimPrintExposureEv, kMaximumFlimPrintExposureEv}},
    {SettingField::flimPrintDensity, {kMinimumFlimPrintDensity, kMaximumFlimPrintDensity}},
    {SettingField::flimPrintBacklightRed, {kMinimumFlimBacklight, kMaximumFlimBacklight}},
    {SettingField::flimPrintBacklightGreen, {kMinimumFlimBacklight, kMaximumFlimBacklight}},
    {SettingField::flimPrintBacklightBlue, {kMinimumFlimBacklight, kMaximumFlimBacklight}},
    {SettingField::flimToeX, {kMinimumFlimToeX, kMaximumFlimToeX}},
    {SettingField::flimToeY, {kMinimumFlimToeY, kMaximumFlimToeY}},
    {SettingField::flimShoulderX, {kMinimumFlimShoulderX, kMaximumFlimShoulderX}},
    {SettingField::flimShoulderY, {kMinimumFlimShoulderY, kMaximumFlimShoulderY}},
    {SettingField::flimLog2Minimum, {kMinimumFlimLog2Minimum, kMaximumFlimLog2Minimum}},
    {SettingField::flimLog2Maximum, {kMinimumFlimLog2Maximum, kMaximumFlimLog2Maximum}},
    {SettingField::flimPostFormationFilterRed, {0.0, 1.0}},
    {SettingField::flimPostFormationFilterGreen, {0.0, 1.0}},
    {SettingField::flimPostFormationFilterBlue, {0.0, 1.0}},
    {SettingField::flimPostFormationFilterStrength, {0.0, kMaximumFlimFilterStrengthPercent}},
    {SettingField::flimLuminanceWeightRed, {kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight}},
    {SettingField::flimLuminanceWeightGreen, {kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight}},
    {SettingField::flimLuminanceWeightBlue, {kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight}},
    {SettingField::spektrafilmWhiteLevel, {kMinimumSpektrafilmWhiteLevel, kMaximumSpektrafilmWhiteLevel}},
    {SettingField::spektrafilmBlackLevel, {0.0, kMaximumSpektrafilmBlackLevel}},
    {SettingField::perHueStrength, {kMinimumPerHueStrengthPercent, kMaximumPerHueStrengthPercent}},
    {SettingField::perHueHueRange, {kMinimumPerHueHueRangePercent, kMaximumPerHueHueRangePercent}},
    {SettingField::perHueSaturationMask, {kMinimumPerHueMask, kMaximumPerHueMask}},
    {SettingField::perHueValueMask, {kMinimumPerHueMask, kMaximumPerHueMask}},
    {SettingField::perHueRedHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueOrangeHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueYellowHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueGreenHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueCyanHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueBlueHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueMagentaHue, {kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees}},
    {SettingField::perHueRedSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueOrangeSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueYellowSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueGreenSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueCyanSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueBlueSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueMagentaSaturation, {kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent}},
    {SettingField::perHueRedBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueOrangeBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueYellowBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueGreenBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueCyanBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueBlueBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::perHueMagentaBrightness, {kMinimumPerHueBrightness, kMaximumPerHueBrightness}},
    {SettingField::lightTemperature, {kMinimumLightTemperatureKelvin, kMaximumLightTemperatureKelvin}},
    {SettingField::saturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::highlightSaturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::shadowSaturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::colorBoost, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::filmSaturation, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::neonColors, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::autoWhiteBalance, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::density, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneShadowHue, {0.0, kMaximumHueDegrees}},
    {SettingField::splitToneShadowStrength, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneShadowRange, {kMinimumSplitToneRangeEv, kMaximumSplitToneRangeEv}},
    {SettingField::splitToneShadowBrightness, {-kMaximumSplitToneBrightnessEv, kMaximumSplitToneBrightnessEv}},
    {SettingField::splitToneMidtoneHue, {0.0, kMaximumHueDegrees}},
    {SettingField::splitToneMidtoneStrength, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneMidtoneRange, {kMinimumSplitToneRangeEv, kMaximumSplitToneRangeEv}},
    {SettingField::splitToneMidtoneBrightness, {-kMaximumSplitToneBrightnessEv, kMaximumSplitToneBrightnessEv}},
    {SettingField::splitToneHighlightHue, {0.0, kMaximumHueDegrees}},
    {SettingField::splitToneHighlightStrength, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneHighlightRange, {kMinimumSplitToneRangeEv, kMaximumSplitToneRangeEv}},
    {SettingField::splitToneHighlightBrightness, {-kMaximumSplitToneBrightnessEv, kMaximumSplitToneBrightnessEv}},
    {SettingField::splitToneSmoothness, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::colorBalanceOffsetRed, {kMinimumColorBalanceOffset, kMaximumColorBalanceOffset}},
    {SettingField::colorBalanceOffsetGreen, {kMinimumColorBalanceOffset, kMaximumColorBalanceOffset}},
    {SettingField::colorBalanceOffsetBlue, {kMinimumColorBalanceOffset, kMaximumColorBalanceOffset}},
    {SettingField::colorBalancePowerRed, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::colorBalancePowerGreen, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::colorBalancePowerBlue, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::colorBalanceSlopeRed, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::colorBalanceSlopeGreen, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::colorBalanceSlopeBlue, {kMinimumColorBalanceScale, kMaximumColorBalanceScale}},
    {SettingField::vanillaColorGradingLuminance, {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent}},
    {SettingField::vanillaColorGradingColor, {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent}},
    {SettingField::fallbackGradeLuminance, {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent}},
    {SettingField::fallbackGradeColor, {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent}},
    {SettingField::spektrafilmGradeShare, {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent}},
    {SettingField::bloomStrength, {kMinimumBloomStrengthPercent, kMaximumBloomStrengthPercent}},
    {SettingField::bloomThreshold, {0.0, kMaximumBloomThresholdPercent}},
    {SettingField::bloomSaturation, {0.0, kMaximumBloomSaturationPercent}},
    {SettingField::softGlow, {0.0, 100.0}},
    {SettingField::softGlowSize, {kMinimumSoftGlowSizePercent, kMaximumSoftGlowSizePercent}},
    {SettingField::distanceBlurStrength, {kMinimumDistanceBlurStrengthPercent, kMaximumDistanceBlurStrengthPercent}},
    {SettingField::halationAmount, {0.0, kMaximumHalationAmountPercent}},
    {SettingField::filmGrainAmount, {0.0, kMaximumFilmGrainAmountPercent}},
    {SettingField::filmGrainSize, {kMinimumFilmGrainSizePercent, kMaximumFilmGrainSizePercent}},
    {SettingField::filmGrainColor, {0.0, kMaximumFilmGrainColorPercent}},
    {SettingField::localToneMappingShadowExposure, {0.0, kMaximumLocalToneMappingShadowExposureEv}},
    {SettingField::localToneMappingHighlightExposure, {0.0, kMaximumLocalToneMappingHighlightExposureEv}},
    {SettingField::localToneMappingMiddleGray, {kMinimumLocalToneMappingMiddleGrayEv, kMaximumLocalToneMappingMiddleGrayEv}},
    {SettingField::localToneMappingShadowThreshold, {0.0, kMaximumLocalToneMappingThresholdEv}},
    {SettingField::localToneMappingHighlightThreshold, {0.0, kMaximumLocalToneMappingThresholdEv}},
    {SettingField::localToneMappingRegionalContrast, {0.0, 100.0}},
    {SettingField::evilsAmount, {0.0, 100.0}},
    {SettingField::lpmAmount, {0.0, 100.0}},
    {SettingField::maxRgbAmount, {0.0, 100.0}},
    {SettingField::pathToWhite, {0.0, 100.0}},
    {SettingField::crossSaturation, {kMinimumCrossSaturation, kMaximumCrossSaturation}},
    {SettingField::crosstalkRed, {kMinimumLpmCrosstalk, 1.0}},
    {SettingField::crosstalkGreen, {kMinimumLpmCrosstalk, 1.0}},
    {SettingField::crosstalkBlue, {kMinimumLpmCrosstalk, 1.0}},
    {SettingField::gamutExpansion, {0.0, 100.0}},
    {SettingField::toneCurveSaturation, {0.0, 100.0}},
};

[[nodiscard]] constexpr std::array<double, 2> NumericRange(SettingField key) noexcept
{
    const auto found = std::ranges::find(kConfigurationRanges, key, &ConfigurationRange::key);
    return found == std::end(kConfigurationRanges) ?
        std::array{kMinimumImageAdjustment, kMaximumImageAdjustment} : found->range;
}

// A key's own range, else its field's, with SDR's limits of AgX Middle Gray, GT7 Shoulder
// Start and Pip-Boy Brightness.
[[nodiscard]] constexpr std::array<double, 2> KeyNumericRange(const SettingKey& key, bool sdr) noexcept
{
    if (key.range[0] < key.range[1]) return key.range;
    constexpr std::array middleGray{SettingField::agxMiddleGrayEv, SettingField::punchyMiddleGrayEv};
    if (sdr && std::ranges::find(middleGray, key.field) != middleGray.end())
        return {kMinimumAgxMiddleGrayEv, kMaximumSdrAgxMiddleGrayEv};
    if (sdr && key.field == SettingField::gt7ShoulderStart)
        return {kMinimumSdrGt7ShoulderStart, kMaximumGt7ShoulderStart};
    if (sdr && key.field == SettingField::pipBoyBrightness)
        return {kMinimumPipBoyBrightnessPercent, kMaximumSdrPipBoyBrightnessPercent};
    return NumericRange(key.field);
}

// The switches both profiles hold.
bool* ProfileBooleanTarget(HdrSettings& profile, SettingField key) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    auto& film = profile.toneMapperParameters.spektrafilm;
    struct Target { SettingField key; bool* value; };
    const auto own = std::ranges::find(kProfileSwitches, key, &ProfileSwitch::key);
    if (own != std::end(kProfileSwitches)) return &(profile.*own->value);
    const Target targets[]{
        {SettingField::weatherEnabled, &profile.weatherGradeResponse.enabled},
        {SettingField::perHueEnabled, &profile.perHue.enabled},
        {SettingField::splitTonePreserveLuminance, &profile.splitTone.preserveLuminance},
        {SettingField::splitToneColorize, &profile.splitTone.colorize},
        {SettingField::localToneMappingEnabled, &profile.localToneMapping.enabled},
        {SettingField::neonHidesOverlaps, &profile.lighting.neonHidesOverlaps},
        {SettingField::neonSmoothsBends, &profile.lighting.neonSmoothsBends},
        {SettingField::characterLightFade, &profile.lighting.characterLightFades},
        {SettingField::aces2WeatherResponse, &OperatorWeatherResponse(profile, aces2)},
        {SettingField::agxWeatherResponse, &OperatorWeatherResponse(profile, agX)},
        {SettingField::gt7WeatherResponse, &OperatorWeatherResponse(profile, gt7)},
        {SettingField::openDrtWeatherResponse, &OperatorWeatherResponse(profile, openDrt)},
        {SettingField::spektrafilmWeatherResponse, &OperatorWeatherResponse(profile, spektrafilm)},
        {SettingField::sigmoidWeatherResponse, &OperatorWeatherResponse(profile, sigmoid)},
        {SettingField::flimWeatherResponse, &OperatorWeatherResponse(profile, flim)},
        {SettingField::dcfWeatherResponse, &OperatorWeatherResponse(profile, dcf)},
        {SettingField::basecurveWeatherResponse, &OperatorWeatherResponse(profile, kinematic)},
        {SettingField::basecurveHdrHeadroomAuto, &profile.toneMapperParameters.baseCurve.hdrHeadroomAuto},
        {SettingField::basecurvePreserveColor, &profile.toneMapperParameters.baseCurve.preserveColor},
        {SettingField::dcfPreserveColor, &profile.toneMapperParameters.dcf.preserveColor},
        {SettingField::flimHdrHeadroomAuto, &profile.toneMapperParameters.flim.hdrHeadroomAuto},
        {SettingField::spektrafilmCouplersEnabled, &film.couplersEnabled},
        {SettingField::spektrafilmPrintAutoCompensation, &film.printAutoCompensation},
        {SettingField::spektrafilmPrintAuto, &film.printAuto},
        {SettingField::spektrafilmHdrHeadroomAuto, &film.hdrHeadroomAuto},
        {SettingField::spektrafilmWhiteCorrection, &film.whiteCorrection},
        {SettingField::spektrafilmBlackCorrection, &film.blackCorrection}};
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

// Null for a switch neither table holds, which then fails to parse instead of reading
// and writing another switch.
bool* BooleanTarget(PluginConfiguration& parsed, SettingField key) noexcept
{
    if (auto* profile = ProfileBooleanTarget(parsed, key)) return profile;
    struct Target { SettingField key; bool* value; };
    const Target targets[]{
        {SettingField::enabled, &parsed.enabled}, {SettingField::hostedPresentation, &parsed.hostedPresentation},
        {SettingField::developerMode, &parsed.developerMode}, {SettingField::displayPeakAuto, &parsed.displayPeakAuto},
        {SettingField::traceRenderPipeline, &parsed.traceRenderPipeline},
        {SettingField::measurePerformance, &parsed.measurePerformance},
        {SettingField::developerHdr10Reference, &parsed.developerHdr10Reference},
        {SettingField::forceHdrSwapChainFailure, &parsed.forceHdrSwapChainFailure},
        {SettingField::sdrEnabled, &parsed.sdrEnabled}, {SettingField::highPrecision, &parsed.highPrecision},
        {SettingField::dithering, &parsed.interfaceSettings.dithering},
        {SettingField::nightAndInterior, &parsed.interfaceSettings.nightAndInterior}};
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
}

[[nodiscard]] HdrSettings& Profile(PluginConfiguration& stored, bool sdr) noexcept
{
    return sdr ? stored.sdrSettings : static_cast<HdrSettings&>(stored);
}

// An OpenDRT look section's copy of one of [OpenDRT]'s settings.
[[nodiscard]] double* OpenDrtLookNumericTarget(HdrSettings& profile, SettingField field,
    OpenDrtLook look) noexcept
{
    if (!IsOpenDrtLookSlot(look)) return nullptr;
    auto& settings = profile.toneMapperParameters.openDrtLooks[OpenDrtLookSlot(look)];
    switch (field)
    {
    case SettingField::openDrtMiddleGrayNits: return &settings.middleGrayNits;
    case SettingField::openDrtContrast: return &settings.contrast;
    case SettingField::openDrtShadowToe: return &settings.shadowToe;
    case SettingField::openDrtHdrPurity: return &settings.hdrPurity;
    case SettingField::openDrtLookIntensity: return &settings.lookIntensity;
    default: return nullptr;
    }
}

[[nodiscard]] FlimParameters& FlimLookSettings(PluginConfiguration& stored, const SettingKey& key, bool sdr) noexcept
{
    return FlimLookParameters(Profile(stored, sdr).toneMapperParameters, key.flimLook);
}

// A number that its key points at itself, or null.
[[nodiscard]] double* MemberNumber(HdrSettings& profile, const SettingKey& key) noexcept
{
    if (key.field == SettingField::lightingNumber) return &(profile.lighting.*key.lightingNumber);
    if (key.field == SettingField::fogNumber) return &(profile.fog.*key.fogNumber);
    return key.field == SettingField::skyNumber ? &(profile.sky.*key.skyNumber) : nullptr;
}

// One of the Tone Curve's curves, or null.
[[nodiscard]] ToneCurve* CurveTarget(HdrSettings& profile, SettingField field) noexcept
{
    using enum SettingField;
    constexpr std::array<SettingField, kToneCurveCount> curves{toneCurve, toneCurveRed, toneCurveGreen, toneCurveBlue};
    const auto found = std::ranges::find(curves, field);
    return found == curves.end() ? nullptr : &profile.toneCurve.curves[static_cast<std::size_t>(found - curves.begin())];
}

[[nodiscard]] double* KeyNumber(PluginConfiguration& stored, const SettingKey& key, bool sdr) noexcept
{
    if (key.openDrtLook != OpenDrtLook::standard)
        return OpenDrtLookNumericTarget(Profile(stored, sdr), key.field, key.openDrtLook);
    if (key.sigmoidLook != SigmoidLook::standard)
        return SigmoidFieldTarget(SigmoidLookParameters(Profile(stored, sdr).toneMapperParameters, key.sigmoidLook),
            key.field);
    if (key.flimLook != FlimLook::standard) return FlimFieldTarget(FlimLookSettings(stored, key, sdr), key.field);
    auto& profile = Profile(stored, sdr);
    auto& parameters = profile.toneMapperParameters;
    if (auto* const member = MemberNumber(profile, key)) return member;
    if (key.field == SettingField::basecurveNumber) return &(parameters.baseCurve.*key.basecurveNumber);
    if (key.field == SettingField::dcfNumber) return &(parameters.dcf.*key.dcfNumber);
    return sdr ? ProfileNumericTarget(stored.sdrSettings, key.field) : NumericTarget(stored, key.field);
}

[[nodiscard]] bool* KeyFlag(PluginConfiguration& stored, const SettingKey& key, bool sdr) noexcept
{
    if (key.flimLook != FlimLook::standard) return &FlimLookSettings(stored, key, sdr).hdrHeadroomAuto;
    return sdr ? ProfileBooleanTarget(stored.sdrSettings, key.field) : BooleanTarget(stored, key.field);
}

// Weather weights and LPM's crosstalk, whose default 1/32 needs a fifth decimal, keep every
// digit; other numbers keep the menu's 0.001 steps.
[[nodiscard]] constexpr bool IsPreciseNumber(SettingField field) noexcept
{
    return (field >= SettingField::weatherLuminanceBase && field <= SettingField::weatherColorColorChange) ||
        (field >= SettingField::crosstalkRed && field <= SettingField::crosstalkBlue);
}

[[nodiscard]] bool ParseBoolean(std::string_view text, bool& value) noexcept
{
    constexpr std::array<std::string_view, 4> on{"1", "true", "yes", "on"};
    constexpr std::array<std::string_view, 4> off{"0", "false", "no", "off"};
    const auto matches = [text](std::string_view word) { return EqualsIgnoreCase(text, word); };
    if (std::ranges::any_of(on, matches)) value = true;
    else if (std::ranges::any_of(off, matches)) value = false;
    else return false;
    return true;
}

// A choice by the name ToString gives it, in any case, among those offered.
template <typename Choice, std::size_t Count, typename Offered>
[[nodiscard]] bool ParseOffered(std::string_view text, Choice& target, Offered offered) noexcept
{
    for (std::size_t index = 0; index < Count; ++index)
    {
        const auto choice = static_cast<Choice>(index);
        if (!offered(choice) || !EqualsIgnoreCase(text, ToString(choice))) continue;
        target = choice;
        return true;
    }
    return false;
}

template <typename Choice, std::size_t Count>
[[nodiscard]] bool ParseChoice(std::string_view text, Choice& target) noexcept
{
    return ParseOffered<Choice, Count>(text, target, [](Choice) noexcept { return true; });
}

// The SDR profile adds the vanilla curve. Basecurve reads as its first workflow
// until the resolver applies its Workflow key; 1.5.0 shipped it as BouhonBaseCurve,
// which a launch rewrites.
[[nodiscard]] bool ParseAlgorithm(std::string_view text,
    ProductionToneMapperAlgorithm& target, bool sdr, bool& formerName) noexcept
{
    formerName = EqualsIgnoreCase(text, "BouhonBaseCurve");
    if (formerName) text = ToString(ProductionToneMapperAlgorithm::kinematic);
    return ParseOffered<ProductionToneMapperAlgorithm, kProductionToneMapperAlgorithmCount>(text, target,
        [sdr](ProductionToneMapperAlgorithm algorithm) noexcept {
            return sdr ? IsSelectableSdrToneMapper(algorithm) : algorithm != ProductionToneMapperAlgorithm::native;
        });
}

// Radial and NativeReference shipped as method names; a launch rewrites them.
[[nodiscard]] bool ParseGradingMethod(std::string_view text,
    ColorGradingMethod& target, bool& formerName) noexcept
{
    struct Name { std::string_view text; ColorGradingMethod method; bool former; };
    constexpr std::array names{
        Name{"RgbRatio", ColorGradingMethod::rgbRatio, false},
        Name{"Affine", ColorGradingMethod::affine, false},
        Name{"Radial", ColorGradingMethod::rgbRatio, true},
        Name{"NativeReference", ColorGradingMethod::affine, true}};
    const auto found = std::ranges::find_if(names,
        [text](const Name& name) { return EqualsIgnoreCase(text, name.text); });
    if (found == names.end()) return false;
    target = found->method;
    formerName = found->former;
    return true;
}

struct AppliedValue
{
    bool accepted{};
    bool clamped{};
    bool formerName{};
};

[[nodiscard]] AppliedValue ApplyNumber(double& target, std::string_view text,
    std::array<double, 2> range, bool precise)
{
    const auto number = ParseNumber(text);
    if (!number) return {};
    const auto canonical = CanonicalNumber(*number, precise);
    target = std::clamp(canonical, range[0], range[1]);
    return {.accepted = true, .clamped = target != canonical};
}

[[nodiscard]] bool ApplyFlag(
    PluginConfiguration& stored, const SettingKey& key, bool sdr, std::string_view text)
{
    auto* flag = KeyFlag(stored, key, sdr);
    return flag != nullptr && ParseBoolean(text, *flag);
}

[[nodiscard]] std::string FormatFlag(PluginConfiguration& stored, const SettingKey& key, bool sdr)
{
    const auto* flag = KeyFlag(stored, key, sdr);
    return flag != nullptr && *flag ? "1" : "0";
}

// 3DCF's looks start with the base curve's, under the same tokens.
static_assert(std::ranges::equal(kBasecurveLookIds, kDcfLookIds | std::views::take(kBasecurveLookCount)));
// Color Processing's method tokens, in method order.
constexpr std::array<std::string_view, kColorProcessingMethodCount> kColorProcessingMethodIds{"ToneMapper", "MaxRGB", "EVILS", "LPM"};

// A spektrafilm stock, a look or a color processing method, by its id, in any case.
template <typename Stock, std::size_t Count>
[[nodiscard]] bool ParseStock(
    std::string_view text, const std::array<std::string_view, Count>& ids, Stock& target) noexcept
{
    const auto found =
        std::ranges::find_if(ids, [text](std::string_view id) { return EqualsIgnoreCase(text, id); });
    if (found == ids.end()) return false;
    target = static_cast<Stock>(found - ids.begin());
    return true;
}

// A tone mapper's look or sigmoid's Channel Mode, or spektrafilm's film or print by
// profile id; nullopt for any other setting. A look the menu doesn't offer yet
// reads as invalid, so the file falls back to Standard.
[[nodiscard]] std::optional<bool> ApplyLookName(
    ToneMapperParameters& parameters, const SettingKey& key, bool sdr, std::string_view text) noexcept
{
    auto& film = parameters.spektrafilm;
    const auto field = key.field;
    if (field == SettingField::agxLook)
        return ParseOffered<AgxLook, kAgxLookCount>(text, parameters.agxLook,
            [sdr](AgxLook look) noexcept { return IsSelectableAgxLook(look, sdr); });
    if (field == SettingField::openDrtLook)
        return ParseOffered<OpenDrtLook, kOpenDrtLookCount>(text, parameters.openDrtLook,
            [sdr](OpenDrtLook look) noexcept { return IsSelectableOpenDrtLook(look, sdr); });
    if (field == SettingField::sigmoidLook)
        return ParseOffered<SigmoidLook, kSigmoidLookCount>(text, parameters.sigmoidLook,
            [sdr](SigmoidLook look) noexcept { return IsSelectableSigmoidLook(look, sdr); });
    if (field == SettingField::flimLook)
        return ParseOffered<FlimLook, kFlimLookCount>(text, parameters.flimLook,
            [sdr](FlimLook look) noexcept { return IsSelectableFlimLook(look, sdr); });
    if (field == SettingField::spektrafilmFilm) return ParseStock(text, kSpektrafilmFilmIds, film.film);
    if (field == SettingField::spektrafilmPrint) return ParseStock(text, kSpektrafilmPrintIds, film.print);
    if (field == SettingField::sigmoidChannelMode)
        return ParseChoice<SigmoidChannelMode, kSigmoidChannelModeCount>(
            text, SigmoidLookParameters(parameters, key.sigmoidLook).channelMode);
    return std::nullopt;
}

[[nodiscard]] std::optional<std::string_view> FormatLookName(
    const ToneMapperParameters& parameters, const SettingKey& key) noexcept
{
    const auto& film = parameters.spektrafilm;
    const auto field = key.field;
    if (field == SettingField::agxLook) return ToString(parameters.agxLook);
    if (field == SettingField::openDrtLook) return ToString(parameters.openDrtLook);
    if (field == SettingField::sigmoidLook) return ToString(parameters.sigmoidLook);
    if (field == SettingField::flimLook) return ToString(parameters.flimLook);
    if (field == SettingField::spektrafilmFilm) return kSpektrafilmFilmIds[static_cast<std::size_t>(film.film)];
    if (field == SettingField::spektrafilmPrint) return kSpektrafilmPrintIds[static_cast<std::size_t>(film.print)];
    if (field == SettingField::sigmoidChannelMode)
        return ToString(SigmoidLookParameters(parameters, key.sigmoidLook).channelMode);
    return std::nullopt;
}

// A setting that takes a name, such as a tone mapper; nullopt for any other.
[[nodiscard]] std::optional<AppliedValue> ApplyNamedValue(PluginConfiguration& stored,
    const SettingKey& key, bool sdr, std::string_view text)
{
    auto& profile = Profile(stored, sdr);
    if (const auto look = ApplyLookName(profile.toneMapperParameters, key, sdr, text)) return AppliedValue{.accepted = *look};
    AppliedValue applied{};
    switch (key.field)
    {
    case SettingField::algorithm:
        applied.accepted = ParseAlgorithm(text, profile.productionAlgorithm, sdr, applied.formerName);
        break;
    case SettingField::colorGradingMethod:
        applied.accepted = ParseGradingMethod(text, profile.colorGradingMethod, applied.formerName);
        break;
    case SettingField::colorGradingCurve:
        applied.accepted = ParseChoice<ColorGradingCurve, 2>(text, profile.colorGradingCurve);
        break;
    case SettingField::saturationMethod:
        applied.accepted = ParseChoice<SaturationMethod, 2>(text, profile.saturationMethod);
        break;
    default:
        return std::nullopt;
    }
    return applied;
}

// Whether a list of points was taken; nullopt for a setting that is none.
[[nodiscard]] std::optional<bool> ApplyPoints(HdrSettings& profile, SettingField field, bool sdr, std::string_view text)
{
    if (field == SettingField::basecurveCurve) return ParseBasecurveCurve(text, profile.toneMapperParameters.baseCurve);
    auto* const curve = CurveTarget(profile, field);
    if (curve == nullptr) return std::nullopt;
    return ParseToneCurve(text, sdr ? kToneCurveWhitePercent : kToneCurvePeakPercent, *curve);
}

[[nodiscard]] std::optional<std::string> FormatPoints(HdrSettings& profile, SettingField field)
{
    if (field == SettingField::basecurveCurve) return FormatBasecurveCurve(profile.toneMapperParameters.baseCurve);
    const auto* const curve = CurveTarget(profile, field);
    if (curve == nullptr) return std::nullopt;
    return FormatToneCurve(*curve);
}

[[nodiscard]] AppliedValue ApplySetting(PluginConfiguration& stored,
    const SettingKey& key, bool sdr, std::string_view text)
{
    if (auto* number = KeyNumber(stored, key, sdr))
        return ApplyNumber(*number, text, KeyNumericRange(key, sdr), IsPreciseNumber(key.field));
    auto& profile = Profile(stored, sdr);
    auto& parameters = profile.toneMapperParameters;
    if (key.field == SettingField::basecurveWorkflow)
        return {.accepted = ParseStock(text, kBasecurveWorkflowIds, parameters.baseCurve.workflow)};
    if (const auto taken = ApplyPoints(profile, key.field, sdr, text)) return {.accepted = *taken};
    if (key.field == SettingField::basecurveLook)
        return {.accepted = ParseStock(text, kBasecurveLookIds, parameters.baseCurve.look)};
    if (key.field == SettingField::dcfLook) return {.accepted = ParseStock(text, kDcfLookIds, parameters.dcf.look)};
    if (key.field == SettingField::colorProcessingMethod) return {.accepted = ParseStock(text, kColorProcessingMethodIds, profile.colorProcessing.method)};
    if (const auto named = ApplyNamedValue(stored, key, sdr, text)) return *named;
    return {.accepted = ApplyFlag(stored, key, sdr, text)};
}

// The name a named setting holds; nullopt for any other.
[[nodiscard]] std::optional<std::string_view> FormatNamedValue(
    PluginConfiguration& stored, const SettingKey& key, bool sdr)
{
    const auto& profile = Profile(stored, sdr);
    if (const auto look = FormatLookName(profile.toneMapperParameters, key)) return look;
    switch (key.field)
    {
    case SettingField::algorithm: return ToString(profile.productionAlgorithm);
    case SettingField::colorGradingMethod: return ToString(profile.colorGradingMethod);
    case SettingField::colorGradingCurve: return ToString(profile.colorGradingCurve);
    case SettingField::saturationMethod: return ToString(profile.saturationMethod);
    default: return std::nullopt;
    }
}

[[nodiscard]] std::string FormatSetting(PluginConfiguration& stored,
    const SettingKey& key, bool sdr)
{
    if (const auto* number = KeyNumber(stored, key, sdr)) return FormatNumber(*number, IsPreciseNumber(key.field));
    auto& profile = Profile(stored, sdr);
    if (auto points = FormatPoints(profile, key.field)) return std::move(*points);
    const auto& parameters = profile.toneMapperParameters;
    if (key.field == SettingField::basecurveWorkflow)
        return std::string(kBasecurveWorkflowIds[static_cast<std::size_t>(parameters.baseCurve.workflow)]);

    if (key.field == SettingField::basecurveLook)
        return std::string(kBasecurveLookIds[static_cast<std::size_t>(parameters.baseCurve.look)]);
    if (key.field == SettingField::dcfLook) return std::string(kDcfLookIds[static_cast<std::size_t>(parameters.dcf.look)]);
    if (key.field == SettingField::colorProcessingMethod)
        return std::string(kColorProcessingMethodIds[static_cast<std::size_t>(profile.colorProcessing.method)]);
    if (const auto named = FormatNamedValue(stored, key, sdr)) return std::string(*named);
    return FormatFlag(stored, key, sdr);
}

// Whether scenes can change a key: those of the Color Management and World pages, not the grading keys that share
// their sections.
[[nodiscard]] constexpr bool InScenes(const SettingKey& key) noexcept
{
    using enum SettingField;
    constexpr std::array<std::string_view, 6> sections{"Image", "PerHue", "Lighting", "Fog", "Sky", "Effects"};
    constexpr std::array grading{colorGradingMethod, colorGradingCurve, vanillaColorGradingLuminance,
        vanillaColorGradingColor, fallbackGradeLuminance, fallbackGradeColor};
    return std::ranges::contains(sections, key.section) && !std::ranges::contains(grading, key.field);
}

constexpr auto kSceneKeys = [] {
    std::array<const SettingKey*, std::ranges::count_if(kSettingKeys, InScenes)> keys{};
    std::ranges::transform(kSettingKeys | std::views::filter(InScenes), keys.begin(),
        [](const SettingKey& key) { return &key; });
    return keys;
}();

static_assert(std::ranges::all_of(kSceneKeys, [](const SettingKey* key) {
    return key->profile == SettingProfile::shared && KeyNumericRange(*key, false) == KeyNumericRange(*key, true);
}), "a scene's numbers are read and written alike in both profiles");

[[nodiscard]] double* SceneNumber(HdrSettings& profile, const SettingKey& key) noexcept
{
    auto* const member = MemberNumber(profile, key);
    return member ? member : ProfileNumericTarget(profile, key.field);
}

// Missing or invalid keys keep these: production HDR and SDR mode requested, diagnostics off.
[[nodiscard]] PluginConfiguration StoredDefaults() noexcept
{
    PluginConfiguration stored{};
    static_cast<HdrSettings&>(stored) = HdrSettings{};
    stored.enabled = true;
    stored.sdrEnabled = true;
    return stored;
}

// The render leaves out every key at its default, while each release wrote all of them, so a
// file with this many keys at today's defaults was written in full by an earlier release.
constexpr std::size_t kFullFileKeysAtDefault{32};

// Resolves every schema key from a loaded INI and records each repair.
class ConfigurationResolver
{
public:
    ConfigurationResolver(const CSimpleIniA& ini, ConfigurationRepairs& repairs) noexcept :
        ini_(ini), repairs_(repairs)
    {
    }

    void Resolve(PluginConfiguration& stored)
    {
        for (const auto& key : kSettingKeys)
        {
            if (key.profile != SettingProfile::sdr) ResolveKey(stored, key, false);
            if (HasSdrTwin(key.profile)) ResolveKey(stored, key, true);
        }
        if (keysAtDefault_ >= kFullFileKeysAtDefault) UpdateReleasedDefaults(stored);
        for (const bool sdr : {false, true}) KeepMaximumsAboveMinimums(stored, sdr);
        // Releases before Auto stored only the peak, so one stored without Auto was chosen by
        // hand. Their default of 1000 nits reads the same chosen or not, and takes Auto.
        if (ini_.GetValue("Output", "DisplayPeakAuto", nullptr) == nullptr)
            stored.displayPeakAuto = stored.displayPeakNits == defaults_.displayPeakNits;
        KeepWhiteLevelsAtPeak(stored);
        for (const bool sdr : {false, true}) FollowBasecurveWorkflow(Profile(stored, sdr));
        ResolveScenes(stored);
        RecordDroppedEntries();
    }

private:
    struct FoundText
    {
        const char* text{};
        std::string_view section;
        std::string_view name;

        // Found under a released former section or key name.
        [[nodiscard]] bool Former(std::string_view current, const SettingKey& key) const noexcept
        {
            return section != current || name != key.name;
        }
    };

    // The current name first, then each released former name, newest first.
    [[nodiscard]] FoundText FindInSection(std::string_view section, const SettingKey& key) const
    {
        if (const auto* text = ini_.GetValue(section.data(), key.name.data(), nullptr))
            return {text, section, key.name};
        for (const auto former : key.formerNames)
        {
            const auto* text =
                former.empty() ? nullptr : ini_.GetValue(section.data(), former.data(), nullptr);
            if (text != nullptr) return {text, section, former};
        }
        return {nullptr, section, key.name};
    }

    // The current section first, then the key's or the section's released former name.
    [[nodiscard]] FoundText Find(std::string_view section, const SettingKey& key) const
    {
        const auto found = FindInSection(section, key);
        const auto former =
            key.formerSection.empty() ? FormerSectionName(section) : key.formerSection;
        if (found.text != nullptr || former.empty()) return found;
        const auto inFormer = FindInSection(former, key);
        return inFormer.text != nullptr ? inFormer : found;
    }

    void ResolveKey(PluginConfiguration& stored, const SettingKey& key, bool sdr)
    {
        const auto section = SectionOf(key, sdr);
        const auto found = Find(section, key);
        if (found.text == nullptr) return;
        consumed_.emplace_back(found.section, found.name);
        const auto applied = ApplySetting(stored, key, sdr, found.text);
        if (!applied.accepted)
        {
            // Text that does not parse still shows the setting was changed.
            changedSections_.push_back(section);
            return Record(ConfigurationRepairKind::defaulted, section, key.name, found.text);
        }
        if (found.Former(section, key) || applied.formerName)
            Record(ConfigurationRepairKind::renamed, section, key.name, found.text);
        if (applied.clamped) Record(ConfigurationRepairKind::clamped, section, key.name, found.text);
        const auto text = FormatSetting(stored, key, sdr);
        if (text == FormatSetting(defaults_, key, sdr))
            ++keysAtDefault_;
        else if (IsReleasedDefault(section, key.name, text))
            releasedValues_.push_back({&key, sdr, found.text});
        else
            changedSections_.push_back(section);
    }

    // A file written in full also holds the defaults of the release that wrote it. Those a later
    // release changed take today's, except where a section that holds them back has a key at
    // neither default: a changed setting keeps the values it was set beside.
    void UpdateReleasedDefaults(PluginConfiguration& stored)
    {
        for (const auto& [key, sdr, text] : releasedValues_)
        {
            const auto section = SectionOf(*key, sdr);
            const auto holders = ReleasedDefaultsHeldBy(section);
            if (std::ranges::find_first_of(changedSections_, holders) != changedSections_.end()) continue;
            (void)ApplySetting(stored, *key, sdr, FormatSetting(defaults_, *key, sdr));
            Record(ConfigurationRepairKind::updated, section, key->name, text);
        }
    }

    // A channel's Minimum must not exceed its Maximum.
    void KeepMaximumsAboveMinimums(PluginConfiguration& stored, bool sdr)
    {
        const std::string_view base{"WeatherLutResponse"};
        const auto section = sdr ? SdrProfileSectionName(base) : base;
        auto& response = Profile(stored, sdr).weatherGradeResponse;
        struct Channel { WeatherGradeChannel& channel; std::string_view maximum; };
        for (const auto& [channel, maximum] : {Channel{response.luminance, "LuminanceMaximum"},
                 Channel{response.color, "ColorMaximum"}})
        {
            if (channel.maximum >= channel.minimum) continue;
            Record(ConfigurationRepairKind::clamped, section, maximum,
                FormatNumber(channel.maximum, true));
            channel.maximum = channel.minimum;
        }
    }

    // Menu & HUD White and Video White must not exceed Peak Brightness. On Auto the renderer
    // holds them to the display's peak, which no INI knows.
    void KeepWhiteLevelsAtPeak(PluginConfiguration& stored)
    {
        struct White { double& nits; std::string_view key; };
        for (const auto& [nits, key] : {White{stored.uiPaperWhiteNits, "UiPaperWhiteNits"},
                 White{stored.videoWhiteNits, "VideoWhiteNits"}})
        {
            if (stored.displayPeakAuto || nits <= stored.displayPeakNits) continue;
            Record(ConfigurationRepairKind::clamped, "Output", key, FormatNumber(nits, true));
            nits = stored.displayPeakNits;
        }
    }

    void ResolveScenes(PluginConfiguration& stored)
    {
        IniText ini{.find = [this](const char* section, const char* key) { return ini_.GetValue(section, key, nullptr); }};
        for (const auto& section : Sections()) ini.sections.push_back(section.pItem);
        auto read = ReadSceneSections(ini);
        stored.scenes = std::move(read.scenes);
        std::ranges::copy(read.taken, std::back_inserter(consumed_));
        for (const auto& [kind, section, key, text] : read.repairs) Record(kind, section, key, text);
    }

    [[nodiscard]] CSimpleIniA::TNamesDepend Sections() const
    {
        CSimpleIniA::TNamesDepend sections;
        ini_.GetAllSections(sections);
        sections.sort(CSimpleIniA::Entry::LoadOrder());
        return sections;
    }

    void RecordDroppedEntries()
    {
        for (const auto& section : Sections())
        {
            CSimpleIniA::TNamesDepend keys;
            ini_.GetAllKeys(section.pItem, keys);
            keys.sort(CSimpleIniA::Entry::LoadOrder());
            for (const auto& key : keys)
                if (!Consumed(section.pItem, key.pItem))
                    Record(ConfigurationRepairKind::dropped, section.pItem, key.pItem,
                        ini_.GetValue(section.pItem, key.pItem, ""));
        }
    }

    [[nodiscard]] bool Consumed(std::string_view section, std::string_view key) const noexcept
    {
        return std::ranges::any_of(consumed_, [section, key](const auto& entry) {
            return EqualsIgnoreCase(entry.first, section) && EqualsIgnoreCase(entry.second, key);
        });
    }

    void Record(ConfigurationRepairKind kind, std::string_view section,
        std::string_view key, std::string_view text)
    {
        constexpr std::size_t kMaximumRecordedText{64};
        ++repairs_.counts[static_cast<std::size_t>(kind)];
        if (repairs_.entries.size() < kMaximumListedConfigurationRepairs)
            repairs_.entries.push_back({kind, std::string(section), std::string(key),
                std::string(text.substr(0, kMaximumRecordedText))});
    }

    const CSimpleIniA& ini_;
    ConfigurationRepairs& repairs_;
    std::vector<std::pair<std::string_view, std::string_view>> consumed_;
    PluginConfiguration defaults_{StoredDefaults()};
    std::size_t keysAtDefault_{};
    // A key holding a default an earlier release wrote, with its text.
    struct ReleasedValue { const SettingKey* key; bool sdr; std::string text; };
    std::vector<ReleasedValue> releasedValues_;
    // Sections with a key at neither today's default nor a released one, or one that does not parse.
    std::vector<std::string_view> changedSections_;
};

// Diagnostics need DeveloperMode, and the forced failure needs an HDR request.
[[nodiscard]] PluginConfiguration EffectiveConfiguration(PluginConfiguration configuration) noexcept
{
    if (!configuration.developerMode)
    {
        configuration.traceRenderPipeline = false;
        configuration.measurePerformance = false;
        configuration.developerHdr10Reference = false;
        configuration.forceHdrSwapChainFailure = false;
    }
    // The reference requests its own HDR chain, which hosted presentation never creates.
    if (configuration.hostedPresentation) configuration.developerHdr10Reference = false;
    // An explicit diagnostic reference request suppresses the production path, and
    // hosted presentation leaves the swap chain to Community Shaders: HdrEnabled
    // then asks for HDR through it.
    const bool hdrRequested = configuration.enabled && !configuration.developerHdr10Reference;
    configuration.productionRequested = hdrRequested && !configuration.hostedPresentation;
    configuration.hostedHdrRequested = hdrRequested && configuration.hostedPresentation;
    configuration.forceHdrSwapChainFailure = configuration.forceHdrSwapChainFailure &&
        (configuration.developerHdr10Reference || configuration.productionRequested);
    configuration.sceneExposureMultiplier = std::exp2(configuration.exposureEv);
    configuration.interfaceSettings = {.hdrEnabled = configuration.enabled,
        .hostedPresentation = configuration.hostedPresentation, .highPrecision = configuration.highPrecision,
        .dithering = configuration.interfaceSettings.dithering,
        .nightAndInterior = configuration.interfaceSettings.nightAndInterior};
    return configuration;
}

void Require(SI_Error result)
{
    if (result < 0) throw std::runtime_error("SimpleIni could not build the INI.");
}

// Adds the keys of one pass in table order, leaving out those that match defaults; without
// defaults it adds every key.
void AddKeys(
    CSimpleIniA& ini, PluginConfiguration& values, PluginConfiguration* defaults, RenderPass pass)
{
    const auto sdr = pass == RenderPass::sdr;
    for (const auto& key : kSettingKeys)
    {
        if (!InRenderPass(key, pass)) continue;
        const auto text = FormatSetting(values, key, sdr);
        if (defaults == nullptr || text != FormatSetting(*defaults, key, sdr))
            Require(ini.SetValue(SectionOf(key, sdr).data(), key.name.data(), text.c_str()));
    }
}

}  // namespace

std::size_t SceneSettingCount() noexcept { return kSceneKeys.size(); }

SceneFade SceneSettingFade(std::size_t setting) noexcept
{
    static const auto fades = [] {
        using enum SettingField;
        constexpr std::array tints{splitToneShadowHue, splitToneShadowStrength, splitToneShadowBrightness,
            splitToneMidtoneHue, splitToneMidtoneStrength, splitToneMidtoneBrightness, splitToneHighlightHue,
            splitToneHighlightStrength, splitToneHighlightBrightness};
        constexpr std::array grain{filmGrainSize, filmGrainColor};
        std::array<SceneFade, kSceneKeys.size()> list{};
        HdrSettings profile{};
        std::ranges::transform(kSceneKeys, list.begin(), [&](const SettingKey* key) {
            if (CurveTarget(profile, key->field) != nullptr) return SceneFade::curve;
            const bool held = std::ranges::contains(grain, key->field);
            if (held || SceneNumber(profile, *key) == nullptr) return SceneFade::fixed;
            if (std::ranges::contains(tints, key->field)) return SceneFade::tint;
            return key->field == lightTemperature ? SceneFade::mired : SceneFade::even;
        });
        return list;
    }();
    return fades[setting];
}

SceneValue SceneValueOf(const HdrSettings& settings, std::size_t setting) noexcept
{
    // The accessors hand out mutable pointers, which this only reads.
    auto& profile = const_cast<HdrSettings&>(settings);
    const auto& key = *kSceneKeys[setting];
    if (const auto* curve = CurveTarget(profile, key.field)) return {.setting = setting, .curve = *curve};
    if (const auto* number = SceneNumber(profile, key)) return {setting, *number};
    if (const auto* flag = ProfileBooleanTarget(profile, key.field)) return {setting, *flag ? 1.0 : 0.0};
    return {setting, static_cast<double>(profile.saturationMethod)};
}

void SetSceneValue(HdrSettings& settings, const SceneValue& value) noexcept
{
    const auto& key = *kSceneKeys[value.setting];
    if (auto* curve = CurveTarget(settings, key.field)) *curve = value.curve;
    else if (auto* number = SceneNumber(settings, key)) *number = value.value;
    else if (auto* flag = ProfileBooleanTarget(settings, key.field)) *flag = value.value != 0.0;
    else settings.saturationMethod = static_cast<SaturationMethod>(value.value);
}

const std::string& SceneSettingName(std::size_t setting)
{
    static const auto names = [] {
        std::array<std::string, kSceneKeys.size()> list;
        std::ranges::transform(kSceneKeys, list.begin(), [](const SettingKey* key) {
            return std::string(key->section == "PerHue" ? "PerHue" : "").append(key->name);
        });
        return list;
    }();
    return names[setting];
}

SceneSettingRead ReadSceneSetting(std::size_t setting, std::string_view text, bool sdr)
{
    PluginConfiguration parsed{};
    const auto applied = ApplySetting(parsed, *kSceneKeys[setting], sdr, text);
    if (!applied.accepted) return {};
    return {SceneValueOf(Profile(parsed, sdr), setting), applied.clamped};
}

std::string FormatSceneSetting(const SceneValue& value)
{
    PluginConfiguration values{};
    SetSceneValue(values, value);
    return FormatSetting(values, *kSceneKeys[value.setting], false);
}

PluginConfiguration FallbackPluginConfiguration() noexcept
{
    PluginConfiguration fallback{};
    fallback.sdrEnabled = true;
    fallback.configurationDefaults = true;
    fallback.interfaceSettings.hdrEnabled = false;
    return fallback;
}

std::string RenderPluginConfiguration(const PluginConfiguration& stored, bool everyKey)
{
    auto values = stored;  // the field accessors return mutable references
    auto defaults = StoredDefaults();
    // Reading takes a chosen peak without its switch as Auto off, so off needs no key there.
    defaults.displayPeakAuto = values.displayPeakNits == defaults.displayPeakNits;
    CSimpleIniA ini;
    ini.SetUnicode(true);
    ini.SetSpaces(false);
    for (const auto pass : {RenderPass::hdr, RenderPass::sdr, RenderPass::debug})
    {
        AddKeys(ini, values, everyKey ? nullptr : &defaults, pass);
        if (pass == RenderPass::debug) continue;
        for (const auto& [section, key, text] : SceneEntries(values.scenes, pass == RenderPass::sdr))
            Require(ini.SetValue(section.c_str(), key.c_str(), text.c_str()));
    }
    std::string text;
    Require(ini.Save(text, false));
    return text;
}

bool UpscalingCustomGeneratesFrames(std::string_view text) noexcept
{
    try
    {
        CSimpleIniA ini;
        ini.SetUnicode(true);
        return ini.LoadData(text.data(), text.size()) >= 0 &&
            (ini.GetLongValue("Settings", "iFrameGenerationMode") != 0 ||
                ini.GetLongValue("Settings", "bDynamicMFGEnabled") != 0);
    }
    catch (...)
    {
        return false;
    }
}

PluginConfigurationResult ParsePluginConfiguration(std::string_view text) noexcept
{
    try
    {
        CSimpleIniA ini;
        ini.SetUnicode(true);
        if (ini.LoadData(text.data(), text.size()) < 0) return {};
        PluginConfigurationResult result;
        result.stored = StoredDefaults();
        ConfigurationResolver(ini, result.repairs).Resolve(result.stored);
        result.value = EffectiveConfiguration(result.stored);
        result.text = RenderPluginConfiguration(result.stored);
        result.rewriteNeeded = text != result.text;
        if (result.repairs.counts[static_cast<std::size_t>(ConfigurationRepairKind::updated)] != 0)
            result.previousText = text;
        result.error = PluginConfigurationError::none;
        result.valid = true;
        return result;
    }
    catch (...)
    {
        return {};
    }
}

PluginConfigurationResult LoadPluginConfiguration(
    const std::filesystem::path& path) noexcept
{
    try
    {
        std::error_code error;
        const auto exists = std::filesystem::exists(path, error);
        if (error) return {};
        std::string text;
        if (exists)
        {
            std::ifstream stream(path, std::ios::binary);
            if (!stream) return {};
            text.assign(std::istreambuf_iterator<char>(stream), {});
            if (stream.bad()) return {};
        }
        auto result = ParsePluginConfiguration(text);
        result.fileMissing = !exists;
        result.rewriteNeeded = result.valid && (result.fileMissing || result.rewriteNeeded);
        return result;
    }
    catch (...)
    {
        return {};
    }
}

void IgnoreHostedPresentation(PluginConfigurationResult& configuration) noexcept
{
    if (!configuration.valid || !configuration.stored.hostedPresentation) return;
    auto session = configuration.stored;
    session.hostedPresentation = false;
    configuration.value = EffectiveConfiguration(session);
    configuration.value.interfaceSettings.hostedPresentation = true;
    configuration.value.hostedPresentationIgnored = true;
}

bool ApplyWindowsHdrToGeneratedFile(
    PluginConfigurationResult& configuration, bool windowsHdrOff) noexcept
{
    const auto generated = configuration.valid && configuration.fileMissing;
    if (!generated || !windowsHdrOff) return false;
    try
    {
        auto stored = configuration.stored;
        stored.enabled = false;
        configuration.text = RenderPluginConfiguration(stored);
        configuration.stored = stored;
        configuration.value = EffectiveConfiguration(stored);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

}  // namespace fo4hdr
