// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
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
    exposureEv,
    measurePerformance,
    videoWhiteNits,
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
    temperature,
    tint,
    saturationMethod,
    colorBoost,
    density,
    densityRange,
    densityPreserveLuminance,
    splitToneShadowHue,
    splitToneShadowStrength,
    splitToneHighlightHue,
    splitToneHighlightStrength,
    splitToneBalance,
    splitToneSmoothness,
    splitTonePreserveLuminance,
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
    distanceBlurStrength,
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
    renderPrecision,
    hostedPresentation,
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
    sigmoidColorProcessing,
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
    basecurveLook,
    basecurveNumber,
    basecurvePreserveColor,
    basecurveHdrHeadroomAuto,
    basecurveWeatherResponse,
    dcfLook,
    dcfNumber,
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
    crosstalkBlue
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
    const char* comment{};
    const char* sdrComment{};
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
};

// The file's keys in order. The Sdr twins follow the HDR sections,
// and [Debug] ends the file.
constexpr SettingKey kSettingKeys[]{
    {"General", "HdrEnabled", SettingField::enabled, SettingProfile::global,
        "# Enable HDR: needs an HDR10 display with Windows HDR on; applies at game start."},
    {"General", "SdrEnabled", SettingField::sdrEnabled, SettingProfile::global,
        "# SDR color controls (the Sdr sections) when HDR is off or unavailable; they\n"
        "# have no effect under ENB or while Community Shaders presents HDR."},
    {"General", "HostedPresentation", SettingField::hostedPresentation, SettingProfile::global,
        "# Hosted Presentation: makes Community Shaders the host, for compatibility with\n"
        "# its display features. Isotope keeps its tone mapping and color settings. For\n"
        "# HDR, also turn on HDR in Community Shaders. Applies at game start."},
    {"General", "DeveloperMode", SettingField::developerMode, SettingProfile::global,
        "# Required by the [Debug] keys; adds the Diagnostics menu and detailed logging."},
    {"Output", "DisplayPeakNits", SettingField::displayPeakNits, SettingProfile::hdr,
        "# Peak Brightness: 400 to 2000 nits."},
    {"Output", "UiPaperWhiteNits", SettingField::uiPaperWhiteNits, SettingProfile::hdr,
        "# Menu & HUD White: 80 to 500 nits, at most Peak Brightness."},
    {"Output", "VideoWhiteNits", SettingField::videoWhiteNits, SettingProfile::hdr,
        "# Video White: 80 to 500 nits, at most Peak Brightness."},
    {"GlobalToneMapping", "Algorithm", SettingField::algorithm, SettingProfile::shared,
        "# Tone Mapper: 3DCF, ACES2, AgX, BouhonBaseCurve, flim, GT7, OpenDRT, Sigmoid or\n"
        "# spektrafilm.",
        "# The Sdr sections apply when HDR is off or unavailable. They take the keys and\n"
        "# ranges of the matching sections above except where noted.\n"
        "# Tone Mapper: 3DCF, ACES2, AgX, BouhonBaseCurve, flim, GT7, OpenDRT, Sigmoid or\n"
        "# spektrafilm replace the game's curve; Vanilla keeps it."},
    {"ACES2", "LookIntensity", SettingField::acesLookIntensity, SettingProfile::shared,
        "# Look Intensity: 0 to 1; 0 removes ACES 2.0's contrast look.", nullptr,
        {"ContrastLookStrength"}},
    {"ACES2", "ShadowLift", SettingField::acesShadowLift, SettingProfile::shared,
        "# Shadow Lift: 0 to 1; 0 keeps ACES 2.0's own shadows."},
    {"ACES2", "AutomaticWeatherResponse", SettingField::aces2WeatherResponse, SettingProfile::sdr,
        nullptr,
        "# Weather Response (Recommended), in each tone mapper's section: 1 turns it on\n"
        "# while that tone mapper is selected, whatever [SdrWeatherLutResponse] Enabled\n"
        "# says; Vanilla follows that setting.",
        {}, {}, "SdrToneMapper"},
    {"AgX", "MiddleGrayOffsetEV", SettingField::agxMiddleGrayEv, SettingProfile::shared,
        "# Middle Gray: -0.5 to 0.5 EV.",
        "# Middle Gray: -0.5 to 0 EV; AgX can only lower middle gray in SDR.\n"
        "# No ShoulderPower: it has no effect at the SDR white."},
    {"AgX", "Contrast", SettingField::agxContrast, SettingProfile::shared,
        "# Curve Contrast: 2.2 to 3.0."},
    {"AgX", "Purity", SettingField::agxHdrPurity, SettingProfile::shared,
        "# Purity: 0 to 1.", nullptr, {"ColorResponse", "HdrColorResponse"}},
    {"AgX", "ShoulderPower", SettingField::agxHdrShoulderPower, SettingProfile::hdr,
        "# Highlight Shoulder, HDR only: 1.75 to 2.25."},
    {"AgX", "Look", SettingField::agxLook, SettingProfile::shared,
        "# Look: Standard or Punchy. Each look keeps its own settings in its section\n"
        "# below; the keys above are Standard's."},
    {"AgX", "AutomaticWeatherResponse", SettingField::agxWeatherResponse, SettingProfile::sdr,
        nullptr, nullptr, {}, {}, "SdrToneMapper"},
    {"AgXPunchy", "LookIntensity", SettingField::punchyLookIntensity, SettingProfile::shared,
        "# Punchy: Blender's AgX Punchy. Look Intensity: 0 to 1.",
        "# Punchy: Blender's AgX Punchy."},
    {"AgXPunchy", "ShadowLift", SettingField::punchyShadowLift, SettingProfile::shared,
        "# Shadow Lift: 0 to 1; 0 keeps the look's shadows."},
    {"AgXPunchy", "MiddleGrayOffsetEV", SettingField::punchyMiddleGrayEv, SettingProfile::shared,
        "# Middle Gray: -0.5 to 0.5 EV.",
        "# Middle Gray: -0.5 to 0 EV."},
    {"AgXPunchy", "Contrast", SettingField::punchyContrast, SettingProfile::shared,
        "# Curve Contrast: 2.2 to 3.0."},
    {"AgXPunchy", "Purity", SettingField::punchyHdrPurity, SettingProfile::shared,
        "# Purity: 0 to 1."},
    {"AgXPunchy", "ShoulderPower", SettingField::punchyHdrShoulderPower, SettingProfile::hdr,
        "# Highlight Shoulder, HDR only: 1.75 to 2.25."},
    {"GT7", "ToeStrength", SettingField::gt7ToeStrength, SettingProfile::shared,
        "# Shadow Toe: 1.0 to 1.5."},
    {"GT7", "ShoulderStart", SettingField::gt7ShoulderStart, SettingProfile::shared,
        "# Shoulder Start: 0.35 to 0.60.",
        "# Shoulder Start: 0.216 to 0.60; 0.216 starts the shoulder where the toe ends."},
    {"GT7", "ColorBlend", SettingField::gt7ColorBlend, SettingProfile::shared,
        "# Color Blend: 0 to 1."},
    {"GT7", "AutomaticWeatherResponse", SettingField::gt7WeatherResponse, SettingProfile::sdr,
        nullptr, nullptr, {}, {}, "SdrToneMapper"},
    {"OpenDRT", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        "# Middle Gray: 3 to 25 nits at a 100-nit peak; higher peaks raise it.",
        "# No Purity: it has no effect at the SDR white."},
    {"OpenDRT", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        "# Curve Contrast: 1.0 to 2.0."},
    {"OpenDRT", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        "# Shadow Toe: 0 to 0.1."},
    {"OpenDRT", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        "# Purity, HDR only: 0 to 1."},
    {"OpenDRT", "Look", SettingField::openDrtLook, SettingProfile::shared,
        "# Look: Standard, Aery, Arriba, Colorful, Dystopic, Sylvan or Umbra. Each look\n"
        "# keeps its own settings, with these keys and ranges, in its section below;\n"
        "# the keys above are Standard's."},
    {"OpenDRT", "AutomaticWeatherResponse", SettingField::openDrtWeatherResponse,
        SettingProfile::sdr, nullptr, nullptr, {}, {}, "SdrToneMapper"},
    {"OpenDRTAery", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Aery: OpenDRT's Aery look. Look Intensity: 0 to 1.",
        "# Aery: OpenDRT's Aery look.", {}, OpenDrtLook::aery},
    {"OpenDRTAery", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::aery},
    {"OpenDRTAery", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::aery},
    {"OpenDRTAery", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::aery},
    {"OpenDRTAery", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::aery},
    {"OpenDRTArriba", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Arriba: OpenDRT's Arriba look. Look Intensity: 0 to 1.",
        "# Arriba: OpenDRT's Arriba look.", {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::arriba},
    {"OpenDRTArriba", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::arriba},
    {"OpenDRTColorful", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Colorful: OpenDRT's Colorful look. Look Intensity: 0 to 1.",
        "# Colorful: OpenDRT's Colorful look.", {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::colorful},
    {"OpenDRTColorful", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::colorful},
    {"OpenDRTDystopic", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Dystopic: OpenDRT's Dystopic look. Look Intensity: 0 to 1.",
        "# Dystopic: OpenDRT's Dystopic look.", {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::dystopic},
    {"OpenDRTDystopic", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::dystopic},
    {"OpenDRTSylvan", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Sylvan: OpenDRT's Sylvan look. Look Intensity: 0 to 1.",
        "# Sylvan: OpenDRT's Sylvan look.", {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::sylvan},
    {"OpenDRTSylvan", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::sylvan},
    {"OpenDRTUmbra", "LookIntensity", SettingField::openDrtLookIntensity, SettingProfile::shared,
        "# Umbra: OpenDRT's Umbra look. Look Intensity: 0 to 1.",
        "# Umbra: OpenDRT's Umbra look.", {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "MiddleGrayNits", SettingField::openDrtMiddleGrayNits, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "Contrast", SettingField::openDrtContrast, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "ShadowToe", SettingField::openDrtShadowToe, SettingProfile::shared,
        nullptr, nullptr, {}, OpenDrtLook::umbra},
    {"OpenDRTUmbra", "Purity", SettingField::openDrtHdrPurity, SettingProfile::hdr,
        nullptr, nullptr, {}, OpenDrtLook::umbra},
    {"spektrafilm", "Film", SettingField::spektrafilmFilm, SettingProfile::shared,
        "# Film, by its spektrafilm profile: fujifilm_c200, fujifilm_pro_400h,\n"
        "# fujifilm_xtra_400, kodak_ektar_100, kodak_gold_200, kodak_ultramax_400,\n"
        "# kodak_portra_160, kodak_portra_400, kodak_portra_800, kodak_portra_800_push1,\n"
        "# kodak_portra_800_push2, kodak_verita_200d, kodak_vision3_50d,\n"
        "# kodak_vision3_200t, kodak_vision3_250d or kodak_vision3_500t."},
    {"spektrafilm", "PrintAuto", SettingField::spektrafilmPrintAuto, SettingProfile::shared,
        "# Print: PrintAuto 0 or 1, the film's recommended paper when 1; Print, used when\n"
        "# PrintAuto is 0, by its spektrafilm profile: kodak_ultra_endura,\n"
        "# kodak_endura_premier, kodak_ektacolor_edge, kodak_supra_endura,\n"
        "# kodak_portra_endura, fujifilm_crystal_archive_typeii, kodak_2383 or kodak_2393."},
    {"spektrafilm", "Print", SettingField::spektrafilmPrint, SettingProfile::shared},
    {"spektrafilm", "HdrHeadroomAuto", SettingField::spektrafilmHdrHeadroomAuto, SettingProfile::hdr,
        "# HDR Headroom, HDR only: HdrHeadroomAuto 0 or 1, from Peak Brightness when 1;\n"
        "# HdrHeadroomEV 0.5 to 4 EV, used when HdrHeadroomAuto is 0."},
    {"spektrafilm", "HdrHeadroomEV", SettingField::spektrafilmHdrHeadroomEv, SettingProfile::hdr},
    {"spektrafilm", "FilmExposureEV", SettingField::spektrafilmFilmExposureEv, SettingProfile::shared,
        "# Film Exposure: -4 to 4 EV."},
    {"spektrafilm", "CouplersEnabled", SettingField::spektrafilmCouplersEnabled, SettingProfile::shared,
        "# Couplers: CouplersEnabled 0 or 1; CouplersAmount 0 to 1.25; SameLayerInhibition\n"
        "# 0 to 2; InterLayerInhibition 0 to 1.5."},
    {"spektrafilm", "CouplersAmount", SettingField::spektrafilmCouplersAmount, SettingProfile::shared},
    {"spektrafilm", "SameLayerInhibition", SettingField::spektrafilmSameLayerInhibition,
        SettingProfile::shared},
    {"spektrafilm", "InterLayerInhibition", SettingField::spektrafilmInterLayerInhibition,
        SettingProfile::shared},
    {"spektrafilm", "PrintAutoCompensation", SettingField::spektrafilmPrintAutoCompensation,
        SettingProfile::shared,
        "# Print: PrintAutoCompensation 0 or 1; PrintExposure 0.5 to 1.8; PrintYFilterCC and\n"
        "# PrintMFilterCC -40 to 40; PreflashExposure 0 to 0.05; PreflashYFilterCC and\n"
        "# PreflashMFilterCC -20 to 20."},
    {"spektrafilm", "PrintExposure", SettingField::spektrafilmPrintExposure, SettingProfile::shared},
    {"spektrafilm", "PrintYFilterCC", SettingField::spektrafilmPrintYFilterCc, SettingProfile::shared},
    {"spektrafilm", "PrintMFilterCC", SettingField::spektrafilmPrintMFilterCc, SettingProfile::shared},
    {"spektrafilm", "PreflashExposure", SettingField::spektrafilmPreflashExposure,
        SettingProfile::shared},
    {"spektrafilm", "PreflashYFilterCC", SettingField::spektrafilmPreflashYFilterCc,
        SettingProfile::shared},
    {"spektrafilm", "PreflashMFilterCC", SettingField::spektrafilmPreflashMFilterCc,
        SettingProfile::shared},
    {"spektrafilm", "GammaFactor", SettingField::spektrafilmGammaFactor, SettingProfile::shared,
        "# Advanced Print Chemistry: GammaFactor and GammaFactorSlow 0.5 to 1.25; GammaFactorFast,\n"
        "# GammaFactorRed, GammaFactorGreen and GammaFactorBlue 0.5 to 2; DeveloperExhaustion 0 to 1."},
    {"spektrafilm", "GammaFactorFast", SettingField::spektrafilmGammaFactorFast, SettingProfile::shared},
    {"spektrafilm", "GammaFactorSlow", SettingField::spektrafilmGammaFactorSlow, SettingProfile::shared},
    {"spektrafilm", "GammaFactorRed", SettingField::spektrafilmGammaFactorRed, SettingProfile::shared},
    {"spektrafilm", "GammaFactorGreen", SettingField::spektrafilmGammaFactorGreen,
        SettingProfile::shared},
    {"spektrafilm", "GammaFactorBlue", SettingField::spektrafilmGammaFactorBlue, SettingProfile::shared},
    {"spektrafilm", "DeveloperExhaustion", SettingField::spektrafilmDeveloperExhaustion,
        SettingProfile::shared},
    {"spektrafilm", "WhiteCorrection", SettingField::spektrafilmWhiteCorrection, SettingProfile::shared,
        "# Scanner: WhiteCorrection and BlackCorrection 0 or 1; WhiteLevel 0.9 to 0.995;\n"
        "# BlackLevel 0 to 0.05."},
    {"spektrafilm", "WhiteLevel", SettingField::spektrafilmWhiteLevel, SettingProfile::shared},
    {"spektrafilm", "BlackCorrection", SettingField::spektrafilmBlackCorrection, SettingProfile::shared},
    {"spektrafilm", "BlackLevel", SettingField::spektrafilmBlackLevel, SettingProfile::shared},
    {"spektrafilm", "AutomaticWeatherResponse", SettingField::spektrafilmWeatherResponse,
        SettingProfile::sdr, nullptr, nullptr, {}, {}, "SdrToneMapper"},
    {"spektrafilm", "GradeShare", SettingField::spektrafilmGradeShare, SettingProfile::shared,
        "# Grade Share: 0 to 100 percent of [Effects] VanillaColorGradingLuminance and\n"
        "# VanillaColorGradingColor kept while spektrafilm is selected."},
    {"Sigmoid", "ColorProcessing", SettingField::sigmoidColorProcessing, SettingProfile::shared,
        "# Color Processing: PerChannel or RgbRatio."},
    {"Sigmoid", "Contrast", SettingField::sigmoidContrast, SettingProfile::shared,
        "# Contrast: 0.7 to 3; Skew: -1 to 1; PreserveHue: 0 to 100 percent, PerChannel only;\n"
        "# TargetBlack: 0 to 100 hundredths of a percent of white."},
    {"Sigmoid", "Skew", SettingField::sigmoidSkew, SettingProfile::shared},
    {"Sigmoid", "PreserveHue", SettingField::sigmoidPreserveHue, SettingProfile::shared},
    {"Sigmoid", "TargetBlack", SettingField::sigmoidTargetBlack, SettingProfile::shared},
    {"Sigmoid", "RedAttenuation", SettingField::sigmoidRedAttenuation, SettingProfile::shared,
        "# PerChannel only: RedAttenuation, GreenAttenuation and BlueAttenuation 0 to 50 percent;\n"
        "# RedRotation, GreenRotation and BlueRotation -22.918 to 22.918 degrees;\n"
        "# RecoverPurity 0 to 100 percent."},
    {"Sigmoid", "GreenAttenuation", SettingField::sigmoidGreenAttenuation, SettingProfile::shared},
    {"Sigmoid", "BlueAttenuation", SettingField::sigmoidBlueAttenuation, SettingProfile::shared},
    {"Sigmoid", "RedRotation", SettingField::sigmoidRedRotation, SettingProfile::shared},
    {"Sigmoid", "GreenRotation", SettingField::sigmoidGreenRotation, SettingProfile::shared},
    {"Sigmoid", "BlueRotation", SettingField::sigmoidBlueRotation, SettingProfile::shared},
    {"Sigmoid", "RecoverPurity", SettingField::sigmoidRecoverPurity, SettingProfile::shared},
    {"Sigmoid", "Look", SettingField::sigmoidLook, SettingProfile::shared,
        "# Look: Standard, Aces100NitLike, NeutralGray, Reinhard or Smooth. Each look keeps its\n"
        "# own settings, with these keys and ranges, in its section below; the keys above are\n"
        "# Standard's."},
    {"Sigmoid", "AutomaticWeatherResponse", SettingField::sigmoidWeatherResponse, SettingProfile::sdr,
        nullptr, nullptr, {}, {}, "SdrToneMapper"},
#define FO4HDR_SIGMOID_LOOK_KEY(section, look, name, field, heading) \
    {section, name, SettingField::field, SettingProfile::shared, heading, heading, {}, {}, {}, look}
#define FO4HDR_SIGMOID_LOOK_KEYS(section, look, heading) \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "ColorProcessing", sigmoidColorProcessing, heading), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "Contrast", sigmoidContrast, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "Skew", sigmoidSkew, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "PreserveHue", sigmoidPreserveHue, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "TargetBlack", sigmoidTargetBlack, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RedAttenuation", sigmoidRedAttenuation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "GreenAttenuation", sigmoidGreenAttenuation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "BlueAttenuation", sigmoidBlueAttenuation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RedRotation", sigmoidRedRotation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "GreenRotation", sigmoidGreenRotation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "BlueRotation", sigmoidBlueRotation, nullptr), \
    FO4HDR_SIGMOID_LOOK_KEY(section, look, "RecoverPurity", sigmoidRecoverPurity, nullptr)
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidAces100NitLike", SigmoidLook::aces100NitLike,
        "# Aces100NitLike: sigmoid's ACES 100-nit Like look."),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidNeutralGray", SigmoidLook::neutralGray,
        "# NeutralGray: sigmoid's Neutral Gray look."),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidReinhard", SigmoidLook::reinhard, "# Reinhard: sigmoid's Reinhard look."),
    FO4HDR_SIGMOID_LOOK_KEYS("SigmoidSmooth", SigmoidLook::smooth, "# Smooth: sigmoid's Smooth look."),
#undef FO4HDR_SIGMOID_LOOK_KEYS
#undef FO4HDR_SIGMOID_LOOK_KEY
    {"flim", "Contrast", SettingField::flimContrast, SettingProfile::shared,
        "# Contrast: -1.5 to 1 stops on the print's exposure, with the scene re-timed to keep\n"
        "# middle gray; TargetBlack: 0 to 100 hundredths of a percent of white over the print's\n"
        "# own black; MidtoneSaturation: 0 to 200 percent."},
    {"flim", "TargetBlack", SettingField::flimTargetBlack, SettingProfile::shared},
    {"flim", "MidtoneSaturation", SettingField::flimMidtoneSaturation, SettingProfile::shared},
    {"flim", "HdrHeadroomAuto", SettingField::flimHdrHeadroomAuto, SettingProfile::hdr,
        "# HDR Headroom, HDR only: HdrHeadroomAuto 0 or 1, from Peak Brightness when 1;\n"
        "# HdrHeadroomEV 0.5 to 4 EV, used when HdrHeadroomAuto is 0."},
    {"flim", "HdrHeadroomEV", SettingField::flimHdrHeadroomEv, SettingProfile::hdr},
    {"flim", "PreExposureEV", SettingField::flimPreExposureEv, SettingProfile::shared,
        "# Pre-Formation: PreExposureEV 0 to 8 EV; PreFormationFilterRed, PreFormationFilterGreen\n"
        "# and PreFormationFilterBlue 0 to 1; PreFormationFilterStrength 0 to 100 percent."},
    {"flim", "PreFormationFilterRed", SettingField::flimPreFormationFilterRed, SettingProfile::shared},
    {"flim", "PreFormationFilterGreen", SettingField::flimPreFormationFilterGreen, SettingProfile::shared},
    {"flim", "PreFormationFilterBlue", SettingField::flimPreFormationFilterBlue, SettingProfile::shared},
    {"flim", "PreFormationFilterStrength", SettingField::flimPreFormationFilterStrength, SettingProfile::shared},
    {"flim", "RedAttenuation", SettingField::flimRedAttenuation, SettingProfile::shared,
        "# Extended Gamut: RedAttenuation, GreenAttenuation and BlueAttenuation 0 to 50 percent;\n"
        "# RedRotation, GreenRotation and BlueRotation -22.918 to 22.918 degrees; RedMultiplier,\n"
        "# GreenMultiplier and BlueMultiplier 0.8 to 1.25."},
    {"flim", "GreenAttenuation", SettingField::flimGreenAttenuation, SettingProfile::shared},
    {"flim", "BlueAttenuation", SettingField::flimBlueAttenuation, SettingProfile::shared},
    {"flim", "RedRotation", SettingField::flimRedRotation, SettingProfile::shared},
    {"flim", "GreenRotation", SettingField::flimGreenRotation, SettingProfile::shared},
    {"flim", "BlueRotation", SettingField::flimBlueRotation, SettingProfile::shared},
    {"flim", "RedMultiplier", SettingField::flimRedMultiplier, SettingProfile::shared},
    {"flim", "GreenMultiplier", SettingField::flimGreenMultiplier, SettingProfile::shared},
    {"flim", "BlueMultiplier", SettingField::flimBlueMultiplier, SettingProfile::shared},
    {"flim", "FilmExposureEV", SettingField::flimFilmExposureEv, SettingProfile::shared,
        "# Film: FilmExposureEV 2 to 9 EV; FilmDensity 2 to 10. Print: PrintExposureEV 3 to 9 EV;\n"
        "# PrintDensity 10 to 50; PrintBacklightRed, PrintBacklightGreen and PrintBacklightBlue\n"
        "# 0.8 to 1.25."},
    {"flim", "FilmDensity", SettingField::flimFilmDensity, SettingProfile::shared},
    {"flim", "PrintExposureEV", SettingField::flimPrintExposureEv, SettingProfile::shared},
    {"flim", "PrintDensity", SettingField::flimPrintDensity, SettingProfile::shared},
    {"flim", "PrintBacklightRed", SettingField::flimPrintBacklightRed, SettingProfile::shared},
    {"flim", "PrintBacklightGreen", SettingField::flimPrintBacklightGreen, SettingProfile::shared},
    {"flim", "PrintBacklightBlue", SettingField::flimPrintBacklightBlue, SettingProfile::shared},
    {"flim", "ToeX", SettingField::flimToeX, SettingProfile::shared,
        "# Curve: ToeX 0.38 to 0.48; ToeY 0.2 to 0.34; ShoulderX 0.55 to 0.65; ShoulderY 0.7 to\n"
        "# 0.85; Log2Minimum -14 to -6 EV; Log2Maximum 18 to 26 EV."},
    {"flim", "ToeY", SettingField::flimToeY, SettingProfile::shared},
    {"flim", "ShoulderX", SettingField::flimShoulderX, SettingProfile::shared},
    {"flim", "ShoulderY", SettingField::flimShoulderY, SettingProfile::shared},
    {"flim", "Log2Minimum", SettingField::flimLog2Minimum, SettingProfile::shared},
    {"flim", "Log2Maximum", SettingField::flimLog2Maximum, SettingProfile::shared},
    {"flim", "PostFormationFilterRed", SettingField::flimPostFormationFilterRed, SettingProfile::shared,
        "# Post-Formation: PostFormationFilterRed, PostFormationFilterGreen and\n"
        "# PostFormationFilterBlue 0 to 1; PostFormationFilterStrength 0 to 100 percent;\n"
        "# LuminanceWeightRed, LuminanceWeightGreen and LuminanceWeightBlue 0.05 to 1."},
    {"flim", "PostFormationFilterGreen", SettingField::flimPostFormationFilterGreen, SettingProfile::shared},
    {"flim", "PostFormationFilterBlue", SettingField::flimPostFormationFilterBlue, SettingProfile::shared},
    {"flim", "PostFormationFilterStrength", SettingField::flimPostFormationFilterStrength, SettingProfile::shared},
    {"flim", "LuminanceWeightRed", SettingField::flimLuminanceWeightRed, SettingProfile::shared},
    {"flim", "LuminanceWeightGreen", SettingField::flimLuminanceWeightGreen, SettingProfile::shared},
    {"flim", "LuminanceWeightBlue", SettingField::flimLuminanceWeightBlue, SettingProfile::shared},
    {"flim", "Look", SettingField::flimLook, SettingProfile::shared,
        "# Look: Standard, Nostalgia or Silver. Each look keeps its own settings, with these keys\n"
        "# and ranges, in its section below; the keys above are Standard's."},
    {"flim", "AutomaticWeatherResponse", SettingField::flimWeatherResponse, SettingProfile::sdr,
        nullptr, nullptr, {}, {}, "SdrToneMapper"},
#define FO4HDR_FLIM_LOOK_KEY(section, look, name, field, profile, heading) \
    {section, name, SettingField::field, SettingProfile::profile, heading, heading, {}, {}, {}, {}, look}
#define FO4HDR_FLIM_LOOK_KEYS(section, look, heading) \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Contrast", flimContrast, shared, heading), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "TargetBlack", flimTargetBlack, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "MidtoneSaturation", flimMidtoneSaturation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "HdrHeadroomAuto", flimHdrHeadroomAuto, hdr, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "HdrHeadroomEV", flimHdrHeadroomEv, hdr, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreExposureEV", flimPreExposureEv, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterRed", flimPreFormationFilterRed, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterGreen", flimPreFormationFilterGreen, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PreFormationFilterBlue", flimPreFormationFilterBlue, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY( \
        section, look, "PreFormationFilterStrength", flimPreFormationFilterStrength, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedAttenuation", flimRedAttenuation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenAttenuation", flimGreenAttenuation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueAttenuation", flimBlueAttenuation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedRotation", flimRedRotation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenRotation", flimGreenRotation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueRotation", flimBlueRotation, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "RedMultiplier", flimRedMultiplier, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "GreenMultiplier", flimGreenMultiplier, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "BlueMultiplier", flimBlueMultiplier, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "FilmExposureEV", flimFilmExposureEv, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "FilmDensity", flimFilmDensity, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintExposureEV", flimPrintExposureEv, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintDensity", flimPrintDensity, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightRed", flimPrintBacklightRed, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightGreen", flimPrintBacklightGreen, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PrintBacklightBlue", flimPrintBacklightBlue, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ToeX", flimToeX, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ToeY", flimToeY, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ShoulderX", flimShoulderX, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "ShoulderY", flimShoulderY, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Log2Minimum", flimLog2Minimum, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "Log2Maximum", flimLog2Maximum, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterRed", flimPostFormationFilterRed, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterGreen", flimPostFormationFilterGreen, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "PostFormationFilterBlue", flimPostFormationFilterBlue, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY( \
        section, look, "PostFormationFilterStrength", flimPostFormationFilterStrength, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightRed", flimLuminanceWeightRed, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightGreen", flimLuminanceWeightGreen, shared, nullptr), \
    FO4HDR_FLIM_LOOK_KEY(section, look, "LuminanceWeightBlue", flimLuminanceWeightBlue, shared, nullptr)
    FO4HDR_FLIM_LOOK_KEYS("flimNostalgia", FlimLook::nostalgia, "# Nostalgia: flim's Nostalgia look."),
    FO4HDR_FLIM_LOOK_KEYS("flimSilver", FlimLook::silver, "# Silver: flim's Silver look."),
#undef FO4HDR_FLIM_LOOK_KEYS
#undef FO4HDR_FLIM_LOOK_KEY
#define FO4HDR_BASECURVE_NUMBER(name, member, profile, minimum, maximum) \
    {"BouhonBaseCurve", name, SettingField::basecurveNumber, SettingProfile::profile, nullptr, nullptr, {}, {}, {}, {}, \
        {}, &BasecurveParameters::member, {}, {minimum, maximum}}
    {"BouhonBaseCurve", "Workflow", SettingField::basecurveWorkflow, SettingProfile::shared,
        "# BouhonBaseCurve: Christian Bouhon's base curve from libre-dt-lab, whose settings its\n"
        "# workflows share. Workflow: CinematicDRT, Dynamic or Kinematic; Kinematic and Dynamic fit\n"
        "# ACES 1 (Narkowicz's and Hill's fits) and in HDR run the ACES 1.1 tone scale."},
    {"BouhonBaseCurve", "Look", SettingField::basecurveLook, SettingProfile::shared,
        "# Look: Neutral, NaturalLook, Portrait, Vibrant, Nature, BlueSky, SoftWarm, Soft,\n"
        "# DeepCool, AuthenticCinema or BrightAtmosphere. LookIntensity and HighlightRollOff: 0 to\n"
        "# 100 percent; HighlightGain, ShadowCorrection and SaturationBalance: -75 to 75 percent;\n"
        "# Contrast, SaturationBoost and HighlightHueSat: -100 to 100 percent. ShadowCorrection\n"
        "# acts in Kinematic and Dynamic, Contrast in Cinematic DRT."},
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
    {"BouhonBaseCurve", "GamutCompression", SettingField::basecurveNumber, SettingProfile::shared,
        "# GamutCompression, CyanThreshold, MagentaThreshold, YellowThreshold, CyanLimit,\n"
        "# MagentaLimit and YellowLimit: 0 to 100 percent; the thresholds and limits act on colors\n"
        "# low in red (cyan), green (magenta) and blue (yellow).",
        nullptr, {}, {}, {}, {}, {}, &BasecurveParameters::gamutCompressionPercent, {},
        {0.0, kMaximumBasecurveGamutPercent}},
    FO4HDR_BASECURVE_NUMBER("CyanThreshold", cyanThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("MagentaThreshold", magentaThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("YellowThreshold", yellowThresholdPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("CyanLimit", cyanLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("MagentaLimit", magentaLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    FO4HDR_BASECURVE_NUMBER("YellowLimit", yellowLimitPercent, shared, 0.0, kMaximumBasecurveGamutPercent),
    {"BouhonBaseCurve", "PreserveColor", SettingField::basecurvePreserveColor, SettingProfile::shared,
        "# PreserveColor, Kinematic and Dynamic: 0 or 1; 1 keeps the hue of colors past the display's\n"
        "# range and darkens them, 0 moves them toward gray of the same brightness."},
    {"BouhonBaseCurve", "HdrHeadroomAuto", SettingField::basecurveHdrHeadroomAuto, SettingProfile::hdr,
        "# HdrHeadroomAuto, HDR only, Cinematic DRT: 1 sets the headroom from Peak Brightness;\n"
        "# HdrHeadroomEV: 0.5 to 4 stops over its 100-nit SDR white."},
    FO4HDR_BASECURVE_NUMBER("HdrHeadroomEV", hdrHeadroomEv, hdr, kMinimumBasecurveHdrHeadroomEv,
        kMaximumBasecurveHdrHeadroomEv),
    {"BouhonBaseCurve", "AutomaticWeatherResponse", SettingField::basecurveWeatherResponse, SettingProfile::sdr},
#undef FO4HDR_BASECURVE_NUMBER
#define FO4HDR_DCF_NUMBER(name, member, minimum, maximum) \
    {"3DCF", name, SettingField::dcfNumber, SettingProfile::shared, nullptr, nullptr, {}, {}, {}, {}, {}, {}, \
        &DcfParameters::member, {minimum, maximum}}
    {"3DCF", "Look", SettingField::dcfLook, SettingProfile::shared,
        "# 3DCF: libre-dt-lab's 3D Colorimetric Film; SDR takes its sRGB display target.\n"
        "# Look: as [BouhonBaseCurve]'s, or Monochrome. LookIntensity, HighlightRollOff,\n"
        "# DesaturationThreshold, ChromaticBoost, GamutKnee and GamutSteepness: 0 to 100 percent;\n"
        "# Contrast, HighlightHueRotation, Gamma and Vibrance: -100 to 100 percent; CurvePeak:\n"
        "# -50 to 100 percent; ToePower and ShoulderPower: -75 to 200 percent; ContrastPivot:\n"
        "# -49 to 49 percent."},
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
    {"3DCF", "PreserveColor", SettingField::dcfPreserveColor, SettingProfile::shared,
        "# PreserveColor: 0 or 1, as [BouhonBaseCurve]'s."},
    {"3DCF", "AutomaticWeatherResponse", SettingField::dcfWeatherResponse, SettingProfile::sdr},
    {"ColorProcessing", "Method", SettingField::colorProcessingMethod, SettingProfile::shared,
        "# Color Processing: ToneMapper keeps the tone mapper's own color; EVILS, LPM or MaxRGB\n"
        "# tone map each color's brightness and keep its hue. SDR's Vanilla keeps its own."},
    {"ColorProcessingEVILS", "Amount", SettingField::evilsAmount, SettingProfile::shared,
        "# Amount: 0 to 100 percent, the strength of the method; 0 keeps the tone mapper's color."},
    {"ColorProcessingLPM", "Amount", SettingField::lpmAmount, SettingProfile::shared,
        "# Amount: as [ColorProcessingEVILS]'s."},
    {"ColorProcessingLPM", "CrosstalkRed", SettingField::crosstalkRed, SettingProfile::shared,
        "# Crosstalk: CrosstalkRed, CrosstalkGreen and CrosstalkBlue, 0.0078125 to 1, each\n"
        "# channel's share of the white added to too-bright colors. Only their ratios matter;\n"
        "# equal values fade straight to white, as EVILS does."},
    {"ColorProcessingLPM", "CrosstalkGreen", SettingField::crosstalkGreen, SettingProfile::shared},
    {"ColorProcessingLPM", "CrosstalkBlue", SettingField::crosstalkBlue, SettingProfile::shared},
    {"ColorProcessingMaxRGB", "Amount", SettingField::maxRgbAmount, SettingProfile::shared,
        "# Amount: as [ColorProcessingEVILS]'s."},
    {"ColorProcessingMaxRGB", "PathToWhite", SettingField::pathToWhite, SettingProfile::shared,
        "# Path to White: 0 to 100 percent, how early bright colors fade to white; 0 never\n"
        "# fades them."},
    {"ColorProcessingMaxRGB", "CrossSaturation", SettingField::crossSaturation, SettingProfile::shared,
        "# Cross Saturation: 1 to 32, saturation kept on the path to white by raising each\n"
        "# color's brighter channels first; 1 fades straight to white."},
    {"LocalToneMapping", "Enabled", SettingField::localToneMappingEnabled, SettingProfile::shared,
        "# Local Tone Mapping: 0 or 1, exposure fusion before the tone mapper. ShadowExposure and\n"
        "# HighlightExposure: 0 to 4 EV; MiddleGrayOffsetEV: -2 to 2 EV; ShadowThreshold and\n"
        "# HighlightThreshold: 0 to 4 EV; RegionalContrast: 0 to 100 percent."},
    {"LocalToneMapping", "ShadowExposure", SettingField::localToneMappingShadowExposure, SettingProfile::shared},
    {"LocalToneMapping", "HighlightExposure", SettingField::localToneMappingHighlightExposure, SettingProfile::shared},
    {"LocalToneMapping", "MiddleGrayOffsetEV", SettingField::localToneMappingMiddleGray, SettingProfile::shared},
    {"LocalToneMapping", "ShadowThreshold", SettingField::localToneMappingShadowThreshold, SettingProfile::shared},
    {"LocalToneMapping", "HighlightThreshold", SettingField::localToneMappingHighlightThreshold, SettingProfile::shared},
    {"LocalToneMapping", "RegionalContrast", SettingField::localToneMappingRegionalContrast, SettingProfile::shared},
    {"Precision", "RenderPrecision", SettingField::renderPrecision, SettingProfile::global,
        "# Render Precision, HDR only: High, Medium or Low; applies at game start. Medium keeps\n"
        "# the two lighting buffers and Low every scene target at the game's own 11-bit instead\n"
        "# of 16-bit: half the memory per target, with possible banding in smooth gradients.\n"
        "# Hosted Presentation keeps the game's own precision."},
    {"Precision", "Dithering", SettingField::dithering, SettingProfile::global,
        "# Dithering: faint static noise that hides banding in smooth gradients. In HDR it\n"
        "# dithers the HDR10 output; with Render Precision Low, Hosted Presentation or SDR\n"
        "# mode it also dithers the lower-precision buffers Isotope writes. Applies at once."},
    {"Image", "ColorGradingMethod", SettingField::colorGradingMethod, SettingProfile::hdr,
        "# Grading Method, HDR only: RgbRatio or Affine."},
    {"Image", "ColorGradingCurve", SettingField::colorGradingCurve, SettingProfile::hdr,
        "# Grading Curve, HDR only: Gamma22 or sRGB. Gamma22 keeps the look's\n"
        "# deeper shadows; sRGB lifts graded shadows."},
    {"Image", "ExposureEV", SettingField::exposureEv, SettingProfile::shared,
        "# Exposure: -4 to 4 EV.",
        "# No ColorGradingMethod or ColorGradingCurve: they apply only to HDR."},
    {"Image", "Contrast", SettingField::contrast, SettingProfile::shared,
        "# -100 to 100, except ContrastPreserveColor: 0 or 1, ContrastMidpointEV: -3 to 3 EV,\n"
        "# and Saturation, HighlightSaturation and ShadowSaturation: 0 to 200 percent."},
    {"Image", "ContrastPreserveColor", SettingField::contrastPreserveColor, SettingProfile::shared},
    {"Image", "ShadowContrast", SettingField::shadowContrast, SettingProfile::shared},
    {"Image", "HighlightContrast", SettingField::highlightContrast, SettingProfile::shared},
    {"Image", "ContrastMidpointEV", SettingField::contrastMidpointEv, SettingProfile::shared},
    {"Image", "Blacks", SettingField::blacks, SettingProfile::shared},
    {"Image", "Highlights", SettingField::highlights, SettingProfile::shared},
    {"Image", "Shadows", SettingField::shadows, SettingProfile::shared},
    {"Image", "Saturation", SettingField::saturation, SettingProfile::shared},
    {"Image", "HighlightSaturation", SettingField::highlightSaturation, SettingProfile::shared},
    {"Image", "ShadowSaturation", SettingField::shadowSaturation, SettingProfile::shared},
    {"Image", "Temperature", SettingField::temperature, SettingProfile::shared},
    {"Image", "Tint", SettingField::tint, SettingProfile::shared},
    {"Image", "SaturationMethod", SettingField::saturationMethod, SettingProfile::shared,
        "# SaturationMethod: Luminance or Perceptual. ColorBoost and Density: 0 to 100\n"
        "# percent; DensityRange: -100 (darks) to 100 (brights);\n"
        "# DensityPreserveLuminance: 0 or 1."},
    {"Image", "ColorBoost", SettingField::colorBoost, SettingProfile::shared},
    {"Image", "Density", SettingField::density, SettingProfile::shared},
    {"Image", "DensityRange", SettingField::densityRange, SettingProfile::shared},
    {"Image", "DensityPreserveLuminance", SettingField::densityPreserveLuminance,
        SettingProfile::shared},
    {"Image", "SplitToneShadowHue", SettingField::splitToneShadowHue, SettingProfile::shared,
        "# Split Tone hues: 0 to 360 degrees; strengths and Smoothness: 0 to 100 percent;\n"
        "# Balance: -100 to 100; PreserveLuminance: 0 or 1."},
    {"Image", "SplitToneShadowStrength", SettingField::splitToneShadowStrength,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightHue", SettingField::splitToneHighlightHue,
        SettingProfile::shared},
    {"Image", "SplitToneHighlightStrength", SettingField::splitToneHighlightStrength,
        SettingProfile::shared},
    {"Image", "SplitToneBalance", SettingField::splitToneBalance, SettingProfile::shared},
    {"Image", "SplitToneSmoothness", SettingField::splitToneSmoothness, SettingProfile::shared},
    {"Image", "SplitTonePreserveLuminance", SettingField::splitTonePreserveLuminance,
        SettingProfile::shared},
    {"Image", "OffsetRed", SettingField::colorBalanceOffsetRed, SettingProfile::shared,
        "# Color Balance per channel: Offset -0.02 to 0.02; Power and Slope 0.5 to 2."},
    {"Image", "OffsetGreen", SettingField::colorBalanceOffsetGreen, SettingProfile::shared},
    {"Image", "OffsetBlue", SettingField::colorBalanceOffsetBlue, SettingProfile::shared},
    {"Image", "PowerRed", SettingField::colorBalancePowerRed, SettingProfile::shared},
    {"Image", "PowerGreen", SettingField::colorBalancePowerGreen, SettingProfile::shared},
    {"Image", "PowerBlue", SettingField::colorBalancePowerBlue, SettingProfile::shared},
    {"Image", "SlopeRed", SettingField::colorBalanceSlopeRed, SettingProfile::shared},
    {"Image", "SlopeGreen", SettingField::colorBalanceSlopeGreen, SettingProfile::shared},
    {"Image", "SlopeBlue", SettingField::colorBalanceSlopeBlue, SettingProfile::shared},
    {"PerHue", "Enabled", SettingField::perHueEnabled, SettingProfile::shared,
        "# Strength: 0 to 100 percent. HueRange: 0 (narrow) to 100 (wide) percent;\n"
        "# SaturationMask: -100 (dull) to 100 (saturated); ValueMask: -100 (darks) to\n"
        "# 100 (brights). Per color, Hue: -10 to 10 degrees; Saturation: 50 to 150\n"
        "# percent; Brightness: -100 to 100."},
    {"PerHue", "Strength", SettingField::perHueStrength, SettingProfile::shared, nullptr, nullptr,
        "Amount"},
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
    {"Effects", "VanillaColorGradingLuminance", SettingField::vanillaColorGradingLuminance,
        SettingProfile::shared,
        "# 0 to 100 percent. The menu shows VanillaColorGradingLuminance and\n"
        "# VanillaColorGradingColor as Grade Luminance and Grade Color. The Fallback\n"
        "# Grade keys apply only while Weather Response is on, to the scenes it does not\n"
        "# cover, as a share of those two.",
        nullptr, "VanillaColorGradingStrength"},
    {"Effects", "VanillaColorGradingColor", SettingField::vanillaColorGradingColor,
        SettingProfile::shared, nullptr, nullptr, "VanillaColorGradingStrength"},
    {"Effects", "FallbackGradeLuminance", SettingField::fallbackGradeLuminance,
        SettingProfile::shared, nullptr, nullptr, "VanillaGradeLuminanceStrength"},
    {"Effects", "FallbackGradeColor", SettingField::fallbackGradeColor,
        SettingProfile::shared, nullptr, nullptr, "VanillaGradeColorStrength"},
    {"Effects", "BloomStrength", SettingField::bloomStrength, SettingProfile::shared},
    {"Effects", "DistanceBlurStrength", SettingField::distanceBlurStrength, SettingProfile::shared,
        "# Distance Blur Strength: 0 to 100 percent of the game's distance blur, also behind the\n"
        "# Pip-Boy; 0 removes it."},
    {"WeatherLutResponse", "Enabled", SettingField::weatherEnabled, SettingProfile::shared,
        "# Weather Response: one automatic, fixed response per weather ImageSpace.\n"
        "# While Weather Response is off, only VanillaColorGradingLuminance and\n"
        "# VanillaColorGradingColor set how much grading applies.\n"
        "# Base, Minimum and Maximum: 0 to 100 percent, Minimum not above Maximum.\n"
        "# Gain: 0 to 2. Intercept and the four weights: -1000 to 1000.\n"
        "# The menu shows Base as Baseline, Gain as Response Amount, Minimum and Maximum\n"
        "# as Minimum and Maximum Retention, and ColorChange as Sunlight Color Change."},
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
    {"Debug", "TraceRenderPipeline", SettingField::traceRenderPipeline, SettingProfile::global,
        "# Developer diagnostics; each has an effect only with DeveloperMode=1.\n"
        "# Logs a draw and Present trace: Ctrl+Shift+F11 captures eight frames; with HDR\n"
        "# on, Ctrl+Alt+Shift+F11 captures up to the first black frame."},
    {"Debug", "MeasurePerformance", SettingField::measurePerformance, SettingProfile::global,
        "# Logs CPU and GPU frame times after a save; runs only at exactly 2560x1440."},
    {"Debug", "DeveloperHdr10Reference", SettingField::developerHdr10Reference,
        SettingProfile::global,
        "# Replaces the tone mapper with a fixed reference: scene 1.0 maps to 203 nits."},
    {"Debug", "ForceHdrSwapChainFailure", SettingField::forceHdrSwapChainFailure,
        SettingProfile::global,
        "# Fails HDR swap-chain creation once to test the fallback to the original one."},
};

// The file comment, written before [General].
constexpr const char* kFileComment =
    "# Isotope settings. Isotope rewrites this file each time the game starts:\n"
    "# it adds new settings, corrects invalid values, and removes unknown\n"
    "# settings and added comments. Corrections are listed in FO4Isotope.log.\n"
    "# Edit this file only while the game is closed.";

// SDR profile sections reuse their HDR section's key names.
struct SdrProfileSection { std::string_view sdr; std::string_view base; };
constexpr std::array kSdrProfileSections{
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
    SdrProfileSection{"SdrBouhonBaseCurve", "BouhonBaseCurve"},
    SdrProfileSection{"Sdr3DCF", "3DCF"},
    SdrProfileSection{"SdrColorProcessing", "ColorProcessing"},
    SdrProfileSection{"SdrColorProcessingEVILS", "ColorProcessingEVILS"},
    SdrProfileSection{"SdrColorProcessingLPM", "ColorProcessingLPM"},
    SdrProfileSection{"SdrColorProcessingMaxRGB", "ColorProcessingMaxRGB"},
    SdrProfileSection{"SdrLocalToneMapping", "LocalToneMapping"},
    SdrProfileSection{"SdrImage", "Image"},
    SdrProfileSection{"SdrPerHue", "PerHue"},
    SdrProfileSection{"SdrEffects", "Effects"},
    SdrProfileSection{"SdrWeatherLutResponse", "WeatherLutResponse"}};

[[nodiscard]] constexpr std::string_view SdrProfileSectionName(std::string_view base) noexcept
{
    for (const auto& entry : kSdrProfileSections)
        if (entry.base == base) return entry.sdr;
    return {};
}

// Sections renamed after a release; a launch still reads the released name.
struct FormerSection { std::string_view current; std::string_view former; };
constexpr std::array kFormerSections{
    FormerSection{"GlobalToneMapping", "ToneMapper"},
    FormerSection{"SdrGlobalToneMapping", "SdrToneMapper"},
    FormerSection{"PerHue", "SelectiveColor"},
    FormerSection{"SdrPerHue", "SdrSelectiveColor"},
    FormerSection{"Precision", "Performance"}};

[[nodiscard]] constexpr std::string_view FormerSectionName(std::string_view current) noexcept
{
    for (const auto& entry : kFormerSections)
        if (entry.current == current) return entry.former;
    return {};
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

[[nodiscard]] constexpr char AsciiLower(char value) noexcept
{
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

[[nodiscard]] constexpr bool EqualsIgnoreCase(std::string_view left, std::string_view right) noexcept
{
    return std::ranges::equal(left, right,
        [](char first, char second) { return AsciiLower(first) == AsciiLower(second); });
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

[[nodiscard]] double* SpektrafilmNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    auto& film = configuration.toneMapperParameters.spektrafilm;
    struct Target { SettingField key; double* value; };
    const Target targets[]{
        {SettingField::spektrafilmHdrHeadroomEv, &film.hdrHeadroomEv},
        {SettingField::spektrafilmFilmExposureEv, &film.filmExposureEv},
        {SettingField::spektrafilmCouplersAmount, &film.couplersAmount},
        {SettingField::spektrafilmSameLayerInhibition, &film.sameLayerInhibition},
        {SettingField::spektrafilmInterLayerInhibition, &film.interLayerInhibition},
        {SettingField::spektrafilmPrintExposure, &film.printExposure},
        {SettingField::spektrafilmPrintYFilterCc, &film.printYFilterCc},
        {SettingField::spektrafilmPrintMFilterCc, &film.printMFilterCc},
        {SettingField::spektrafilmPreflashExposure, &film.preflashExposure},
        {SettingField::spektrafilmPreflashYFilterCc, &film.preflashYFilterCc},
        {SettingField::spektrafilmPreflashMFilterCc, &film.preflashMFilterCc},
        {SettingField::spektrafilmGammaFactor, &film.gammaFactor},
        {SettingField::spektrafilmGammaFactorFast, &film.gammaFactorFast},
        {SettingField::spektrafilmGammaFactorSlow, &film.gammaFactorSlow},
        {SettingField::spektrafilmGammaFactorRed, &film.gammaFactorRed},
        {SettingField::spektrafilmGammaFactorGreen, &film.gammaFactorGreen},
        {SettingField::spektrafilmGammaFactorBlue, &film.gammaFactorBlue},
        {SettingField::spektrafilmDeveloperExhaustion, &film.developerExhaustion},
        {SettingField::spektrafilmWhiteLevel, &film.whiteLevel},
        {SettingField::spektrafilmBlackLevel, &film.blackLevel},
        {SettingField::spektrafilmGradeShare, &configuration.spektrafilmGradeSharePercent},
    };
    const auto found = std::ranges::find(targets, key, &Target::key);
    return found == std::end(targets) ? nullptr : found->value;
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

struct EffectsField { SettingField key; double HdrSettings::* value; };
constexpr EffectsField kEffectsFields[]{
    {SettingField::vanillaColorGradingLuminance, &HdrSettings::vanillaColorGradingLuminancePercent},
    {SettingField::vanillaColorGradingColor, &HdrSettings::vanillaColorGradingColorPercent},
    {SettingField::fallbackGradeLuminance, &HdrSettings::fallbackGradeLuminancePercent},
    {SettingField::fallbackGradeColor, &HdrSettings::fallbackGradeColorPercent},
    {SettingField::bloomStrength, &HdrSettings::bloomStrengthPercent},
    {SettingField::distanceBlurStrength, &HdrSettings::distanceBlurStrengthPercent},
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
};

// The Colors page's saturations, Color Boost, Density, Split Tone and Color Balance,
// Local Tone Mapping's and Color Processing's sliders, and the [Effects] section's.
[[nodiscard]] double* ColorNumericTarget(HdrSettings& configuration, SettingField key) noexcept
{
    auto& split = configuration.splitTone;
    auto& [red, green, blue] = configuration.colorBalance;
    struct Target { SettingField key; double* value; };
    const auto handling = std::ranges::find(kColorProcessingFields, key, &ColorProcessingField::key);
    if (handling != std::end(kColorProcessingFields)) return &(configuration.colorProcessing.*handling->value);
    const auto local = std::ranges::find(kLocalToneMappingFields, key, &LocalToneMappingField::key);
    if (local != std::end(kLocalToneMappingFields)) return &(configuration.localToneMapping.*local->value);
    const auto effect = std::ranges::find(kEffectsFields, key, &EffectsField::key);
    if (effect != std::end(kEffectsFields)) return &(configuration.*effect->value);
    const Target targets[]{
        {SettingField::saturation, &configuration.saturationPercent},
        {SettingField::highlightSaturation, &configuration.highlightSaturationPercent},
        {SettingField::shadowSaturation, &configuration.shadowSaturationPercent},
        {SettingField::colorBoost, &configuration.colorBoostPercent},
        {SettingField::density, &configuration.densityPercent},
        {SettingField::densityRange, &configuration.densityRange},
        {SettingField::splitToneShadowHue, &split.shadowHueDegrees},
        {SettingField::splitToneShadowStrength, &split.shadowStrengthPercent},
        {SettingField::splitToneHighlightHue, &split.highlightHueDegrees},
        {SettingField::splitToneHighlightStrength, &split.highlightStrengthPercent},
        {SettingField::splitToneBalance, &split.balance},
        {SettingField::splitToneSmoothness, &split.smoothnessPercent},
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
    {SettingField::exposureEv, {kMinimumSceneExposureEv, kMaximumSceneExposureEv}},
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
    {SettingField::saturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::highlightSaturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::shadowSaturation, {kMinimumSaturationPercent, kMaximumSaturationPercent}},
    {SettingField::colorBoost, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::density, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneShadowHue, {0.0, kMaximumHueDegrees}},
    {SettingField::splitToneShadowStrength, {kMinimumColorPercent, kMaximumColorPercent}},
    {SettingField::splitToneHighlightHue, {0.0, kMaximumHueDegrees}},
    {SettingField::splitToneHighlightStrength, {kMinimumColorPercent, kMaximumColorPercent}},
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
    {SettingField::distanceBlurStrength, {kMinimumDistanceBlurStrengthPercent, kMaximumDistanceBlurStrengthPercent}},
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
};

[[nodiscard]] constexpr std::array<double, 2> NumericRange(SettingField key) noexcept
{
    const auto found = std::ranges::find(kConfigurationRanges, key, &ConfigurationRange::key);
    return found == std::end(kConfigurationRanges) ?
        std::array{kMinimumImageAdjustment, kMaximumImageAdjustment} : found->range;
}

// A key's own range, else its field's, with the SDR AgX Middle Gray and GT7 Shoulder
// Start limits in SDR.
[[nodiscard]] constexpr std::array<double, 2> KeyNumericRange(const SettingKey& key, bool sdr) noexcept
{
    if (key.range[0] < key.range[1]) return key.range;
    constexpr std::array middleGray{SettingField::agxMiddleGrayEv, SettingField::punchyMiddleGrayEv};
    if (sdr && std::ranges::find(middleGray, key.field) != middleGray.end())
        return {kMinimumAgxMiddleGrayEv, kMaximumSdrAgxMiddleGrayEv};
    if (sdr && key.field == SettingField::gt7ShoulderStart)
        return {kMinimumSdrGt7ShoulderStart, kMaximumGt7ShoulderStart};
    return NumericRange(key.field);
}

// The switches both profiles hold.
bool* ProfileBooleanTarget(HdrSettings& profile, SettingField key) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    auto& film = profile.toneMapperParameters.spektrafilm;
    struct Target { SettingField key; bool* value; };
    const Target targets[]{
        {SettingField::weatherEnabled, &profile.weatherGradeResponse.enabled},
        {SettingField::perHueEnabled, &profile.perHue.enabled},
        {SettingField::splitTonePreserveLuminance, &profile.splitTone.preserveLuminance},
        {SettingField::contrastPreserveColor, &profile.contrastPreserveColor},
        {SettingField::densityPreserveLuminance, &profile.densityPreserveLuminance},
        {SettingField::localToneMappingEnabled, &profile.localToneMapping.enabled},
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
        {SettingField::enabled, &parsed.enabled},
        {SettingField::developerMode, &parsed.developerMode},
        {SettingField::traceRenderPipeline, &parsed.traceRenderPipeline},
        {SettingField::measurePerformance, &parsed.measurePerformance},
        {SettingField::developerHdr10Reference, &parsed.developerHdr10Reference},
        {SettingField::forceHdrSwapChainFailure, &parsed.forceHdrSwapChainFailure},
        {SettingField::sdrEnabled, &parsed.sdrEnabled}, {SettingField::dithering, &parsed.interfaceSettings.dithering},
        {SettingField::hostedPresentation, &parsed.hostedPresentation}};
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

[[nodiscard]] double* KeyNumber(PluginConfiguration& stored, const SettingKey& key, bool sdr) noexcept
{
    if (key.openDrtLook != OpenDrtLook::standard)
        return OpenDrtLookNumericTarget(Profile(stored, sdr), key.field, key.openDrtLook);
    if (key.sigmoidLook != SigmoidLook::standard)
        return SigmoidFieldTarget(SigmoidLookParameters(Profile(stored, sdr).toneMapperParameters, key.sigmoidLook),
            key.field);
    if (key.flimLook != FlimLook::standard) return FlimFieldTarget(FlimLookSettings(stored, key, sdr), key.field);
    auto& parameters = Profile(stored, sdr).toneMapperParameters;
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

[[nodiscard]] std::string FormatNumber(double value, bool precise)
{
    std::array<char, 64> buffer{};
    auto* const end = buffer.data() + buffer.size();
    const auto result = precise ?
        std::to_chars(buffer.data(), end, value) :
        std::to_chars(buffer.data(), end, value, std::chars_format::fixed, 3);
    // Fixed notation overflows only far outside every range. Returning nothing
    // lets CanonicalNumber keep the value, which the clamp then bounds.
    if (result.ec != std::errc{}) return {};
    std::string text(buffer.data(), result.ptr);
    if (!precise)
    {
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
    }
    return text == "-0" ? std::string{"0"} : text;
}

[[nodiscard]] std::optional<double> ParseNumber(std::string_view text) noexcept
{
    // from_chars takes no plus sign; strip one, but not before a minus sign.
    if (text.starts_with('+') && !text.starts_with("+-")) text.remove_prefix(1);
    double number{};
    const auto* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(number))
        return std::nullopt;
    return number;
}

// The value its saved text reads back as, so the file and the settings agree.
[[nodiscard]] double CanonicalNumber(double value, bool precise)
{
    return precise ? value : ParseNumber(FormatNumber(value, false)).value_or(value);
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

// The SDR profile adds the vanilla curve. BouhonBaseCurve reads as its first workflow
// until the resolver applies its Workflow key.
[[nodiscard]] bool ParseAlgorithm(std::string_view text,
    ProductionToneMapperAlgorithm& target, bool sdr) noexcept
{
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

// A tone mapper's look or color processing, or spektrafilm's film or print by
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
    if (field == SettingField::sigmoidColorProcessing)
        return ParseChoice<SigmoidColorProcessing, kSigmoidColorProcessingCount>(
            text, SigmoidLookParameters(parameters, key.sigmoidLook).colorProcessing);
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
    if (field == SettingField::sigmoidColorProcessing)
        return ToString(SigmoidLookParameters(parameters, key.sigmoidLook).colorProcessing);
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
        applied.accepted = ParseAlgorithm(text, profile.productionAlgorithm, sdr);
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
    case SettingField::renderPrecision:
        applied.accepted = ParseChoice<RenderPrecision, 3>(text, stored.renderPrecision);
        break;
    default:
        return std::nullopt;
    }
    return applied;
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
    case SettingField::renderPrecision: return ToString(stored.renderPrecision);
    default: return std::nullopt;
    }
}

[[nodiscard]] std::string FormatSetting(PluginConfiguration& stored,
    const SettingKey& key, bool sdr)
{
    if (const auto* number = KeyNumber(stored, key, sdr)) return FormatNumber(*number, IsPreciseNumber(key.field));
    const auto& profile = Profile(stored, sdr);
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
        KeepMaximumsAboveMinimums(stored, false);
        KeepMaximumsAboveMinimums(stored, true);
        KeepWhiteLevelsAtPeak(stored);
        for (const bool sdr : {false, true}) FollowBasecurveWorkflow(Profile(stored, sdr));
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
        if (found.text == nullptr) return Record(ConfigurationRepairKind::added, section, key.name, {});
        consumed_.emplace_back(found.section, found.name);
        const auto applied = ApplySetting(stored, key, sdr, found.text);
        if (!applied.accepted)
            return Record(ConfigurationRepairKind::defaulted, section, key.name, found.text);
        if (found.Former(section, key) || applied.formerName)
            Record(ConfigurationRepairKind::renamed, section, key.name, found.text);
        if (applied.clamped) Record(ConfigurationRepairKind::clamped, section, key.name, found.text);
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

    // Menu & HUD White and Video White must not exceed Peak Brightness.
    void KeepWhiteLevelsAtPeak(PluginConfiguration& stored)
    {
        auto& output = Profile(stored, false);
        struct White { double& nits; std::string_view key; };
        for (const auto& [nits, key] : {White{output.uiPaperWhiteNits, "UiPaperWhiteNits"},
                 White{output.videoWhiteNits, "VideoWhiteNits"}})
        {
            if (nits <= output.displayPeakNits) continue;
            Record(ConfigurationRepairKind::clamped, "Output", key, FormatNumber(nits, true));
            nits = output.displayPeakNits;
        }
    }

    void RecordDroppedEntries()
    {
        CSimpleIniA::TNamesDepend sections;
        ini_.GetAllSections(sections);
        sections.sort(CSimpleIniA::Entry::LoadOrder());
        for (const auto& section : sections)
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
};

// Missing or invalid keys keep these: production HDR and SDR mode requested, diagnostics off.
[[nodiscard]] PluginConfiguration StoredDefaults() noexcept
{
    PluginConfiguration stored{};
    static_cast<HdrSettings&>(stored) = HdrSettings{};
    stored.enabled = true;
    stored.sdrEnabled = true;
    return stored;
}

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
    configuration.interfaceSettings = {configuration.enabled, configuration.hostedPresentation,
        configuration.renderPrecision, configuration.interfaceSettings.dithering};
    return configuration;
}

void Require(SI_Error result)
{
    if (result < 0) throw std::runtime_error("SimpleIni could not build the INI.");
}

// Adds the keys of one pass in table order, each with its comment.
void AddKeys(CSimpleIniA& ini, PluginConfiguration& values, RenderPass pass)
{
    const auto sdr = pass == RenderPass::sdr;
    for (const auto& key : kSettingKeys)
    {
        if (!InRenderPass(key, pass)) continue;
        const auto text = FormatSetting(values, key, sdr);
        Require(ini.SetValue(SectionOf(key, sdr).data(), key.name.data(), text.c_str(),
            sdr ? key.sdrComment : key.comment));
    }
}

}  // namespace

PluginConfiguration FallbackPluginConfiguration() noexcept
{
    PluginConfiguration fallback{};
    fallback.sdrEnabled = true;
    fallback.configurationDefaults = true;
    fallback.interfaceSettings.hdrEnabled = false;
    return fallback;
}

std::string RenderPluginConfiguration(const PluginConfiguration& stored)
{
    auto values = stored;  // the field accessors return mutable references
    CSimpleIniA ini;
    ini.SetUnicode(true);
    ini.SetSpaces(false);
    // SimpleIni takes its file comment only from loaded text.
    const std::string_view fileComment{kFileComment};
    Require(ini.LoadData(fileComment.data(), fileComment.size()));
    for (const auto pass : {RenderPass::hdr, RenderPass::sdr, RenderPass::debug})
        AddKeys(ini, values, pass);
    std::string text;
    Require(ini.Save(text, false));
    return text;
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

std::string_view ToString(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    // The INI's tokens, in enumeration order; Bouhon BaseCurve's three workflows share one,
    // and its Workflow key selects among them.
    constexpr std::array<std::string_view, kProductionToneMapperAlgorithmCount> names{"ACES2", "AgX", "GT7",
        "Vanilla", "OpenDRT", "spektrafilm", "Sigmoid", "flim", "BouhonBaseCurve", "BouhonBaseCurve",
        "BouhonBaseCurve", "3DCF"};
    const auto index = static_cast<std::size_t>(algorithm);
    return index < names.size() ? names[index] : "unknown";
}

std::string_view ToString(
    ColorGradingMethod method) noexcept
{
    switch (method)
    {
    case ColorGradingMethod::rgbRatio: return "RgbRatio";
    case ColorGradingMethod::affine: return "Affine";
    }
    return "unknown";
}

std::string_view ToString(
    ColorGradingCurve curve) noexcept
{
    switch (curve)
    {
    case ColorGradingCurve::gamma22: return "Gamma22";
    case ColorGradingCurve::srgb: return "sRGB";
    }
    return "unknown";
}

std::string_view ToString(SaturationMethod method) noexcept
{
    switch (method)
    {
    case SaturationMethod::luminance: return "Luminance";
    case SaturationMethod::perceptual: return "Perceptual";
    }
    return "unknown";
}

std::string_view ToString(AgxLook look) noexcept
{
    switch (look)
    {
    case AgxLook::standard: return "Standard";
    case AgxLook::punchy: return "Punchy";
    }
    return "unknown";
}

std::string_view ToString(OpenDrtLook look) noexcept
{
    switch (look)
    {
    case OpenDrtLook::standard: return "Standard";
    case OpenDrtLook::arriba: return "Arriba";
    case OpenDrtLook::sylvan: return "Sylvan";
    case OpenDrtLook::colorful: return "Colorful";
    case OpenDrtLook::aery: return "Aery";
    case OpenDrtLook::dystopic: return "Dystopic";
    case OpenDrtLook::umbra: return "Umbra";
    }
    return "unknown";
}

std::string_view ToString(SigmoidLook look) noexcept
{
    switch (look)
    {
    case SigmoidLook::standard: return "Standard";
    case SigmoidLook::aces100NitLike: return "Aces100NitLike";
    case SigmoidLook::neutralGray: return "NeutralGray";
    case SigmoidLook::reinhard: return "Reinhard";
    case SigmoidLook::smooth: return "Smooth";
    }
    return "unknown";
}

std::string_view ToString(FlimLook look) noexcept
{
    switch (look)
    {
    case FlimLook::standard: return "Standard";
    case FlimLook::nostalgia: return "Nostalgia";
    case FlimLook::silver: return "Silver";
    }
    return "unknown";
}

std::string_view ToString(SigmoidColorProcessing processing) noexcept
{
    return processing == SigmoidColorProcessing::rgbRatio ? "RgbRatio" : "PerChannel";
}

std::string_view ToString(RenderPrecision precision) noexcept
{
    switch (precision)
    {
    case RenderPrecision::high: return "High";
    case RenderPrecision::medium: return "Medium";
    case RenderPrecision::low: return "Low";
    }
    return "unknown";
}

std::string_view ToString(PluginConfigurationError error) noexcept
{
    switch (error)
    {
    case PluginConfigurationError::none: return "none";
    case PluginConfigurationError::fileUnavailable: return "file-unavailable";
    }
    return "unknown";
}

std::string_view ToString(ConfigurationRepairKind kind) noexcept
{
    switch (kind)
    {
    case ConfigurationRepairKind::added: return "added";
    case ConfigurationRepairKind::renamed: return "renamed";
    case ConfigurationRepairKind::defaulted: return "defaulted";
    case ConfigurationRepairKind::clamped: return "clamped";
    case ConfigurationRepairKind::dropped: return "dropped";
    }
    return "unknown";
}

}  // namespace fo4hdr
