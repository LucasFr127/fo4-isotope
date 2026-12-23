// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <utility>

namespace fo4hdr::tests {
namespace {

// Split Tone gains are HSV colors at value 1 and saturation 0.75 at 100%, scaled to
// luminance 1, and Smoothness maps 0 to 100% onto -1 to 1; the other Colors page
// values reach the shaders as set.
void CheckColorControlsMath()
{
    HdrSettings colors{};
    colors.saturationMethod = SaturationMethod::perceptual;
    colors.colorBoostPercent = 40.0;
    colors.filmSaturationPercent = 30.0;
    colors.densityPercent = 100.0;
    colors.densityRange = -50.0;
    colors.densityPreserveLuminance = true;
    colors.splitTone = {0.0, 100.0, 120.0, 50.0, 50.0, 75.0, true};
    colors.colorBalance[1] = {0.02, 1.5, 0.75};
    const auto math = DeriveHdrSettingsMath(colors);
    FO4HDR_CHECK(math.saturationMethod == SaturationMethod::perceptual);
    FO4HDR_CHECK(math.colorBoost == 0.4 && math.filmSaturation == 0.3 && math.densityExponent == 2.0);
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
void CheckSplitToneHues()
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

// Each Colors page control rejects a value past its range.
void CheckColorControlsValidation()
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
             Case{[](HdrSettings& s) { s.filmSaturationPercent = 100.01; },
                 Error::filmSaturationOutOfRange},
             Case{[](HdrSettings& s) {
                 s.filmSaturationPercent = std::numeric_limits<double>::quiet_NaN();
             }, Error::filmSaturationOutOfRange},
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

// Each profile keeps its own Film Saturation, which alone changes nothing: it only shapes a
// raise in saturation, so the SDR pass keeps the game's shader.
void CheckFilmSaturationConfiguration()
{
    const auto parsed = ParseWith("[Image]\nFilmSaturation=35\n[SdrImage]\nFilmSaturation=101\n");
    FO4HDR_CHECK(parsed.value.filmSaturationPercent == 35.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.filmSaturationPercent == 100.0);
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::clamped) == 1);
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Image"), "FilmSaturation=35"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrImage"), "FilmSaturation=100"));
    auto sdr = DefaultSdrSettings();
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    sdr.filmSaturationPercent = 100.0;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.saturationPercent = 101.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
}

}  // namespace

void TestColorControls()
{
    CheckColorControlsMath();
    CheckSplitToneHues();
    CheckColorControlsValidation();
    CheckFilmSaturationConfiguration();
}

}  // namespace fo4hdr::tests
