// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "OperatorConstants.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

namespace fo4hdr::tests {
namespace {

struct Range
{
    double minimum;
    double maximum;
};

// A [Lighting] number, its range in each profile and its default, which leaves the game's light.
struct LightingNumber
{
    std::string_view key;
    double LightingSettings::* value;
    Range hdr;
    Range sdr;
    double neutral{100.0};
};

constexpr std::array kLightingNumbers{
    LightingNumber{"PipBoyBrightness", &LightingSettings::pipBoyBrightnessPercent, {25.0, 400.0}, {25.0, 100.0}}};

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
    const auto [minimum, maximum] = sdr ? number.sdr : number.hdr;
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

// SDR replaces the game's tone map only for a control that changes the picture.
void CheckSdrNeutrality()
{
    HdrSettings neutral{};
    neutral.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    neutral.localToneMapping.enabled = false;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
    for (const auto& number : kLightingNumbers)
    {
        auto changed = neutral;
        changed.lighting.*number.value = number.sdr.minimum;
        FO4HDR_CHECK(!SdrSceneControlsNeutral(changed));
    }
}

}  // namespace

// The Lighting page's settings load from [Lighting] and [SdrLighting] apart, clamped to each
// profile's range, and their lanes hold the change from the default, so that a zeroed buffer
// keeps the game's light.
void TestLightingConfiguration()
{
    for (const auto& number : kLightingNumbers)
    {
        FO4HDR_CHECK(LightingSettings{}.*number.value == number.neutral);
        for (const bool sdr : {false, true}) CheckLightingNumber(number, sdr);
    }
    CheckSdrNeutrality();
    OperatorConstants lanes{};
    SetLightingLanes({}, lanes);
    FO4HDR_CHECK(lanes.pipBoyBrightnessChange == 0.0F);
    SetLightingLanes({.pipBoyBrightnessPercent = 250.0}, lanes);
    FO4HDR_CHECK(lanes.pipBoyBrightnessChange == 1.5F);
}

}  // namespace fo4hdr::tests
