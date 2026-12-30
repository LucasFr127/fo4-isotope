// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace fo4hdr::tests {
namespace {

using enum ConfigurationRepairKind;
using RepairCounts = decltype(ConfigurationRepairs{}.counts);

[[nodiscard]] RepairCounts Repairs(
    std::uint32_t renamedKeys, std::uint32_t updatedKeys, std::uint32_t droppedKeys = 0)
{
    RepairCounts counts{};
    counts[static_cast<std::size_t>(renamed)] = renamedKeys;
    counts[static_cast<std::size_t>(updated)] = updatedKeys;
    counts[static_cast<std::size_t>(dropped)] = droppedKeys;
    return counts;
}

// Every released INI has ContrastLookStrength and ColorResponse, now LookIntensity and
// Purity, Selective Color's 23 keys, now Per Hue's, and VanillaColorGradingStrength, now
// both Grade keys, in both profiles, [SdrToneMapper] AutomaticWeatherResponse, now each of
// the first seven SDR tone mappers' own, and both Algorithm keys, now under
// [GlobalToneMapping] and [SdrGlobalToneMapping].
constexpr std::uint32_t kRenamedIn132{4 + 46 + 4 + 7 + 2};
// 1.3.0 to 1.3.3 wrote AgX's Contrast, Bloom Strength, both Fallback Grade keys and both Response
// Amounts in HDR, and SDR's Vanilla, ACES 2.0 Look Intensity, AgX Middle Gray and Contrast, GT7
// Shoulder Start, both Fallback Grade keys and both Response Amounts; their defaults have
// changed since.
constexpr std::uint32_t kUpdatedIn13x{15};
// 1.4.0 and 1.4.1 wrote the same defaults: SDR OpenDRT's 21 fitted values and nine of those above.
constexpr std::uint32_t kUpdatedIn14x{30};

// The INIs that 1.3.0 to 1.4.1 wrote hold only defaults, so each upgrades to an empty file;
// 1.3.0 and 1.3.1 also shipped the former Fallback Grade names in both profiles.
void CheckReleasedFiles()
{
    const auto shipped = ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.3.1.ini"));
    FO4HDR_CHECK(shipped.valid && shipped.rewriteNeeded && shipped.text.empty());
    FO4HDR_CHECK(shipped.repairs.counts == Repairs(kRenamedIn132 + 4, kUpdatedIn13x));
    FO4HDR_CHECK(shipped.value.sdrSettings == DefaultSdrSettings());
    FO4HDR_CHECK(ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.3.2.ini")).repairs.counts ==
        Repairs(kRenamedIn132, kUpdatedIn13x));
    // 1.4.1 still wrote [ToneMapper] and [SdrToneMapper], and RenderPrecision's default High.
    const auto released = ReadText("tests/unit/config/FO4Isotope-1.4.1.ini");
    const auto upgraded = ParsePluginConfiguration(released);
    FO4HDR_CHECK(upgraded.valid && upgraded.text.empty());
    FO4HDR_CHECK(upgraded.repairs.counts == Repairs(2, kUpdatedIn14x, 1));
    FO4HDR_CHECK(upgraded.previousText == released);
    FO4HDR_CHECK(static_cast<const HdrSettings&>(upgraded.value) == HdrSettings{});
    FO4HDR_CHECK(upgraded.value.sdrSettings == DefaultSdrSettings());
    FO4HDR_CHECK(!upgraded.value.highPrecision);
}

// A released file keeps its changed values, and a section with one keeps its old defaults
// beside it; a repeated key's last value wins, so the appended text changes the file.
void CheckChangedReleasedFiles()
{
    // A changed SDR GT7 Shoulder Start also keeps SDR's Vanilla.
    const auto changed = ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.3.2.ini") +
        "[Output]\r\nDisplayPeakNits=1400\r\n[ToneMapper]\r\nAlgorithm=AgX\r\n[SdrGT7]\r\nShoulderStart=0.3\r\n");
    FO4HDR_CHECK(changed.repairs.counts == Repairs(kRenamedIn132, kUpdatedIn13x - 2));
    FO4HDR_CHECK(changed.value.displayPeakNits == 1400.0 && !changed.value.displayPeakAuto);
    FO4HDR_CHECK(changed.value.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_CHECK(changed.value.sdrSettings.toneMapperParameters.gt7ShoulderStart == 0.3);
    FO4HDR_CHECK(HasIniLine(IniSection(changed.text, "Output"), "DisplayPeakNits=1400"));
    FO4HDR_CHECK(HasIniLine(IniSection(changed.text, "GlobalToneMapping"), "Algorithm=AgX"));
    FO4HDR_CHECK(HasIniLine(IniSection(changed.text, "SdrGlobalToneMapping"), "Algorithm=Vanilla"));
    FO4HDR_CHECK(HasIniLine(IniSection(changed.text, "SdrGT7"), "ShoulderStart=0.3"));
    FO4HDR_CHECK(std::ranges::count(changed.text, '=') == 4);

    // 1.3.x's one SDR Weather Response switch, now each SDR tone mapper's own, holds their old
    // settings; SDR then keeps Vanilla too rather than run GT7 with GT7's old Shoulder Start.
    const auto switched = ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.3.2.ini") +
        "[SdrToneMapper]\r\nAutomaticWeatherResponse=0\r\n");
    FO4HDR_CHECK(switched.repairs.counts == Repairs(kRenamedIn132, kUpdatedIn13x - 5));
    FO4HDR_CHECK(switched.value.sdrSettings.productionAlgorithm == ProductionToneMapperAlgorithm::native);
    FO4HDR_CHECK(switched.value.sdrSettings.toneMapperParameters.gt7ShoulderStart == 0.28);

    // Contrast text that does not parse is a change too: it takes its default, and the
    // section's old Middle Gray and Shadow Toe stay.
    const auto mistyped =
        ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.4.1.ini") + "[SdrOpenDRT]\r\nContrast=1.8x\r\n");
    FO4HDR_CHECK(RepairCount(mistyped, defaulted) == 1);
    FO4HDR_CHECK(RepairCount(mistyped, updated) == kUpdatedIn14x - 3);
    FO4HDR_CHECK(mistyped.text == "[SdrOpenDRT]\r\nMiddleGrayNits=10.3\r\nShadowToe=0.003\r\n");

    // Contrast set beside SDR OpenDRT's old Middle Gray and Shadow Toe keeps both.
    const auto tuned =
        ParsePluginConfiguration(ReadText("tests/unit/config/FO4Isotope-1.4.1.ini") + "[SdrOpenDRT]\r\nContrast=1.8\r\n");
    FO4HDR_CHECK(tuned.repairs.counts == Repairs(2, kUpdatedIn14x - 3, 1));
    FO4HDR_CHECK(tuned.text == "[SdrOpenDRT]\r\nMiddleGrayNits=10.3\r\nContrast=1.8\r\nShadowToe=0.003\r\n");

    // The next launch reads the file the update wrote and finds nothing to change.
    for (const auto* updatedFile : {&changed, &switched, &mistyped, &tuned})
    {
        const auto next = ParsePluginConfiguration(updatedFile->text);
        FO4HDR_CHECK(next.stored == updatedFile->stored);
        FO4HDR_CHECK(next.repairs.counts == RepairCounts{});
        FO4HDR_CHECK(!next.rewriteNeeded);
        FO4HDR_CHECK(next.previousText.empty());
    }
}

// The plugin writes only changed values, so an old default in a file it wrote was chosen
// and stays; the same value in a file written in full is updated, and the log lists it.
void CheckChosenOldDefaults()
{
    constexpr std::string_view chosen{"[SdrGlobalToneMapping]\r\nAlgorithm=Vanilla\r\n"};
    const auto kept = ParsePluginConfiguration(chosen);
    FO4HDR_CHECK(kept.valid && kept.text == chosen);
    FO4HDR_CHECK(!kept.rewriteNeeded);
    FO4HDR_CHECK(kept.repairs.counts == RepairCounts{});
    FO4HDR_CHECK(kept.previousText.empty());
    FO4HDR_CHECK(kept.value.sdrSettings.productionAlgorithm == ProductionToneMapperAlgorithm::native);

    const auto full = EveryDefaultKey() + std::string(chosen);
    const auto updatedFile = ParsePluginConfiguration(full);
    FO4HDR_CHECK(updatedFile.text.empty());
    FO4HDR_CHECK(updatedFile.previousText == full);
    FO4HDR_CHECK(updatedFile.repairs.counts == Repairs(0, 1));
    // As the log lists them.
    std::string listed;
    for (const auto& entry : updatedFile.repairs.entries)
        listed += std::string(ToString(entry.kind)) + " [" + entry.section + "]" + entry.key + "=" + entry.text + "\n";
    FO4HDR_CHECK(listed == "updated [SdrGlobalToneMapping]Algorithm=Vanilla\n");
}

}  // namespace

void TestReleasedConfigurations()
{
    CheckReleasedFiles();
    CheckChangedReleasedFiles();
    CheckChosenOldDefaults();
}

}  // namespace fo4hdr::tests
