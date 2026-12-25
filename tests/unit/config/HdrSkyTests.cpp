// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace fo4hdr::tests {
namespace {

struct SkyNumber
{
    std::string_view key;
    double SkySettings::* value;
    double minimum;
    double maximum;
};

constexpr std::array kSkyNumbers{
    SkyNumber{"SkyBrightnessEV", &SkySettings::brightnessEv, -4.0, 4.0},
    SkyNumber{"SkySaturation", &SkySettings::saturationPercent, 0.0, 200.0},
    SkyNumber{"SkyTemperature", &SkySettings::temperature, -100.0, 100.0},
    SkyNumber{"SkyTint", &SkySettings::tint, -100.0, 100.0},
    SkyNumber{"Fog", &SkySettings::fogPercent, 0.0, 400.0},
    SkyNumber{"WaterBrightnessEV", &SkySettings::waterBrightnessEv, -4.0, 4.0},
    SkyNumber{"WaterTemperature", &SkySettings::waterTemperature, -100.0, 100.0},
    SkyNumber{"WaterTint", &SkySettings::waterTint, -100.0, 100.0}};

[[nodiscard]] SkySettings ParsedSky(const PluginConfigurationResult& result, bool sdr)
{
    return sdr ? result.value.sdrSettings.sky : result.value.sky;
}

// All of the page's numbers, each as `value` gives it.
[[nodiscard]] std::string SkyLines(bool sdr, const auto& value)
{
    auto lines = std::format("[{}Sky]\n", sdr ? "Sdr" : "");
    for (const auto& number : kSkyNumbers) lines += std::format("{}={}\n", number.key, value(number));
    return lines;
}

void CheckSkyNumberIsValidated(const SkyNumber& number, double value, bool sdr)
{
    using enum HdrSettingsValidationError;
    const double past = value + (value == number.minimum ? -1.0 : 1.0);
    for (const auto& [tried, error] : {std::pair{value, none}, std::pair{past, skyOutOfRange},
             std::pair{std::numeric_limits<double>::quiet_NaN(), skyOutOfRange}})
    {
        auto settings = sdr ? DefaultSdrSettings() : HdrSettings{};
        settings.sky.*number.value = tried;
        FO4HDR_CHECK(ValidateProfileSettings(settings, sdr) == error);
    }
}

// Each profile's keys load apart and stop at their ranges.
void CheckSkyNumbers(bool sdr)
{
    constexpr auto count = std::ssize(kSkyNumbers);
    const auto unread = SkyLines(sdr, [](const SkyNumber&) { return "far"; });
    FO4HDR_CHECK(ParsedSky(ParseWith(unread), sdr) == SkySettings{});
    FO4HDR_CHECK(ExtraRepairs(unread, ConfigurationRepairKind::defaulted) == count);
    // A value of its own for each shows that no key writes another's number.
    const auto own = [](const SkyNumber& number) {
        return static_cast<double>(&number - kSkyNumbers.data() + 1) / 4.0;
    };
    const auto apart = ParseWith(SkyLines(sdr, own));
    FO4HDR_CHECK(ParsedSky(apart, !sdr) == SkySettings{});
    for (const auto& number : kSkyNumbers) FO4HDR_CHECK(ParsedSky(apart, sdr).*number.value == own(number));
    for (const auto end : {&SkyNumber::minimum, &SkyNumber::maximum})
    {
        const double step = end == &SkyNumber::minimum ? -1.0 : 1.0;
        const auto outside = SkyLines(sdr, [&](const SkyNumber& number) { return number.*end + step; });
        FO4HDR_CHECK(ExtraRepairs(outside, ConfigurationRepairKind::clamped) == count);
        for (const auto& number : kSkyNumbers)
        {
            FO4HDR_CHECK(ParsedSky(ParseWith(outside), sdr).*number.value == number.*end);
            CheckSkyNumberIsValidated(number, number.*end, sdr);
        }
    }
}

[[nodiscard]] std::array<double, 3> Turned(const SkyChanges& changes, const std::array<double, 3>& color)
{
    std::array<double, 3> turned{};
    for (std::size_t entry = 0; entry < changes.sky.size(); ++entry)
        turned[entry / 3] += changes.sky[entry] * color[entry % 3];
    return turned;
}

[[nodiscard]] double Luminance(const std::array<double, 3>& color)
{
    return 0.2125 * color[0] + 0.7154 * color[1] + 0.0721 * color[2];
}

// Brightness and Saturation mean what Exposure and Saturation do to the picture, and Fog is a share.
void CheckSkyChanges()
{
    constexpr std::array blue{0.2, 0.4, 0.9};
    FO4HDR_CHECK(DeriveSkyChanges({}) == SkyChanges{});
    const auto dimmed = Turned(DeriveSkyChanges({.brightnessEv = -2.0}), blue);
    const auto gray = Turned(DeriveSkyChanges({.saturationPercent = 0.0}), blue);
    const auto vivid = Turned(DeriveSkyChanges({.saturationPercent = 200.0}), blue);
    for (std::size_t channel = 0; channel < blue.size(); ++channel)
    {
        FO4HDR_CHECK(test::Approx(dimmed[channel], blue[channel] / 4.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(gray[channel], Luminance(blue), 1.0e-6));
        FO4HDR_CHECK(test::Approx(vivid[channel], 2.0 * blue[channel] - Luminance(blue), 1.0e-6));
    }
    // Temperature comes before Saturation, so without color a warmer sky is gray, too.
    const auto warmGray = Turned(DeriveSkyChanges({.saturationPercent = 0.0, .temperature = 80.0}), blue);
    FO4HDR_CHECK(test::Approx(warmGray[0], warmGray[1], 1.0e-6) && test::Approx(warmGray[1], warmGray[2], 1.0e-6));
    FO4HDR_CHECK(DeriveSkyChanges({.fogPercent = 250.0}).fog == 2.5F);
}

// Temperature and Tint turn the sky as the picture's own do, and white water with it.
void CheckSkyAndWaterWhite()
{
    HdrSettings picture{};
    picture.temperature = 40.0;
    picture.tint = -30.0;
    const auto matrix = DeriveHdrSettingsMath(picture).colorAdaptationBt709;
    const auto sky = DeriveSkyChanges({.temperature = 40.0, .tint = -30.0});
    for (std::size_t entry = 0; entry < matrix.size(); ++entry)
        FO4HDR_CHECK(test::Approx(sky.sky[entry], matrix[entry], 1.0e-6));
    // White water takes the color that the sky's white does, and even the strongest leaves it some light of each.
    const auto water = DeriveSkyChanges(
        {.waterBrightnessEv = 1.0, .waterTemperature = 40.0, .waterTint = -30.0}).water;
    const auto white = Turned(sky, {1.0, 1.0, 1.0});
    for (std::size_t channel = 0; channel < white.size(); ++channel)
        FO4HDR_CHECK(test::Approx(water[channel], 2.0 * white[channel], 1.0e-6));
    for (const auto& [temperature, tint] :
        {std::pair{-100.0, -100.0}, {-100.0, 100.0}, {100.0, -100.0}, {100.0, 100.0}})
        FO4HDR_CHECK(std::ranges::all_of(DeriveSkyChanges({.waterTemperature = temperature, .waterTint = tint}).water,
            [](float gain) { return gain > 0.05F && gain < 2.0F; }));
}

// The game draws these colors itself, so SDR does not need FO4Isotope's tone map for them.
void CheckSkyNeedsNoToneMap()
{
    HdrSettings sdr{};
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.sky = {.brightnessEv = -1.0, .fogPercent = 50.0, .waterBrightnessEv = 1.0};
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
}

}  // namespace

void TestSkyConfiguration()
{
    for (const bool sdr : {false, true}) CheckSkyNumbers(sdr);
    CheckSkyChanges();
    CheckSkyAndWaterWhite();
    CheckSkyNeedsNoToneMap();
}

}  // namespace fo4hdr::tests
