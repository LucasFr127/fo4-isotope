// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/config/SettingsPersistence.hpp"
#include "SettingsPersistence.hpp"
#include "TestHarness.hpp"
#include <Windows.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace fo4hdr::tests {
namespace {

using enum ConfigurationRepairKind;
using RepairCounts = decltype(ConfigurationRepairs{}.counts);

[[nodiscard]] std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

// Replaces the first occurrence; a missing pattern fails the check.
void Replace(std::string& text, std::string_view from, std::string_view to)
{
    const auto position = text.find(from);
    FO4HDR_CHECK(position != std::string::npos);
    if (position != std::string::npos) text.replace(position, from.size(), to);
}

// Replaces the first occurrence after a section header.
void ReplaceInSection(
    std::string& text, std::string_view section, std::string_view from, std::string_view to)
{
    const auto start = text.find(section);
    const auto position = start == std::string::npos ? start : text.find(from, start);
    FO4HDR_CHECK(position != std::string::npos);
    if (position != std::string::npos) text.replace(position, from.size(), to);
}

// The default INI with the values the released INIs saved, which an upgrade
// keeps: AgX's defaults until 2026-11-22, SDR ACES 2.0's and GT7's, HDR Bloom
// Strength and the SDR Fallback Grade until 2026-11-23, and SDR's Vanilla, the HDR
// Fallback Grade and SDR's Response Amounts until 2026-12-12.
[[nodiscard]] std::string WithReleasedValues(std::string text)
{
    ReplaceInSection(text, "[Effects]", "BloomStrength=100", "BloomStrength=50");
    for (const auto* key : {"FallbackGradeLuminance=", "FallbackGradeColor="})
    {
        ReplaceInSection(text, "[Effects]", std::string(key) + "87", std::string(key) + "67");
        ReplaceInSection(text, "[SdrEffects]", std::string(key) + "87", std::string(key) + "100");
    }
    ReplaceInSection(text, "[AgX]", "Contrast=2.4", "Contrast=2.7");
    ReplaceInSection(text, "[SdrGlobalToneMapping]", "Algorithm=GT7", "Algorithm=Vanilla");
    ReplaceInSection(text, "[SdrACES2]", "LookIntensity=1", "LookIntensity=0.44");
    ReplaceInSection(text, "[SdrAgX]", "MiddleGrayOffsetEV=0", "MiddleGrayOffsetEV=-0.39");
    ReplaceInSection(text, "[SdrAgX]", "Contrast=2.4", "Contrast=2.7");
    ReplaceInSection(text, "[SdrGT7]", "ShoulderStart=0.444", "ShoulderStart=0.28");
    ReplaceInSection(text, "[SdrWeatherLutResponse]", "LuminanceGain=0.6", "LuminanceGain=1");
    ReplaceInSection(text, "[SdrWeatherLutResponse]", "ColorGain=0.75", "ColorGain=1");
    return text;
}

}  // namespace

// The INI the plugin writes when none exists is the expected default, byte for byte.
void TestExpectedDefaultConfiguration()
{
    const auto expected = ReadText("config/FO4Isotope.ini");
    const auto generated = ParsePluginConfiguration("");
    FO4HDR_CHECK(generated.valid && generated.rewriteNeeded);
    if (generated.text != expected)
    {
        // Review this render, then copy it over the expected file; never edit that by hand.
        std::filesystem::create_directories("build/expected-config");
        std::ofstream("build/expected-config/FO4Isotope.ini", std::ios::binary) << generated.text;
    }
    FO4HDR_CHECK(generated.text == expected);
    FO4HDR_CHECK(expected.starts_with("# Isotope settings."));
    const auto reparsed = ParsePluginConfiguration(expected);
    FO4HDR_CHECK(reparsed.valid && !reparsed.rewriteNeeded);
    FO4HDR_CHECK(reparsed.repairs.counts == RepairCounts{});
    FO4HDR_CHECK(reparsed.stored == generated.stored);
    FO4HDR_CHECK(reparsed.value.enabled && reparsed.value.productionRequested);
    FO4HDR_CHECK(reparsed.value.weatherGradeResponse == WeatherGradeResponseSettings{});
    FO4HDR_CHECK(reparsed.value.productionAlgorithm ==
        ProductionToneMapperAlgorithm::gt7);
    FO4HDR_CHECK(reparsed.value.toneMapperParameters ==
        ToneMapperParameters{});
    FO4HDR_CHECK(reparsed.value.toneMapperParameters.agxContrast == 2.4);
    FO4HDR_CHECK(reparsed.value.colorGradingMethod == ColorGradingMethod::rgbRatio);
    FO4HDR_CHECK(reparsed.value.colorGradingCurve == ColorGradingCurve::gamma22);
    FO4HDR_CHECK(reparsed.value.exposureEv == 0.0);
    FO4HDR_CHECK(reparsed.value.displayPeakNits == 1000.0);
    FO4HDR_CHECK(reparsed.value.uiPaperWhiteNits == 203.0);
    FO4HDR_CHECK(reparsed.value.videoWhiteNits == 203.0);
    FO4HDR_CHECK(reparsed.value.contrast == 0.0);
    FO4HDR_CHECK(reparsed.value.blacks == 0.0);
    FO4HDR_CHECK(reparsed.value.highlights == 0.0);
    FO4HDR_CHECK(reparsed.value.shadows == 0.0);
    FO4HDR_CHECK(reparsed.value.saturationPercent == 100.0);
    FO4HDR_CHECK(reparsed.value.highlightSaturationPercent == 100.0);
    FO4HDR_CHECK(reparsed.value.temperature == 0.0);
    FO4HDR_CHECK(reparsed.value.tint == 0.0);
    FO4HDR_CHECK(!reparsed.value.perHue.enabled);
    FO4HDR_CHECK(reparsed.value.perHue.strengthPercent == 100.0);
    FO4HDR_CHECK(!IsPerHueEffective(reparsed.value.perHue));
    FO4HDR_CHECK(reparsed.value.vanillaColorGradingLuminancePercent == 100.0);
    FO4HDR_CHECK(reparsed.value.vanillaColorGradingColorPercent == 100.0);
    FO4HDR_CHECK(reparsed.value.fallbackGradeLuminancePercent == 87.0);
    FO4HDR_CHECK(reparsed.value.fallbackGradeColorPercent == 87.0);
    FO4HDR_CHECK(reparsed.value.bloomStrengthPercent == 100.0);
    FO4HDR_CHECK(reparsed.value.interfaceSettings.hdrEnabled);
    FO4HDR_CHECK(!reparsed.value.hostedPresentation);
    FO4HDR_CHECK(reparsed.value.renderPrecision == RenderPrecision::high);
    FO4HDR_CHECK(reparsed.value.interfaceSettings.renderPrecision == RenderPrecision::high);
    FO4HDR_CHECK(HasIniLine(expected, "RenderPrecision=High"));
    FO4HDR_CHECK(!reparsed.value.developerMode);
    FO4HDR_CHECK(!reparsed.value.traceRenderPipeline);
    FO4HDR_CHECK(!reparsed.value.measurePerformance);
    FO4HDR_CHECK(!reparsed.value.developerHdr10Reference);
    FO4HDR_CHECK(!reparsed.value.forceHdrSwapChainFailure);
    FO4HDR_CHECK(reparsed.value.sdrEnabled);
    FO4HDR_CHECK(reparsed.value.sdrSettings == DefaultSdrSettings());
    // The parser still accepts the former names; the expected file must not use them.
    FO4HDR_CHECK(HasIniLine(expected, "ColorGradingMethod=RgbRatio"));
    for (const auto* former : {"Radial", "NativeReference", "ColorResponse",
             "ContrastLookStrength", "VanillaGradeLuminanceStrength", "VanillaGradeColorStrength",
             "[Interface]", "SelectiveColor", "ToneMapper]", "[Performance]"})
        FO4HDR_CHECK(!expected.contains(former));
    // Per Hue's former Amount is its Strength; other sections keep Amount keys of their own.
    for (const auto* section : {"PerHue", "SdrPerHue"})
        FO4HDR_CHECK(!IniSection(expected, section).contains("Amount="));
}

// The INIs that 1.3.0 to 1.3.2 shipped upgrade to the expected default, keeping their values.
void TestReleasedConfigurationUpgrade()
{
    // [General] HostedPresentation, [Precision] RenderPrecision, the AgX Punchy look,
    // ACES 2.0's Shadow Lift, the four contrast keys, the Colors page's 22 keys,
    // Per Hue's three Selection keys and OpenDRT came after 1.3.2, so every
    // released INI adds them: Look and ShadowLift in both profiles and Punchy's
    // section, its SDR twin without ShoulderPower, the contrast, Colors and
    // Selection keys in both profiles, and OpenDRT's section with its SDR twin
    // without Purity, its Look in both profiles and its six looks' sections with
    // their Look Intensity, each with its SDR twin without Purity, spektrafilm's
    // 27 keys in both profiles and its two HDR Headroom keys in HDR, Sigmoid's
    // 13 keys and its four looks' 12 each in both profiles, flim's 40 keys in
    // HDR and 38 in SDR and its two looks' 39 and 37, libre-dt-lab's tone
    // mappers' 36 keys in each profile, Local Tone Mapping's 7 keys in both
    // profiles, [Precision] Dithering, Color Processing's 9 keys in both profiles and
    // Distance Blur Strength in both profiles.
    // Every released INI also has ContrastLookStrength and ColorResponse, now
    // LookIntensity and Purity, Selective Color's 23 keys, now Per Hue's, and
    // VanillaColorGradingStrength, now both Grade keys, in both profiles, and
    // [SdrToneMapper] AutomaticWeatherResponse, now each of the first seven SDR tone
    // mappers' own, and both Algorithm keys, now under [GlobalToneMapping] and
    // [SdrGlobalToneMapping].
    auto upgradeRepairs = RepairCounts{};
    upgradeRepairs[static_cast<std::size_t>(added)] =
        2 + 2 + 2 + 11 + 8 + 44 + 6 + 7 + 2 + 6 * 9 + 2 * 27 + 2 + 2 * 13 + 2 * 4 * 12 + 40 + 38 + 2 * (39 + 37) +
        2 * 36 + 2 * 7 + 1 + 2 * 9 + 2;
    upgradeRepairs[static_cast<std::size_t>(renamed)] = 4 + 46 + 4 + 7 + 2;
    // 1.3.0 and 1.3.1 shipped the former Fallback Grade names in both profiles.
    const auto previous =
        ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.3.1.ini"));
    auto previousRepairs = upgradeRepairs;
    previousRepairs[static_cast<std::size_t>(renamed)] = 4 + 46 + 4 + 7 + 2 + 4;
    FO4HDR_CHECK(previous.valid && previous.rewriteNeeded);
    FO4HDR_CHECK(previous.repairs.counts == previousRepairs);
    FO4HDR_CHECK(previous.text == WithReleasedValues(ReadText("config/FO4Isotope.ini")));

    const auto released = ReadText("tests/unit/config/FO4Isotope-1.3.2.ini");
    const auto upgraded = ParsePluginConfiguration(released);
    FO4HDR_CHECK(upgraded.valid && upgraded.rewriteNeeded);
    FO4HDR_CHECK(upgraded.repairs.counts == upgradeRepairs);
    FO4HDR_CHECK(upgraded.text == WithReleasedValues(ReadText("config/FO4Isotope.ini")));

    auto changed = released;
    Replace(changed, "DisplayPeakNits=1000", "DisplayPeakNits=1400");
    Replace(changed, "Algorithm=GT7", "Algorithm=AgX");
    Replace(changed, "ShoulderStart=0.28", "ShoulderStart=0.3");
    const auto upgradedChanged = ParsePluginConfiguration(changed);
    FO4HDR_CHECK(upgradedChanged.valid);
    FO4HDR_CHECK(upgradedChanged.repairs.counts == upgradeRepairs);
    FO4HDR_CHECK(upgradedChanged.value.displayPeakNits == 1400.0);
    FO4HDR_CHECK(upgradedChanged.value.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_CHECK(upgradedChanged.value.sdrSettings.toneMapperParameters.gt7ShoulderStart == 0.3);
    FO4HDR_CHECK(HasIniLine(upgradedChanged.text, "DisplayPeakNits=1400"));
    FO4HDR_CHECK(HasIniLine(upgradedChanged.text, "Algorithm=AgX"));
}

// Each tone mapper's SDR-only switch parses in its SDR section; the HDR section
// drops it. The released [SdrToneMapper] switch moves to every tone mapper's.
void CheckSdrOnlySwitches()
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::string_view own{
        "[SdrGT7]\nAutomaticWeatherResponse=0\n[GT7]\nAutomaticWeatherResponse=1\n"};
    auto switches = ParseWith(own);
    FO4HDR_CHECK(switches.valid);
    FO4HDR_CHECK(!OperatorWeatherResponse(switches.value.sdrSettings, gt7));
    FO4HDR_CHECK(OperatorWeatherResponse(switches.value.sdrSettings, agX));
    FO4HDR_CHECK(!OperatorWeatherResponse(switches.value, gt7));
    FO4HDR_CHECK(ExtraRepairs(own, dropped) == 1);

    constexpr std::string_view released{"[SdrToneMapper]\nAutomaticWeatherResponse=0\n"};
    auto moved = ParseWith(released);
    FO4HDR_CHECK(moved.valid && moved.rewriteNeeded);
    for (const auto algorithm : {aces2, agX, gt7, openDrt, spektrafilm, sigmoid, flim})
        FO4HDR_CHECK(!OperatorWeatherResponse(moved.value.sdrSettings, algorithm));
    FO4HDR_CHECK(ExtraRepairs(released, renamed) == 7 && ExtraRepairs(released, dropped) == 0);
    // A tone mapper's own switch wins over the released one.
    auto both = ParseWith(std::string(released) + "[SdrAgX]\nAutomaticWeatherResponse=1\n");
    FO4HDR_CHECK(OperatorWeatherResponse(both.value.sdrSettings, agX));
    FO4HDR_CHECK(!OperatorWeatherResponse(both.value.sdrSettings, gt7));
}

void TestSdrProfileConfiguration()
{
    // A file without SDR keys requests SDR mode with the default SDR profile.
    const auto minimal = ParsePluginConfiguration(MinimalProductionConfiguration());
    FO4HDR_CHECK(minimal.valid && minimal.value.sdrEnabled);
    FO4HDR_CHECK(minimal.value.sdrSettings == DefaultSdrSettings());
    // A failed load falls back to default construction, which stays inert.
    FO4HDR_CHECK(!PluginConfiguration{}.sdrEnabled);

    constexpr std::string_view sdrKeys =
        "[General]\nSdrEnabled=0\n"
        "[SdrImage]\nExposureEV=0.5\nSaturation=120\nHighlightSaturation=60\nColorGradingMethod=Unknown\n"
        "[SdrEffects]\nBloomStrength=40\nFallbackGradeColor=20\n"
        "[SdrPerHue]\nEnabled=1\nRedHue=5\n"
        "[SdrWeatherLutResponse]\nEnabled=1\nColorGain=0.5\n"
        "[SdrGlobalToneMapping]\nAlgorithm=Vanilla\n"
        "[SdrAgX]\nContrast=2.5\nShoulderPower=1.8\n";
    const auto parsed = ParseWith(sdrKeys);
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(!parsed.value.sdrEnabled);
    auto expected = DefaultSdrSettings();
    expected.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    expected.toneMapperParameters.agxContrast = 2.5;
    expected.exposureEv = 0.5;
    expected.saturationPercent = 120.0;
    expected.highlightSaturationPercent = 60.0;
    expected.bloomStrengthPercent = 40.0;
    expected.fallbackGradeColorPercent = 20.0;
    expected.perHue.enabled = true;
    expected.perHue.regions[0].hueDegrees = 5.0;
    expected.weatherGradeResponse.enabled = true;
    expected.weatherGradeResponse.color.gain = 0.5;
    FO4HDR_CHECK(parsed.value.sdrSettings == expected);
    // HDR-only names in an Sdr section are dropped.
    FO4HDR_CHECK(ExtraRepairs(sdrKeys, dropped) == 2);
    // SDR keys never reach the HDR settings or the production request.
    FO4HDR_CHECK(static_cast<const HdrSettings&>(parsed.value) ==
        static_cast<const HdrSettings&>(minimal.value));
    FO4HDR_CHECK(parsed.value.productionRequested == minimal.value.productionRequested);
}

// A repeated key keeps its last value, and SDR numbers clamp to the SDR ranges.
void TestSdrProfileRanges()
{
    const auto sdr = [](std::string_view extra) { return ParseWith(extra).value.sdrSettings; };
    FO4HDR_CHECK(sdr("[Image]\nContrast=1\n[SdrImage]\nContrast=2\n").contrast == 2.0);
    FO4HDR_CHECK(sdr("[SdrImage]\nContrast=1\n[SdrImage]\nContrast=2\n").contrast == 2.0);
    FO4HDR_CHECK(sdr("[SdrImage]\nExposureEV=4.5\n").exposureEv == kMaximumSceneExposureEv);
    FO4HDR_CHECK(sdr("[SdrEffects]\nBloomStrength=100.01\n").bloomStrengthPercent == 100.0);
    FO4HDR_CHECK(sdr("[SdrEffects]\nDistanceBlurStrength=100.01\n").distanceBlurStrengthPercent ==
        100.0);
    FO4HDR_CHECK(sdr("[SdrPerHue]\nRedSaturation=151\n").perHue.regions[0]
        .saturationPercent == kMaximumPerHueSaturationPercent);
    FO4HDR_CHECK(sdr("[SdrPerHue]\nValueMask=-101\n").perHue.valueMask == kMinimumPerHueMask);
    FO4HDR_CHECK(sdr("[SdrPerHue]\nHueRange=101\n").perHue.hueRangePercent ==
        kMaximumPerHueHueRangePercent);
    FO4HDR_CHECK(sdr("[SdrImage]\nContrastMidpointEV=3.01\n").contrastMidpointEv ==
        kMaximumContrastMidpointEv);
    FO4HDR_CHECK(sdr("[SdrImage]\nColorBoost=-1\n").colorBoostPercent == kMinimumColorPercent);
    FO4HDR_CHECK(sdr("[SdrImage]\nDensity=101\n").densityPercent == kMaximumColorPercent);
    FO4HDR_CHECK(sdr("[SdrImage]\nOffsetRed=0.06\n").colorBalance[0].offset ==
        kMaximumColorBalanceOffset);
    FO4HDR_CHECK(!sdr("[SdrWeatherLutResponse]\nEnabled=2\n").weatherGradeResponse.enabled);
    FO4HDR_CHECK(ExtraRepairs("[SdrWeatherLutResponse]\nEnabled=2\n", defaulted) == 1);
    FO4HDR_CHECK(!ParseWith("[General]\nSdrEnabled=off\n").value.sdrEnabled);
    FO4HDR_CHECK(sdr("[SdrAgX]\nContrast=3.1\n").toneMapperParameters.agxContrast ==
        kMaximumAgxContrast);
    // At the SDR white AgX can only lower middle gray.
    FO4HDR_CHECK(sdr("[SdrAgX]\nMiddleGrayOffsetEV=0.1\n").toneMapperParameters.agxMiddleGrayEv ==
        kMaximumSdrAgxMiddleGrayEv);
    FO4HDR_CHECK(sdr("[SdrAgX]\nMiddleGrayOffsetEV=-0.5\n").toneMapperParameters.agxMiddleGrayEv ==
        -0.5);
    // SDR GT7's shoulder may start where its toe ends, below the HDR minimum.
    FO4HDR_CHECK(sdr("[SdrGT7]\nShoulderStart=0.216\n").toneMapperParameters.gt7ShoulderStart ==
        kMinimumSdrGt7ShoulderStart);
    FO4HDR_CHECK(sdr("[SdrGT7]\nShoulderStart=0.215\n").toneMapperParameters.gt7ShoulderStart ==
        kMinimumSdrGt7ShoulderStart);
    FO4HDR_CHECK(ExtraRepairs("[SdrGT7]\nShoulderStart=0.215\n", clamped) == 1);
    FO4HDR_CHECK(ParseWith("[GT7]\nShoulderStart=0.216\n").value.toneMapperParameters
        .gt7ShoulderStart == kMinimumGt7ShoulderStart);
}

void TestSdrProfileAlgorithms()
{
    CheckSdrOnlySwitches();
    const auto sdr = [](std::string_view extra) { return ParseWith(extra).value.sdrSettings; };
    // SDR offers the vanilla curve plus each operator once it is selectable.
    for (const auto [name, algorithm] : {std::pair{"ACES2", ProductionToneMapperAlgorithm::aces2},
             std::pair{"AgX", ProductionToneMapperAlgorithm::agX},
             std::pair{"GT7", ProductionToneMapperAlgorithm::gt7},
             std::pair{"OpenDRT", ProductionToneMapperAlgorithm::openDrt},
             std::pair{"spektrafilm", ProductionToneMapperAlgorithm::spektrafilm},
             std::pair{"Sigmoid", ProductionToneMapperAlgorithm::sigmoid}})
        FO4HDR_CHECK(sdr("[SdrGlobalToneMapping]\nAlgorithm=" + std::string(name) + "\n")
            .productionAlgorithm == (IsSelectableSdrToneMapper(algorithm) ? algorithm :
                ProductionToneMapperAlgorithm::native));
    // The HDR profile never takes the vanilla curve.
    auto hdrVanilla = MinimalProductionConfiguration();
    Replace(hdrVanilla, "Algorithm=ACES2", "Algorithm=Vanilla");
    const auto vanilla = ParsePluginConfiguration(hdrVanilla);
    FO4HDR_CHECK(vanilla.valid);
    FO4HDR_CHECK(vanilla.value.productionAlgorithm == HdrSettings{}.productionAlgorithm);
    FO4HDR_CHECK(RepairCount(vanilla, defaulted) ==
        RepairCount(ParsePluginConfiguration(MinimalProductionConfiguration()), defaulted) + 1);
}

void TestProductionConfiguration()
{
    auto text = MinimalProductionConfiguration();
    const auto production = ParsePluginConfiguration(text);
    FO4HDR_CHECK(production.valid);
    FO4HDR_CHECK(production.value.enabled && production.value.productionRequested);
    FO4HDR_CHECK(!production.value.developerMode);

    Replace(text, "HdrEnabled=1", "HdrEnabled=0");
    const auto disabled = ParsePluginConfiguration(text);
    FO4HDR_CHECK(disabled.valid);
    FO4HDR_CHECK(!disabled.value.enabled && !disabled.value.productionRequested);

    Replace(text, "HdrEnabled=0", "HdrEnabled=1");
    Replace(text, "DeveloperMode=0", "DeveloperMode=1");
    Replace(text, "DeveloperHdr10Reference=0", "DeveloperHdr10Reference=1");
    const auto diagnostic = ParsePluginConfiguration(text);
    FO4HDR_CHECK(diagnostic.valid);
    FO4HDR_CHECK(diagnostic.value.enabled && diagnostic.value.developerHdr10Reference);
    FO4HDR_CHECK(!diagnostic.value.productionRequested);
}

void TestDefaultRoundTrip(const PluginConfigurationResult& parsed)
{
    auto raisedContrastSettings = static_cast<HdrSettings>(parsed.value);
    raisedContrastSettings.toneMapperParameters.agxContrast = 2.7;
    const auto raisedContrastSaved = RewriteHdrSettingsIni(
        MinimalProductionConfiguration(), {raisedContrastSettings}, {});
    FO4HDR_CHECK(HasIniLine(IniSection(raisedContrastSaved, "AgX"), "Contrast=2.7"));
    const auto raisedContrastReloaded =
        ParsePluginConfiguration(raisedContrastSaved);
    FO4HDR_CHECK(raisedContrastReloaded.valid);
    FO4HDR_CHECK(
        raisedContrastReloaded.value.toneMapperParameters.agxContrast == 2.7);
    FO4HDR_CHECK(parsed.value.colorGradingMethod == ColorGradingMethod::rgbRatio);
    for (const auto method : {ColorGradingMethod::rgbRatio,
             ColorGradingMethod::affine})
    {
        auto settings = static_cast<HdrSettings>(parsed.value);
        settings.colorGradingMethod = method;
        const auto saved = RewriteHdrSettingsIni(
            MinimalProductionConfiguration(), {settings}, {});
        const auto loaded = ParsePluginConfiguration(saved);
        FO4HDR_CHECK(loaded.valid);
        FO4HDR_CHECK(loaded.value.colorGradingMethod == method);
        FO4HDR_CHECK(RewriteHdrSettingsIni(saved, {settings}, {}) == saved);
        settings.colorGradingMethod = HdrSettings{}.colorGradingMethod;
        const auto reset = ParsePluginConfiguration(
            RewriteHdrSettingsIni(saved, {settings}, {}));
        FO4HDR_CHECK(reset.valid);
        FO4HDR_CHECK(reset.value.colorGradingMethod == ColorGradingMethod::rgbRatio);
    }
}

void TestGradingCurveRoundTrip(const PluginConfigurationResult& parsed)
{
    FO4HDR_CHECK(parsed.value.colorGradingCurve == ColorGradingCurve::gamma22);
    for (const auto curve : {ColorGradingCurve::gamma22, ColorGradingCurve::srgb})
    {
        auto settings = static_cast<HdrSettings>(parsed.value);
        settings.colorGradingCurve = curve;
        const auto saved = RewriteHdrSettingsIni(
            MinimalProductionConfiguration(), {settings}, {});
        FO4HDR_CHECK(HasIniLine(saved, "ColorGradingCurve=" + std::string(ToString(curve))));
        const auto loaded = ParsePluginConfiguration(saved);
        FO4HDR_CHECK(loaded.valid);
        FO4HDR_CHECK(loaded.value.colorGradingCurve == curve);
        FO4HDR_CHECK(RewriteHdrSettingsIni(saved, {settings}, {}) == saved);
    }
}

void TestMinimalConfiguration()
{
    auto parsed = ParsePluginConfiguration(
        MinimalProductionConfiguration());
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.toneMapperParameters ==
        ToneMapperParameters{});
    FO4HDR_CHECK(parsed.value.toneMapperParameters.agxContrast == 2.4);
    TestDefaultRoundTrip(parsed);
    TestGradingCurveRoundTrip(parsed);
    FO4HDR_CHECK(parsed.value.videoWhiteNits == 203.0);
    FO4HDR_CHECK(parsed.value.contrast == 0.0);
    FO4HDR_CHECK(parsed.value.blacks == 0.0);
    FO4HDR_CHECK(parsed.value.highlights == 0.0);
    FO4HDR_CHECK(parsed.value.shadows == 0.0);
    FO4HDR_CHECK(parsed.value.saturationPercent == 100.0);
    FO4HDR_CHECK(parsed.value.highlightSaturationPercent == 100.0);
    FO4HDR_CHECK(parsed.value.temperature == 0.0);
    FO4HDR_CHECK(parsed.value.tint == 0.0);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingLuminancePercent == 100.0);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingColorPercent == 100.0);
    FO4HDR_CHECK(parsed.value.fallbackGradeLuminancePercent == 87.0);
    FO4HDR_CHECK(parsed.value.fallbackGradeColorPercent == 87.0);
    FO4HDR_CHECK(parsed.value.bloomStrengthPercent == 100.0);
    // Each schema key the file lacks is added with its default.
    const auto present = static_cast<std::uint32_t>(
        std::ranges::count(MinimalProductionConfiguration(), '='));
    FO4HDR_CHECK(RepairCount(parsed, added) + present ==
        RepairCount(ParsePluginConfiguration(""), added));
    FO4HDR_CHECK(RepairCount(parsed, defaulted) == 0);
}

// DeveloperMode and the Debug keys default to off when absent.
void TestOptionalDiagnosticKeys()
{
    const auto parsed = ParsePluginConfiguration(
        "[General]\nHdrEnabled=1\n[Output]\nDisplayPeakNits=1000\nUiPaperWhiteNits=203\n"
        "[GlobalToneMapping]\nAlgorithm=AgX\n[Image]\nExposureEV=0\n");
    FO4HDR_CHECK(parsed.valid && parsed.value.productionRequested);
    FO4HDR_CHECK(!parsed.value.developerMode && !parsed.value.traceRenderPipeline);
    FO4HDR_CHECK(!parsed.value.measurePerformance && !parsed.value.developerHdr10Reference);
    FO4HDR_CHECK(!parsed.value.forceHdrSwapChainFailure);
}

// Hosted presentation keeps the saved HDR request but never requests the HDR path.
void TestHostedPresentationConfiguration()
{
    const auto minimal = ParsePluginConfiguration(MinimalProductionConfiguration());
    FO4HDR_CHECK(minimal.valid && !minimal.value.hostedPresentation);
    FO4HDR_CHECK(!minimal.value.interfaceSettings.hostedPresentation);
    const auto hosted = ParseWith("\n[General]\nHostedPresentation=1\n");
    FO4HDR_CHECK(hosted.valid && hosted.value.hostedPresentation);
    FO4HDR_CHECK(hosted.value.enabled && !hosted.value.productionRequested);
    // HdrEnabled then asks for HDR through the host.
    FO4HDR_CHECK(hosted.value.hostedHdrRequested && !minimal.value.hostedHdrRequested);
    FO4HDR_CHECK(HasIniLine(IniSection(hosted.text, "General"), "HostedPresentation=1"));
    const auto hostedSdr = ParsePluginConfiguration(
        "[General]\nHdrEnabled=0\nHostedPresentation=1\n");
    FO4HDR_CHECK(hostedSdr.valid && hostedSdr.value.hostedPresentation);
    FO4HDR_CHECK(!hostedSdr.value.hostedHdrRequested);
    FO4HDR_CHECK(hosted.value.sdrEnabled);
    FO4HDR_CHECK(hosted.value.interfaceSettings.hdrEnabled);
    FO4HDR_CHECK(hosted.value.interfaceSettings.hostedPresentation);
}

// The developer reference and the forced failure need an HDR chain that hosted
// presentation never creates, so they have no effect; unparsable text keeps 0.
void TestHostedPresentationRepairs()
{
    for (const std::string_view debug : {"DeveloperHdr10Reference=1\n", "ForceHdrSwapChainFailure=1\n"})
    {
        const auto parsed = ParsePluginConfiguration("[General]\nHdrEnabled=1\nDeveloperMode=1\n"
            "HostedPresentation=1\n[Debug]\n" + std::string(debug));
        FO4HDR_CHECK(parsed.valid && parsed.value.hostedHdrRequested);
        FO4HDR_CHECK(!parsed.value.productionRequested);
        FO4HDR_CHECK(!parsed.value.developerHdr10Reference);
        FO4HDR_CHECK(!parsed.value.forceHdrSwapChainFailure);
    }
    const std::string_view unparsable{"\n[General]\nHostedPresentation=2\n"};
    FO4HDR_CHECK(!ParseWith(unparsable).value.hostedPresentation);
    FO4HDR_CHECK(ExtraRepairs(unparsable, defaulted) == 1);
}

// Without a host the session takes HostedPresentation=0's path, the developer
// reference included, while the saved switch and the INI keep 1.
void TestIgnoredHostedPresentation()
{
    auto hosted = ParsePluginConfiguration("[General]\nHdrEnabled=1\nDeveloperMode=1\n"
        "HostedPresentation=1\n[Debug]\nDeveloperHdr10Reference=1\n");
    const auto text = hosted.text;
    IgnoreHostedPresentation(hosted);
    FO4HDR_CHECK(!hosted.value.hostedPresentation && hosted.value.hostedPresentationIgnored);
    FO4HDR_CHECK(!hosted.value.hostedHdrRequested && hosted.value.developerHdr10Reference);
    FO4HDR_CHECK(hosted.value.interfaceSettings.hostedPresentation);
    FO4HDR_CHECK(hosted.stored.hostedPresentation && hosted.text == text);

    auto production = ParseWith("\n[General]\nHostedPresentation=1\n");
    IgnoreHostedPresentation(production);
    FO4HDR_CHECK(production.value.productionRequested && !production.value.hostedHdrRequested);
    auto direct = ParseWith("");
    const auto before = direct.value;
    IgnoreHostedPresentation(direct);
    FO4HDR_CHECK(direct.value == before);
}

// The released ACES 2.0 and AgX names still load in both profiles; the current name
// wins, then the newer former one. Punchy's keys never shipped under another name.
void TestFormerOperatorNames()
{
    for (const auto* key : {"ColorResponse", "HdrColorResponse"})
    {
        const auto parsed =
            ParseWith(std::string("[AgX]\n") + key + "=0.4\n[SdrAgX]\n" + key + "=0.3\n");
        FO4HDR_CHECK(parsed.valid && parsed.value.toneMapperParameters.agxHdrPurity == 0.4);
        FO4HDR_CHECK(parsed.value.sdrSettings.toneMapperParameters.agxHdrPurity == 0.3);
        FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "AgX"), "Purity=0.4"));
        FO4HDR_CHECK(!parsed.text.contains("ColorResponse"));
    }
    const auto aces =
        ParseWith("[ACES2]\nContrastLookStrength=0.4\n[SdrACES2]\nContrastLookStrength=0.3\n");
    FO4HDR_CHECK(aces.valid && aces.value.toneMapperParameters.acesLookIntensity == 0.4);
    FO4HDR_CHECK(aces.value.sdrSettings.toneMapperParameters.acesLookIntensity == 0.3);
    FO4HDR_CHECK(HasIniLine(IniSection(aces.text, "SdrACES2"), "LookIntensity=0.3"));
    FO4HDR_CHECK(!aces.text.contains("ContrastLookStrength"));
    FO4HDR_CHECK(ExtraRepairs("[AgX]\nHdrColorResponse=0.4\n", renamed) == 1);
    for (const auto* both : {"Purity=0.4\nColorResponse=0.5\n",
             "HdrColorResponse=0.5\nColorResponse=0.4\n"})
    {
        const auto text = std::string("[AgX]\n") + both;
        FO4HDR_CHECK(ParseWith(text).value.toneMapperParameters.agxHdrPurity == 0.4);
        FO4HDR_CHECK(ExtraRepairs(text, dropped) == 1);
    }
    for (const auto* unreleased : {"[AgXPunchy]\nIntensity=0.4\n",
             "[AgXPunchy]\nColorResponse=0.4\n"})
        FO4HDR_CHECK(ExtraRepairs(unreleased, dropped) == 1);
}

// The former Fallback Grade names still load in both profiles; with both names
// the current one wins.
void TestFormerFallbackGradeNames()
{
    constexpr std::string_view formerNames =
        "[Effects]\nVanillaGradeLuminanceStrength=40\nVanillaGradeColorStrength=30\n"
        "[SdrEffects]\nVanillaGradeLuminanceStrength=20\nVanillaGradeColorStrength=10\n";
    const auto former = ParseWith(formerNames);
    FO4HDR_CHECK(former.valid);
    FO4HDR_CHECK(former.value.fallbackGradeLuminancePercent == 40.0);
    FO4HDR_CHECK(former.value.fallbackGradeColorPercent == 30.0);
    FO4HDR_CHECK(former.value.sdrSettings.fallbackGradeLuminancePercent == 20.0);
    FO4HDR_CHECK(former.value.sdrSettings.fallbackGradeColorPercent == 10.0);
    FO4HDR_CHECK(ExtraRepairs(formerNames, renamed) == 4);
    FO4HDR_CHECK(!former.text.contains("VanillaGrade"));
    for (const auto* both : {"FallbackGradeLuminance=40\nVanillaGradeLuminanceStrength=50\n",
             "VanillaGradeColorStrength=50\nFallbackGradeColor=40\n"})
    {
        const auto text = std::string("[Effects]\n") + both;
        const auto parsed = ParseWith(text);
        FO4HDR_CHECK(parsed.value.fallbackGradeLuminancePercent +
            parsed.value.fallbackGradeColorPercent == 40.0 + 87.0);
        FO4HDR_CHECK(ExtraRepairs(text, dropped) == 1);
    }
}

// Selective Color's released sections and its Amount key load into Per Hue in
// both profiles; with both sections the current one wins.
void TestFormerPerHueNames()
{
    constexpr std::string_view formerNames =
        "[SelectiveColor]\nEnabled=1\nAmount=40\nRedHue=5\n"
        "[SdrSelectiveColor]\nAmount=30\nBlueBrightness=-20\n";
    const auto former = ParseWith(formerNames);
    FO4HDR_CHECK(former.valid);
    FO4HDR_CHECK(former.value.perHue.enabled);
    FO4HDR_CHECK(former.value.perHue.strengthPercent == 40.0);
    FO4HDR_CHECK(former.value.perHue.regions[0].hueDegrees == 5.0);
    FO4HDR_CHECK(former.value.sdrSettings.perHue.strengthPercent == 30.0);
    FO4HDR_CHECK(former.value.sdrSettings.perHue.regions[5].brightness == -20.0);
    FO4HDR_CHECK(ExtraRepairs(formerNames, renamed) == 5);
    FO4HDR_CHECK(ExtraRepairs(formerNames, dropped) == 0);
    FO4HDR_CHECK(HasIniLine(IniSection(former.text, "PerHue"), "Strength=40"));
    FO4HDR_CHECK(HasIniLine(IniSection(former.text, "SdrPerHue"), "Strength=30"));
    FO4HDR_CHECK(!former.text.contains("SelectiveColor"));
    FO4HDR_CHECK(!IniSection(former.text, "PerHue").contains("Amount=") &&
        !IniSection(former.text, "SdrPerHue").contains("Amount="));
    constexpr std::string_view both = "[PerHue]\nStrength=60\n[SelectiveColor]\nAmount=40\n";
    FO4HDR_CHECK(ParseWith(both).value.perHue.strengthPercent == 60.0);
    FO4HDR_CHECK(ExtraRepairs(both, dropped) == 1);
    FO4HDR_CHECK(ParseWith("[PerHue]\nAmount=45\n").value.perHue.strengthPercent == 45.0);
}

// The Colors page's keys load and render in both profiles; an unknown Saturation
// method falls back to Luminance.
void TestColorControlConfiguration()
{
    const auto parsed = ParsePluginConfiguration(ExtendedProductionConfiguration());
    const auto& value = parsed.value;
    FO4HDR_CHECK(value.saturationMethod == SaturationMethod::perceptual);
    FO4HDR_CHECK(value.colorBoostPercent == 30.0);
    FO4HDR_CHECK(value.densityPercent == 40.0);
    FO4HDR_CHECK(value.densityRange == -50.0);
    FO4HDR_CHECK((value.splitTone == SplitToneSettings{200.0, 25.0, 45.0, 35.0, 10.0, 60.0, true}));
    FO4HDR_CHECK((value.colorBalance[0] == ColorBalanceChannelSettings{0.01, 1.0, 1.0}));
    FO4HDR_CHECK((value.colorBalance[1] == ColorBalanceChannelSettings{0.0, 1.2, 1.0}));
    FO4HDR_CHECK((value.colorBalance[2] == ColorBalanceChannelSettings{0.0, 1.0, 0.9}));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Image"), "SaturationMethod=Perceptual"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Image"), "SlopeBlue=0.9"));
    FO4HDR_CHECK(ParseWith("[SdrImage]\nSaturationMethod=perceptual\n")
        .value.sdrSettings.saturationMethod == SaturationMethod::perceptual);
    FO4HDR_CHECK(ExtraRepairs("[Image]\nSaturationMethod=Vivid\n", defaulted) == 1);
}

// The released Grading Strength loads into both Grade Luminance and Grade Color in
// both profiles; a current key wins over it.
void TestFormerGradingStrength()
{
    constexpr std::string_view former = "[Effects]\nVanillaColorGradingStrength=60\n"
        "[SdrEffects]\nVanillaColorGradingStrength=40\n";
    const auto parsed = ParseWith(former);
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingLuminancePercent == 60.0);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingColorPercent == 60.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.vanillaColorGradingLuminancePercent == 40.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.vanillaColorGradingColorPercent == 40.0);
    FO4HDR_CHECK(ExtraRepairs(former, renamed) == 4);
    FO4HDR_CHECK(ExtraRepairs(former, dropped) == 0);
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Effects"), "VanillaColorGradingColor=60"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrEffects"),
        "VanillaColorGradingLuminance=40"));
    FO4HDR_CHECK(!parsed.text.contains("VanillaColorGradingStrength"));
    constexpr std::string_view mixed =
        "[Effects]\nVanillaColorGradingLuminance=70\nVanillaColorGradingStrength=60\n";
    FO4HDR_CHECK(ParseWith(mixed).value.vanillaColorGradingLuminancePercent == 70.0);
    FO4HDR_CHECK(ParseWith(mixed).value.vanillaColorGradingColorPercent == 60.0);
    FO4HDR_CHECK(ExtraRepairs(mixed, dropped) == 0);
    constexpr std::string_view current = "[Effects]\nVanillaColorGradingLuminance=70\n"
        "VanillaColorGradingColor=50\nVanillaColorGradingStrength=60\n";
    FO4HDR_CHECK(ExtraRepairs(current, dropped) == 1);
}

namespace {

// OpenDRT's Middle Gray, Contrast, Shadow Toe and Purity added to positional values.
[[nodiscard]] ToneMapperParameters WithOpenDrt(
    ToneMapperParameters parameters, const std::array<double, 4>& openDrt) noexcept
{
    parameters.openDrtMiddleGrayNits = openDrt[0];
    parameters.openDrtContrast = openDrt[1];
    parameters.openDrtShadowToe = openDrt[2];
    parameters.openDrtHdrPurity = openDrt[3];
    return parameters;
}

}  // namespace

void TestToneMapperConfigurationRanges()
{
    for (const auto parameters : {
             WithOpenDrt({0.0, -0.5, 2.2, 0.25, 1.75, 1.0, 0.35, 0.0}, {3.0, 1.0, 0.0, 0.0}),
             WithOpenDrt({1.0, 0.5, 3.0, 0.6, 2.25, 1.5, 0.6, 1.0}, {25.0, 2.0, 0.1, 1.0}),
             WithOpenDrt({0.5, 0.4, 2.3, 0.3, 2.2, 1.2, 0.5, 0.9}, {12.5, 1.5, 0.05, 0.25})})
    {
        HdrSettings settings;
        settings.toneMapperParameters = parameters;
        const auto saved = RewriteHdrSettingsIni(
            MinimalProductionConfiguration(), {settings}, {});
        const auto loaded = ParsePluginConfiguration(saved);
        FO4HDR_CHECK(loaded.valid);
        FO4HDR_CHECK(loaded.value.toneMapperParameters == parameters);
        FO4HDR_CHECK(RewriteHdrSettingsIni(saved, {settings}, {}) == saved);
    }
}

// Each AgX look reads its own section in both profiles, within its own ranges.
void TestAgxLookConfiguration()
{
    const auto parse = [](std::string_view extra) { return ParseWith(extra).value; };
    const auto punchy = AgxLookSlot(AgxLook::punchy);
    const auto edited = parse("[AgXPunchy]\nContrast=2.3\n[SdrAgXPunchy]\nContrast=2.5\n");
    FO4HDR_CHECK(edited.toneMapperParameters.agxLooks[punchy].contrast == 2.3);
    FO4HDR_CHECK(edited.toneMapperParameters.agxContrast == ToneMapperParameters{}.agxContrast);
    FO4HDR_CHECK(edited.sdrSettings.toneMapperParameters.agxLooks[punchy].contrast == 2.5);
    FO4HDR_CHECK(parse("[AgXPunchy]\nContrast=3.1\n").toneMapperParameters.agxLooks[punchy]
        .contrast == kMaximumAgxContrast);
    FO4HDR_CHECK(ExtraRepairs("[AgXPunchy]\nContrast=3.1\n", clamped) == 1);
    const auto blended =
        parse("[AgXPunchy]\nLookIntensity=0.4\n[SdrAgXPunchy]\nLookIntensity=0\n");
    FO4HDR_CHECK(blended.toneMapperParameters.agxLooks[punchy].lookIntensity == 0.4);
    FO4HDR_CHECK(blended.sdrSettings.toneMapperParameters.agxLooks[punchy].lookIntensity == 0.0);
    FO4HDR_CHECK(parse("[AgXPunchy]\nLookIntensity=1.2\n").toneMapperParameters.agxLooks[punchy]
        .lookIntensity == kMaximumAgxLookIntensity);
    const auto lifted = parse("[AgXPunchy]\nShadowLift=0.5\n[SdrAgXPunchy]\nShadowLift=1\n");
    FO4HDR_CHECK(lifted.toneMapperParameters.agxLooks[punchy].shadowLift == 0.5);
    FO4HDR_CHECK(lifted.sdrSettings.toneMapperParameters.agxLooks[punchy].shadowLift == 1.0);
    FO4HDR_CHECK(parse("[AgXPunchy]\nShadowLift=1.2\n").toneMapperParameters.agxLooks[punchy]
        .shadowLift == kMaximumAgxShadowLift);
    // At the SDR white every look can only lower middle gray, and has no shoulder key.
    FO4HDR_CHECK(parse("[SdrAgXPunchy]\nMiddleGrayOffsetEV=0.1\n").sdrSettings
        .toneMapperParameters.agxLooks[punchy].middleGrayEv == kMaximumSdrAgxMiddleGrayEv);
    FO4HDR_CHECK(ExtraRepairs("[SdrAgXPunchy]\nShoulderPower=2\n", dropped) == 1);
    // Tokens match without regard to case; any other, a removed look's name included,
    // keeps Standard.
    FO4HDR_CHECK(parse("[AgX]\nLook=PUNCHY\n").toneMapperParameters.agxLook == AgxLook::punchy);
    FO4HDR_CHECK(ExtraRepairs("[AgX]\nLook=PUNCHY\n", defaulted) == 0);
    FO4HDR_CHECK(parse("[AgX]\nLook=Kraken\n").toneMapperParameters.agxLook == AgxLook::standard);
    FO4HDR_CHECK(ExtraRepairs("[AgX]\nLook=Kraken\n", defaulted) == 1);
    FO4HDR_CHECK(ExtraRepairs("[SdrAgX]\nLook=Unknown\n", defaulted) == 1);
}

void TestConfigurationEndpoints()
{
    for (const auto blacks : {-100.0, 100.0})
    {
        const auto endpoint = ParseWith("\n[Image]\nBlacks=" + std::to_string(blacks) + "\n");
        FO4HDR_CHECK(endpoint.valid);
        FO4HDR_CHECK(endpoint.value.blacks == blacks);
    }
    for (const auto percent : {"0", "200"})
    {
        const auto endpoint = ParseWith(std::string("\n[Image]\nHighlightSaturation=") + percent + "\n");
        FO4HDR_CHECK(endpoint.valid);
        FO4HDR_CHECK(endpoint.value.highlightSaturationPercent == std::stod(percent));
    }
    const auto oversaturated = ParseWith("\n[Image]\nHighlightSaturation=200.01\n");
    FO4HDR_CHECK(oversaturated.valid);
    FO4HDR_CHECK(oversaturated.value.highlightSaturationPercent == kMaximumSaturationPercent);
    FO4HDR_CHECK(ExtraRepairs("\n[Image]\nHighlightSaturation=200.01\n", clamped) == 1);
    for (const auto key : {"FallbackGradeLuminance", "FallbackGradeColor"})
        for (const auto endpointValue : {0.0, 100.0})
        {
            const auto endpoint = ParseWith("\n[Effects]\n" + std::string(key) + "=" +
                std::to_string(endpointValue) + "\n");
            FO4HDR_CHECK(endpoint.valid);
            FO4HDR_CHECK((std::string_view{key} == "FallbackGradeLuminance" ?
                    endpoint.value.fallbackGradeLuminancePercent :
                    endpoint.value.fallbackGradeColorPercent) == endpointValue);
        }

    constexpr std::string_view unknownKeys =
        "\n[Image]\nThirdPartyImageSetting=malformed\n"
        "MidtoneBrightness=malformed\n"
        "[Effects]\nThirdPartyEffectSetting=invalid\n"
        "[Interface]\nThirdPartyInterfaceSetting=nan\n";
    const auto unknown = ParseWith(unknownKeys);
    FO4HDR_CHECK(unknown.valid);
    FO4HDR_CHECK(unknown.value.blacks == 0.0);
    FO4HDR_CHECK(ExtraRepairs(unknownKeys, dropped) == 4);
    for (const auto value : {"Original", "PreserveHDRColor"})
    {
        const auto retired = ParseWith(std::string("\n[Image]\nGradeTransfer=") + value + "\n");
        FO4HDR_CHECK(retired.valid && !retired.text.contains("GradeTransfer"));
    }
}

void TestExtendedConfiguration()
{
    const auto parsed = ParsePluginConfiguration(
        ExtendedProductionConfiguration());
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.colorGradingMethod == ColorGradingMethod::affine);
    FO4HDR_CHECK(parsed.value.colorGradingCurve == ColorGradingCurve::srgb);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.acesLookIntensity == 0.25);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.acesShadowLift == 0.75);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.agxMiddleGrayEv == -0.25);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.agxContrast == 2.9);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.agxHdrPurity == 0.6);
    FO4HDR_CHECK(
        parsed.value.toneMapperParameters.agxHdrShoulderPower == 2.1);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.gt7ToeStrength == 1.4);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.gt7ShoulderStart == 0.55);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.gt7ColorBlend == 0.25);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.openDrtMiddleGrayNits == 18.5);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.openDrtContrast == 1.45);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.openDrtShadowToe == 0.02);
    FO4HDR_CHECK(parsed.value.toneMapperParameters.openDrtHdrPurity == 0.75);
    FO4HDR_CHECK(!parsed.value.developerMode);
    FO4HDR_CHECK(parsed.value.videoWhiteNits == 250.0);
    FO4HDR_CHECK(parsed.value.contrast == -25.0);
    FO4HDR_CHECK(parsed.value.shadowContrast == -20.0);
    FO4HDR_CHECK(parsed.value.highlightContrast == 35.0);
    FO4HDR_CHECK(parsed.value.contrastMidpointEv == 0.5);
    FO4HDR_CHECK(parsed.value.blacks == -40.0);
    FO4HDR_CHECK(parsed.value.highlights == 50.0);
    FO4HDR_CHECK(parsed.value.shadows == -75.0);
    FO4HDR_CHECK(parsed.value.saturationPercent == 125.0);
    FO4HDR_CHECK(parsed.value.highlightSaturationPercent == 40.0);
    FO4HDR_CHECK(parsed.value.temperature == 20.0);
    FO4HDR_CHECK(parsed.value.tint == -30.0);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingLuminancePercent == 60.0);
    FO4HDR_CHECK(parsed.value.vanillaColorGradingColorPercent == 45.0);
    FO4HDR_CHECK(parsed.value.fallbackGradeLuminancePercent == 75.0);
    FO4HDR_CHECK(parsed.value.fallbackGradeColorPercent == 40.0);
    FO4HDR_CHECK(parsed.value.bloomStrengthPercent == 75.0);
    FO4HDR_CHECK(parsed.value.distanceBlurStrengthPercent == 50.0);
    FO4HDR_CHECK(parsed.value.perHue.hueRangePercent == 30.0);
    FO4HDR_CHECK(parsed.value.perHue.saturationMask == -40.0);
    FO4HDR_CHECK(parsed.value.perHue.valueMask == 60.0);
}

// Layout, case and spelling differences do not change the settings; the render
// puts every key back in its canonical form.
void TestConfigurationNormalization()
{
    const auto canonical = ParsePluginConfiguration("").text;
    auto lineFeeds = canonical;
    for (auto position = lineFeeds.find("\r\n"); position != std::string::npos;
         position = lineFeeds.find("\r\n", position))
        lineFeeds.erase(position, 1);
    const auto fromLineFeeds = ParsePluginConfiguration("\xEF\xBB\xBF" + lineFeeds);
    FO4HDR_CHECK(fromLineFeeds.valid && fromLineFeeds.rewriteNeeded);
    FO4HDR_CHECK(fromLineFeeds.text == canonical);
    FO4HDR_CHECK(fromLineFeeds.repairs.counts == RepairCounts{});
    const auto lower = ParsePluginConfiguration(
        "[output]\r\ndisplaypeaknits=1400\r\n[TONEMAPPER]\r\nalgorithm=agx\r\n");
    FO4HDR_CHECK(lower.value.displayPeakNits == 1400.0);
    FO4HDR_CHECK(lower.value.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_CHECK(HasIniLine(lower.text, "DisplayPeakNits=1400"));
    FO4HDR_CHECK(HasIniLine(lower.text, "Algorithm=AgX"));

    // Keys before the first section, unknown keys and hand-written comments are dropped.
    auto edited = "Stray=1\r\n# my note\r\n" + canonical;
    Replace(edited, "[Output]\r\n", "[Output]\r\nThirdParty=kept\r\n");
    const auto cleaned = ParsePluginConfiguration(edited);
    FO4HDR_CHECK(cleaned.text == canonical);
    FO4HDR_CHECK(RepairCount(cleaned, dropped) == 2);
    FO4HDR_CHECK(cleaned.repairs.entries.size() == 2);
    FO4HDR_CHECK(!cleaned.repairs.entries.empty() && cleaned.repairs.entries[0].key == "Stray");

    // Switches take words; spaces and a leading plus sign parse.
    auto words = canonical;
    Replace(words, "SdrEnabled=1", "SdrEnabled = off");
    Replace(words, "DisplayPeakNits=1000", "DisplayPeakNits = +1200");
    const auto spelled = ParsePluginConfiguration(words);
    FO4HDR_CHECK(!spelled.value.sdrEnabled && spelled.value.displayPeakNits == 1200.0);
    FO4HDR_CHECK(spelled.repairs.counts == RepairCounts{});
    FO4HDR_CHECK(HasIniLine(spelled.text, "SdrEnabled=0"));
    // A plus sign before a minus sign does not parse.
    auto signs = canonical;
    Replace(signs, "ExposureEV=0\r\n", "ExposureEV=+-1\r\n");
    FO4HDR_CHECK(RepairCount(ParsePluginConfiguration(signs), defaulted) == 1);

    // A channel Maximum below its Minimum rises to it.
    auto channel = canonical;
    Replace(channel, "LuminanceMinimum=0", "LuminanceMinimum=60");
    Replace(channel, "LuminanceMaximum=100", "LuminanceMaximum=40");
    const auto raised = ParsePluginConfiguration(channel);
    FO4HDR_CHECK(raised.value.weatherGradeResponse.luminance.maximum == 60.0);
    FO4HDR_CHECK(RepairCount(raised, clamped) == 1);

    // A diagnostic switch without DeveloperMode keeps its value and has no effect.
    auto diagnostics = canonical;
    Replace(diagnostics, "TraceRenderPipeline=0", "TraceRenderPipeline=1");
    const auto inert = ParsePluginConfiguration(diagnostics);
    FO4HDR_CHECK(!inert.value.traceRenderPipeline && inert.stored.traceRenderPipeline);
    FO4HDR_CHECK(!inert.rewriteNeeded);
    Replace(diagnostics, "DeveloperMode=0", "DeveloperMode=1");
    FO4HDR_CHECK(ParsePluginConfiguration(diagnostics).value.traceRenderPipeline);

    // Numbers keep the 0.001 steps they are saved with.
    auto precise = canonical;
    Replace(precise, "ShoulderStart=0.444", "ShoulderStart=0.4444");
    FO4HDR_CHECK(ParsePluginConfiguration(precise).value.toneMapperParameters.gt7ShoulderStart ==
        0.444);
}

// A missing INI is generated; one that exists but cannot be read is never rewritten.
void TestConfigurationFiles()
{
    const auto root = std::filesystem::temp_directory_path() /
        ("FO4Isotope-config-files-" + std::to_string(GetCurrentProcessId()) + "-" +
         std::to_string(GetTickCount64()));
    FO4HDR_CHECK(std::filesystem::create_directory(root));
    const auto path = root / "FO4Isotope.ini";
    const auto missing = LoadPluginConfiguration(path);
    FO4HDR_CHECK(missing.valid && missing.fileMissing && missing.rewriteNeeded);
    FO4HDR_CHECK(WriteSettingsFile(path, missing.text));
    FO4HDR_CHECK(ReadText(path) == missing.text);
    const auto existing = LoadPluginConfiguration(path);
    FO4HDR_CHECK(existing.valid && !existing.fileMissing && !existing.rewriteNeeded);

    const auto locked = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    FO4HDR_CHECK(locked != INVALID_HANDLE_VALUE);
    const auto unreadable = LoadPluginConfiguration(path);
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    FO4HDR_CHECK(!unreadable.valid && !unreadable.rewriteNeeded);
    FO4HDR_CHECK(unreadable.error == PluginConfigurationError::fileUnavailable);
    FO4HDR_CHECK(ToString(unreadable.error) == "file-unavailable");

    // A read-only INI keeps its bytes, and the failed write is reported.
    FO4HDR_CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    FO4HDR_CHECK(!WriteSettingsFile(path, "[General]\r\nHdrEnabled=0\r\n"));
    FO4HDR_CHECK(ReadText(path) == missing.text);
    FO4HDR_CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    std::error_code error;
    FO4HDR_CHECK(std::filesystem::remove_all(root, error) != 0 && !error);
}

void TestConfigurationValues()
{
    TestExpectedDefaultConfiguration();
    TestReleasedConfigurationUpgrade();
    TestSdrProfileConfiguration();
    TestSdrProfileRanges();
    TestSdrProfileAlgorithms();
    TestProductionConfiguration();
    TestMinimalConfiguration();
    TestFormerOperatorNames();
    TestFormerFallbackGradeNames();
    TestFormerPerHueNames();
    TestFormerGradingStrength();
    TestColorControlConfiguration();
    TestOptionalDiagnosticKeys();
    TestHostedPresentationConfiguration();
    TestToneMapperConfigurationRanges();
    TestAgxLookConfiguration();
    TestConfigurationEndpoints();
    TestExtendedConfiguration();
    TestConfigurationNormalization();
    TestConfigurationFiles();
}

// Tokens match without regard to case; unknown ones take the default.
void TestConfigurationCurveRepairs()
{
    for (const auto [token, curve] : {std::pair{"SRGB", ColorGradingCurve::srgb},
             std::pair{"srgb", ColorGradingCurve::srgb},
             std::pair{"gamma22", ColorGradingCurve::gamma22}})
    {
        const auto parsed = ParseWith(std::string("\n[Image]\nColorGradingCurve=") + token + "\n");
        FO4HDR_CHECK(parsed.valid && parsed.value.colorGradingCurve == curve);
        FO4HDR_CHECK(HasIniLine(parsed.text, "ColorGradingCurve=" + std::string(ToString(curve))));
    }
    for (const auto token : {"Gamma 2.2", "2.2", ""})
    {
        const auto text = std::string("\n[Image]\nColorGradingCurve=") + token + "\n";
        const auto parsed = ParseWith(text);
        FO4HDR_CHECK(parsed.valid && parsed.value.colorGradingCurve == ColorGradingCurve::gamma22);
        FO4HDR_CHECK(parsed.value.productionRequested);
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == 1);
    }
    const auto repeatedCurve = ParseWith(
        "\n[Image]\nColorGradingCurve=Gamma22\nColorGradingCurve=sRGB\n");
    FO4HDR_CHECK(repeatedCurve.value.colorGradingCurve == ColorGradingCurve::srgb);
}

// A global switch: any case parses, unknown text keeps High, and the menu draft follows it.
void TestConfigurationRenderPrecisionRepairs()
{
    for (const auto [token, precision] : {std::pair{"LOW", RenderPrecision::low},
             std::pair{"low", RenderPrecision::low}, std::pair{"Medium", RenderPrecision::medium},
             std::pair{"medium", RenderPrecision::medium}, std::pair{"high", RenderPrecision::high}})
    {
        const auto parsed = ParseWith(std::string("\n[Precision]\nRenderPrecision=") + token + "\n");
        FO4HDR_CHECK(parsed.valid && parsed.value.renderPrecision == precision);
        FO4HDR_CHECK(parsed.value.interfaceSettings.renderPrecision == precision);
        FO4HDR_CHECK(parsed.value.enabled && parsed.value.productionRequested);
        FO4HDR_CHECK(HasIniLine(parsed.text, "RenderPrecision=" + std::string(ToString(precision))));
    }
    // The unreleased former values have no alias either.
    for (const auto token : {"Lowest", "1", "", "Full", "VanillaLighting", "Vanilla"})
    {
        const auto text = std::string("\n[Precision]\nRenderPrecision=") + token + "\n";
        FO4HDR_CHECK(ParseWith(text).value.renderPrecision == RenderPrecision::high);
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == 1);
    }
    const auto repeated = ParseWith("\n[Precision]\nRenderPrecision=High\nRenderPrecision=Low\n");
    FO4HDR_CHECK(repeated.value.renderPrecision == RenderPrecision::low);
    // The unreleased former key has no alias, so its value is not carried over.
    const auto former = ParseWith("\n[Performance]\nLightingPrecision=Vanilla\n");
    FO4HDR_CHECK(former.value.renderPrecision == RenderPrecision::high);
}

void TestConfigurationMethodRepairs()
{
    for (const auto token : {"Independent", "Native Reference", "RGB Ratio", "999"})
    {
        const auto text = std::string("\n[Image]\nColorGradingMethod=") + token + "\n";
        const auto parsed = ParseWith(text);
        FO4HDR_CHECK(parsed.valid);
        FO4HDR_CHECK(parsed.value.colorGradingMethod == ColorGradingMethod::rgbRatio);
        FO4HDR_CHECK(ExtraRepairs(text, defaulted) == 1);
    }
    // Former names, in any case, load and are renamed.
    for (const auto [token, method] : {std::pair{"radial", ColorGradingMethod::rgbRatio},
             std::pair{"NativeReference", ColorGradingMethod::affine}})
    {
        const auto text = std::string("\n[Image]\nColorGradingMethod=") + token + "\n";
        FO4HDR_CHECK(ParseWith(text).value.colorGradingMethod == method);
        FO4HDR_CHECK(ExtraRepairs(text, renamed) == 1);
    }
    FO4HDR_CHECK(ParseWith("\n[Image]\nColorGradingMethod=affine\n").value.colorGradingMethod ==
        ColorGradingMethod::affine);
    const auto repeatedMethod = ParseWith(
        "\n[Image]\nColorGradingMethod=RgbRatio\nColorGradingMethod=Affine\n");
    FO4HDR_CHECK(repeatedMethod.value.colorGradingMethod == ColorGradingMethod::affine);
    const auto repeatedParameter = ParseWith("\n[AgX]\nContrast=2.4\nContrast=2.5\n");
    FO4HDR_CHECK(repeatedParameter.value.toneMapperParameters.agxContrast == 2.5);
    const auto distinctContrastKeys = ParseWith(
        "\n[Image]\nContrast=-25\n[AgX]\nContrast=2.75\n");
    FO4HDR_CHECK(distinctContrastKeys.valid);
    FO4HDR_CHECK(distinctContrastKeys.value.contrast == -25.0);
    FO4HDR_CHECK(
        distinctContrastKeys.value.toneMapperParameters.agxContrast == 2.75);
}

// Out-of-range operator values clamp; text that does not parse takes the default.
void TestConfigurationOperatorRepairs()
{
    const auto retiredLookSection = ParseWith("\n[ACES2LMT]\nContrastLookStrength=0.25\n");
    FO4HDR_CHECK(retiredLookSection.valid);
    FO4HDR_CHECK(retiredLookSection.value.toneMapperParameters.acesLookIntensity ==
        ToneMapperParameters{}.acesLookIntensity);

    for (const auto invalidParameter : {
             "[ACES2]\nLookIntensity=-0.01\n",
             "[ACES2]\nShadowLift=1.01\n",
             "[SdrACES2]\nShadowLift=nan\n",
             "[AgX]\nMiddleGrayOffsetEV=nan\n",
             "[AgX]\nMiddleGrayOffsetEV=0.51\n",
             "[AgX]\nContrast=2.19\n",
             "[AgX]\nContrast=3.51\n",
             "[AgX]\nPurity=-0.01\n",
             "[AgX]\nColorResponse=1.01\n",
             "[AgX]\nHdrColorResponse=-0.01\n",
             "[AgX]\nShoulderPower=0.99\n",
             "[AgX]\nShoulderPower=2.26\n",
             "[GT7]\nToeStrength=2.01\n",
             "[GT7]\nShoulderStart=0.34\n",
             "[GT7]\nColorBlend=-0.01\n",
             "[GT7]\nColorBlend=1.01\n"})
    {
        const auto text = std::string("\n") + invalidParameter;
        const auto repaired = ParseWith(text);
        FO4HDR_CHECK(repaired.valid);
        FO4HDR_CHECK(ValidateHdrSettings(repaired.value) == HdrSettingsValidationError::none);
        const auto notANumber = std::string_view{invalidParameter}.contains("nan");
        FO4HDR_CHECK(ExtraRepairs(text, notANumber ? defaulted : clamped) == 1);
    }
}

void TestConfigurationRangeRepairs()
{
    const auto extended = ParsePluginConfiguration(ExtendedProductionConfiguration());
    for (const auto keyValue : {"VideoWhiteNits=79", "Contrast=-101", "ShadowContrast=-101",
             "HighlightContrast=101", "ContrastMidpointEV=nan", "ContrastMidpointEV=3.01",
             "ColorBoost=101", "Density=-1", "DensityRange=101", "SplitToneShadowHue=361",
             "SplitToneHighlightStrength=nan", "SplitToneBalance=-101", "SplitToneSmoothness=101",
             "OffsetRed=0.021", "PowerGreen=2.5", "SlopeBlue=nan", "Blacks=101", "Blacks=nan",
             "Highlights=101", "Shadows=nan", "Saturation=201", "Temperature=-101", "Tint=101",
             "VanillaColorGradingLuminance=101", "VanillaColorGradingColor=-1",
             "FallbackGradeLuminance=-1", "FallbackGradeColor=nan", "HueRange=101",
             "SaturationMask=nan", "ValueMask=-101", "BloomStrength=-1", "BloomStrength=100.01",
             "DistanceBlurStrength=-1", "DistanceBlurStrength=100.01", "DistanceBlurStrength=nan",
             "MiddleGrayNits=25.1", "ShadowToe=nan", "DisplayPeakNits=1e70"})
    {
        auto text = ExtendedProductionConfiguration();
        const std::string_view replacement{keyValue};
        const auto position = text.find(replacement.substr(0, replacement.find('=')));
        FO4HDR_CHECK(position != std::string::npos);
        const auto end = text.find('\n', position);
        text.replace(position, end - position, keyValue);
        const auto parsed = ParsePluginConfiguration(text);
        FO4HDR_CHECK(parsed.valid);
        FO4HDR_CHECK(ValidateHdrSettings(parsed.value) == HdrSettingsValidationError::none);
        const auto kind = replacement.ends_with("=nan") ? defaulted : clamped;
        FO4HDR_CHECK(RepairCount(parsed, kind) == RepairCount(extended, kind) + 1);
    }
}

void TestConfigurationRepeatedEffects()
{
    auto text = ExtendedProductionConfiguration();
    text += "\n[Effects]\nBloomStrength=100\n";
    FO4HDR_CHECK(ParsePluginConfiguration(text).value.bloomStrengthPercent == 100.0);

    text = ExtendedProductionConfiguration();
    text += "\n[Effects]\nFallbackGradeColor=50\n";
    FO4HDR_CHECK(ParsePluginConfiguration(text).value.fallbackGradeColorPercent == 50.0);
}

// The released settings-window keys load and are dropped.
void TestRetiredInterfaceKeys()
{
    constexpr std::string_view retired =
        "\n[Interface]\nToggleKey=Win+H\nScale=1.1\nWindowWidth=519\n"
        "WindowHeight=1001\nWindowX=-2\nWindowY=nan\n";
    const auto parsed = ParseWith(retired);
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.interfaceSettings == HdrInterfaceSettings{});
    FO4HDR_CHECK(ExtraRepairs(retired, dropped) == 6);
    FO4HDR_CHECK(!parsed.text.contains("[Interface]"));
}

// Every key has a default; only an unreadable INI starts neutral SDR.
void TestFallbackConfiguration()
{
    const auto parsed = ParsePluginConfiguration("[General]\nDeveloperMode=1\n");
    FO4HDR_CHECK(parsed.valid && parsed.value.enabled && parsed.value.developerMode);
    FO4HDR_CHECK(parsed.value.productionRequested);
    const auto fallback = FallbackPluginConfiguration();
    FO4HDR_CHECK(fallback.sdrEnabled && fallback.configurationDefaults);
    FO4HDR_CHECK(!fallback.enabled && !fallback.productionRequested && !fallback.developerMode);
    FO4HDR_CHECK(!fallback.interfaceSettings.hdrEnabled);
    FO4HDR_CHECK(fallback.sdrSettings == DefaultSdrSettings());
}

// Each listed repair names its kind, section and key, and keeps the entry's old text.
void TestConfigurationRepairEntries()
{
    auto text = ParsePluginConfiguration("").text;
    Replace(text, "UiPaperWhiteNits=203\r\n", "");
    Replace(text, "Purity=0.5", "HdrColorResponse=0.55");
    Replace(text, "ColorGradingCurve=Gamma22", "ColorGradingCurve=Linear");
    Replace(text, "DisplayPeakNits=1000", "DisplayPeakNits=5000");
    Replace(text, "[Output]\r\n", "[Output]\r\nThirdParty=kept\r\n");
    const auto parsed = ParsePluginConfiguration(text);
    const auto listed = [&parsed](ConfigurationRepairKind kind, std::string_view section,
                            std::string_view key, std::string_view old) {
        return std::ranges::any_of(parsed.repairs.entries, [&](const ConfigurationRepair& entry) {
            return entry.kind == kind && entry.section == section && entry.key == key &&
                entry.text == old;
        });
    };
    FO4HDR_CHECK(parsed.repairs.entries.size() == 5);
    FO4HDR_CHECK(listed(added, "Output", "UiPaperWhiteNits", ""));
    FO4HDR_CHECK(listed(renamed, "AgX", "Purity", "0.55"));
    FO4HDR_CHECK(listed(defaulted, "Image", "ColorGradingCurve", "Linear"));
    FO4HDR_CHECK(listed(clamped, "Output", "DisplayPeakNits", "5000"));
    FO4HDR_CHECK(listed(dropped, "Output", "ThirdParty", "kept"));
}

// Menu & HUD White and Video White above the peak come down to it.
void TestConfigurationWhiteLevelsAtPeak()
{
    auto text = ParsePluginConfiguration("").text;
    Replace(text, "DisplayPeakNits=1000", "DisplayPeakNits=400");
    Replace(text, "UiPaperWhiteNits=203", "UiPaperWhiteNits=500");
    Replace(text, "VideoWhiteNits=203", "VideoWhiteNits=450");
    const auto parsed = ParsePluginConfiguration(text);
    FO4HDR_CHECK(parsed.value.uiPaperWhiteNits == 400.0 && parsed.value.videoWhiteNits == 400.0);
    FO4HDR_CHECK(RepairCount(parsed, clamped) == 2);
    FO4HDR_CHECK(HasIniLine(parsed.text, "UiPaperWhiteNits=400"));
    FO4HDR_CHECK(HasIniLine(parsed.text, "VideoWhiteNits=400"));
}

void TestConfigurationRepairs()
{
    TestFallbackConfiguration();
    TestConfigurationRepairEntries();
    TestConfigurationWhiteLevelsAtPeak();
    TestConfigurationMethodRepairs();
    TestConfigurationCurveRepairs();
    TestConfigurationRenderPrecisionRepairs();
    TestHostedPresentationRepairs();
    TestIgnoredHostedPresentation();
    TestConfigurationOperatorRepairs();
    TestConfigurationRangeRepairs();
    TestConfigurationRepeatedEffects();
    TestRetiredInterfaceKeys();
}

}  // namespace fo4hdr::tests
