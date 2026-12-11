// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace fo4hdr::tests {

// flim's settings load from [flim] and [SdrFlim] apart, Target Black in hundredths of a
// percent, and SDR can select it with its own Weather Response switch. The HDR
// Headroom keys belong to HDR. A value out of range is clamped at either end in
// either profile.
void TestFlimConfiguration()
{
    using enum ConfigurationRepairKind;
    auto edited = ParseWith(
        "[flim]\nContrast=0.5\nTargetBlack=2.5\nMidtoneSaturation=120\nHdrHeadroomAuto=0\nHdrHeadroomEV=3.5\n"
        "PreExposureEV=5\nPreFormationFilterRed=0.25\nRedAttenuation=12\nGreenRotation=-3\nBlueMultiplier=1.1\n"
        "FilmExposureEV=7\nPrintDensity=35\nPrintBacklightGreen=1.05\nToeX=0.4\nLog2Maximum=20\n"
        "PostFormationFilterStrength=50\nLuminanceWeightBlue=0.4\n"
        "[SdrGlobalToneMapping]\nAlgorithm=flim\n[SdrFlim]\nContrast=-1\nShoulderY=0.8\nAutomaticWeatherResponse=0\n");
    const FlimParameters expected{.curveContrast = 0.5, .targetBlack = 2.5, .midtoneSaturationPercent = 120.0,
        .hdrHeadroomAuto = false, .hdrHeadroomEv = 3.5, .preExposureEv = 5.0, .preFormationFilter = {0.25, 1.0, 1.0},
        .attenuationPercent = {12.0, 10.714, 4.306}, .rotationDegrees = {0.5, -3.0, 0.1},
        .multiplier = {1.0, 1.0, 1.1}, .filmExposureEv = 7.0, .printDensity = 35.0, .printBacklight = {1.0, 1.05, 1.0},
        .toeX = 0.4, .log2Maximum = 20.0, .postFormationFilterStrengthPercent = 50.0,
        .luminanceWeights = {0.3, 0.5, 0.4}};
    FO4HDR_CHECK(edited.value.toneMapperParameters.flim == expected);
    const auto& sdr = edited.value.sdrSettings.toneMapperParameters.flim;
    FO4HDR_CHECK(sdr == (FlimParameters{.curveContrast = -1.0, .shoulderY = 0.8}));
    FO4HDR_CHECK(edited.value.sdrSettings.productionAlgorithm == ProductionToneMapperAlgorithm::flim);
    FO4HDR_CHECK(!OperatorWeatherResponse(edited.value.sdrSettings, ProductionToneMapperAlgorithm::flim));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "flim"), "HdrHeadroomEV=3.5"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SdrFlim"), "ShoulderY=0.8"));
    FO4HDR_CHECK(!IniSection(edited.text, "SdrFlim").contains("HdrHeadroom"));
    FO4HDR_CHECK(ExtraRepairs("[SdrFlim]\nHdrHeadroomAuto=0\n", dropped) == 1);
    const auto bounded = ParseWith("[flim]\nContrast=5\nTargetBlack=-1\nToeY=0.1\nLog2Minimum=-20\n").value;
    FO4HDR_CHECK(bounded.toneMapperParameters.flim ==
        (FlimParameters{.curveContrast = kMaximumFlimCurveContrast, .toeY = kMinimumFlimToeY,
            .log2Minimum = kMinimumFlimLog2Minimum}));
    FO4HDR_CHECK(ExtraRepairs("[SdrFlim]\nPrintExposureEV=12\nRedMultiplier=0.5\n", clamped) == 2);
}

// Each look reads its own section in both profiles, within [flim]'s ranges, and the
// file keeps every look's settings. Look names match without regard to case, and an
// unknown one keeps Standard.
void TestFlimLookConfiguration()
{
    using enum ConfigurationRepairKind;
    const auto silver = FlimLookSlot(FlimLook::silver);
    const auto nostalgia = FlimLookSlot(FlimLook::nostalgia);
    const auto edited = ParseWith("[flim]\nLook=silver\n[flimSilver]\nPrintDensity=33\nHdrHeadroomAuto=0\n"
                                  "[SdrFlimNostalgia]\nTargetBlack=20\nBlueRotation=40\n");
    const auto& hdr = edited.value.toneMapperParameters;
    FO4HDR_CHECK(hdr.flimLook == FlimLook::silver && hdr.flim == FlimParameters{});
    FO4HDR_CHECK(hdr.flimLooks[silver].printDensity == 33.0 && !hdr.flimLooks[silver].hdrHeadroomAuto);
    FO4HDR_CHECK(hdr.flimLooks[nostalgia] == kDefaultFlimLooks[nostalgia]);
    const auto& sdr = edited.value.sdrSettings.toneMapperParameters;
    FO4HDR_CHECK(sdr.flimLook == FlimLook::standard && sdr.flimLooks[silver] == kDefaultFlimLooks[silver]);
    FO4HDR_CHECK(sdr.flimLooks[nostalgia].targetBlack == 20.0);
    FO4HDR_CHECK(sdr.flimLooks[nostalgia].rotationDegrees[2] == kMaximumFlimRotationDegrees);
    FO4HDR_CHECK(ExtraRepairs("[SdrFlimNostalgia]\nBlueRotation=40\n", clamped) == 1);
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "flim"), "Look=Silver"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "flimSilver"), "HdrHeadroomAuto=0"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "flimSilver"), "PostFormationFilterBlue=0"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SdrFlimNostalgia"), "TargetBlack=20"));
    // The rewritten file reads back to the same looks.
    const auto reread = ParsePluginConfiguration(edited.text);
    FO4HDR_CHECK(reread.valid && !reread.rewriteNeeded);
    FO4HDR_CHECK(reread.value.toneMapperParameters.flimLooks == hdr.flimLooks);
    FO4HDR_CHECK(reread.value.sdrSettings.toneMapperParameters.flimLooks == sdr.flimLooks);
    for (const auto* name : {"STANDARD", "Nostalgia", "silver"})
    {
        const auto text = std::string("[SdrFlim]\nLook=") + name + "\n";
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == 0);
    }
    FO4HDR_CHECK(ParseWith("[SdrFlim]\nLook=SILVER\n").value.sdrSettings.toneMapperParameters.flimLook ==
        FlimLook::silver);
    FO4HDR_CHECK(ExtraRepairs("[flim]\nLook=Unknown\n", defaulted) == 1);
}

// Each look keeps its own settings, starting at upstream's preset in both profiles.
// The active parameters carry only the selected look's, and every look's settings
// stay valid whichever operator is selected.
void TestFlimLookSettings()
{
    using enum ProductionToneMapperAlgorithm;
    const ToneMapperParameters parameters{};
    FO4HDR_CHECK(parameters.flimLook == FlimLook::standard && parameters.flimLooks == kDefaultFlimLooks);
    FO4HDR_CHECK(&SelectedFlimParameters(parameters) == &parameters.flim);
    const auto silver = FlimLookSlot(FlimLook::silver);
    auto edited = parameters;
    edited.flimLooks[silver].printDensity = 33.0;
    FO4HDR_CHECK(ActiveToneMapperParameters(flim, edited) == ActiveToneMapperParameters(flim, parameters));
    edited.flimLook = FlimLook::silver;
    edited.flim.printDensity = 45.0;
    const auto active = ActiveToneMapperParameters(flim, edited);
    FO4HDR_CHECK(active.flimLook == FlimLook::silver && active.flimLooks[silver].printDensity == 33.0);
    FO4HDR_CHECK(active.flim == FlimParameters{} && SelectedFlimParameters(edited).printDensity == 33.0);
    auto destination = parameters;
    destination.flim.toeX = 0.4;
    CopySelectedFlimParameters(edited, destination);
    FO4HDR_CHECK(destination.flimLook == FlimLook::silver && destination.flimLooks[silver].printDensity == 33.0);
    FO4HDR_CHECK(destination.flim.toeX == 0.4);
    auto outOfRange = parameters;
    outOfRange.flimLooks[silver].luminanceWeights[1] = kMaximumFlimLuminanceWeight + 0.001;
    FO4HDR_CHECK(!ValidateToneMapperParameters(flim, outOfRange));
    HdrSettings settings{};
    settings.productionAlgorithm = gt7;
    settings.toneMapperParameters = outOfRange;
    FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::toneMapperParametersOutOfRange);
    HdrSettings unoffered{};
    unoffered.toneMapperParameters.flimLook = static_cast<FlimLook>(kFlimLookCount);
    FO4HDR_CHECK(!ValidateToneMapperParameters(flim, unoffered.toneMapperParameters));
    FO4HDR_CHECK(ValidateHdrSettings(unoffered) == HdrSettingsValidationError::unsupportedFlimLook);
    for (std::size_t index = 0; index < kFlimLookCount; ++index)
        for (const bool sdr : {false, true})
        {
            auto profile = sdr ? DefaultSdrSettings() : HdrSettings{};
            profile.productionAlgorithm = flim;
            profile.toneMapperParameters.flimLook = static_cast<FlimLook>(index);
            FO4HDR_CHECK(ValidateProfileSettings(profile, sdr) == HdrSettingsValidationError::none);
        }
    // flim's HDR Headroom follows the display within its range unless set by hand.
    FO4HDR_CHECK(FlimHdrHeadroomEv({}, 1000.0) == std::log2(1000.0 / 203.0));
    FO4HDR_CHECK(FlimHdrHeadroomEv({}, 200.0) == kMinimumFlimHdrHeadroomEv);
    FO4HDR_CHECK(FlimHdrHeadroomEv({.hdrHeadroomAuto = false, .hdrHeadroomEv = 3.0}, 1000.0) == 3.0);
}

}  // namespace fo4hdr::tests
