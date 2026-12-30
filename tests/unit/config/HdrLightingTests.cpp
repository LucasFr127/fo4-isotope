// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "OperatorConstants.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace fo4hdr::tests {
namespace {

struct Range
{
    double minimum;
    double maximum;
};

// A [Lighting] number, its range and its default, which leaves the game's light.
struct LightingNumber
{
    std::string_view key;
    double LightingSettings::* value;
    Range range;
    double neutral{100.0};
};

constexpr std::array kLightingNumbers{
    LightingNumber{"LampBrightness", &LightingSettings::lampBrightnessPercent, {0.0, 400.0}},
    LightingNumber{"HighlightStrength", &LightingSettings::highlightStrengthPercent, {0.0, 400.0}},
    LightingNumber{"LightContrast", &LightingSettings::lightContrastPercent, {-50.0, 100.0}, 0.0},
    LightingNumber{"LightEffectsBrightness", &LightingSettings::lightEffectsPercent, {0.0, 400.0}},
    LightingNumber{"NeonBrightness", &LightingSettings::neonBrightnessPercent, {0.0, 400.0}},
    LightingNumber{"NeonRoundness", &LightingSettings::neonRoundnessPercent, {0.0, 100.0}, 0.0},
    LightingNumber{"NeonSurfaceLight", &LightingSettings::neonSurfaceLightPercent, {0.0, 100.0}, 0.0},
    LightingNumber{"CharacterRimLight", &LightingSettings::rimLightPercent, {0.0, 400.0}},
    LightingNumber{"CharacterFillLight", &LightingSettings::fillLightPercent, {0.0, 200.0}, 0.0}};

[[nodiscard]] LightingSettings Parsed(const PluginConfigurationResult& result, bool sdr)
{
    return sdr ? result.value.sdrSettings.lighting : result.value.lighting;
}

[[nodiscard]] HdrSettingsValidationError Validated(const LightingNumber& number, double value, bool sdr)
{
    auto settings = sdr ? DefaultSdrSettings() : HdrSettings{};
    settings.lighting.*number.value = value;
    return ValidateProfileSettings(settings, sdr);
}

void CheckLightingNumber(const LightingNumber& number, bool sdr)
{
    const auto [minimum, maximum] = number.range;
    const auto line = [&](std::string_view value) {
        return std::format("[{}Lighting]\n{}={}\n", sdr ? "Sdr" : "", number.key, value);
    };
    for (const auto value : {minimum, number.neutral, maximum})
    {
        const auto text = line(std::format("{}", value));
        const auto parsed = ParseWith(text);
        FO4HDR_CHECK(Parsed(parsed, sdr).*number.value == value);
        FO4HDR_CHECK(Parsed(parsed, !sdr) == LightingSettings{});
        FO4HDR_CHECK(ExtraRepairs(text, ConfigurationRepairKind::clamped) == 0);
        FO4HDR_CHECK(Validated(number, value, sdr) == HdrSettingsValidationError::none);
    }
    for (const auto& [value, nearest] : {Range{minimum - 1.0, minimum}, Range{maximum + 1.0, maximum}})
    {
        const auto text = line(std::format("{}", value));
        FO4HDR_CHECK(Parsed(ParseWith(text), sdr).*number.value == nearest);
        FO4HDR_CHECK(ExtraRepairs(text, ConfigurationRepairKind::clamped) == 1);
        FO4HDR_CHECK(Validated(number, value, sdr) == HdrSettingsValidationError::lightingOutOfRange);
    }
    FO4HDR_CHECK(Parsed(ParseWith(line("nan")), sdr).*number.value == number.neutral);
    FO4HDR_CHECK(ExtraRepairs(line("nan"), ConfigurationRepairKind::defaulted) == 1);
    FO4HDR_CHECK(Validated(number, std::nan(""), sdr) == HdrSettingsValidationError::lightingOutOfRange);
}

// The switch loads into its own profile, off by default, and leaves SDR's tone map to the game.
void CheckCharacterLightFade()
{
    FO4HDR_CHECK(!LightingSettings{}.characterLightFades);
    for (const bool sdr : {false, true})
    {
        const auto parsed = ParseWith(std::format("[{}Lighting]\nCharacterLightFade=1\n", sdr ? "Sdr" : ""));
        FO4HDR_CHECK((Parsed(parsed, sdr) == LightingSettings{.characterLightFades = true}));
        FO4HDR_CHECK(Parsed(parsed, !sdr) == LightingSettings{});
    }
    auto settings = VanillaSdrSettings();
    settings.lighting.characterLightFades = true;
    FO4HDR_CHECK(SdrSceneControlsNeutral(settings));
}

// Both switches of Neon Roundness load into their own profile, on by default, and leave SDR's tone map to the game.
void CheckNeonSwitches()
{
    for (const auto& [key, member] : {std::pair{"NeonHideOverlaps", &LightingSettings::neonHidesOverlaps},
             std::pair{"NeonSmoothBends", &LightingSettings::neonSmoothsBends}})
    {
        FO4HDR_CHECK(LightingSettings{}.*member);
        LightingSettings off{};
        off.*member = false;
        for (const bool sdr : {false, true})
        {
            const auto parsed = ParseWith(std::format("[{}Lighting]\n{}=0\n", sdr ? "Sdr" : "", key));
            FO4HDR_CHECK(Parsed(parsed, sdr) == off && Parsed(parsed, !sdr) == LightingSettings{});
        }
        auto settings = VanillaSdrSettings();
        settings.lighting = off;
        FO4HDR_CHECK(SdrSceneControlsNeutral(settings));
    }
}

// SDR replaces the game's tone map only for a control that the tone map applies.
void CheckSdrNeutrality()
{
    const auto neutral = VanillaSdrSettings();
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
    for (const auto& number : kLightingNumbers)
    {
        auto changed = neutral;
        changed.lighting.*number.value =
            number.neutral == number.range.minimum ? number.range.maximum : number.range.minimum;
        const std::array outsideToneMap{&LightingSettings::lightEffectsPercent,
            &LightingSettings::neonBrightnessPercent, &LightingSettings::neonRoundnessPercent,
            &LightingSettings::rimLightPercent, &LightingSettings::fillLightPercent};
        FO4HDR_CHECK(SdrSceneControlsNeutral(changed) ==
            (std::ranges::find(outsideToneMap, number.value) != outsideToneMap.end()));
    }
}

// Pip-Boy Brightness loads from [Output] and [SdrOutput] apart, SDR's up to the game's own screen.
void CheckPipBoyKeys()
{
    const auto parsed = ParseWith("[Output]\nPipBoyBrightness=300\n[SdrOutput]\nPipBoyBrightness=300\n").value;
    FO4HDR_CHECK(parsed.pipBoyBrightnessPercent == 300.0);
    FO4HDR_CHECK(parsed.sdrSettings.pipBoyBrightnessPercent == 100.0);
    constexpr std::string_view sdrText = "[SdrOutput]\nPipBoyBrightness=60\n";
    const auto dimmed = ParseWith(sdrText).value;
    FO4HDR_CHECK(dimmed.pipBoyBrightnessPercent == 100.0);
    FO4HDR_CHECK(dimmed.sdrSettings.pipBoyBrightnessPercent == 60.0);
    FO4HDR_CHECK(ExtraRepairs(sdrText, ConfigurationRepairKind::clamped) == 0);
    FO4HDR_CHECK(ExtraRepairs("[Output]\nPipBoyBrightness=10\n", ConfigurationRepairKind::clamped) == 1);
}

void CheckPipBoyRange(bool sdr)
{
    const auto error = [sdr](double percent) {
        auto settings = sdr ? DefaultSdrSettings() : HdrSettings{};
        settings.pipBoyBrightnessPercent = percent;
        return ValidateProfileSettings(settings, sdr);
    };
    using enum HdrSettingsValidationError;
    FO4HDR_CHECK(error(25.0) == none && error(100.0) == none);
    FO4HDR_CHECK(error(400.0) == (sdr ? pipBoyBrightnessOutOfRange : none));
    for (const double percent : {24.0, 401.0, std::nan("")}) FO4HDR_CHECK(error(percent) == pipBoyBrightnessOutOfRange);
}

// SDR's tone map draws for it.
void CheckPipBoyNeutrality()
{
    auto settings = VanillaSdrSettings();
    FO4HDR_CHECK(SdrSceneControlsNeutral(settings));
    settings.pipBoyBrightnessPercent = 60.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(settings));
}

// Only the controls that read the game's surfaces ask for them.
void CheckLightingLanes()
{
    const auto lanes = [](const HdrSettings& values) {
        OperatorConstants result{};
        SetLightingLanes(values, result);
        return result;
    };
    const auto neutral = lanes({});
    FO4HDR_CHECK(neutral.surfaceControls == 0U && neutral.lampBrightnessChange == 0.0F);
    FO4HDR_CHECK(neutral.highlightStrengthChange == 0.0F && neutral.lightContrast == 0.0F);
    FO4HDR_CHECK(neutral.pipBoyBrightnessChange == 0.0F);
    const auto screen = lanes({.pipBoyBrightnessPercent = 250.0, .lighting = {}});
    FO4HDR_CHECK(screen.surfaceControls == 0U && screen.pipBoyBrightnessChange == 1.5F);
    const auto lamps = lanes({.lighting = {.lampBrightnessPercent = 300.0}});
    FO4HDR_CHECK(lamps.surfaceControls == kSurfaceLights && lamps.lampBrightnessChange == 2.0F);
    const auto shine = lanes({.lighting = {.highlightStrengthPercent = 0.0}});
    FO4HDR_CHECK(shine.surfaceControls == kSurfaceLights && shine.highlightStrengthChange == -1.0F);
    const auto contrast = lanes({.lighting = {.lightContrastPercent = -50.0}});
    FO4HDR_CHECK(contrast.surfaceControls == kSurfaceLights && contrast.lightContrast == -0.5F);
    const auto neon = lanes({.lighting = {.neonSurfaceLightPercent = 50.0}});
    FO4HDR_CHECK(neon.surfaceControls == kSurfaceNeonLight && neon.lampBrightnessChange == 0.0F);
}

}  // namespace

// The Lighting page's settings load from [Lighting] and [SdrLighting] apart, clamped to their
// range, and their lanes, Pip-Boy Brightness's among them, hold the change from the default, so
// that a zeroed buffer keeps the game's light.
void TestLightingConfiguration()
{
    for (const auto& number : kLightingNumbers)
    {
        FO4HDR_CHECK(LightingSettings{}.*number.value == number.neutral);
        for (const bool sdr : {false, true}) CheckLightingNumber(number, sdr);
    }
    CheckCharacterLightFade();
    CheckNeonSwitches();
    CheckSdrNeutrality();
    CheckPipBoyKeys();
    for (const bool sdr : {false, true}) CheckPipBoyRange(sdr);
    CheckPipBoyNeutrality();
    CheckLightingLanes();
}

}  // namespace fo4hdr::tests
