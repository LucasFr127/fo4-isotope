// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>

namespace fo4hdr::tests {

// Sigmoid's settings load from [Sigmoid] and [SdrSigmoid] apart, Color
// Processing by name in any case and Target Black in hundredths of a percent;
// SDR can select it. An unknown name keeps the default, a value out of range is
// clamped at either end in either profile, and the file is rewritten with the names.
void TestSigmoidConfiguration()
{
    using enum ConfigurationRepairKind;
    auto edited = ParseWith(
        "[Sigmoid]\nColorProcessing=rgbratio\nContrast=2.25\nSkew=-0.4\nPreserveHue=35\nTargetBlack=0.5\n"
        "[SdrGlobalToneMapping]\nAlgorithm=Sigmoid\n"
        "[SdrSigmoid]\nContrast=0.9\nTargetBlack=12.5\nAutomaticWeatherResponse=0\n");
    const auto& hdr = edited.value.toneMapperParameters.sigmoid;
    FO4HDR_CHECK(hdr.colorProcessing == SigmoidColorProcessing::rgbRatio);
    FO4HDR_CHECK(hdr.contrast == 2.25 && hdr.skew == -0.4);
    FO4HDR_CHECK(hdr.preserveHuePercent == 35.0 && hdr.targetBlack == 0.5);
    const auto& sdr = edited.value.sdrSettings.toneMapperParameters.sigmoid;
    FO4HDR_CHECK(sdr == (SigmoidParameters{.contrast = 0.9, .targetBlack = 12.5}));
    FO4HDR_CHECK(edited.value.sdrSettings.productionAlgorithm == ProductionToneMapperAlgorithm::sigmoid);
    FO4HDR_CHECK(!OperatorWeatherResponse(edited.value.sdrSettings, ProductionToneMapperAlgorithm::sigmoid));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "Sigmoid"), "ColorProcessing=RgbRatio"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SdrSigmoid"), "TargetBlack=12.5"));
    FO4HDR_CHECK(ExtraRepairs("[Sigmoid]\nColorProcessing=Luminance\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[Sigmoid]\nContrast=5\n").value.toneMapperParameters.sigmoid.contrast ==
        kMaximumSigmoidContrast);
    FO4HDR_CHECK(ExtraRepairs("[SdrSigmoid]\nTargetBlack=-1\n", clamped) == 1);
    const auto sdrOnly = ParseWith("[SdrSigmoid]\nColorProcessing=RgbRatio\n").value;
    FO4HDR_CHECK(sdrOnly.sdrSettings.toneMapperParameters.sigmoid.colorProcessing ==
        SigmoidColorProcessing::rgbRatio);
    FO4HDR_CHECK(sdrOnly.toneMapperParameters.sigmoid.colorProcessing == SigmoidColorProcessing::perChannel);
    const auto bounded = ParseWith("[Sigmoid]\nContrast=0.5\nSkew=-2\nPreserveHue=150\n").value;
    const auto& low = bounded.toneMapperParameters.sigmoid;
    FO4HDR_CHECK(low.contrast == kMinimumSigmoidContrast && low.skew == -kMaximumSigmoidSkew);
    FO4HDR_CHECK(low.preserveHuePercent == kMaximumSigmoidPreserveHuePercent);
    FO4HDR_CHECK(ExtraRepairs("[SdrSigmoid]\nSkew=2\nPreserveHue=-5\n", clamped) == 2);
}

// The primaries keys load in either profile and clamp to upstream's slider ranges:
// attenuations 0 to 50 percent, rotations within 22.918 degrees and Recover Purity
// 0 to 100 percent.
void TestSigmoidPrimariesConfiguration()
{
    using enum ConfigurationRepairKind;
    const auto edited = ParseWith(
        "[Sigmoid]\nRedAttenuation=12.5\nGreenAttenuation=5\nBlueAttenuation=20\nRedRotation=-4.5\n"
        "GreenRotation=1\nBlueRotation=3\nRecoverPurity=40\n[SdrSigmoid]\nBlueRotation=-2\n");
    const auto& hdr = edited.value.toneMapperParameters.sigmoid;
    FO4HDR_CHECK((hdr.attenuationPercent == std::array{12.5, 5.0, 20.0}));
    FO4HDR_CHECK((hdr.rotationDegrees == std::array{-4.5, 1.0, 3.0}) && hdr.recoverPurityPercent == 40.0);
    FO4HDR_CHECK((edited.value.sdrSettings.toneMapperParameters.sigmoid.rotationDegrees ==
        std::array{0.0, 0.0, -2.0}));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "Sigmoid"), "RedRotation=-4.5"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SdrSigmoid"), "BlueRotation=-2"));
    const auto bounded =
        ParseWith("[Sigmoid]\nRedAttenuation=80\nGreenRotation=-30\nRecoverPurity=150\n").value;
    const auto& high = bounded.toneMapperParameters.sigmoid;
    FO4HDR_CHECK(high.attenuationPercent[0] == kMaximumSigmoidAttenuationPercent);
    FO4HDR_CHECK(high.rotationDegrees[1] == -kMaximumSigmoidRotationDegrees);
    FO4HDR_CHECK(high.recoverPurityPercent == kMaximumSigmoidRecoverPurityPercent);
    FO4HDR_CHECK(
        ExtraRepairs("[SdrSigmoid]\nBlueAttenuation=-1\nRedRotation=23\nRecoverPurity=-1\n", clamped) == 3);
}

// Each look reads its own section in both profiles, within [Sigmoid]'s ranges, and
// the file keeps every look's settings. Look names match without regard to case,
// and an unknown one keeps Standard.
void TestSigmoidLookConfiguration()
{
    using enum ConfigurationRepairKind;
    const auto smooth = SigmoidLookSlot(SigmoidLook::smooth);
    const auto reinhard = SigmoidLookSlot(SigmoidLook::reinhard);
    const auto edited = ParseWith("[Sigmoid]\nLook=smooth\n[SigmoidSmooth]\nContrast=2\nBlueRotation=-5\n"
                                  "[SdrSigmoidReinhard]\nColorProcessing=PerChannel\nRedAttenuation=60\n");
    const auto& hdr = edited.value.toneMapperParameters;
    FO4HDR_CHECK(hdr.sigmoidLook == SigmoidLook::smooth && hdr.sigmoid == SigmoidParameters{});
    FO4HDR_CHECK(hdr.sigmoidLooks[smooth].contrast == 2.0 && hdr.sigmoidLooks[smooth].rotationDegrees[2] == -5.0);
    FO4HDR_CHECK(hdr.sigmoidLooks[reinhard] == kDefaultSigmoidLooks[reinhard]);
    const auto& sdr = edited.value.sdrSettings.toneMapperParameters;
    FO4HDR_CHECK(sdr.sigmoidLook == SigmoidLook::standard && sdr.sigmoidLooks[smooth] == kDefaultSigmoidLooks[smooth]);
    FO4HDR_CHECK(sdr.sigmoidLooks[reinhard].colorProcessing == SigmoidColorProcessing::perChannel);
    FO4HDR_CHECK(sdr.sigmoidLooks[reinhard].attenuationPercent[0] == kMaximumSigmoidAttenuationPercent);
    FO4HDR_CHECK(ExtraRepairs("[SdrSigmoidReinhard]\nRedAttenuation=60\n", clamped) == 1);
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "Sigmoid"), "Look=Smooth"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SigmoidSmooth"), "Contrast=2"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SigmoidSmooth"), "BlueAttenuation=15"));
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "SdrSigmoidReinhard"), "ColorProcessing=PerChannel"));
    // The rewritten file reads back to the same looks.
    const auto reread = ParsePluginConfiguration(edited.text);
    FO4HDR_CHECK(reread.valid && !reread.rewriteNeeded);
    FO4HDR_CHECK(reread.value.toneMapperParameters.sigmoidLooks == hdr.sigmoidLooks);
    FO4HDR_CHECK(reread.value.sdrSettings.toneMapperParameters.sigmoidLooks == sdr.sigmoidLooks);
    for (std::size_t index = 0; index < kSigmoidLookCount; ++index)
    {
        const auto look = static_cast<SigmoidLook>(index);
        std::string name(ToString(look));
        std::ranges::transform(name, name.begin(), [](char letter) {
            return letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter;
        });
        const auto text = "[SdrSigmoid]\nLook=" + name + "\n";
        FO4HDR_CHECK(ParseWith(text).value.sdrSettings.toneMapperParameters.sigmoidLook == look);
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == 0);
    }
    FO4HDR_CHECK(ExtraRepairs("[Sigmoid]\nLook=Unknown\n", defaulted) == 1);
}

// Each look keeps its own settings, starting at upstream's preset in both profiles.
// The active parameters carry only the selected look's, and every look's settings
// stay valid whichever operator is selected.
void TestSigmoidLookSettings()
{
    using enum ProductionToneMapperAlgorithm;
    const ToneMapperParameters parameters{};
    FO4HDR_CHECK(parameters.sigmoidLook == SigmoidLook::standard && parameters.sigmoidLooks == kDefaultSigmoidLooks);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.sigmoidLooks == kDefaultSigmoidLooks);
    FO4HDR_CHECK(&SelectedSigmoidParameters(parameters) == &parameters.sigmoid);
    const auto smooth = SigmoidLookSlot(SigmoidLook::smooth);
    auto edited = parameters;
    edited.sigmoidLooks[smooth].contrast = 2.0;
    FO4HDR_CHECK(ActiveToneMapperParameters(sigmoid, edited) == ActiveToneMapperParameters(sigmoid, parameters));
    edited.sigmoidLook = SigmoidLook::smooth;
    edited.sigmoid.contrast = 2.5;
    const auto active = ActiveToneMapperParameters(sigmoid, edited);
    FO4HDR_CHECK(active.sigmoidLook == SigmoidLook::smooth && active.sigmoidLooks[smooth].contrast == 2.0);
    FO4HDR_CHECK(active.sigmoid == SigmoidParameters{} && SelectedSigmoidParameters(edited).contrast == 2.0);
    auto destination = parameters;
    destination.sigmoid.skew = 0.5;
    CopySelectedSigmoidParameters(edited, destination);
    FO4HDR_CHECK(destination.sigmoidLook == SigmoidLook::smooth && destination.sigmoidLooks[smooth].contrast == 2.0);
    FO4HDR_CHECK(destination.sigmoid.skew == 0.5);
    auto outOfRange = parameters;
    outOfRange.sigmoidLooks[smooth].rotationDegrees[1] = kMaximumSigmoidRotationDegrees + 0.001;
    FO4HDR_CHECK(!ValidateToneMapperParameters(sigmoid, outOfRange));
    HdrSettings settings{};
    settings.productionAlgorithm = gt7;
    settings.toneMapperParameters = outOfRange;
    FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::toneMapperParametersOutOfRange);
    auto unknown = parameters;
    unknown.sigmoidLook = static_cast<SigmoidLook>(kSigmoidLookCount);
    FO4HDR_CHECK(!ValidateToneMapperParameters(sigmoid, unknown));
    HdrSettings unoffered{};
    unoffered.toneMapperParameters.sigmoidLook = unknown.sigmoidLook;
    FO4HDR_CHECK(ValidateHdrSettings(unoffered) == HdrSettingsValidationError::unsupportedSigmoidLook);
    for (std::size_t index = 0; index < kSigmoidLookCount; ++index)
        for (const bool sdr : {false, true})
        {
            auto profile = sdr ? DefaultSdrSettings() : HdrSettings{};
            profile.toneMapperParameters.sigmoidLook = static_cast<SigmoidLook>(index);
            FO4HDR_CHECK(ValidateProfileSettings(profile, sdr) == HdrSettingsValidationError::none);
        }
}

}  // namespace fo4hdr::tests
