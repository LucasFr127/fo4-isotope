// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "OperatorConstants.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <cmath>

namespace fo4hdr::tests {
namespace {

// Validation refuses each field out of its range in both profiles.
void CheckColorModeValidation()
{
    for (const auto& invalidMode : {ColorModeSettings{static_cast<ColorMode>(kColorModeCount), 100.0, 25.0},
             ColorModeSettings{ColorMode::lpm, 100.5, 25.0}, ColorModeSettings{ColorMode::maxRgb, 50.0, -0.5},
             ColorModeSettings{ColorMode::evils, std::nan(""), 25.0}})
    {
        HdrSettings settings{};
        settings.colorMode = invalidMode;
        FO4HDR_CHECK(ValidateProfileSettings(settings, false) == HdrSettingsValidationError::colorModeOutOfRange);
        auto sdr = DefaultSdrSettings();
        sdr.colorMode = invalidMode;
        FO4HDR_CHECK(ValidateProfileSettings(sdr, true) == HdrSettingsValidationError::colorModeOutOfRange);
    }
}

// The lanes carry the mode only while it replaces some color, with Path to White's exponent
// from 32 at 0%, which fades nothing, to 1 at 100%.
void CheckColorModeLanes()
{
    FO4HDR_CHECK(PathToWhiteExponent(0.0) == 32.0 && PathToWhiteExponent(100.0) == 1.0);
    FO4HDR_CHECK(std::abs(PathToWhiteExponent(25.0) - std::pow(32.0, 0.75)) < 1.0e-12);
    FO4HDR_CHECK(!ColorModeActive(ColorModeSettings{}) && !ColorModeActive({ColorMode::evils, 0.0, 25.0}));
    OperatorConstants lanes{};
    SetColorModeLanes({ColorMode::maxRgb, 60.0, 0.0}, lanes);
    FO4HDR_CHECK(lanes.colorMode == 1U && lanes.colorModeAmount == 0.6F);
    FO4HDR_CHECK(lanes.colorModeCrosstalk == 32.0F && lanes.colorModePathToWhiteOff == 1U);
    SetColorModeLanes({ColorMode::lpm, 100.0, 100.0}, lanes);
    FO4HDR_CHECK(lanes.colorMode == 3U && lanes.colorModeCrosstalk == 1.0F && lanes.colorModePathToWhiteOff == 0U);
    SetColorModeLanes({ColorMode::evils, 0.0, 25.0}, lanes);
    FO4HDR_CHECK(lanes.colorMode == 0U);
}

}  // namespace

// Color Mode loads from [GlobalToneMapping] and [SdrGlobalToneMapping] apart: Tone Mapper,
// Amount 100% and Path to White 25% by default, its tokens in any case, out-of-range
// percentages clamped and an unknown mode repaired. Validation refuses what the file never
// holds, and the b13 lanes carry the mode only while it replaces some color, with Path to
// White's exponent running from 32 at 0%, which fades nothing, to 1 at 100%.
void TestColorModeConfiguration()
{
    using enum ConfigurationRepairKind;
    const ColorModeSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.colorMode == defaults && DefaultSdrSettings().colorMode == defaults);
    FO4HDR_CHECK(defaults == (ColorModeSettings{ColorMode::toneMapper, 100.0, 25.0}));

    const auto parsed = ParseWith("[GlobalToneMapping]\nColorMode=maxrgb\nColorModeAmount=60\nPathToWhite=0\n"
        "[SdrGlobalToneMapping]\nColorMode=LPM\nColorModeAmount=150\nPathToWhite=-5\n");
    FO4HDR_CHECK(parsed.value.colorMode == (ColorModeSettings{ColorMode::maxRgb, 60.0, 0.0}));
    FO4HDR_CHECK(parsed.value.sdrSettings.colorMode == (ColorModeSettings{ColorMode::lpm, 100.0, 0.0}));
    const auto hdrSection = IniSection(parsed.text, "GlobalToneMapping");
    FO4HDR_CHECK(HasIniLine(hdrSection, "ColorMode=MaxRGB") && HasIniLine(hdrSection, "ColorModeAmount=60"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrGlobalToneMapping"), "ColorMode=LPM"));
    FO4HDR_CHECK(ExtraRepairs("[GlobalToneMapping]\nColorModeAmount=150\n", clamped) == 1);
    const auto unknown = ParseWith("[GlobalToneMapping]\nColorMode=Hue\n");
    FO4HDR_CHECK(unknown.value.colorMode.mode == ColorMode::toneMapper);
    FO4HDR_CHECK(ExtraRepairs("[GlobalToneMapping]\nColorMode=Hue\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[GlobalToneMapping]\nColorMode=evils\n").value.colorMode.mode == ColorMode::evils);

    CheckColorModeValidation();
    CheckColorModeLanes();
}

}  // namespace fo4hdr::tests
