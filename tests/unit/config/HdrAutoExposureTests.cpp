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
#include <utility>

namespace fo4hdr::tests {
namespace {

// An Auto Exposure number in percent of the game's own, and whether the tone map applies it.
struct AutoExposureNumber
{
    std::string_view key;
    double HdrSettings::* value;
    double minimum;
    double maximum;
    bool inToneMap;
};

constexpr std::array kAutoExposureNumbers{
    AutoExposureNumber{"AutoExposureDarkPlaces", &HdrSettings::autoExposureDarkPlacesPercent, 0.0, 200.0, true},
    AutoExposureNumber{"AutoExposureBrightPlaces", &HdrSettings::autoExposureBrightPlacesPercent, 0.0, 200.0, true},
    AutoExposureNumber{"AutoExposureSpeed", &HdrSettings::autoExposureSpeedPercent, 5.0, 400.0, false}};

[[nodiscard]] const HdrSettings& Profile(const PluginConfigurationResult& result, bool sdr)
{
    return sdr ? result.value.sdrSettings : static_cast<const HdrSettings&>(result.value);
}

[[nodiscard]] HdrSettingsValidationError Validated(const AutoExposureNumber& number, double value, bool sdr)
{
    auto settings = sdr ? DefaultSdrSettings() : HdrSettings{};
    settings.*number.value = value;
    return ValidateProfileSettings(settings, sdr);
}

void CheckNumber(const AutoExposureNumber& number, bool sdr)
{
    const auto line = [&](std::string_view value) {
        return std::format("[{}Effects]\n{}={}\n", sdr ? "Sdr" : "", number.key, value);
    };
    for (const double value : {number.minimum, 100.0, number.maximum})
    {
        const auto text = line(std::format("{}", value));
        const auto parsed = ParseWith(text);
        FO4HDR_CHECK(Profile(parsed, sdr).*number.value == value);
        FO4HDR_CHECK(Profile(parsed, !sdr).*number.value == 100.0);
        FO4HDR_CHECK(ExtraRepairs(text, ConfigurationRepairKind::clamped) == 0);
        FO4HDR_CHECK(Validated(number, value, sdr) == HdrSettingsValidationError::none);
    }
    for (const auto& [value, nearest] :
        {std::pair{number.minimum - 1.0, number.minimum}, std::pair{number.maximum + 1.0, number.maximum}})
    {
        const auto text = line(std::format("{}", value));
        FO4HDR_CHECK(Profile(ParseWith(text), sdr).*number.value == nearest);
        FO4HDR_CHECK(ExtraRepairs(text, ConfigurationRepairKind::clamped) == 1);
        FO4HDR_CHECK(Validated(number, value, sdr) == HdrSettingsValidationError::autoExposureOutOfRange);
    }
    FO4HDR_CHECK(Profile(ParseWith(line("nan")), sdr).*number.value == 100.0);
    FO4HDR_CHECK(Validated(number, std::nan(""), sdr) == HdrSettingsValidationError::autoExposureOutOfRange);
}

void CheckFullAdaptation()
{
    FO4HDR_CHECK(!HdrSettings{}.autoExposureFullAdaptation && !DefaultSdrSettings().autoExposureFullAdaptation);
    for (const bool sdr : {false, true})
    {
        const auto parsed = ParseWith(std::format("[{}Effects]\nAutoExposureFullAdaptation=1\n", sdr ? "Sdr" : ""));
        FO4HDR_CHECK(Profile(parsed, sdr).autoExposureFullAdaptation);
        FO4HDR_CHECK(!Profile(parsed, !sdr).autoExposureFullAdaptation);
    }
}

// SDR replaces the game's tone map only for what the tone map applies.
void CheckSdrNeutrality()
{
    HdrSettings neutral{};
    neutral.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    neutral.localToneMapping.enabled = false;
    neutral.autoExposureFullAdaptation = true;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
    for (const auto& number : kAutoExposureNumbers)
    {
        auto changed = neutral;
        changed.*number.value = number.minimum;
        FO4HDR_CHECK(SdrSceneControlsNeutral(changed) != number.inToneMap);
    }
}

void CheckLanes()
{
    const auto places = [](double dark, double bright) {
        OperatorConstants lanes{};
        SetAutoExposureLanes({.autoExposureDarkPlacesPercent = dark, .autoExposureBrightPlacesPercent = bright}, lanes);
        return lanes.autoExposurePlaces;
    };
    FO4HDR_CHECK((places(100.0, 100.0) == std::array{0.0F, 0.0F}));
    FO4HDR_CHECK((places(0.0, 200.0) == std::array{-1.0F, 1.0F}));
    FO4HDR_CHECK((places(150.0, 75.0) == std::array{0.5F, -0.25F}));
}

}  // namespace

// Auto Exposure's settings load from [Effects] and [SdrEffects] apart, clamped to their range, and are the game's own
// by default.
void TestAutoExposureConfiguration()
{
    for (const auto& number : kAutoExposureNumbers)
    {
        FO4HDR_CHECK(HdrSettings{}.*number.value == 100.0 && DefaultSdrSettings().*number.value == 100.0);
        for (const bool sdr : {false, true}) CheckNumber(number, sdr);
    }
    CheckFullAdaptation();
    CheckSdrNeutrality();
    CheckLanes();
}

}  // namespace fo4hdr::tests
