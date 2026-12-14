// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr::tests {
namespace {

// Where a rendered key line's value starts and ends, and its section and key for reports.
struct KeyValue
{
    std::size_t begin{};
    std::size_t end{};
    std::string name;
};

[[nodiscard]] std::vector<KeyValue> KeyValues(const std::string& text)
{
    std::vector<KeyValue> values;
    std::string_view section;
    for (std::size_t start = 0; start < text.size();)
    {
        auto end = text.find("\r\n", start);
        if (end == std::string::npos) end = text.size();
        const auto line = std::string_view(text).substr(start, end - start);
        const auto separator = line.find('=');
        if (line.starts_with('['))
            section = line;
        else if (!line.starts_with('#') && !line.starts_with(';') && separator != std::string_view::npos)
            values.push_back({start + separator + 1, end, std::string(section).append(line.substr(0, separator))});
        start = end + 2;
    }
    return values;
}

[[nodiscard]] std::string_view ValueOf(const std::string& text, const KeyValue& key)
{
    return std::string_view(text).substr(key.begin, key.end - key.begin);
}

// A list of Input:Output points, such as CurvePoints'.
[[nodiscard]] bool IsPointList(std::string_view value)
{
    return value.contains(':');
}

// A number, not a point list.
[[nodiscard]] bool IsNumber(std::string_view value)
{
    return value.find_first_of("-0123456789") == 0 && !IsPointList(value);
}

// The text with every number replaced by replacement.
[[nodiscard]] std::string WithNumbers(
    const std::string& text, const std::vector<KeyValue>& values, std::string_view replacement)
{
    std::string result;
    std::size_t copied = 0;
    for (const auto& [begin, end, name] : values)
    {
        if (!IsNumber(std::string_view(text).substr(begin, end - begin))) continue;
        result.append(text, copied, begin - copied);
        result.append(replacement);
        copied = end;
    }
    return result.append(text, copied);
}

[[nodiscard]] bool ProfilesValid(const PluginConfiguration& value)
{
    return ValidateHdrSettings(value) == HdrSettingsValidationError::none &&
        ValidateProfileSettings(value.sdrSettings, true) == HdrSettingsValidationError::none;
}

// The INI rendered after changing a value: a point list to the two-point straight line, 0
// and 1 to the other, anything else to 0. A switch shows the change and a number its clamp of
// it; a number at the end of its range clamps the change back, so it then goes past the other
// end.
[[nodiscard]] std::string RenderedAfterChange(const std::string& text, const KeyValue& key)
{
    const std::string value(text, key.begin, key.end - key.begin);
    const auto rendered = [&](std::string_view replacement) {
        auto changed = text;
        changed.replace(key.begin, value.size(), replacement);
        const auto parsed = ParsePluginConfiguration(changed);
        // The listing counts as a file written in full, so a value a release wrote as its
        // default would move to today's and hide the change.
        FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::updated) == 0);
        return RenderPluginConfiguration(parsed.stored, true);
    };
    if (IsPointList(value)) return rendered("0:0, 100:100");
    auto result = rendered(value == "0" ? "1" : "0");
    if (result != text) return result;
    if (value == "0") return rendered("-1");
    return rendered(value == "1" ? "2" : "1000000000");
}

// The rendered INI differs from the original in the key's own line alone.
[[nodiscard]] bool OnlyLineMoved(std::string_view original, std::string_view rendered, const KeyValue& key)
{
    const auto after = original.substr(key.end);
    return rendered != original && rendered.starts_with(original.substr(0, key.begin)) &&
        rendered.ends_with(after) && rendered.size() > key.begin + after.size();
}

}  // namespace

// Every INI line owns its setting. Any switch, number or point list changed moves that line
// and no other, so each key has a target of its own; numbers pushed far past either end parse
// to values the settings accept, so no key falls back to a range wider than its own.
void TestSettingKeysOwnTheirValues()
{
    const auto text = EveryDefaultKey();
    const auto values = KeyValues(text);
    FO4HDR_CHECK(values.size() > 100);
    for (const auto& key : values)
    {
        const auto value = ValueOf(text, key);
        if (IsNumber(value) || IsPointList(value))
            test::Check(OnlyLineMoved(text, RenderedAfterChange(text, key), key), key.name, __FILE__, __LINE__);
    }
    // Among them CurvePoints, in the HDR and SDR profiles.
    FO4HDR_CHECK(std::ranges::count_if(values, [&text](const KeyValue& key) {
        return IsPointList(ValueOf(text, key));
    }) == 2);
    for (const auto* extreme : {"1000000000", "-1000000000"})
    {
        const auto parsed = ParsePluginConfiguration(WithNumbers(text, values, extreme));
        FO4HDR_CHECK(parsed.valid && ProfilesValid(parsed.value));
    }
}

// The released [ToneMapper], [SdrToneMapper] and [Performance] sections load into
// [GlobalToneMapping], [SdrGlobalToneMapping] and [Precision] and are rewritten under
// those names; with both names present, the current section wins.
void TestRenamedSectionsLoad()
{
    constexpr std::string_view released = "[General]\nHdrEnabled=1\n"
        "[ToneMapper]\nAlgorithm=AgX\n[SdrToneMapper]\nAlgorithm=ACES2\n[Performance]\nRenderPrecision=Low\n";
    const auto parsed = ParsePluginConfiguration(released);
    FO4HDR_CHECK(parsed.valid);
    FO4HDR_CHECK(parsed.value.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_CHECK(parsed.value.sdrSettings.productionAlgorithm == ProductionToneMapperAlgorithm::aces2);
    FO4HDR_CHECK(parsed.value.renderPrecision == RenderPrecision::low);
    const auto current = ParsePluginConfiguration(parsed.text);
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::renamed) ==
        RepairCount(current, ConfigurationRepairKind::renamed) + 3);
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "GlobalToneMapping"), "Algorithm=AgX"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrGlobalToneMapping"), "Algorithm=ACES2"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Precision"), "RenderPrecision=Low"));
    for (const auto* former : {"[ToneMapper]", "[SdrToneMapper]", "[Performance]"})
        FO4HDR_CHECK(!parsed.text.contains(former));
    const auto both = ParsePluginConfiguration(
        "[GlobalToneMapping]\nAlgorithm=GT7\n[ToneMapper]\nAlgorithm=AgX\n");
    FO4HDR_CHECK(both.value.productionAlgorithm == ProductionToneMapperAlgorithm::gt7);
}

}  // namespace fo4hdr::tests
