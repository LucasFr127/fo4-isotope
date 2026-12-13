// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "OperatorConstants.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cmath>

namespace fo4hdr::tests {
namespace {

// Validation refuses each field out of its range in both profiles.
void CheckColorProcessingValidation()
{
    using enum ColorProcessingMethod;
    const auto unknown = static_cast<ColorProcessingMethod>(kColorProcessingMethodCount);
    const std::array invalid{ColorProcessingSettings{unknown}, ColorProcessingSettings{lpm, 100.5},
        ColorProcessingSettings{maxRgb, 50.0, -0.5}, ColorProcessingSettings{evils, std::nan("")},
        ColorProcessingSettings{maxRgb, 100.0, 60.0, 0.5}, ColorProcessingSettings{maxRgb, 100.0, 60.0, 33.0},
        ColorProcessingSettings{lpm, 100.0, 60.0, 16.0, 0.0}, ColorProcessingSettings{lpm, 100.0, 60.0, 16.0, 1.0, 1.5},
        ColorProcessingSettings{lpm, 100.0, 60.0, 16.0, 1.0, 0.5, std::nan("")}};
    for (const auto& settings : invalid)
    {
        HdrSettings hdr{};
        hdr.colorProcessing = settings;
        FO4HDR_CHECK(ValidateProfileSettings(hdr, false) == HdrSettingsValidationError::colorProcessingOutOfRange);
        auto sdr = DefaultSdrSettings();
        sdr.colorProcessing = settings;
        FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::colorProcessingOutOfRange);
    }
}

// The lanes carry the method only while it replaces some color, with Path to White's
// exponent from 32 at 0%, which fades nothing, to 1 at 100%, Cross Saturation and LPM's
// crosstalk.
void CheckColorProcessingLanes()
{
    using enum ColorProcessingMethod;
    FO4HDR_CHECK(PathToWhiteExponent(0.0) == 32.0 && PathToWhiteExponent(100.0) == 1.0);
    FO4HDR_CHECK(std::abs(PathToWhiteExponent(kDefaultPathToWhitePercent) - 4.0) < 1.0e-12);
    FO4HDR_CHECK(!ColorProcessingActive(ColorProcessingSettings{}) && !ColorProcessingActive({evils, 0.0}));
    OperatorConstants lanes{};
    SetColorProcessingLanes({maxRgb, 60.0, 0.0, 4.0}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 1U && lanes.colorProcessingAmount == 0.6F);
    FO4HDR_CHECK(lanes.colorProcessingCrosstalk == 32.0F && lanes.colorProcessingPathToWhiteOff == 1U);
    FO4HDR_CHECK(lanes.colorProcessingCrossSaturation == 4.0F);
    SetColorProcessingLanes({lpm, 100.0, 100.0, 16.0, 0.5, 1.0, 0.25}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 3U && lanes.colorProcessingCrosstalk == 1.0F);
    FO4HDR_CHECK(lanes.colorProcessingPathToWhiteOff == 0U);
    FO4HDR_CHECK((lanes.colorProcessingLpmCrosstalk == std::array{0.5F, 1.0F, 0.25F}));
    SetColorProcessingLanes({evils, 0.0}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 0U);
}

}  // namespace

// Color Processing loads from [ColorProcessing] and [SdrColorProcessing] apart: Tone Mapper,
// Amount 100%, Path to White 60%, Cross Saturation 16 and LPM's crosstalk {1, 1/2, 1/32} by
// default, its tokens in any case, out-of-range values clamped, the crosstalk saved with
// every digit and an unknown method repaired. Validation refuses what the file never holds,
// and the b13 lanes carry the method only while it replaces some color.
void TestColorProcessingConfiguration()
{
    using enum ConfigurationRepairKind;
    const ColorProcessingSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.colorProcessing == defaults && DefaultSdrSettings().colorProcessing == defaults);
    FO4HDR_CHECK(defaults == (ColorProcessingSettings{ColorProcessingMethod::toneMapper, 100.0, 60.0, 16.0, 1.0, 0.5,
        1.0 / 32.0}));

    const auto parsed = ParseWith("[ColorProcessing]\nMethod=maxrgb\nAmount=60\nPathToWhite=0\nCrossSaturation=4\n"
        "CrosstalkRed=0.5\nCrosstalkGreen=1\nCrosstalkBlue=0.0078125\n"
        "[SdrColorProcessing]\nMethod=LPM\nAmount=150\nPathToWhite=-5\nCrossSaturation=0.5\nCrosstalkBlue=0\n");
    FO4HDR_CHECK(parsed.value.colorProcessing ==
        (ColorProcessingSettings{ColorProcessingMethod::maxRgb, 60.0, 0.0, 4.0, 0.5, 1.0, 1.0 / 128.0}));
    FO4HDR_CHECK(parsed.value.sdrSettings.colorProcessing ==
        (ColorProcessingSettings{ColorProcessingMethod::lpm, 100.0, 0.0, 1.0, 1.0, 0.5, 1.0 / 128.0}));
    const auto hdrSection = IniSection(parsed.text, "ColorProcessing");
    FO4HDR_CHECK(HasIniLine(hdrSection, "Method=MaxRGB") && HasIniLine(hdrSection, "Amount=60"));
    FO4HDR_CHECK(HasIniLine(hdrSection, "CrossSaturation=4") && HasIniLine(hdrSection, "CrosstalkBlue=0.0078125"));
    const auto sdrSection = IniSection(parsed.text, "SdrColorProcessing");
    FO4HDR_CHECK(HasIniLine(sdrSection, "Method=LPM") && HasIniLine(sdrSection, "CrosstalkBlue=0.0078125"));
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessing]\nAmount=150\n", clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessing]\nCrosstalkGreen=2\n", clamped) == 1);
    const auto unknown = ParseWith("[ColorProcessing]\nMethod=Hue\n");
    FO4HDR_CHECK(unknown.value.colorProcessing.method == ColorProcessingMethod::toneMapper);
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessing]\nMethod=Hue\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[ColorProcessing]\nMethod=evils\n").value.colorProcessing.method == ColorProcessingMethod::evils);
    FO4HDR_CHECK(HasIniLine(IniSection(ParseWith("").text, "ColorProcessing"), "CrosstalkBlue=0.03125"));

    CheckColorProcessingValidation();
    CheckColorProcessingLanes();
}

}  // namespace fo4hdr::tests
