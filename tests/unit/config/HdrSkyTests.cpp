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
#include <type_traits>
#include <utility>

namespace fo4hdr::tests {
namespace {

template <class Settings>
struct PageNumber
{
    std::string_view key;
    double Settings::* value;
    double minimum;
    double maximum;
};

// One of the two pages: its section, where its settings are, and its numbers.
template <class Settings, std::size_t Count>
struct Page
{
    std::string_view section;
    Settings HdrSettings::* settings;
    HdrSettingsValidationError outOfRange;
    std::array<PageNumber<Settings>, Count> numbers;
};

constexpr Page<SkySettings, 7> kSkyPage{"Sky", &HdrSettings::sky, HdrSettingsValidationError::skyOutOfRange,
    {{{"SkyBrightnessEV", &SkySettings::brightnessEv, -4.0, 4.0},
        {"SkySaturation", &SkySettings::saturationPercent, 0.0, 200.0},
        {"SkyTemperature", &SkySettings::temperature, -100.0, 100.0}, {"SkyTint", &SkySettings::tint, -100.0, 100.0},
        {"WaterBrightnessEV", &SkySettings::waterBrightnessEv, -4.0, 4.0},
        {"WaterTemperature", &SkySettings::waterTemperature, -100.0, 100.0},
        {"WaterTint", &SkySettings::waterTint, -100.0, 100.0}}}};

constexpr Page<FogSettings, 12> kFogPage{"Fog", &HdrSettings::fog, HdrSettingsValidationError::fogOutOfRange,
    {{{"Fog", &FogSettings::fogPercent, 0.0, 400.0}, {"NearFog", &FogSettings::nearFogPercent, 0.0, 400.0},
        {"GroundFog", &FogSettings::groundFogPercent, 0.0, 400.0},
        {"GroundFogHeight", &FogSettings::groundFogHeightMeters, 10.0, 300.0},
        {"FogOnSky", &FogSettings::fogOnSkyPercent, 0.0, 100.0},
        {"FogBrightnessEV", &FogSettings::brightnessEv, -4.0, 4.0},
        {"FogSaturation", &FogSettings::saturationPercent, 0.0, 200.0},
        {"FogTemperature", &FogSettings::temperature, -100.0, 100.0}, {"FogTint", &FogSettings::tint, -100.0, 100.0},
        {"SunGlow", &FogSettings::sunGlowPercent, 0.0, 400.0}, {"Mist", &FogSettings::mistPercent, 0.0, 200.0},
        {"GodRays", &FogSettings::godRaysPercent, 0.0, 400.0}}}};

[[nodiscard]] auto Parsed(const auto& page, const std::string& ini, bool sdr)
{
    const auto result = ParseWith(ini);
    return (sdr ? result.value.sdrSettings : static_cast<const HdrSettings&>(result.value)).*page.settings;
}

// All of a page's numbers, each as `value` gives it.
[[nodiscard]] std::string Lines(const auto& page, bool sdr, const auto& value)
{
    auto lines = std::format("[{}{}]\n", sdr ? "Sdr" : "", page.section);
    for (const auto& number : page.numbers) lines += std::format("{}={}\n", number.key, value(number));
    return lines;
}

void CheckNumberIsValidated(const auto& page, const auto& number, double value, bool sdr)
{
    const double past = value + (value == number.minimum ? -1.0 : 1.0);
    for (const auto& [tried, error] :
        {std::pair{value, HdrSettingsValidationError::none}, std::pair{past, page.outOfRange},
            std::pair{std::numeric_limits<double>::quiet_NaN(), page.outOfRange}})
    {
        auto settings = sdr ? DefaultSdrSettings() : HdrSettings{};
        settings.*page.settings.*number.value = tried;
        FO4HDR_CHECK(ValidateProfileSettings(settings, sdr) == error);
    }
}

// Each profile's keys load apart and stop at their ranges.
void CheckNumbers(const auto& page, bool sdr)
{
    using Settings = std::remove_cvref_t<decltype(HdrSettings{}.*page.settings)>;
    const auto count = std::ssize(page.numbers);
    const auto unread = Lines(page, sdr, [](const auto&) { return "far"; });
    FO4HDR_CHECK(Parsed(page, unread, sdr) == Settings{});
    FO4HDR_CHECK(ExtraRepairs(unread, ConfigurationRepairKind::defaulted) == count);
    // A value of its own for each shows that no key writes another's number.
    const auto own = [&page](const auto& number) {
        return number.maximum / 2.0 - static_cast<double>(&number - page.numbers.data() + 1) / 64.0;
    };
    const auto apart = Lines(page, sdr, own);
    FO4HDR_CHECK(Parsed(page, apart, !sdr) == Settings{});
    for (const auto& number : page.numbers)
        FO4HDR_CHECK(test::Approx(Parsed(page, apart, sdr).*number.value, own(number), 1.0e-3));
    for (const bool lowest : {false, true})
    {
        const auto end = [lowest](const auto& number) { return lowest ? number.minimum : number.maximum; };
        const auto outside =
            Lines(page, sdr, [&](const auto& number) { return end(number) + (lowest ? -1.0 : 1.0); });
        FO4HDR_CHECK(ExtraRepairs(outside, ConfigurationRepairKind::clamped) == count);
        for (const auto& number : page.numbers)
        {
            FO4HDR_CHECK(Parsed(page, outside, sdr).*number.value == end(number));
            CheckNumberIsValidated(page, number, end(number), sdr);
        }
    }
}

[[nodiscard]] std::array<double, 3> Turned(const ColorMatrix& matrix, const std::array<double, 3>& color)
{
    std::array<double, 3> turned{};
    for (std::size_t entry = 0; entry < matrix.size(); ++entry) turned[entry / 3] += matrix[entry] * color[entry % 3];
    return turned;
}

[[nodiscard]] double Luminance(const std::array<double, 3>& color)
{
    return 0.2125 * color[0] + 0.7154 * color[1] + 0.0721 * color[2];
}

// Brightness and Saturation mean what Exposure and Saturation do to the picture.
void CheckSkyChanges()
{
    constexpr std::array blue{0.2, 0.4, 0.9};
    FO4HDR_CHECK(DeriveSkyChanges({}, {}) == SkyChanges{});
    const auto sky = [&blue](const SkySettings& settings) { return Turned(DeriveSkyChanges(settings, {}).sky, blue); };
    const auto dimmed = sky({.brightnessEv = -2.0});
    const auto gray = sky({.saturationPercent = 0.0});
    const auto vivid = sky({.saturationPercent = 200.0});
    for (std::size_t channel = 0; channel < blue.size(); ++channel)
    {
        FO4HDR_CHECK(test::Approx(dimmed[channel], blue[channel] / 4.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(gray[channel], Luminance(blue), 1.0e-6));
        FO4HDR_CHECK(test::Approx(vivid[channel], 2.0 * blue[channel] - Luminance(blue), 1.0e-6));
    }
    // Temperature comes before Saturation, so without color a warmer sky is gray, too.
    const auto warmGray = sky({.saturationPercent = 0.0, .temperature = 80.0});
    FO4HDR_CHECK(test::Approx(warmGray[0], warmGray[1], 1.0e-6) && test::Approx(warmGray[1], warmGray[2], 1.0e-6));
}

// The amounts are shares, and a height without ground fog is no change.
void CheckFogAmounts()
{
    const auto fog = [](const FogSettings& settings) { return DeriveSkyChanges({}, settings); };
    FO4HDR_CHECK((fog({.fogPercent = 250.0, .nearFogPercent = 50.0}) ==
        SkyChanges{.fog = {.amount = 2.5F, .closeBy = 0.5F}}));
    FO4HDR_CHECK((fog({.groundFogPercent = 100.0, .fogOnSkyPercent = 25.0, .sunGlowPercent = 0.0}) ==
        SkyChanges{.fog = {.ground = 1.0F, .groundHeight = 2800.0F, .onSky = 0.25F, .sunGlow = 0.0F}}));
    FO4HDR_CHECK(fog({.groundFogHeightMeters = 80.0}) == SkyChanges{});
    // Two of the page's settings act where the game draws mist and light shafts.
    FO4HDR_CHECK(fog({.mistPercent = 0.0, .godRaysPercent = 0.0}) == SkyChanges{});
}

// The fog has the sky's color and its own on top, but a room's has only its own. The horizon takes the fog's hue
// without its brightness, and the rest of the sky none of it.
void CheckFogColor()
{
    constexpr std::array blue{0.2, 0.4, 0.9};
    const SkySettings sky{.brightnessEv = 1.0, .saturationPercent = 50.0, .temperature = -20.0};
    const FogSettings hue{.saturationPercent = 30.0, .temperature = 60.0, .tint = 10.0};
    auto fog = hue;
    fog.brightnessEv = -2.0;
    const auto changes = DeriveSkyChanges(sky, fog);
    FO4HDR_CHECK(changes.sky == DeriveSkyChanges(sky, {}).sky);
    const auto room = Turned(changes.fog.rooms, blue);
    const auto outdoors = Turned(changes.fog.outdoors, blue);
    const auto horizon = Turned(changes.horizon, blue);
    const auto after = Turned(changes.fog.rooms, Turned(changes.sky, blue));
    const auto bright = Turned(DeriveSkyChanges({}, hue).fog.rooms, blue);
    for (std::size_t channel = 0; channel < blue.size(); ++channel)
    {
        FO4HDR_CHECK(test::Approx(outdoors[channel], after[channel], 1.0e-6));
        FO4HDR_CHECK(test::Approx(horizon[channel], 4.0 * after[channel], 1.0e-5));
        FO4HDR_CHECK(test::Approx(room[channel], bright[channel] / 4.0, 1.0e-6));
    }
    const auto unchanged = DeriveSkyChanges(sky, {});
    FO4HDR_CHECK(unchanged.horizon == unchanged.sky && unchanged.fog.outdoors == unchanged.sky);
    FO4HDR_CHECK(unchanged.fog.rooms == kSameColors);
    // Each setting does to the fog what its namesake does to the sky.
    FO4HDR_CHECK(DeriveSkyChanges({}, {.temperature = 40.0, .tint = -30.0}).fog.rooms ==
        DeriveSkyChanges({.temperature = 40.0, .tint = -30.0}, {}).sky);
    FO4HDR_CHECK(DeriveSkyChanges({}, {.brightnessEv = 1.0, .saturationPercent = 30.0}).fog.rooms ==
        DeriveSkyChanges({.brightnessEv = 1.0, .saturationPercent = 30.0}, {}).sky);
}

// Temperature and Tint turn the sky as the picture's own do, and white water with it.
void CheckSkyAndWaterWhite()
{
    HdrSettings picture{};
    picture.temperature = 40.0;
    picture.tint = -30.0;
    const auto matrix = DeriveHdrSettingsMath(picture).colorAdaptationBt709;
    const auto sky = DeriveSkyChanges({.temperature = 40.0, .tint = -30.0}, {}).sky;
    for (std::size_t entry = 0; entry < matrix.size(); ++entry)
        FO4HDR_CHECK(test::Approx(sky[entry], matrix[entry], 1.0e-6));
    // White water takes the color that the sky's white does, and even the strongest leaves it some light of each.
    const auto water = DeriveSkyChanges(
        {.waterBrightnessEv = 1.0, .waterTemperature = 40.0, .waterTint = -30.0}, {}).water;
    const auto white = Turned(sky, {1.0, 1.0, 1.0});
    for (std::size_t channel = 0; channel < white.size(); ++channel)
        FO4HDR_CHECK(test::Approx(water[channel], 2.0 * white[channel], 1.0e-6));
    for (const auto& [temperature, tint] :
        {std::pair{-100.0, -100.0}, {-100.0, 100.0}, {100.0, -100.0}, {100.0, 100.0}})
        FO4HDR_CHECK(std::ranges::all_of(
            DeriveSkyChanges({.waterTemperature = temperature, .waterTint = tint}, {}).water,
            [](float gain) { return gain > 0.05F && gain < 2.0F; }));
}

// The game draws these colors itself, so SDR does not need FO4Isotope's tone map for them.
void CheckSkyNeedsNoToneMap()
{
    HdrSettings sdr{};
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.sky = {.brightnessEv = -1.0, .waterBrightnessEv = 1.0};
    sdr.fog = {.fogPercent = 50.0, .brightnessEv = -1.0, .mistPercent = 0.0};
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
}

}  // namespace

void TestSkyConfiguration()
{
    for (const bool sdr : {false, true})
    {
        CheckNumbers(kSkyPage, sdr);
        CheckNumbers(kFogPage, sdr);
    }
    CheckSkyChanges();
    CheckFogAmounts();
    CheckFogColor();
    CheckSkyAndWaterWhite();
    CheckSkyNeedsNoToneMap();
}

}  // namespace fo4hdr::tests
