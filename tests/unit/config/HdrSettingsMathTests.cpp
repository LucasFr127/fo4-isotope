// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>

namespace fo4hdr::tests {

void TestLiveSettingsThreads()
{
    // Startup/load Presents may migrate before a production draw exists.
    FO4HDR_CHECK(LiveSettingsFrameThreadsCompatible(0, false, 101));
    FO4HDR_CHECK(LiveSettingsFrameThreadsCompatible(0, false, 202));
    FO4HDR_CHECK(LiveSettingsFrameThreadsCompatible(202, false, 202));
    FO4HDR_CHECK(!LiveSettingsFrameThreadsCompatible(101, false, 202));
    FO4HDR_CHECK(!LiveSettingsFrameThreadsCompatible(202, true, 202));
    // A later compatible frame recovers after a prior mismatch.
    FO4HDR_CHECK(LiveSettingsFrameThreadsCompatible(202, false, 202));
}

void TestDefaultSettingsValues()
{
    FO4HDR_CHECK(kMaximumSelectiveExposureEv == 2.0);
    const HdrSettings defaults{};
    FO4HDR_CHECK(ValidateHdrSettings(defaults) ==
        HdrSettingsValidationError::none);
    FO4HDR_CHECK(defaults.productionAlgorithm ==
        ProductionToneMapperAlgorithm::gt7);
    FO4HDR_CHECK(defaults.toneMapperParameters == ToneMapperParameters{});
    FO4HDR_CHECK(defaults.toneMapperParameters.acesLookIntensity == 1.0);
    FO4HDR_CHECK(defaults.toneMapperParameters.acesShadowLift == 0.7);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.acesLookIntensity == 1.0);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.acesShadowLift == 0.7);
    FO4HDR_CHECK(defaults.toneMapperParameters.agxMiddleGrayEv == 0.0);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.agxMiddleGrayEv == 0.0);
    FO4HDR_CHECK(defaults.toneMapperParameters.agxContrast == 2.4);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.agxContrast == 2.4);
    FO4HDR_CHECK(defaults.toneMapperParameters.agxHdrPurity == 0.5);
    FO4HDR_CHECK(defaults.toneMapperParameters.agxHdrShoulderPower == 2.0);
    FO4HDR_CHECK(defaults.toneMapperParameters.gt7ToeStrength == 1.28);
    FO4HDR_CHECK(defaults.toneMapperParameters.gt7ShoulderStart == 0.444);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.gt7ShoulderStart == 0.444);
    FO4HDR_CHECK(defaults.toneMapperParameters.gt7ColorBlend == 0.6);
    FO4HDR_CHECK(defaults.toneMapperParameters.gt7ShoulderHardness == 0.25);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.gt7ShoulderHardness == 0.01);
    // OpenDRT's Standard look, in HDR and SDR.
    FO4HDR_CHECK(defaults.toneMapperParameters.openDrtMiddleGrayNits == 16.5);
    FO4HDR_CHECK(defaults.toneMapperParameters.openDrtContrast == 1.75);
    FO4HDR_CHECK(defaults.toneMapperParameters.openDrtShadowToe == 0.003);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.openDrtMiddleGrayNits == 13.1);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.openDrtContrast == 1.67);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.openDrtShadowToe == 0.1);
    for (const auto& parameters : {defaults.toneMapperParameters, kDefaultSdrToneMapperParameters})
        FO4HDR_CHECK(parameters.openDrtHdrPurity == 0.5);
    // 3DCF: upstream's defaults in HDR, its own tone settings in SDR, Preserve Color off in both.
    FO4HDR_CHECK(defaults.toneMapperParameters.dcf == DcfParameters{});
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.dcf == kDefaultSdrDcfParameters);
    FO4HDR_CHECK(kDefaultSdrDcfParameters.curvePeakPercent == -50.0);
    FO4HDR_CHECK(kDefaultSdrDcfParameters.gammaPercent == -15.6);
    FO4HDR_CHECK(!kDefaultSdrDcfParameters.preserveColor);
    FO4HDR_CHECK(defaults.fallbackGradeLuminancePercent == 87.0);
    FO4HDR_CHECK(defaults.fallbackGradeColorPercent == 87.0);
    FO4HDR_CHECK(defaults.bloomStrengthPercent == 100.0);
    FO4HDR_CHECK(defaults.distanceBlurStrengthPercent == 100.0);
}

// The operators an SDR profile can select besides the game's curve.
constexpr std::array kSdrOperators{ProductionToneMapperAlgorithm::aces2,
    ProductionToneMapperAlgorithm::agX, ProductionToneMapperAlgorithm::gt7,
    ProductionToneMapperAlgorithm::openDrt, ProductionToneMapperAlgorithm::spektrafilm,
    ProductionToneMapperAlgorithm::sigmoid, ProductionToneMapperAlgorithm::flim,
    ProductionToneMapperAlgorithm::kinematic, ProductionToneMapperAlgorithm::dynamic,
    ProductionToneMapperAlgorithm::cinematicDrt, ProductionToneMapperAlgorithm::dcf};

// The SDR-only switches: by default an SDR operator turns the weather response on
// while Vanilla does not, and each operator follows only its own switch.
void CheckSdrOperatorSwitches(const HdrSettings& sdr)
{
    for (const auto algorithm : kSdrOperators)
    {
        auto selected = sdr;
        selected.productionAlgorithm = algorithm;
        FO4HDR_CHECK(EffectiveWeatherGradeResponse(selected).enabled);
        FO4HDR_CHECK(!selected.weatherGradeResponse.enabled);
        FO4HDR_CHECK(!SdrGradeControlsNeutral(selected));
        selected.sdrOperatorWeatherResponse.fill(false);
        OperatorWeatherResponse(selected, algorithm) = true;
        FO4HDR_CHECK(EffectiveWeatherGradeResponse(selected).enabled);
        selected.sdrOperatorWeatherResponse.fill(true);
        OperatorWeatherResponse(selected, algorithm) = false;
        FO4HDR_CHECK(!EffectiveWeatherGradeResponse(selected).enabled);
    }
    FO4HDR_CHECK(!EffectiveWeatherGradeResponse(sdr).enabled);
    // The HDR profile keeps its own weather setting.
    auto hdr = HdrSettings{};
    hdr.weatherGradeResponse.enabled = false;
    FO4HDR_CHECK(!EffectiveWeatherGradeResponse(hdr).enabled);
}

// The Fallback Grade counts only while the weather response is on, including the
// response an SDR operator turns on.
void CheckFallbackGradeNeedsResponse(const HdrSettings& sdr)
{
    auto fallbackOnly = sdr;
    fallbackOnly.fallbackGradeLuminancePercent = 90.0;
    fallbackOnly.fallbackGradeColorPercent = 0.0;
    FO4HDR_CHECK(SdrGradeControlsNeutral(fallbackOnly));
    FO4HDR_CHECK(EffectiveFallbackGrade(fallbackOnly) == ResolvedLutGrade{});
    auto operatorOn = fallbackOnly;
    operatorOn.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
    FO4HDR_CHECK(EffectiveFallbackGrade(operatorOn) == (ResolvedLutGrade{90.0, 0.0}));
    FO4HDR_CHECK(DeriveHdrSettingsMath(operatorOn).fallbackGradeColorRemoval == 1.0);
    fallbackOnly.weatherGradeResponse.enabled = true;
    FO4HDR_CHECK(EffectiveFallbackGrade(fallbackOnly) == (ResolvedLutGrade{90.0, 0.0}));
}

// Edits with nothing to draw keep the SDR scene pass neutral.
void CheckSdrEditsWithoutEffect(const HdrSettings& sdr)
{
    // Enabled Per Hue with neutral regions has no effect to draw.
    auto perHue = sdr;
    perHue.perHue.enabled = true;
    FO4HDR_CHECK(SdrSceneControlsNeutral(perHue));
    // Contrast Midpoint alone only moves the pivot.
    auto midpoint = sdr;
    midpoint.contrastMidpointEv = 1.0;
    FO4HDR_CHECK(SdrSceneControlsNeutral(midpoint));
    // Preserve Color, the Saturation method, Density Range, the Split Tone hues, Balance,
    // Smoothness and both Preserve Luminance switches only shape a neutral control here.
    auto shaping = sdr;
    shaping.contrastPreserveColor = false;
    shaping.saturationMethod = SaturationMethod::perceptual;
    shaping.densityRange = 50.0;
    shaping.densityPreserveLuminance = true;
    shaping.splitTone.shadowHueDegrees = 90.0;
    shaping.splitTone.balance = -40.0;
    shaping.splitTone.smoothnessPercent = 20.0;
    shaping.splitTone.preserveLuminance = true;
    FO4HDR_CHECK(SdrSceneControlsNeutral(shaping));
    using Edit = void (*)(HdrSettings&);
    for (const Edit edit : {Edit{[](HdrSettings& s) { s.colorBoostPercent = 1.0; }},
             Edit{[](HdrSettings& s) { s.densityPercent = 1.0; }},
             Edit{[](HdrSettings& s) { s.splitTone.shadowStrengthPercent = 1.0; }},
             Edit{[](HdrSettings& s) { s.splitTone.highlightStrengthPercent = 1.0; }},
             Edit{[](HdrSettings& s) { s.colorBalance[0].slope = 1.01; }},
             Edit{[](HdrSettings& s) { s.colorBalance[1].power = 0.99; }},
             Edit{[](HdrSettings& s) { s.colorBalance[2].offset = 0.001; }}})
    {
        auto edited = sdr;
        edit(edited);
        FO4HDR_CHECK(!SdrSceneControlsNeutral(edited) && SdrGradeControlsNeutral(edited));
    }
}

// The SDR defaults: GT7 with its own Weather Response, Local Tone Mapping on with a lower
// Highlight Threshold than HDR's, and SDR's Response Amounts.
void CheckSdrDefaults(const HdrSettings& sdr)
{
    FO4HDR_CHECK(sdr.productionAlgorithm == ProductionToneMapperAlgorithm::gt7);
    FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::none);
    FO4HDR_CHECK(sdr.bloomStrengthPercent == 100.0);
    FO4HDR_CHECK(sdr.distanceBlurStrengthPercent == 100.0);
    FO4HDR_CHECK(sdr.fallbackGradeLuminancePercent == 87.0);
    FO4HDR_CHECK(sdr.fallbackGradeColorPercent == 87.0);
    FO4HDR_CHECK(!sdr.weatherGradeResponse.enabled && EffectiveWeatherGradeResponse(sdr).enabled);
    FO4HDR_CHECK(sdr.weatherGradeResponse.luminance.gain == 0.60 && sdr.weatherGradeResponse.color.gain == 0.75);
    FO4HDR_CHECK(sdr.localToneMapping.enabled && sdr.localToneMapping.highlightThresholdEv == 1.6);
    FO4HDR_CHECK(sdr.localToneMapping.regionalContrastPercent == 100.0);
    const HdrSettings hdr{};
    FO4HDR_CHECK(hdr.localToneMapping.enabled && hdr.localToneMapping.highlightThresholdEv == 3.0);
    FO4HDR_CHECK(hdr.localToneMapping.regionalContrastPercent == 100.0);
    FO4HDR_CHECK(hdr.weatherGradeResponse.luminance.gain == 0.60 && hdr.weatherGradeResponse.color.gain == 0.75);
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
}

void TestSdrProfileDefaults()
{
    const auto defaults = DefaultSdrSettings();
    CheckSdrDefaults(defaults);
    // The game's own image: Vanilla without Local Tone Mapping.
    auto sdr = defaults;
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    // The Vanilla curve belongs to the SDR profile; operators join it once selectable.
    FO4HDR_CHECK(ValidateHdrSettings(sdr) == HdrSettingsValidationError::unsupportedAlgorithm);
    for (const auto algorithm : kSdrOperators)
    {
        auto selected = sdr;
        selected.productionAlgorithm = algorithm;
        FO4HDR_CHECK(ValidateProfileSettings(selected, true) ==
            (IsSelectableSdrToneMapper(algorithm) ? HdrSettingsValidationError::none :
                HdrSettingsValidationError::unsupportedAlgorithm));
        // An SDR profile that selects an operator keeps its scene controls.
        selected.exposureEv = 1.0;
        FO4HDR_CHECK(DeriveHdrSettingsMath(selected).sceneExposureMultiplier == 2.0);
    }
    auto brighter = sdr;
    brighter.exposureEv = 1.0;
    FO4HDR_CHECK(DeriveHdrSettingsMath(brighter).sceneExposureMultiplier == 2.0);
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr) && SdrGradeControlsNeutral(sdr));
    // The HDR defaults change the vanilla image, so SDR keeps its own profile.
    FO4HDR_CHECK(!SdrSceneControlsNeutral(HdrSettings{}));
    FO4HDR_CHECK(!SdrGradeControlsNeutral(HdrSettings{}));
    FO4HDR_CHECK(HdrSettingsProfiles{}.sdr == defaults);

    using Edit = void (*)(HdrSettings&);
    const auto sceneOnly = [&sdr](Edit edit) {
        auto settings = sdr;
        edit(settings);
        return !SdrSceneControlsNeutral(settings) && SdrGradeControlsNeutral(settings);
    };
    const auto gradeOnly = [&sdr](Edit edit) {
        auto settings = sdr;
        edit(settings);
        return SdrSceneControlsNeutral(settings) && !SdrGradeControlsNeutral(settings);
    };
    for (const Edit edit : {Edit{[](HdrSettings& s) { s.exposureEv = 0.1; }},
             Edit{[](HdrSettings& s) {
                 s.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
                 OperatorWeatherResponse(s, ProductionToneMapperAlgorithm::agX) = false;
             }},
             Edit{[](HdrSettings& s) { s.bloomStrengthPercent = 99.0; }},
             Edit{[](HdrSettings& s) { s.contrast = 1.0; }},
             Edit{[](HdrSettings& s) { s.shadowContrast = 1.0; }},
             Edit{[](HdrSettings& s) { s.highlightContrast = -1.0; }},
             Edit{[](HdrSettings& s) { s.blacks = -1.0; }},
             Edit{[](HdrSettings& s) { s.highlights = 1.0; }},
             Edit{[](HdrSettings& s) { s.shadows = 1.0; }},
             Edit{[](HdrSettings& s) { s.saturationPercent = 101.0; }},
             Edit{[](HdrSettings& s) { s.highlightSaturationPercent = 99.0; }},
             Edit{[](HdrSettings& s) { s.shadowSaturationPercent = 101.0; }},
             Edit{[](HdrSettings& s) { s.temperature = 1.0; }},
             Edit{[](HdrSettings& s) { s.tint = -1.0; }},
             Edit{[](HdrSettings& s) {
                 s.perHue.enabled = true;
                 s.perHue.regions[2].brightness = 10.0;
             }}})
        FO4HDR_CHECK(sceneOnly(edit));
    for (const Edit edit : {
             Edit{[](HdrSettings& s) { s.vanillaColorGradingLuminancePercent = 50.0; }},
             Edit{[](HdrSettings& s) { s.vanillaColorGradingColorPercent = 50.0; }},
             Edit{[](HdrSettings& s) { s.weatherGradeResponse.enabled = true; }}})
        FO4HDR_CHECK(gradeOnly(edit));
    CheckSdrEditsWithoutEffect(sdr);
    CheckSdrOperatorSwitches(sdr);
    CheckFallbackGradeNeedsResponse(sdr);
}

// SDR operator limits apply even while the operator is not selected.
void TestSdrOperatorLimits()
{
    const auto sdr = DefaultSdrSettings();
    // AgX can only lower middle gray at the SDR white.
    auto raisedGray = sdr;
    raisedGray.toneMapperParameters.agxMiddleGrayEv = 0.1;
    FO4HDR_CHECK(ValidateProfileSettings(raisedGray, true) ==
        HdrSettingsValidationError::toneMapperParametersOutOfRange);
    raisedGray.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    raisedGray.toneMapperParameters.gt7ShoulderStart = kMinimumGt7ShoulderStart;
    FO4HDR_CHECK(ValidateHdrSettings(raisedGray) == HdrSettingsValidationError::none);
    // SDR GT7 may start its shoulder below the HDR minimum, at the default Toe End.
    FO4HDR_CHECK(sdr.toneMapperParameters == kDefaultSdrToneMapperParameters);
    auto toeEndShoulder = sdr;
    toeEndShoulder.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    toeEndShoulder.toneMapperParameters.gt7ShoulderStart = kMinimumSdrGt7ShoulderStart;
    FO4HDR_CHECK(ValidateProfileSettings(toeEndShoulder, true) == HdrSettingsValidationError::none);
    FO4HDR_CHECK(ValidateHdrSettings(toeEndShoulder) ==
        HdrSettingsValidationError::toneMapperParametersOutOfRange);
    toeEndShoulder.toneMapperParameters.gt7ShoulderStart = kMinimumSdrGt7ShoulderStart - 0.001;
    FO4HDR_CHECK(ValidateProfileSettings(toeEndShoulder, true) ==
        HdrSettingsValidationError::toneMapperParametersOutOfRange);
}

void TestSettingsEquality()
{
    const HdrSettings defaults{};
    auto settingsCopy = defaults;
    FO4HDR_CHECK(settingsCopy == defaults);
    settingsCopy.perHue.regions[0].hueDegrees = 1.0;
    FO4HDR_CHECK(settingsCopy != defaults);
    settingsCopy.perHue = defaults.perHue;
    FO4HDR_CHECK(settingsCopy == defaults);
    settingsCopy.weatherGradeResponse.color.gain = 0.5;
    FO4HDR_CHECK(settingsCopy != defaults);
    settingsCopy.weatherGradeResponse = defaults.weatherGradeResponse;
    FO4HDR_CHECK(settingsCopy == defaults);

    const HdrInterfaceSettings interfaceDefaults{};
    auto interfaceCopy = interfaceDefaults;
    FO4HDR_CHECK(interfaceCopy == interfaceDefaults);
    interfaceCopy.hdrEnabled = false;
    FO4HDR_CHECK(interfaceCopy != interfaceDefaults);
    interfaceCopy = interfaceDefaults;
    interfaceCopy.renderPrecision = RenderPrecision::low;
    FO4HDR_CHECK(interfaceCopy != interfaceDefaults);
    interfaceCopy = interfaceDefaults;
    FO4HDR_CHECK(interfaceCopy == interfaceDefaults);

    const PluginConfiguration configurationDefaults{};
    auto configurationCopy = configurationDefaults;
    FO4HDR_CHECK(configurationCopy == configurationDefaults);
    configurationCopy.perHue.regions[0].hueDegrees = 1.0;
    FO4HDR_CHECK(configurationCopy != configurationDefaults);
    configurationCopy = configurationDefaults;
    FO4HDR_CHECK(configurationCopy == configurationDefaults);
    configurationCopy.interfaceSettings.hdrEnabled = false;
    FO4HDR_CHECK(configurationCopy != configurationDefaults);
    configurationCopy = configurationDefaults;
    configurationCopy.renderPrecision = RenderPrecision::low;
    FO4HDR_CHECK(configurationCopy != configurationDefaults);
    configurationCopy = configurationDefaults;
    configurationCopy.developerMode = true;
    FO4HDR_CHECK(configurationCopy != configurationDefaults);
    configurationCopy = configurationDefaults;
    FO4HDR_CHECK(configurationCopy == configurationDefaults);

    const auto equalityNan = std::numeric_limits<double>::quiet_NaN();
    auto nanSettingsLeft = defaults;
    auto nanSettingsRight = defaults;
    nanSettingsLeft.exposureEv = equalityNan;
    nanSettingsRight.exposureEv = equalityNan;
    FO4HDR_CHECK(nanSettingsLeft != nanSettingsRight);
    auto nanConfigurationLeft = configurationDefaults;
    auto nanConfigurationRight = configurationDefaults;
    nanConfigurationLeft.sceneExposureMultiplier = equalityNan;
    nanConfigurationRight.sceneExposureMultiplier = equalityNan;
    FO4HDR_CHECK(nanConfigurationLeft != nanConfigurationRight);
}

void TestActiveOperatorParameters()
{
    ToneMapperParameters parameters{};
    parameters.acesLookIntensity = 0.25;
    parameters.acesShadowLift = 0.75;
    parameters.agxMiddleGrayEv = 0.25;
    parameters.agxContrast = 3.0;
    parameters.agxHdrPurity = 0.6;
    parameters.agxHdrShoulderPower = 2.1;
    parameters.gt7ToeStrength = 1.5;
    parameters.gt7ShoulderStart = 0.55;
    parameters.gt7ColorBlend = 0.25;
    parameters.openDrtMiddleGrayNits = 20.0;
    parameters.openDrtContrast = 1.2;
    parameters.openDrtShadowToe = 0.05;
    parameters.openDrtHdrPurity = 0.9;
    auto active = ActiveToneMapperParameters(
        ProductionToneMapperAlgorithm::aces2, parameters);
    FO4HDR_CHECK(active.acesLookIntensity == 0.25);
    FO4HDR_CHECK(active.acesShadowLift == 0.75);
    FO4HDR_CHECK(active.agxContrast == ToneMapperParameters{}.agxContrast);
    FO4HDR_CHECK(active.gt7ToeStrength ==
        ToneMapperParameters{}.gt7ToeStrength);
    FO4HDR_CHECK(active.openDrtContrast == ToneMapperParameters{}.openDrtContrast);
    active = ActiveToneMapperParameters(
        ProductionToneMapperAlgorithm::agX, parameters);
    FO4HDR_CHECK(active.acesLookIntensity ==
        ToneMapperParameters{}.acesLookIntensity);
    FO4HDR_CHECK(active.acesShadowLift == ToneMapperParameters{}.acesShadowLift);
    FO4HDR_CHECK(active.agxMiddleGrayEv == 0.25);
    FO4HDR_CHECK(active.agxContrast == 3.0);
    FO4HDR_CHECK(active.agxHdrPurity == 0.6);
    FO4HDR_CHECK(active.agxHdrShoulderPower == 2.1);
    FO4HDR_CHECK(active.gt7ColorBlend ==
        ToneMapperParameters{}.gt7ColorBlend);
    active = ActiveToneMapperParameters(
        ProductionToneMapperAlgorithm::gt7, parameters);
    FO4HDR_CHECK(active.acesLookIntensity ==
        ToneMapperParameters{}.acesLookIntensity);
    FO4HDR_CHECK(active.agxContrast == ToneMapperParameters{}.agxContrast);
    FO4HDR_CHECK(active.gt7ToeStrength == 1.5);
    FO4HDR_CHECK(active.gt7ShoulderStart == 0.55);
    FO4HDR_CHECK(active.gt7ColorBlend == 0.25);
    FO4HDR_CHECK(active.openDrtMiddleGrayNits == ToneMapperParameters{}.openDrtMiddleGrayNits);
    active = ActiveToneMapperParameters(
        ProductionToneMapperAlgorithm::openDrt, parameters);
    FO4HDR_CHECK(active.gt7ToeStrength == ToneMapperParameters{}.gt7ToeStrength);
    FO4HDR_CHECK(active.agxContrast == ToneMapperParameters{}.agxContrast);
    FO4HDR_CHECK(active.openDrtMiddleGrayNits == 20.0);
    FO4HDR_CHECK(active.openDrtContrast == 1.2);
    FO4HDR_CHECK(active.openDrtShadowToe == 0.05);
    FO4HDR_CHECK(active.openDrtHdrPurity == 0.9);
    FO4HDR_CHECK(ActiveToneMapperParameters(
        static_cast<ProductionToneMapperAlgorithm>(0xFF), parameters) ==
        ToneMapperParameters{});
}

// Each AgX look keeps its own settings: only the selected one names the table,
// and every look stays within its own ranges whether selected or not.
void TestAgxLookSettings()
{
    using enum ProductionToneMapperAlgorithm;
    const ToneMapperParameters parameters{};
    FO4HDR_CHECK(parameters.agxLook == AgxLook::standard);
    FO4HDR_CHECK(parameters.agxLooks == kDefaultAgxLooks);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.agxLooks == kDefaultSdrAgxLooks);
    const auto punchy = AgxLookSlot(AgxLook::punchy);
    FO4HDR_CHECK(kDefaultAgxLooks[punchy].lookIntensity == 1.0 &&
        kDefaultAgxLooks[punchy].shadowLift == 0.44);
    FO4HDR_CHECK(kDefaultSdrAgxLooks[punchy].lookIntensity == 0.75 &&
        kDefaultSdrAgxLooks[punchy].shadowLift == 0.33);
    FO4HDR_CHECK(SelectedAgxParameters(parameters) == StandardAgxParameters(parameters));
    // Editing another look leaves the selected look's table key alone.
    auto edited = parameters;
    edited.agxLooks[punchy].contrast = 2.3;
    FO4HDR_CHECK(ActiveToneMapperParameters(agX, edited) == ActiveToneMapperParameters(agX, parameters));
    // A selected look's key holds only that look's settings.
    edited.agxLook = AgxLook::punchy;
    edited.agxContrast = 3.0;
    const auto active = ActiveToneMapperParameters(agX, edited);
    FO4HDR_CHECK(active.agxLook == AgxLook::punchy && active.agxLooks[punchy].contrast == 2.3);
    FO4HDR_CHECK(active.agxContrast == ToneMapperParameters{}.agxContrast);
    FO4HDR_CHECK(SelectedAgxParameters(edited).contrast == 2.3);
    // Applying a key keeps the destination's Standard settings.
    auto destination = parameters;
    destination.agxContrast = 2.9;
    CopySelectedAgxParameters(edited, destination);
    FO4HDR_CHECK(destination.agxLook == AgxLook::punchy && destination.agxLooks[punchy].contrast == 2.3);
    FO4HDR_CHECK(destination.agxContrast == 2.9);
    // An unselected look out of range fails, whichever operator is selected.
    FO4HDR_CHECK(ValidateToneMapperParameters(agX, parameters));
    auto outOfRange = parameters;
    outOfRange.agxLooks[punchy].contrast = 2.0;
    FO4HDR_CHECK(!ValidateToneMapperParameters(agX, outOfRange));
    HdrSettings settings{};
    settings.productionAlgorithm = gt7;
    settings.toneMapperParameters = outOfRange;
    FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::toneMapperParametersOutOfRange);
    // SDR keeps every look's Middle Gray at or below neutral.
    auto sdr = DefaultSdrSettings();
    sdr.toneMapperParameters.agxLooks[punchy].middleGrayEv = 0.1;
    FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::toneMapperParametersOutOfRange);
    // A look outside the enumeration fails closed; a profile refuses a look not offered.
    auto unknown = parameters;
    unknown.agxLook = static_cast<AgxLook>(kAgxLookCount);
    FO4HDR_CHECK(!ValidateToneMapperParameters(agX, unknown));
    HdrSettings unoffered{};
    unoffered.toneMapperParameters.agxLook = unknown.agxLook;
    FO4HDR_CHECK(ValidateHdrSettings(unoffered) == HdrSettingsValidationError::unsupportedAgxLook);
    unoffered.toneMapperParameters.agxLook = AgxLook::punchy;
    FO4HDR_CHECK(ValidateHdrSettings(unoffered) == (IsSelectableAgxLook(AgxLook::punchy, false) ?
        HdrSettingsValidationError::none : HdrSettingsValidationError::unsupportedAgxLook));
}

// Whether every OpenDRT look starts at its profile's Standard Middle Gray and
// Purity, at full Look Intensity.
[[nodiscard]] bool LooksStartAtStandard(const ToneMapperParameters& profile) noexcept
{
    return std::ranges::all_of(profile.openDrtLooks, [&](const OpenDrtLookParameters& look) {
        return look.middleGrayNits == profile.openDrtMiddleGrayNits &&
            look.hdrPurity == profile.openDrtHdrPurity && look.lookIntensity == 1.0;
    });
}

// OpenDRT's looks follow the AgX looks' rules: each keeps its own settings at its
// own Contrast and Toe and at full Look Intensity, a table's key holds only the
// selected look's, and every look's settings stay valid.
void TestOpenDrtLookSettings()
{
    using enum ProductionToneMapperAlgorithm;
    const ToneMapperParameters parameters{};
    FO4HDR_CHECK(parameters.openDrtLook == OpenDrtLook::standard);
    FO4HDR_CHECK(parameters.openDrtLooks == kDefaultOpenDrtLooks);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.openDrtLooks == kDefaultSdrOpenDrtLooks);
    FO4HDR_CHECK(LooksStartAtStandard(parameters));
    FO4HDR_CHECK(LooksStartAtStandard(kDefaultSdrToneMapperParameters));
    const auto umbra = OpenDrtLookSlot(OpenDrtLook::umbra);
    FO4HDR_CHECK((kDefaultOpenDrtLooks[umbra] == OpenDrtLookParameters{.contrast = 1.8, .shadowToe = 0.002}));
    FO4HDR_CHECK((kDefaultSdrOpenDrtLooks[umbra] ==
        OpenDrtLookParameters{.middleGrayNits = 13.1, .contrast = 1.6, .shadowToe = 0.086}));
    FO4HDR_CHECK(SelectedOpenDrtParameters(parameters) == StandardOpenDrtParameters(parameters));
    auto edited = parameters;
    edited.openDrtLooks[umbra].contrast = 1.3;
    FO4HDR_CHECK(ActiveToneMapperParameters(openDrt, edited) == ActiveToneMapperParameters(openDrt, parameters));
    edited.openDrtLook = OpenDrtLook::umbra;
    edited.openDrtContrast = 2.0;
    const auto active = ActiveToneMapperParameters(openDrt, edited);
    FO4HDR_CHECK(active.openDrtLook == OpenDrtLook::umbra && active.openDrtLooks[umbra].contrast == 1.3);
    FO4HDR_CHECK(active.openDrtContrast == ToneMapperParameters{}.openDrtContrast);
    FO4HDR_CHECK(SelectedOpenDrtParameters(edited).contrast == 1.3);
    auto destination = parameters;
    destination.openDrtContrast = 1.2;
    CopySelectedOpenDrtParameters(edited, destination);
    FO4HDR_CHECK(destination.openDrtLook == OpenDrtLook::umbra && destination.openDrtLooks[umbra].contrast == 1.3);
    FO4HDR_CHECK(destination.openDrtContrast == 1.2);
    auto strongerThanFull = parameters;
    strongerThanFull.openDrtLooks[umbra].lookIntensity = kMaximumOpenDrtLookIntensity + 0.001;
    FO4HDR_CHECK(!ValidateToneMapperParameters(openDrt, strongerThanFull));
    auto outOfRange = parameters;
    outOfRange.openDrtLooks[umbra].middleGrayNits = 2.0;
    FO4HDR_CHECK(!ValidateToneMapperParameters(openDrt, outOfRange));
    HdrSettings settings{};
    settings.productionAlgorithm = gt7;
    settings.toneMapperParameters = outOfRange;
    FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::toneMapperParametersOutOfRange);
    auto unknown = parameters;
    unknown.openDrtLook = static_cast<OpenDrtLook>(kOpenDrtLookCount);
    FO4HDR_CHECK(!ValidateToneMapperParameters(openDrt, unknown));
    HdrSettings unoffered{};
    unoffered.toneMapperParameters.openDrtLook = unknown.openDrtLook;
    FO4HDR_CHECK(ValidateHdrSettings(unoffered) == HdrSettingsValidationError::unsupportedOpenDrtLook);
    for (std::size_t index = 0; index < kOpenDrtLookCount; ++index)
    {
        const auto look = static_cast<OpenDrtLook>(index);
        for (const bool sdr : {false, true})
        {
            auto profile = sdr ? DefaultSdrSettings() : HdrSettings{};
            profile.toneMapperParameters.openDrtLook = look;
            FO4HDR_CHECK(ValidateProfileSettings(profile, sdr) == (IsSelectableOpenDrtLook(look, sdr) ?
                HdrSettingsValidationError::none : HdrSettingsValidationError::unsupportedOpenDrtLook));
        }
    }
}

void TestDefaultSettingsMath()
{
    const HdrSettings defaults{};
    FO4HDR_CHECK(defaults.colorGradingMethod == ColorGradingMethod::rgbRatio);
    FO4HDR_CHECK(defaults.colorGradingCurve == ColorGradingCurve::gamma22);
    FO4HDR_CHECK(defaults.displayPeakNits == 1000.0);
    FO4HDR_CHECK(defaults.uiPaperWhiteNits == 203.0);
    FO4HDR_CHECK(defaults.videoWhiteNits == 203.0);
    FO4HDR_CHECK(defaults.exposureEv == 0.0);
    FO4HDR_CHECK(defaults.blacks == 0.0);
    const auto derived = DeriveHdrSettingsMath(defaults);
    FO4HDR_CHECK(test::Approx(
        derived.sceneExposureMultiplier, 1.0, 1.0e-15));
    FO4HDR_CHECK(derived.contrastSlope == 1.0 && !derived.contrastPerChannel);
    FO4HDR_CHECK(derived.shadowContrastSlope == 1.0);
    FO4HDR_CHECK(derived.highlightContrastSlope == 1.0);
    FO4HDR_CHECK(derived.contrastPivot == 0.18);
    FO4HDR_CHECK(derived.blacksStrength == 0.0);
    FO4HDR_CHECK(derived.highlightsEv == 0.0);
    FO4HDR_CHECK(derived.shadowsEv == 0.0);
    FO4HDR_CHECK(derived.saturationScale == 1.0);
    FO4HDR_CHECK(derived.highlightSaturationScale == 1.0 && derived.shadowSaturationScale == 1.0);
    FO4HDR_CHECK(derived.vanillaColorGradingBlend == 1.0);
    FO4HDR_CHECK(derived.gradeLuminanceRemoval == 0.0);
    FO4HDR_CHECK(derived.gradeColorRemoval == 0.0);
    FO4HDR_CHECK(test::Approx(derived.fallbackGradeLuminanceRemoval, 0.13, 1.0e-15));
    FO4HDR_CHECK(test::Approx(derived.fallbackGradeColorRemoval, 0.13, 1.0e-15));
    FO4HDR_CHECK(derived.bloomMultiplier == 1.0);
    constexpr std::array<double, 9> identity{
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0,
        0.0, 0.0, 1.0};
    FO4HDR_CHECK(derived.colorAdaptationBt709 == identity);
    const HdrSettingsMath neutral{};
    FO4HDR_CHECK(derived.saturationMethod == SaturationMethod::luminance);
    FO4HDR_CHECK(derived.colorBoost == 0.0 && derived.densityExponent == 1.0);
    FO4HDR_CHECK(derived.densityRange == 0.0 && !derived.densityPreserveLuminance);
    FO4HDR_CHECK(derived.splitTonePivot == 0.18);
    FO4HDR_CHECK(derived.splitToneSmoothness == 0.0 && !derived.splitTonePreserveLuminance);
    FO4HDR_CHECK(derived.splitToneShadowGain == neutral.splitToneShadowGain);
    FO4HDR_CHECK(derived.splitToneHighlightGain == neutral.splitToneHighlightGain);
    FO4HDR_CHECK(derived.colorBalanceSlope == neutral.colorBalanceSlope);
    FO4HDR_CHECK(derived.colorBalanceOffset == neutral.colorBalanceOffset);
    FO4HDR_CHECK(derived.colorBalancePower == neutral.colorBalancePower);
}

// Split Tone gains are HSV colors at value 1 and saturation 0.75 at 100%, scaled to
// luminance 1, and Smoothness maps 0 to 100% onto -1 to 1; the other Colors page
// values reach the shaders as set.
void TestColorControlsMath()
{
    HdrSettings colors{};
    colors.saturationMethod = SaturationMethod::perceptual;
    colors.colorBoostPercent = 40.0;
    colors.densityPercent = 100.0;
    colors.densityRange = -50.0;
    colors.densityPreserveLuminance = true;
    colors.splitTone = {0.0, 100.0, 120.0, 50.0, 50.0, 75.0, true};
    colors.colorBalance[1] = {0.02, 1.5, 0.75};
    const auto math = DeriveHdrSettingsMath(colors);
    FO4HDR_CHECK(math.saturationMethod == SaturationMethod::perceptual);
    FO4HDR_CHECK(math.colorBoost == 0.4 && math.densityExponent == 2.0);
    FO4HDR_CHECK(math.densityRange == -0.5 && math.densityPreserveLuminance);
    FO4HDR_CHECK(math.splitTonePivot == 0.36);
    FO4HDR_CHECK(math.splitToneSmoothness == 0.5 && math.splitTonePreserveLuminance);
    constexpr std::array<double, 3> luma{0.212500006, 0.715399981, 0.0720999986};
    const auto luminance = [&luma](const std::array<double, 3>& gain) {
        return gain[0] * luma[0] + gain[1] * luma[1] + gain[2] * luma[2];
    };
    // Red at saturation 0.75 is (1, 0.25, 0.25); green at 0.375 is (0.625, 1, 0.625).
    const auto& shadow = math.splitToneShadowGain;
    const auto& highlight = math.splitToneHighlightGain;
    FO4HDR_CHECK(test::Approx(luminance(shadow), 1.0, 1.0e-12));
    FO4HDR_CHECK(test::Approx(shadow[0] / shadow[1], 4.0, 1.0e-12) && shadow[1] == shadow[2]);
    FO4HDR_CHECK(test::Approx(luminance(highlight), 1.0, 1.0e-12));
    FO4HDR_CHECK(test::Approx(highlight[1] / highlight[0], 1.0 / 0.625, 1.0e-12));
    FO4HDR_CHECK(highlight[0] == highlight[2]);
    colors.splitTone.shadowHueDegrees = 360.0;
    FO4HDR_CHECK(DeriveHdrSettingsMath(colors).splitToneShadowGain == shadow);
    FO4HDR_CHECK(math.colorBalanceOffset == (std::array<double, 3>{0.0, 0.02, 0.0}));
    FO4HDR_CHECK(math.colorBalancePower == (std::array<double, 3>{1.0, 1.5, 1.0}));
    FO4HDR_CHECK(math.colorBalanceSlope == (std::array<double, 3>{1.0, 0.75, 1.0}));
}

// Between the sextant edges the partial channel is halfway: at 100%, 30 degrees is
// HSV (1, 0.625, 0.25), scaled to luminance 1.
void TestSplitToneHues()
{
    constexpr std::array<double, 3> luma{0.212500006, 0.715399981, 0.0720999986};
    constexpr std::array<std::pair<double, std::array<double, 3>>, 6> hues{{
        {30.0, {1.0, 0.625, 0.25}}, {90.0, {0.625, 1.0, 0.25}}, {150.0, {0.25, 1.0, 0.625}},
        {210.0, {0.25, 0.625, 1.0}}, {270.0, {0.625, 0.25, 1.0}}, {330.0, {1.0, 0.25, 0.625}}}};
    for (const auto& [hue, hsv] : hues)
    {
        HdrSettings colors{};
        colors.splitTone.shadowHueDegrees = hue;
        colors.splitTone.shadowStrengthPercent = 100.0;
        const auto gain = DeriveHdrSettingsMath(colors).splitToneShadowGain;
        const double luminance = hsv[0] * luma[0] + hsv[1] * luma[1] + hsv[2] * luma[2];
        for (std::size_t channel = 0; channel < hsv.size(); ++channel)
            FO4HDR_CHECK(test::Approx(gain[channel], hsv[channel] / luminance, 1.0e-12));
    }
}

void TestAdjustedSettingsMath()
{
    HdrSettings adjusted{};
    adjusted.exposureEv = 4.0;
    adjusted.contrast = 100.0;
    adjusted.contrastPreserveColor = false;
    adjusted.shadowContrast = -100.0;
    adjusted.highlightContrast = 100.0;
    adjusted.contrastMidpointEv = 1.0;
    adjusted.blacks = 100.0;
    adjusted.highlights = 50.0;
    adjusted.shadows = -50.0;
    adjusted.saturationPercent = 0.0;
    adjusted.highlightSaturationPercent = 150.0;
    adjusted.shadowSaturationPercent = 25.0;
    adjusted.vanillaColorGradingLuminancePercent = 25.0;
    adjusted.vanillaColorGradingColorPercent = 0.0;
    adjusted.fallbackGradeLuminancePercent = 25.0;
    adjusted.fallbackGradeColorPercent = 75.0;
    adjusted.bloomStrengthPercent = 50.0;
    const auto adjustedMath = DeriveHdrSettingsMath(adjusted);
    FO4HDR_CHECK(adjustedMath.sceneExposureMultiplier == 16.0);
    FO4HDR_CHECK(adjustedMath.contrastSlope == 2.0 && adjustedMath.contrastPerChannel);
    FO4HDR_CHECK(adjustedMath.shadowContrastSlope == 0.5);
    FO4HDR_CHECK(adjustedMath.highlightContrastSlope == 2.0);
    FO4HDR_CHECK(adjustedMath.contrastPivot == 0.36);
    FO4HDR_CHECK(adjustedMath.blacksStrength == 0.75);
    FO4HDR_CHECK(adjustedMath.highlightsEv == 1.0);
    FO4HDR_CHECK(adjustedMath.shadowsEv == -1.0);
    FO4HDR_CHECK(adjustedMath.saturationScale == 0.0);
    FO4HDR_CHECK(adjustedMath.highlightSaturationScale == 1.5);
    FO4HDR_CHECK(adjustedMath.shadowSaturationScale == 0.25);
    FO4HDR_CHECK(adjustedMath.vanillaColorGradingBlend == 1.0);
    FO4HDR_CHECK(adjustedMath.gradeLuminanceRemoval == 0.75);
    FO4HDR_CHECK(adjustedMath.gradeColorRemoval == 1.0);
    FO4HDR_CHECK(adjustedMath.fallbackGradeLuminanceRemoval == 0.75);
    FO4HDR_CHECK(adjustedMath.fallbackGradeColorRemoval == 0.25);
    FO4HDR_CHECK(adjustedMath.bloomMultiplier == 0.5);
    // With the response off, only Grade Luminance and Grade Color remain.
    auto responseOff = adjusted;
    responseOff.weatherGradeResponse.enabled = false;
    const auto offMath = DeriveHdrSettingsMath(responseOff);
    FO4HDR_CHECK(offMath.fallbackGradeLuminanceRemoval == 0.0);
    FO4HDR_CHECK(offMath.fallbackGradeColorRemoval == 0.0);
    FO4HDR_CHECK(offMath.vanillaColorGradingBlend == 1.0);
    FO4HDR_CHECK(offMath.gradeLuminanceRemoval == 0.75);
    // Both at 0% leave nothing to blend, so the methods skip the grade.
    auto noGrade = adjusted;
    noGrade.vanillaColorGradingLuminancePercent = 0.0;
    FO4HDR_CHECK(DeriveHdrSettingsMath(noGrade).vanillaColorGradingBlend == 0.0);
    for (const auto strength : {0.0, 100.0})
    {
        HdrSettings bloomOnly{};
        bloomOnly.bloomStrengthPercent = strength;
        FO4HDR_CHECK(ValidateHdrSettings(bloomOnly) == HdrSettingsValidationError::none);
        FO4HDR_CHECK(DeriveHdrSettingsMath(bloomOnly).bloomMultiplier == strength / 100.0);
    }
    for (const auto blacks : {-100.0, 100.0})
    {
        HdrSettings blacksOnly{};
        blacksOnly.blacks = blacks;
        FO4HDR_CHECK(ValidateHdrSettings(blacksOnly) ==
            HdrSettingsValidationError::none);
        FO4HDR_CHECK(DeriveHdrSettingsMath(blacksOnly).blacksStrength ==
            blacks * 0.0075);
    }
}

// Distance Blur Strength is valid from 0 to 100%, and its lane holds the change from 100%,
// so a zeroed lane keeps the game's blend.
void TestDistanceBlurStrengthMath()
{
    for (const auto strength : {0.0, 50.0, 100.0})
    {
        HdrSettings distanceBlurOnly{};
        distanceBlurOnly.distanceBlurStrengthPercent = strength;
        FO4HDR_CHECK(ValidateHdrSettings(distanceBlurOnly) == HdrSettingsValidationError::none);
        const auto change = DeriveHdrSettingsMath(distanceBlurOnly).distanceBlurChange;
        FO4HDR_CHECK(change == strength / 100.0 - 1.0);
    }
    for (const auto strength : {-0.01, 100.01, std::numeric_limits<double>::quiet_NaN()})
    {
        HdrSettings outOfRange{};
        outOfRange.distanceBlurStrengthPercent = strength;
        FO4HDR_CHECK(ValidateHdrSettings(outOfRange) ==
            HdrSettingsValidationError::distanceBlurStrengthOutOfRange);
    }
}

// An independent double model of the CIE 15 daylight locus stepped in mired, Tint
// along Krystek's Planckian isotherm and the CAT16 adaptation gives these vectors.
void TestColorAdaptationMath()
{
    HdrSettings colorAdjusted{};
    colorAdjusted.temperature = 20.0;
    colorAdjusted.tint = -30.0;
    const auto colorMatrix =
        DeriveHdrSettingsMath(colorAdjusted).colorAdaptationBt709;
    constexpr std::array<double, 9> expectedColorMatrix{
        0.98388564523646949, -0.036180841531973588,
            0.00043885943581047082,
        0.0043358252610505759, 1.0131096112757876,
            0.022248080052911672,
        -0.0062848479974444271, -0.033131757887929672,
            0.79893560994550694};
    for (std::size_t index = 0; index < colorMatrix.size(); ++index)
        FO4HDR_CHECK(test::Approx(
            colorMatrix[index], expectedColorMatrix[index], 1.0e-12));
}

// Whites above the peak come down to it; whites at or below it stay.
void TestWhiteLevelsAtPeak()
{
    HdrSettings settings{};
    settings.displayPeakNits = 400.0;
    settings.uiPaperWhiteNits = 500.0;
    settings.videoWhiteNits = 450.0;
    LimitWhiteLevelsToPeak(settings);
    FO4HDR_CHECK(settings.uiPaperWhiteNits == 400.0 && settings.videoWhiteNits == 400.0);
    settings.displayPeakNits = 1000.0;
    settings.uiPaperWhiteNits = 80.0;
    LimitWhiteLevelsToPeak(settings);
    FO4HDR_CHECK(settings.uiPaperWhiteNits == 80.0 && settings.videoWhiteNits == 400.0);
}

// OpenDRT is a choice in both profiles, with or without DeveloperMode, and its
// settings load in each profile's own section; SDR has no Purity key.
void TestOpenDrtSelection()
{
    using enum ProductionToneMapperAlgorithm;
    for (const bool developerMode : {false, true})
    {
        const auto parsed = ParsePluginConfiguration(std::string("[General]\nDeveloperMode=") +
            (developerMode ? "1" : "0") +
            "\n[GlobalToneMapping]\nAlgorithm=OpenDRT\n[SdrGlobalToneMapping]\nAlgorithm=OpenDRT\n"
            "[OpenDRT]\nMiddleGrayNits=18\nContrast=1.4\nShadowToe=0.02\nPurity=0.8\n"
            "[SdrOpenDRT]\nMiddleGrayNits=12.5\nContrast=1.9\nShadowToe=0\nPurity=0.1\n");
        FO4HDR_CHECK(parsed.valid);
        FO4HDR_CHECK(parsed.value.productionAlgorithm == openDrt);
        FO4HDR_CHECK(parsed.value.sdrSettings.productionAlgorithm == openDrt);
        const auto& hdr = parsed.value.toneMapperParameters;
        FO4HDR_CHECK(hdr.openDrtMiddleGrayNits == 18.0 && hdr.openDrtContrast == 1.4);
        FO4HDR_CHECK(hdr.openDrtShadowToe == 0.02 && hdr.openDrtHdrPurity == 0.8);
        const auto& sdr = parsed.value.sdrSettings.toneMapperParameters;
        FO4HDR_CHECK(sdr.openDrtMiddleGrayNits == 12.5 && sdr.openDrtContrast == 1.9);
        FO4HDR_CHECK(sdr.openDrtShadowToe == 0.0);
        FO4HDR_CHECK(sdr.openDrtHdrPurity == kDefaultSdrToneMapperParameters.openDrtHdrPurity);
        FO4HDR_CHECK(!parsed.text.contains("Purity=0.1"));
    }
    HdrSettings hdr{};
    hdr.productionAlgorithm = openDrt;
    auto sdr = DefaultSdrSettings();
    sdr.productionAlgorithm = openDrt;
    FO4HDR_CHECK(ValidateHdrSettings(hdr) == HdrSettingsValidationError::none);
    FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::none);
}

// Each OpenDRT look reads its own section in both profiles, within [OpenDRT]'s
// ranges; SDR has no Purity key. Names match without regard to case, and a look
// the menu doesn't offer, Base included, keeps Standard.
void TestOpenDrtLookConfiguration()
{
    using enum ConfigurationRepairKind;
    const auto aery = OpenDrtLookSlot(OpenDrtLook::aery);
    const auto arriba = OpenDrtLookSlot(OpenDrtLook::arriba);
    const auto umbra = OpenDrtLookSlot(OpenDrtLook::umbra);
    const auto edited =
        ParseWith("[OpenDRTAery]\nContrast=1.3\nPurity=0.9\n[SdrOpenDRTAery]\nContrast=1.7\n").value;
    FO4HDR_CHECK(edited.toneMapperParameters.openDrtLooks[aery].contrast == 1.3);
    FO4HDR_CHECK(edited.toneMapperParameters.openDrtLooks[aery].hdrPurity == 0.9);
    FO4HDR_CHECK(edited.toneMapperParameters.openDrtContrast == ToneMapperParameters{}.openDrtContrast);
    FO4HDR_CHECK(edited.toneMapperParameters.openDrtLooks[arriba] == kDefaultOpenDrtLooks[arriba]);
    FO4HDR_CHECK(edited.sdrSettings.toneMapperParameters.openDrtLooks[aery].contrast == 1.7);
    FO4HDR_CHECK(ParseWith("[OpenDRTUmbra]\nShadowToe=0.2\n").value.toneMapperParameters
        .openDrtLooks[umbra].shadowToe == kMaximumOpenDrtShadowToe);
    FO4HDR_CHECK(ExtraRepairs("[OpenDRTUmbra]\nShadowToe=0.2\n", clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[SdrOpenDRTUmbra]\nPurity=0.5\n", dropped) == 1);
    for (std::size_t index = 0; index < kOpenDrtLookCount; ++index)
    {
        const auto look = static_cast<OpenDrtLook>(index);
        std::string name(ToString(look));
        std::ranges::transform(name, name.begin(), [](char letter) {
            return letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter;
        });
        const auto text = "[OpenDRT]\nLook=" + name + "\n";
        const auto offered = IsSelectableOpenDrtLook(look, false);
        FO4HDR_CHECK(ParseWith(text).value.toneMapperParameters.openDrtLook ==
            (offered ? look : OpenDrtLook::standard));
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == (offered ? 0 : 1));
    }
    FO4HDR_CHECK(ExtraRepairs("[OpenDRT]\nLook=Base\n", defaulted) == 1);
    FO4HDR_CHECK(ExtraRepairs("[SdrOpenDRT]\nLook=Unknown\n", defaulted) == 1);
}

// Each OpenDRT look reads its Look Intensity from its own section in both
// profiles, within 0 to 1.
void TestOpenDrtLookIntensityConfiguration()
{
    const auto aery = OpenDrtLookSlot(OpenDrtLook::aery);
    const auto umbra = OpenDrtLookSlot(OpenDrtLook::umbra);
    const auto edited =
        ParseWith("[OpenDRTAery]\nLookIntensity=0.4\n[SdrOpenDRTAery]\nLookIntensity=0.25\n").value;
    FO4HDR_CHECK(edited.toneMapperParameters.openDrtLooks[aery].lookIntensity == 0.4);
    FO4HDR_CHECK(edited.sdrSettings.toneMapperParameters.openDrtLooks[aery].lookIntensity == 0.25);
    FO4HDR_CHECK(ParseWith("[SdrOpenDRTUmbra]\nLookIntensity=1.5\n").value.sdrSettings
        .toneMapperParameters.openDrtLooks[umbra].lookIntensity == kMaximumOpenDrtLookIntensity);
    FO4HDR_CHECK(ExtraRepairs("[SdrOpenDRTUmbra]\nLookIntensity=1.5\n", ConfigurationRepairKind::clamped) == 1);
}

void TestSettingsDefaultsAndMath()
{
    TestLiveSettingsThreads();
    TestDefaultSettingsValues();
    TestSdrProfileDefaults();
    TestOpenDrtSelection();
    TestOpenDrtLookConfiguration();
    TestOpenDrtLookIntensityConfiguration();
    TestSdrOperatorLimits();
    TestSettingsEquality();
    TestActiveOperatorParameters();
    TestAgxLookSettings();
    TestOpenDrtLookSettings();
    TestDefaultSettingsMath();
    TestAdjustedSettingsMath();
    TestDistanceBlurStrengthMath();
    TestColorAdaptationMath();
    TestColorControlsMath();
    TestSplitToneHues();
    TestWhiteLevelsAtPeak();
}

namespace {

struct ParameterRange
{
    ProductionToneMapperAlgorithm algorithm;
    double ToneMapperParameters::*member;
    double minimum;
    double maximum;
};

// Every operator setting and its range.
constexpr std::array kParameterRanges{
    ParameterRange{ProductionToneMapperAlgorithm::aces2,
        &ToneMapperParameters::acesLookIntensity,
        kMinimumAcesLookIntensity, kMaximumAcesLookIntensity},
    ParameterRange{ProductionToneMapperAlgorithm::aces2,
        &ToneMapperParameters::acesShadowLift,
        kMinimumAcesShadowLift, kMaximumAcesShadowLift},
    ParameterRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxMiddleGrayEv,
        kMinimumAgxMiddleGrayEv, kMaximumAgxMiddleGrayEv},
    ParameterRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxContrast,
        kMinimumAgxContrast, kMaximumAgxContrast},
    ParameterRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxHdrPurity,
        kMinimumAgxHdrPurity, kMaximumAgxHdrPurity},
    ParameterRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxHdrShoulderPower,
        kMinimumAgxHdrShoulderPower, kMaximumAgxHdrShoulderPower},
    ParameterRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ToeStrength,
        kMinimumGt7ToeStrength, kMaximumGt7ToeStrength},
    ParameterRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ShoulderStart,
        kMinimumGt7ShoulderStart, kMaximumGt7ShoulderStart},
    ParameterRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ColorBlend,
        kMinimumGt7ColorBlend, kMaximumGt7ColorBlend},
    ParameterRange{ProductionToneMapperAlgorithm::openDrt,
        &ToneMapperParameters::openDrtMiddleGrayNits,
        kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits},
    ParameterRange{ProductionToneMapperAlgorithm::openDrt,
        &ToneMapperParameters::openDrtContrast,
        kMinimumOpenDrtContrast, kMaximumOpenDrtContrast},
    ParameterRange{ProductionToneMapperAlgorithm::openDrt,
        &ToneMapperParameters::openDrtShadowToe,
        kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe},
    ParameterRange{ProductionToneMapperAlgorithm::openDrt,
        &ToneMapperParameters::openDrtHdrPurity,
        kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity}};

}  // namespace

void TestToneMapperParameterRanges()
{
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    for (const auto& range : kParameterRanges)
    {
        ToneMapperParameters parameters{};
        parameters.*range.member = range.minimum;
        FO4HDR_CHECK(ValidateToneMapperParameters(
            range.algorithm, parameters));
        parameters.*range.member = range.maximum;
        FO4HDR_CHECK(ValidateToneMapperParameters(
            range.algorithm, parameters));
        for (const auto invalid : {
                 range.minimum - 0.01, range.maximum + 0.01, nan})
        {
            parameters = {};
            parameters.*range.member = invalid;
            FO4HDR_CHECK(!ValidateToneMapperParameters(
                range.algorithm, parameters));
            HdrSettings invalidSettings{};
            invalidSettings.toneMapperParameters = parameters;
            FO4HDR_CHECK(ValidateHdrSettings(invalidSettings) ==
                HdrSettingsValidationError::toneMapperParametersOutOfRange);
        }
    }
    FO4HDR_CHECK(!ValidateToneMapperParameters(
        static_cast<ProductionToneMapperAlgorithm>(0xFF), {}));
}

// At the slider corners D65 white becomes the adapted white of the same double model:
// 4000 or 10000 K on the daylight locus, moved 1/30 along the isotherm.
void TestColorAdaptationEndpoints()
{
    struct Corner { double temperature; double tint; std::array<double, 3> white; };
    for (const auto& [temperature, tint, white] : {
             Corner{-100.0, -100.0, {0.33477477024979907, 1.1852692126024322, 1.1240311173947448}},
             Corner{100.0, 100.0, {1.7420077690055515, 0.77962419034775943, 0.99759091077711703}},
             Corner{-100.0, 100.0, {1.3659237471801595, 0.81919423152630277, 1.7133302273300643}},
             Corner{100.0, -100.0, {1.0877232077047081, 1.0677828248553254, 0.070129159347737904}}})
    {
        HdrSettings value{};
        value.temperature = temperature;
        value.tint = tint;
        const auto matrix = DeriveHdrSettingsMath(value).colorAdaptationBt709;
        for (std::size_t row = 0; row < 3; ++row)
            FO4HDR_CHECK(test::Approx(matrix[3 * row] + matrix[3 * row + 1] + matrix[3 * row + 2],
                white[row], 1.0e-12));
    }
}

void TestColorGradingValidation()
{
    HdrSettings value{};
    value.colorGradingMethod = static_cast<ColorGradingMethod>(0xFF);
    FO4HDR_CHECK(ValidateHdrSettings(value) ==
        HdrSettingsValidationError::unsupportedColorGradingMethod);
    value.colorGradingMethod = ColorGradingMethod::affine;
    FO4HDR_CHECK(ValidateHdrSettings(value) == HdrSettingsValidationError::none);
    value.colorGradingCurve = static_cast<ColorGradingCurve>(0xFF);
    FO4HDR_CHECK(ValidateHdrSettings(value) ==
        HdrSettingsValidationError::unsupportedColorGradingCurve);
    value.colorGradingCurve = ColorGradingCurve::srgb;
    FO4HDR_CHECK(ValidateHdrSettings(value) == HdrSettingsValidationError::none);
}

// Shadow Contrast, Highlight Contrast and Contrast Midpoint reject values past their ranges.
void TestContrastValidation()
{
    using Error = HdrSettingsValidationError;
    struct Case { double HdrSettings::* member; double invalid; Error expected; };
    for (const auto& [member, invalid, expected] : {
             Case{&HdrSettings::shadowContrast, -100.01, Error::shadowContrastOutOfRange},
             Case{&HdrSettings::highlightContrast, 100.01, Error::highlightContrastOutOfRange},
             Case{&HdrSettings::contrastMidpointEv, std::numeric_limits<double>::quiet_NaN(),
                 Error::contrastMidpointOutOfRange}})
    {
        HdrSettings candidate{};
        candidate.*member = invalid;
        FO4HDR_CHECK(ValidateHdrSettings(candidate) == expected);
    }
}

// Each Colors page control rejects a value past its range.
void TestColorControlsValidation()
{
    using Error = HdrSettingsValidationError;
    using Edit = void (*)(HdrSettings&);
    struct Case { Edit edit; Error expected; };
    for (const auto& [edit, expected] : {
             Case{[](HdrSettings& s) { s.saturationMethod = static_cast<SaturationMethod>(7); },
                 Error::unsupportedSaturationMethod},
             Case{[](HdrSettings& s) { s.shadowSaturationPercent = 200.01; },
                 Error::shadowSaturationOutOfRange},
             Case{[](HdrSettings& s) {
                 s.shadowSaturationPercent = std::numeric_limits<double>::quiet_NaN();
             }, Error::shadowSaturationOutOfRange},
             Case{[](HdrSettings& s) { s.colorBoostPercent = 100.01; },
                 Error::colorBoostOutOfRange},
             Case{[](HdrSettings& s) { s.densityPercent = -0.01; }, Error::densityOutOfRange},
             Case{[](HdrSettings& s) { s.densityRange = 100.01; }, Error::densityRangeOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.shadowHueDegrees = 360.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.highlightStrengthPercent = -1.0; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.balance = -100.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.smoothnessPercent = 100.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.colorBalance[0].offset = 0.0201; },
                 Error::colorBalanceOutOfRange},
             Case{[](HdrSettings& s) { s.colorBalance[1].power = 0.49; },
                 Error::colorBalanceOutOfRange},
             Case{[](HdrSettings& s) {
                 s.colorBalance[2].slope = std::numeric_limits<double>::quiet_NaN();
             }, Error::colorBalanceOutOfRange}})
    {
        HdrSettings candidate{};
        edit(candidate);
        FO4HDR_CHECK(ValidateHdrSettings(candidate) == expected);
    }
}

void TestSettingsValidation()
{
    HdrSettings value{};
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    const auto check = [&](auto member,
                           double invalid,
                           HdrSettingsValidationError expected)
    {
        auto candidate = value;
        candidate.*member = invalid;
        FO4HDR_CHECK(ValidateHdrSettings(candidate) == expected);
    };

    value.productionAlgorithm =
        static_cast<ProductionToneMapperAlgorithm>(0xFF);
    FO4HDR_CHECK(ValidateHdrSettings(value) ==
        HdrSettingsValidationError::unsupportedAlgorithm);
    value = {};
    value.productionAlgorithm = ProductionToneMapperAlgorithm::aces2;
    FO4HDR_CHECK(ValidateHdrSettings(value) ==
        HdrSettingsValidationError::none);
    TestToneMapperParameterRanges();
    TestColorGradingValidation();
    value = {};
    check(&HdrSettings::displayPeakNits, 399.0,
        HdrSettingsValidationError::displayPeakOutOfRange);
    check(&HdrSettings::uiPaperWhiteNits, 501.0,
        HdrSettingsValidationError::uiPaperWhiteOutOfRange);
    check(&HdrSettings::videoWhiteNits, 79.0,
        HdrSettingsValidationError::videoWhiteOutOfRange);
    check(&HdrSettings::exposureEv, nan,
        HdrSettingsValidationError::exposureOutOfRange);
    check(&HdrSettings::contrast, 100.01,
        HdrSettingsValidationError::contrastOutOfRange);
    TestContrastValidation();
    check(&HdrSettings::blacks, -100.01,
        HdrSettingsValidationError::blacksOutOfRange);
    check(&HdrSettings::blacks, nan,
        HdrSettingsValidationError::blacksOutOfRange);
    check(&HdrSettings::blacks,
        std::numeric_limits<double>::infinity(),
        HdrSettingsValidationError::blacksOutOfRange);
    check(&HdrSettings::highlights, -100.01,
        HdrSettingsValidationError::highlightsOutOfRange);
    check(&HdrSettings::shadows, 100.01,
        HdrSettingsValidationError::shadowsOutOfRange);
    check(&HdrSettings::saturationPercent, 200.01,
        HdrSettingsValidationError::saturationOutOfRange);
    check(&HdrSettings::highlightSaturationPercent, -0.01,
        HdrSettingsValidationError::highlightSaturationOutOfRange);
    check(&HdrSettings::highlightSaturationPercent, nan,
        HdrSettingsValidationError::highlightSaturationOutOfRange);
    check(&HdrSettings::temperature, -100.01,
        HdrSettingsValidationError::temperatureOutOfRange);
    check(&HdrSettings::tint, 100.01,
        HdrSettingsValidationError::tintOutOfRange);
    check(&HdrSettings::vanillaColorGradingLuminancePercent, 100.01,
        HdrSettingsValidationError::vanillaColorGradingOutOfRange);
    check(&HdrSettings::vanillaColorGradingColorPercent, nan,
        HdrSettingsValidationError::vanillaColorGradingOutOfRange);
    check(&HdrSettings::fallbackGradeLuminancePercent, -0.01,
        HdrSettingsValidationError::vanillaColorGradingOutOfRange);
    check(&HdrSettings::fallbackGradeColorPercent, nan,
        HdrSettingsValidationError::vanillaColorGradingOutOfRange);
    check(&HdrSettings::bloomStrengthPercent, -0.01,
        HdrSettingsValidationError::bloomStrengthOutOfRange);
    check(&HdrSettings::bloomStrengthPercent, 100.01,
        HdrSettingsValidationError::bloomStrengthOutOfRange);
    TestColorAdaptationEndpoints();
}

}  // namespace fo4hdr::tests
