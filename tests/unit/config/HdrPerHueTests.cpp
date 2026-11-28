// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "SettingsPersistence.hpp"
#include "reference/PerHueSourceOracle.hpp"
#include "TestHarness.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <utility>

namespace fo4hdr::tests {

void TestPerHuePreparationStrengths(PerHuePrepared& prepared)
{
    // Check the public settings-to-source-parameter contract independently of
    // the oracle below, which deliberately starts from prepared parameters.
    constexpr std::array strengths{0.0, 25.0, 50.0, 100.0};
    constexpr std::array rawRegions{
        PerHueRegionSettings{-8.0, 60.0, -75.0},
        PerHueRegionSettings{6.0, 140.0, 50.0}};
    for (const auto strengthPercent : strengths)
    {
        PerHueSettings folded{};
        folded.enabled = true;
        folded.strengthPercent = strengthPercent;
        folded.regions[0] = rawRegions[0];
        folded.regions[4] = rawRegions[1];
        FO4HDR_CHECK(PreparePerHue(folded, prepared));
        const auto strength = strengthPercent / 100.0;
        for (const auto index : {std::size_t{0}, std::size_t{4}})
        {
            const auto& raw = folded.regions[index];
            FO4HDR_CHECK(test::Approx(prepared.regions[index][0],
                raw.hueDegrees * std::numbers::pi / 180.0 * strength,
                1.0e-14));
            FO4HDR_CHECK(test::Approx(prepared.regions[index][1],
                1.0 + (raw.saturationPercent / 100.0 - 1.0) * strength,
                1.0e-14));
            FO4HDR_CHECK(test::Approx(prepared.regions[index][2],
                raw.brightness / 100.0 * strength, 1.0e-14));
        }
        FO4HDR_CHECK(prepared.effectiveActive == (strengthPercent != 0.0));
    }
}

// The smallest 1 + d(shift)/d(hue) around the circle; above 0 keeps hue order.
[[nodiscard]] double MinimumHueOrderSlope(const PerHuePrepared& prepared)
{
    constexpr double step = 360.0 / 4096.0;
    double minimum{std::numeric_limits<double>::infinity()};
    for (unsigned index = 0; index < 4096; ++index)
    {
        const auto hue = index * step;
        const auto left = EvaluatePerHueShiftDegrees(hue, prepared);
        const auto right = EvaluatePerHueShiftDegrees(hue + step, prepared);
        minimum = std::min(minimum, 1.0 + (right - left) / step);
    }
    return minimum;
}

// Per Hue scales with Exposure at every EV of its range while the Value Mask, which
// selects by absolute brightness, is 0.
void CheckPerHueHomogeneity(PerHueRgb sample, const PerHuePrepared& prepared)
{
    const auto output = ApplyPerHue(sample, prepared);
    for (double ev = kMinimumSceneExposureEv; ev <= kMaximumSceneExposureEv; ev += 1.0)
    {
        const double scale = std::exp2(ev);
        const auto scaled = ApplyPerHue(
            {sample.red * scale, sample.green * scale, sample.blue * scale}, prepared);
        FO4HDR_CHECK(test::Approx(scaled.red, output.red * scale, 2.0e-12));
        FO4HDR_CHECK(test::Approx(scaled.green, output.green * scale, 2.0e-12));
        FO4HDR_CHECK(test::Approx(scaled.blue, output.blue * scale, 2.0e-12));
    }
}

void TestPerHueBasicBehavior(PerHueSettings& settings, PerHuePrepared& prepared)
{
    const PerHueRgb sample{0.8, 0.2, 0.1};
    // Restore the moderate settings used by the basic behavior checks.
    FO4HDR_CHECK(PreparePerHue(settings, prepared));
    const auto output = ApplyPerHue(sample, prepared);
    FO4HDR_CHECK(std::isfinite(output.red));
    FO4HDR_CHECK(std::isfinite(output.green));
    FO4HDR_CHECK(std::isfinite(output.blue));
    FO4HDR_CHECK(output.red >= 0.0);
    FO4HDR_CHECK(output.green >= 0.0);
    FO4HDR_CHECK(output.blue >= 0.0);
    const PerHueRgb gray{0.18, 0.18, 0.18};
    const auto unchangedGray = ApplyPerHue(gray, prepared);
    FO4HDR_CHECK(unchangedGray.red == gray.red);
    FO4HDR_CHECK(unchangedGray.green == gray.green);
    FO4HDR_CHECK(unchangedGray.blue == gray.blue);
    CheckPerHueHomogeneity(sample, prepared);
    auto masked = settings;
    masked.saturationMask = 60.0;
    PerHuePrepared maskedPrepared{};
    FO4HDR_CHECK(PreparePerHue(masked, maskedPrepared));
    CheckPerHueHomogeneity(sample, maskedPrepared);

    // A positive angular derivative prevents hue reversal at the +/-10-degree limits
    // at every Hue Range; the narrowest is the steepest.
    for (std::size_t index = 0; index < settings.regions.size(); ++index)
        settings.regions[index].hueDegrees = (index & 1U) == 0U ? 10.0 : -10.0;
    for (const auto hueRange : {0.0, 50.0, 100.0})
    {
        settings.hueRangePercent = hueRange;
        FO4HDR_CHECK(PreparePerHue(settings, prepared));
        FO4HDR_CHECK(MinimumHueOrderSlope(prepared) >= 0.1270);
    }
    settings.hueRangePercent = kDefaultPerHueHueRangePercent;

    settings.strengthPercent = 0.0;
    FO4HDR_CHECK(PreparePerHue(settings, prepared));
    FO4HDR_CHECK(!prepared.effectiveActive);
    settings.strengthPercent = 100.0;
    settings.regions[0].hueDegrees = 10.01;
    FO4HDR_CHECK(!ValidatePerHueSettings(settings));
}

void TestPerHuePersistence()
{
    HdrSettings persisted{};
    persisted.perHue.enabled = true;
    persisted.perHue.strengthPercent = 75.0;
    persisted.perHue.hueRangePercent = 30.0;
    persisted.perHue.saturationMask = -40.0;
    persisted.perHue.valueMask = 60.0;
    for (std::size_t index = 0; index < persisted.perHue.regions.size(); ++index)
    {
        const auto value = static_cast<double>(index);
        persisted.perHue.regions[index] = {
            value - 3.0, 110.0 + value, -30.0 + value};
    }
    const auto rewritten = RewriteHdrSettingsIni(
        ExtendedProductionConfiguration(), {persisted},
        HdrInterfaceSettings{});
    const auto parsed = ParsePluginConfiguration(rewritten);
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.perHue == persisted.perHue);
    const auto section = IniSection(rewritten, "PerHue");
    FO4HDR_CHECK(HasIniLine(section, "RedHue=-3"));
    FO4HDR_CHECK(HasIniLine(section, "OrangeSaturation=111"));
    FO4HDR_CHECK(HasIniLine(section, "MagentaBrightness=-24"));
    FO4HDR_CHECK(HasIniLine(section, "HueRange=30"));
    FO4HDR_CHECK(HasIniLine(section, "SaturationMask=-40"));
    FO4HDR_CHECK(HasIniLine(section, "ValueMask=60"));
}

bool CheckPerHueParity(PerHueRgb input, const PerHuePrepared& prepared)
{
    const auto expected = smooth_tetra_oracle::Apply(input, prepared);
    const std::array channels{expected.red, expected.green, expected.blue};
    if (std::ranges::any_of(channels, [](double value) { return value < 0.0; }))
        return false;
    const auto actual = ApplyPerHue(input, prepared);
    FO4HDR_CHECK(test::Approx(actual.red, expected.red, 2.0e-5));
    FO4HDR_CHECK(test::Approx(actual.green, expected.green, 2.0e-5));
    FO4HDR_CHECK(test::Approx(actual.blue, expected.blue, 2.0e-5));
    return true;
}

// The number of colors in a 7x7x7 grid that match the oracle.
[[nodiscard]] std::size_t CountPerHueParity(const PerHuePrepared& prepared)
{
    constexpr std::array<double, 7> samples{
        0.01, 0.03, 0.07, 0.15, 0.32, 0.65, 1.0};
    std::size_t parityCount{};
    for (const auto red : samples)
        for (const auto green : samples)
            for (const auto blue : samples)
                parityCount += CheckPerHueParity({red, green, blue}, prepared);
    return parityCount;
}

void TestPerHueSourceParity(PerHuePrepared& prepared)
{
    // Compare the optimized/prepared production CPU implementation against a
    // test-only oracle that preserves the source's separate interpolation
    // loops and per-pixel plane fit. Keep domain-adapter cases separate.
    PerHueSettings paritySettings{};
    paritySettings.enabled = true;
    for (std::size_t index = 0; index < paritySettings.regions.size(); ++index)
    {
        paritySettings.regions[index].hueDegrees =
            (static_cast<double>(index) - 3.0) * 1.25;
        paritySettings.regions[index].saturationPercent =
            94.0 + static_cast<double>(index) * 2.0;
        paritySettings.regions[index].brightness =
            (static_cast<double>(index) - 3.0) * 4.0;
    }
    // The oracle takes the Polar Smoothness that Hue Range sets, as upstream does.
    for (const auto hueRange : {0.0, 50.0, 100.0})
    {
        paritySettings.hueRangePercent = hueRange;
        FO4HDR_CHECK(PreparePerHue(paritySettings, prepared));
        FO4HDR_CHECK(CountPerHueParity(prepared) >= 300);
    }
}

// Saturation Mask and Value Mask weights computed from their definitions.
[[nodiscard]] double ExpectedSelectionWeight(PerHueRgb input, const PerHueSettings& settings)
{
    const auto smooth = [](double value) {
        const auto t = std::clamp(value, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    const auto weight = [](double selection, double mask) {
        const auto selected = mask > 0.0 ? selection : 1.0 - selection;
        return 1.0 + (selected - 1.0) * std::abs(mask);
    };
    const auto largest = std::max({input.red, input.green, input.blue});
    const auto smallest = std::min({input.red, input.green, input.blue});
    const auto luminance =
        0.212500006 * input.red + 0.715399981 * input.green + 0.0720999986 * input.blue;
    const auto stops = std::log2(luminance / 0.18);
    return weight(smooth((largest - smallest) / largest), settings.saturationMask / 100.0) *
        weight(smooth((stops + 2.0) / 4.0), settings.valueMask / 100.0);
}

// Each mask setting blends the unmasked result with its input by the selection weight.
void CheckPerHueMasks(PerHueSettings settings, const PerHuePrepared& unmasked)
{
    constexpr std::array inputs{PerHueRgb{0.9, 0.2, 0.1}, PerHueRgb{0.3, 0.28, 0.26},
        PerHueRgb{0.02, 0.05, 0.01}, PerHueRgb{3.0, 1.0, 0.5}};
    PerHuePrepared masked{};
    FO4HDR_CHECK(PreparePerHue(settings, masked));
    for (const auto input : inputs)
    {
        const auto full = ApplyPerHue(input, unmasked);
        const auto actual = ApplyPerHue(input, masked);
        const auto weight = ExpectedSelectionWeight(input, settings);
        FO4HDR_CHECK(test::Approx(actual.red, input.red + weight * (full.red - input.red), 1.0e-12));
        FO4HDR_CHECK(test::Approx(actual.green,
            input.green + weight * (full.green - input.green), 1.0e-12));
        FO4HDR_CHECK(test::Approx(actual.blue,
            input.blue + weight * (full.blue - input.blue), 1.0e-12));
    }
}

// Hue Range sets the Polar Smoothness, 10 to 2.5 with 5 at the default, and the
// masks select which colors keep the result.
void TestPerHueSelection(PerHuePrepared& prepared)
{
    PerHueSettings settings{};
    settings.enabled = true;
    settings.regions[0] = {8.0, 140.0, 40.0};
    settings.regions[3] = {-6.0, 70.0, -30.0};
    for (const auto& [hueRange, smoothness] :
         {std::pair{0.0, 10.0}, std::pair{50.0, 5.0}, std::pair{100.0, 2.5}})
    {
        settings.hueRangePercent = hueRange;
        FO4HDR_CHECK(PreparePerHue(settings, prepared));
        FO4HDR_CHECK(prepared.polarSmoothness == smoothness);
    }
    const auto unmasked = prepared;
    for (const auto& [saturationMask, valueMask] : {std::pair{100.0, 0.0},
             std::pair{-100.0, 0.0}, std::pair{0.0, 60.0}, std::pair{-40.0, -70.0}})
    {
        settings.saturationMask = saturationMask;
        settings.valueMask = valueMask;
        CheckPerHueMasks(settings, unmasked);
    }
    // A saturated color keeps the result under a positive Saturation Mask, a dull one
    // under a negative one.
    settings.valueMask = 0.0;
    settings.saturationMask = 100.0;
    FO4HDR_CHECK(ExpectedSelectionWeight({0.9, 0.2, 0.1}, settings) > 0.9);
    FO4HDR_CHECK(ExpectedSelectionWeight({0.3, 0.28, 0.26}, settings) < 0.1);
}

void TestPerHueMixedParity(PerHuePrepared& prepared)
{
    // Exercise mixed parameter families at every fixed center, representative
    // between-center hues, the polar wrap, and the neutral-axis approach.
    constexpr std::array mixedRegions{
        std::array{PerHueRegionSettings{-9.5, 52.0, -80.0},
            PerHueRegionSettings{7.25, 145.0, 60.0},
            PerHueRegionSettings{-3.0, 80.0, 90.0},
            PerHueRegionSettings{9.0, 130.0, -55.0},
            PerHueRegionSettings{-7.0, 110.0, 25.0},
            PerHueRegionSettings{4.5, 65.0, -35.0},
            PerHueRegionSettings{1.75, 138.0, 70.0}},
        std::array{PerHueRegionSettings{8.0, 148.0, 75.0},
            PerHueRegionSettings{-6.5, 58.0, -65.0},
            PerHueRegionSettings{2.0, 125.0, -30.0},
            PerHueRegionSettings{-8.5, 72.0, 85.0},
            PerHueRegionSettings{6.0, 135.0, -90.0},
            PerHueRegionSettings{-1.5, 95.0, 40.0},
            PerHueRegionSettings{9.5, 55.0, 20.0}}};
    constexpr std::array hueSamples{0.0, 15.0, 30.0, 45.0, 60.0,
        90.0, 120.0, 150.0, 180.0, 210.0, 240.0, 270.0, 300.0,
        330.0, 359.999};
    constexpr std::array saturationSamples{1.0e-7, 0.2};
    for (std::size_t settingIndex = 0;
         settingIndex < mixedRegions.size(); ++settingIndex)
    {
        PerHueSettings mixed{};
        mixed.enabled = true;
        mixed.strengthPercent = settingIndex == 0 ? 37.0 : 83.0;
        mixed.regions = mixedRegions[settingIndex];
        FO4HDR_CHECK(PreparePerHue(mixed, prepared));
        for (const auto hueDegrees : hueSamples)
            for (const auto saturation : saturationSamples)
            {
                const auto hue = hueDegrees * std::numbers::pi / 180.0;
                constexpr double mean{0.25};
                const auto radial = mean * saturation;
                const PerHueRgb input{
                    mean + 2.0 * radial * std::cos(hue),
                    mean - radial * std::cos(hue) +
                        std::sqrt(3.0) * radial * std::sin(hue),
                    mean - radial * std::cos(hue) -
                        std::sqrt(3.0) * radial * std::sin(hue)};
                (void)CheckPerHueParity(input, prepared);
                const auto actual = ApplyPerHue(input, prepared);
                FO4HDR_CHECK(std::isfinite(actual.red));
    FO4HDR_CHECK(actual.red >= 0.0);
                FO4HDR_CHECK(std::isfinite(actual.green));
    FO4HDR_CHECK(actual.green >= 0.0);
                FO4HDR_CHECK(std::isfinite(actual.blue));
    FO4HDR_CHECK(actual.blue >= 0.0);
            }
    }
}

void CheckPerHueGuards(const PerHuePrepared& candidate)
{
    constexpr std::array<PerHueRgb, 5> stressColors{{
        {0.0, 0.0, 0.0},
        {0.18, 0.18, 0.18},
        {1.0, 0.0, 0.0},
        {0.000000059604644775390625, 0.0000000298023223876953125, 0.0},
        {65504.0, 32752.0, 1.0}}};

    for (const auto input : stressColors)
    {
        const auto result = ApplyPerHue(input, candidate);
        FO4HDR_CHECK(std::isfinite(result.red));
        FO4HDR_CHECK(std::isfinite(result.green));
        FO4HDR_CHECK(std::isfinite(result.blue));
        FO4HDR_CHECK(result.red >= 0.0);
        FO4HDR_CHECK(result.red <= 65504.0);
        FO4HDR_CHECK(result.green >= 0.0);
        FO4HDR_CHECK(result.green <= 65504.0);
        FO4HDR_CHECK(result.blue >= 0.0);
        FO4HDR_CHECK(result.blue <= 65504.0);
    }
}

void TestPerHueEndpointGuards(PerHuePrepared& prepared)
{
    // Exhaust every seven-region endpoint pattern independently for each
    // parameter family. These are guarded-domain checks, deliberately
    // separate from the moderate source-parity corpus above.
    struct EndpointFamily
    {
        double PerHueRegionSettings::* member;
        double minimum;
        double maximum;
    };
    constexpr EndpointFamily families[]{
        {&PerHueRegionSettings::hueDegrees, -10.0, 10.0},
        {&PerHueRegionSettings::saturationPercent, 50.0, 150.0},
        {&PerHueRegionSettings::brightness, -100.0, 100.0}};
    for (unsigned bits = 0; bits < 128; ++bits)
    {
        for (const auto& family : families)
        {
            PerHueSettings endpoints{};
            endpoints.enabled = true;
            for (std::size_t index = 0; index < endpoints.regions.size(); ++index)
                endpoints.regions[index].*family.member =
                    (bits & (1U << index)) != 0U ? family.maximum : family.minimum;
            FO4HDR_CHECK(PreparePerHue(endpoints, prepared));
            CheckPerHueGuards(prepared);
        }
    }
}

void TestPerHueInvalidInputs(PerHuePrepared& prepared)
{
    PerHueSettings invalid{};
    invalid.regions[0].brightness =
        std::numeric_limits<double>::infinity();
    FO4HDR_CHECK(!ValidatePerHueSettings(invalid));
    invalid = {};
    invalid.strengthPercent = std::numeric_limits<double>::quiet_NaN();
    FO4HDR_CHECK(!ValidatePerHueSettings(invalid));
    for (const auto edit : {+[](PerHueSettings& s) { s.hueRangePercent = 100.01; },
             +[](PerHueSettings& s) { s.saturationMask = -100.01; },
             +[](PerHueSettings& s) { s.valueMask = std::numeric_limits<double>::quiet_NaN(); }})
    {
        invalid = {};
        edit(invalid);
        FO4HDR_CHECK(!ValidatePerHueSettings(invalid));
    }
    constexpr std::array negativeInputs{
        PerHueRgb{-0.1, 0.2, 0.3},
        PerHueRgb{0.2, -0.1, 0.3},
        PerHueRgb{0.2, 0.3, -0.1}};
    for (const auto input : negativeInputs)
    {
        const auto result = ApplyPerHue(input, prepared);
        FO4HDR_CHECK(result.red == input.red);
    FO4HDR_CHECK(result.green == input.green);
    FO4HDR_CHECK(result.blue == input.blue);
    }
    for (const auto value : {std::numeric_limits<double>::quiet_NaN(),
             std::numeric_limits<double>::infinity()})
    {
        const PerHueRgb input{value, 0.2, 0.3};
        const auto result = ApplyPerHue(input, prepared);
        FO4HDR_CHECK((std::isnan(value) && std::isnan(result.red)) ||
            result.red == value);
        FO4HDR_CHECK(result.green == input.green);
    FO4HDR_CHECK(result.blue == input.blue);
    }}

[[nodiscard]] double PerHueLuminance(PerHueRgb value)
{
    return 0.212500006 * value.red + 0.715399981 * value.green + 0.0720999986 * value.blue;
}

// Hue and Saturation keep luminance at every exposure; keeping the RGB mean instead
// brightened pure blue at 50% Saturation by 1.35 stops.
void TestPerHueKeepsLuminance(PerHuePrepared& prepared)
{
    struct Case
    {
        std::size_t region;
        PerHueRegionSettings adjustment;
        PerHueRgb input;
    };
    constexpr std::array cases{Case{5, {0.0, 50.0, 0.0}, {0.0, 0.0, 1.0}},
        Case{6, {0.0, 50.0, 0.0}, {1.0, 0.0, 1.0}}, Case{5, {0.0, 150.0, 0.0}, {0.5, 0.5, 1.0}},
        Case{0, {10.0, 100.0, 0.0}, {1.0, 0.0, 0.0}}, Case{3, {-10.0, 130.0, 0.0}, {0.2, 0.9, 0.3}}};
    for (const auto& [region, adjustment, input] : cases)
    {
        PerHueSettings settings{};
        settings.enabled = true;
        settings.regions[region] = adjustment;
        FO4HDR_CHECK(PreparePerHue(settings, prepared));
        for (const auto scale : {0.18, 4.0, 1000.0})
        {
            const PerHueRgb scaled{input.red * scale, input.green * scale, input.blue * scale};
            const auto output = ApplyPerHue(scaled, prepared);
            FO4HDR_CHECK(output.red != scaled.red || output.blue != scaled.blue);
            FO4HDR_CHECK(test::Approx(PerHueLuminance(output), PerHueLuminance(scaled), 1.0e-12));
        }
    }
}

// Brightness scales luminance by 2^(chroma^2 * stops): a region at +100 lifts its own pure
// hue by the region's weight at its center, secondaries included, and spares near grays.
void TestPerHueBrightnessReach(PerHuePrepared& prepared)
{
    constexpr std::array centers{0.0, 20.0, 60.0, 120.0, 180.0, 240.0, 300.0};
    constexpr std::array<std::pair<std::size_t, PerHueRgb>, 6> pureHues{{{0, {1.0, 0.0, 0.0}},
        {2, {1.0, 1.0, 0.0}}, {3, {0.0, 1.0, 0.0}}, {4, {0.0, 1.0, 1.0}},
        {5, {0.0, 0.0, 1.0}}, {6, {1.0, 0.0, 1.0}}}};
    for (const auto& [region, input] : pureHues)
    {
        PerHueSettings settings{};
        settings.enabled = true;
        settings.regions[region].brightness = 100.0;
        FO4HDR_CHECK(PreparePerHue(settings, prepared));
        double weightSum{};
        for (const auto center : centers)
            weightSum += std::exp(kDefaultPerHuePolarSmoothness *
                std::cos((centers[region] - center) * std::numbers::pi / 180.0));
        const auto output = ApplyPerHue(input, prepared);
        FO4HDR_CHECK(test::Approx(std::log2(PerHueLuminance(output) / PerHueLuminance(input)),
            std::exp(kDefaultPerHuePolarSmoothness) / weightSum, 1.0e-12));
        const PerHueRgb nearGray{
            0.18 + 0.0018 * input.red, 0.18 + 0.0018 * input.green, 0.18 + 0.0018 * input.blue};
        FO4HDR_CHECK(std::abs(std::log2(PerHueLuminance(ApplyPerHue(nearGray, prepared)) /
            PerHueLuminance(nearGray))) < 1.0e-4);
    }
}

void TestPerHueMathAndPersistence()
{
    PerHueSettings settings{};
    FO4HDR_CHECK(ValidatePerHueSettings(settings));
    FO4HDR_CHECK(!IsPerHueEffective(settings));
    PerHuePrepared prepared{};
    FO4HDR_CHECK(PreparePerHue(settings, prepared));
    const PerHueRgb sample{0.8, 0.2, 0.1};
    FO4HDR_CHECK(ApplyPerHue(sample, prepared).red == sample.red);

    settings.enabled = true;
    settings.regions[0].hueDegrees = 10.0;
    settings.regions[1].saturationPercent = 125.0;
    settings.regions[5].brightness = 50.0;
    FO4HDR_CHECK(IsPerHueEffective(settings));
    FO4HDR_CHECK(PreparePerHue(settings, prepared));

    TestPerHuePreparationStrengths(prepared);
    TestPerHueBasicBehavior(settings, prepared);
    TestPerHuePersistence();
    TestPerHueSourceParity(prepared);
    TestPerHueSelection(prepared);
    TestPerHueMixedParity(prepared);
    TestPerHueEndpointGuards(prepared);
    TestPerHueInvalidInputs(prepared);
    TestPerHueKeepsLuminance(prepared);
    TestPerHueBrightnessReach(prepared);
}

}  // namespace fo4hdr::tests
