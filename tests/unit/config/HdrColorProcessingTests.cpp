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

// Validation refuses each field out of its range in both profiles, an unselected method's
// Amount included.
void CheckColorProcessingValidation()
{
    using enum ColorProcessingMethod;
    const auto unknown = static_cast<ColorProcessingMethod>(kColorProcessingMethodCount);
    const std::array invalid{ColorProcessingSettings{unknown}, ColorProcessingSettings{.method = lpm, .lpmAmountPercent = 100.5},
        ColorProcessingSettings{.method = evils, .evilsAmountPercent = std::nan("")},
        ColorProcessingSettings{.method = evils, .maxRgbAmountPercent = -0.5},
        ColorProcessingSettings{.method = maxRgb, .pathToWhitePercent = -0.5},
        ColorProcessingSettings{.method = maxRgb, .crossSaturation = 0.5},
        ColorProcessingSettings{.method = maxRgb, .crossSaturation = 33.0},
        ColorProcessingSettings{.method = lpm, .crosstalkRed = 0.0}, ColorProcessingSettings{.method = lpm, .crosstalkGreen = 1.5},
        ColorProcessingSettings{.method = lpm, .crosstalkBlue = std::nan("")},
        ColorProcessingSettings{.gamutExpansionPercent = 100.5}, ColorProcessingSettings{.gamutExpansionPercent = -0.5}};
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

// The lanes carry the method only while its own Amount replaces some color, with that
// Amount, Path to White's exponent from 32 at 0%, which fades nothing, to 1 at 100%, Cross
// Saturation and LPM's crosstalk.
void CheckColorProcessingLanes()
{
    using enum ColorProcessingMethod;
    FO4HDR_CHECK(PathToWhiteExponent(0.0) == 32.0 && PathToWhiteExponent(100.0) == 1.0);
    FO4HDR_CHECK(std::abs(PathToWhiteExponent(kDefaultPathToWhitePercent) - 4.0) < 1.0e-12);
    FO4HDR_CHECK(!ColorProcessingActive(ColorProcessingSettings{}) &&
        !ColorProcessingActive({.method = evils, .evilsAmountPercent = 0.0}));
    FO4HDR_CHECK(ColorProcessingActive({.method = evils, .lpmAmountPercent = 0.0}));
    OperatorConstants lanes{};
    SetColorProcessingLanes({.method = maxRgb, .evilsAmountPercent = 20.0, .maxRgbAmountPercent = 60.0,
        .pathToWhitePercent = 0.0, .crossSaturation = 4.0}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 1U && lanes.colorProcessingAmount == 0.6F);
    FO4HDR_CHECK(lanes.colorProcessingCrosstalk == 32.0F && lanes.colorProcessingPathToWhiteOff == 1U);
    FO4HDR_CHECK(lanes.colorProcessingCrossSaturation == 4.0F);
    SetColorProcessingLanes({.method = lpm, .pathToWhitePercent = 100.0, .crosstalkRed = 0.5, .crosstalkGreen = 1.0,
        .crosstalkBlue = 0.25}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 3U && lanes.colorProcessingCrosstalk == 1.0F);
    FO4HDR_CHECK(lanes.colorProcessingPathToWhiteOff == 0U);
    FO4HDR_CHECK((lanes.colorProcessingLpmCrosstalk == std::array{0.5F, 1.0F, 0.25F}));
    SetColorProcessingLanes({.method = evils, .evilsAmountPercent = 0.0}, lanes);
    FO4HDR_CHECK(lanes.colorProcessingMethod == 0U);
}

}  // namespace

// Color Processing loads from [ColorProcessing], with Method, and a section per method,
// such as [ColorProcessingMaxRGB], and from their Sdr twins apart: Tone Mapper, each
// method's Amount 100%, Path to White 60%, Cross Saturation 16 and LPM's crosstalk
// {1, 1/2, 1/32} by default, its keys and tokens in any case, out-of-range values clamped,
// the crosstalk saved with every digit and an unknown method repaired. Gamut Expansion, 100% by
// default, has no Sdr twin. Validation refuses
// what the file never holds, and the b13 lanes carry the method only while it replaces some
// color.
void TestColorProcessingConfiguration()
{
    using enum ConfigurationRepairKind;
    const ColorProcessingSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.colorProcessing == defaults && DefaultSdrSettings().colorProcessing == defaults);
    FO4HDR_CHECK(defaults == (ColorProcessingSettings{ColorProcessingMethod::toneMapper, 100.0, 100.0, 100.0, 60.0,
        16.0, 1.0, 0.5, 1.0 / 32.0, 100.0}));

    const auto parsed = ParseWith("[ColorProcessing]\nMethod=maxrgb\ngamutexpansion=25\n[ColorProcessingEVILS]\namount=30\n"
        "[ColorProcessingMaxRGB]\nAmount=60\nPathToWhite=0\nCrossSaturation=4\n"
        "[ColorProcessingLPM]\nCrosstalkRed=0.5\nCrosstalkGreen=1\nCrosstalkBlue=0.0078125\n"
        "[SdrColorProcessing]\nMethod=LPM\nGamutExpansion=30\n[SdrColorProcessingLPM]\nAmount=150\nCrosstalkBlue=0\n"
        "[SdrColorProcessingMaxRGB]\nPathToWhite=-5\nCrossSaturation=0.5\n");
    FO4HDR_CHECK(parsed.value.colorProcessing ==
        (ColorProcessingSettings{.method = ColorProcessingMethod::maxRgb, .evilsAmountPercent = 30.0,
            .maxRgbAmountPercent = 60.0, .pathToWhitePercent = 0.0, .crossSaturation = 4.0, .crosstalkRed = 0.5,
            .crosstalkGreen = 1.0, .crosstalkBlue = 1.0 / 128.0, .gamutExpansionPercent = 25.0}));
    FO4HDR_CHECK(parsed.value.sdrSettings.colorProcessing ==
        (ColorProcessingSettings{.method = ColorProcessingMethod::lpm, .pathToWhitePercent = 0.0,
            .crossSaturation = 1.0, .crosstalkBlue = 1.0 / 128.0}));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "ColorProcessing"), "Method=MaxRGB"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "ColorProcessing"), "GamutExpansion=25"));
    FO4HDR_CHECK(!IniSection(parsed.text, "SdrColorProcessing").contains("GamutExpansion"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "ColorProcessingEVILS"), "Amount=30"));
    const auto maxRgbSection = IniSection(parsed.text, "ColorProcessingMaxRGB");
    FO4HDR_CHECK(HasIniLine(maxRgbSection, "Amount=60") && HasIniLine(maxRgbSection, "CrossSaturation=4"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "ColorProcessingLPM"), "CrosstalkBlue=0.0078125"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrColorProcessing"), "Method=LPM"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrColorProcessingLPM"), "CrosstalkBlue=0.0078125"));
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessingLPM]\nAmount=150\n", clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessingLPM]\nCrosstalkGreen=2\n", clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessing]\nGamutExpansion=150\n", clamped) == 1);
    const auto unknown = ParseWith("[ColorProcessing]\nMethod=Hue\n");
    FO4HDR_CHECK(unknown.value.colorProcessing.method == ColorProcessingMethod::toneMapper);
    FO4HDR_CHECK(ExtraRepairs("[ColorProcessing]\nMethod=Hue\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[ColorProcessing]\nMethod=evils\n").value.colorProcessing.method == ColorProcessingMethod::evils);
    FO4HDR_CHECK(HasIniLine(IniSection(EveryDefaultKey(), "ColorProcessingLPM"), "CrosstalkBlue=0.03125"));

    CheckColorProcessingValidation();
    CheckColorProcessingLanes();
}

}  // namespace fo4hdr::tests
