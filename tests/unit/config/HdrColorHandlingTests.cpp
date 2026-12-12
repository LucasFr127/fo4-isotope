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
void CheckColorHandlingValidation()
{
    using enum ColorHandlingMethod;
    const auto unknown = static_cast<ColorHandlingMethod>(kColorHandlingMethodCount);
    const std::array invalid{ColorHandlingSettings{unknown}, ColorHandlingSettings{lpm, 100.5},
        ColorHandlingSettings{maxRgb, 50.0, -0.5}, ColorHandlingSettings{evils, std::nan("")},
        ColorHandlingSettings{maxRgb, 100.0, 60.0, 0.5}, ColorHandlingSettings{maxRgb, 100.0, 60.0, 33.0},
        ColorHandlingSettings{lpm, 100.0, 60.0, 16.0, 0.0}, ColorHandlingSettings{lpm, 100.0, 60.0, 16.0, 1.0, 1.5},
        ColorHandlingSettings{lpm, 100.0, 60.0, 16.0, 1.0, 0.5, std::nan("")}};
    for (const auto& settings : invalid)
    {
        HdrSettings hdr{};
        hdr.colorHandling = settings;
        FO4HDR_CHECK(ValidateProfileSettings(hdr, false) == HdrSettingsValidationError::colorHandlingOutOfRange);
        auto sdr = DefaultSdrSettings();
        sdr.colorHandling = settings;
        FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::colorHandlingOutOfRange);
    }
}

// The lanes carry the method only while it replaces some color, with Path to White's
// exponent from 32 at 0%, which fades nothing, to 1 at 100%, Cross Saturation and LPM's
// crosstalk.
void CheckColorHandlingLanes()
{
    using enum ColorHandlingMethod;
    FO4HDR_CHECK(PathToWhiteExponent(0.0) == 32.0 && PathToWhiteExponent(100.0) == 1.0);
    FO4HDR_CHECK(std::abs(PathToWhiteExponent(kDefaultPathToWhitePercent) - 4.0) < 1.0e-12);
    FO4HDR_CHECK(!ColorHandlingActive(ColorHandlingSettings{}) && !ColorHandlingActive({evils, 0.0}));
    OperatorConstants lanes{};
    SetColorHandlingLanes({maxRgb, 60.0, 0.0, 4.0}, lanes);
    FO4HDR_CHECK(lanes.colorHandlingMethod == 1U && lanes.colorHandlingAmount == 0.6F);
    FO4HDR_CHECK(lanes.colorHandlingCrosstalk == 32.0F && lanes.colorHandlingPathToWhiteOff == 1U);
    FO4HDR_CHECK(lanes.colorHandlingCrossSaturation == 4.0F);
    SetColorHandlingLanes({lpm, 100.0, 100.0, 16.0, 0.5, 1.0, 0.25}, lanes);
    FO4HDR_CHECK(lanes.colorHandlingMethod == 3U && lanes.colorHandlingCrosstalk == 1.0F);
    FO4HDR_CHECK(lanes.colorHandlingPathToWhiteOff == 0U);
    FO4HDR_CHECK((lanes.colorHandlingLpmCrosstalk == std::array{0.5F, 1.0F, 0.25F}));
    SetColorHandlingLanes({evils, 0.0}, lanes);
    FO4HDR_CHECK(lanes.colorHandlingMethod == 0U);
}

}  // namespace

// Color Handling loads from [ColorHandling] and [SdrColorHandling] apart: Tone Mapper,
// Amount 100%, Path to White 60%, Cross Saturation 16 and LPM's crosstalk {1, 1/2, 1/32} by
// default, its tokens in any case, out-of-range values clamped, the crosstalk saved with
// every digit and an unknown method repaired. Validation refuses what the file never holds,
// and the b13 lanes carry the method only while it replaces some color.
void TestColorHandlingConfiguration()
{
    using enum ConfigurationRepairKind;
    const ColorHandlingSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.colorHandling == defaults && DefaultSdrSettings().colorHandling == defaults);
    FO4HDR_CHECK(defaults == (ColorHandlingSettings{ColorHandlingMethod::toneMapper, 100.0, 60.0, 16.0, 1.0, 0.5,
        1.0 / 32.0}));

    const auto parsed = ParseWith("[ColorHandling]\nMethod=maxrgb\nAmount=60\nPathToWhite=0\nCrossSaturation=4\n"
        "CrosstalkRed=0.5\nCrosstalkGreen=1\nCrosstalkBlue=0.0078125\n"
        "[SdrColorHandling]\nMethod=LPM\nAmount=150\nPathToWhite=-5\nCrossSaturation=0.5\nCrosstalkBlue=0\n");
    FO4HDR_CHECK(parsed.value.colorHandling ==
        (ColorHandlingSettings{ColorHandlingMethod::maxRgb, 60.0, 0.0, 4.0, 0.5, 1.0, 1.0 / 128.0}));
    FO4HDR_CHECK(parsed.value.sdrSettings.colorHandling ==
        (ColorHandlingSettings{ColorHandlingMethod::lpm, 100.0, 0.0, 1.0, 1.0, 0.5, 1.0 / 128.0}));
    const auto hdrSection = IniSection(parsed.text, "ColorHandling");
    FO4HDR_CHECK(HasIniLine(hdrSection, "Method=MaxRGB") && HasIniLine(hdrSection, "Amount=60"));
    FO4HDR_CHECK(HasIniLine(hdrSection, "CrossSaturation=4") && HasIniLine(hdrSection, "CrosstalkBlue=0.0078125"));
    const auto sdrSection = IniSection(parsed.text, "SdrColorHandling");
    FO4HDR_CHECK(HasIniLine(sdrSection, "Method=LPM") && HasIniLine(sdrSection, "CrosstalkBlue=0.0078125"));
    FO4HDR_CHECK(ExtraRepairs("[ColorHandling]\nAmount=150\n", clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[ColorHandling]\nCrosstalkGreen=2\n", clamped) == 1);
    const auto unknown = ParseWith("[ColorHandling]\nMethod=Hue\n");
    FO4HDR_CHECK(unknown.value.colorHandling.method == ColorHandlingMethod::toneMapper);
    FO4HDR_CHECK(ExtraRepairs("[ColorHandling]\nMethod=Hue\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[ColorHandling]\nMethod=evils\n").value.colorHandling.method == ColorHandlingMethod::evils);
    FO4HDR_CHECK(HasIniLine(IniSection(ParseWith("").text, "ColorHandling"), "CrosstalkBlue=0.03125"));

    CheckColorHandlingValidation();
    CheckColorHandlingLanes();
}

}  // namespace fo4hdr::tests
