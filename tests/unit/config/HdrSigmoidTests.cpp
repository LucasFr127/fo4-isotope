// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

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
        "[SdrToneMapper]\nAlgorithm=Sigmoid\n"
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

}  // namespace fo4hdr::tests
