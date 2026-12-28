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
#include <utility>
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

// The text with each value replaced by the one of the same index, where that is not empty.
[[nodiscard]] std::string WithValues(
    const std::string& text, const std::vector<KeyValue>& keys, const std::vector<std::string_view>& replacements)
{
    std::string result;
    std::size_t copied = 0;
    for (std::size_t index = 0; index < keys.size(); ++index)
    {
        if (replacements[index].empty()) continue;
        result.append(text, copied, keys[index].begin - copied).append(replacements[index]);
        copied = keys[index].end;
    }
    return result.append(text, copied);
}

[[nodiscard]] bool ProfilesValid(const PluginConfiguration& value)
{
    return ValidateHdrSettings(value) == HdrSettingsValidationError::none &&
        ValidateProfileSettings(value.sdrSettings, true) == HdrSettingsValidationError::none;
}

// Another value for a point list, the two-point straight line, or for a number: 0 and 1 turn to the other, anything
// else to 0. A switch shows the change and a number its clamp of it. Empty for a choice.
[[nodiscard]] std::string_view OtherValue(std::string_view value)
{
    if (IsPointList(value)) return "0:0, 100:100";
    if (!IsNumber(value)) return {};
    return value == "0" ? "1" : "0";
}

// A number at the end of its range clamps that change back, so it goes past the other end.
[[nodiscard]] std::string_view PastOtherEnd(std::string_view value)
{
    if (value == "0") return "-1";
    return value == "1" ? "2" : "1000000000";
}

// The INI's listing with some of its values replaced, as it is read and written again.
[[nodiscard]] std::string Rendered(const std::string& text, const std::vector<KeyValue>& keys,
    const std::vector<std::string_view>& replacements)
{
    const auto parsed = ParsePluginConfiguration(WithValues(text, keys, replacements));
    // The listing counts as a file written in full, so a value a release wrote as its default would move to today's
    // and hide the change.
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::updated) == 0);
    return RenderPluginConfiguration(parsed.stored, true);
}

// Whether each line's value differs from the listing's.
[[nodiscard]] std::vector<bool> MovedLines(
    const std::string& text, const std::vector<KeyValue>& keys, const std::string& rendered)
{
    const auto after = KeyValues(rendered);
    FO4HDR_CHECK(std::ranges::equal(keys, after, {}, &KeyValue::name, &KeyValue::name));
    std::vector<bool> moved(keys.size());
    for (std::size_t index = 0; index < std::min(keys.size(), after.size()); ++index)
        moved[index] = ValueOf(text, keys[index]) != ValueOf(rendered, after[index]);
    return moved;
}

// A value for each switch, number and point list that moves its line.
[[nodiscard]] std::vector<std::string_view> MovingValues(const std::string& text, const std::vector<KeyValue>& keys)
{
    std::vector<std::string_view> values;
    for (const auto& key : keys) values.push_back(OtherValue(ValueOf(text, key)));
    const auto moved = MovedLines(text, keys, Rendered(text, keys, values));
    for (std::size_t index = 0; index < keys.size(); ++index)
        if (!values[index].empty() && !moved[index]) values[index] = PastOtherEnd(ValueOf(text, keys[index]));
    return values;
}

// Changes the values whose index has the bit set or clear, which must move their lines and no other.
void CheckHalfMoves(const std::string& text, const std::vector<KeyValue>& keys, std::vector<std::string_view> values,
    const std::pair<std::size_t, bool>& half)
{
    const auto& [bit, set] = half;
    for (std::size_t index = 0; index < keys.size(); ++index)
        if (((index & bit) != 0) != set) values[index] = {};
    const auto moved = MovedLines(text, keys, Rendered(text, keys, values));
    for (std::size_t index = 0; index < keys.size(); ++index)
        test::Check(moved[index] == !values[index].empty(), keys[index].name, __FILE__, __LINE__);
}

}  // namespace

// Every INI line owns its setting: any switch, number or point list changed moves that line and no other. Two halves
// for each bit of a line's index do for all lines, as they put any two lines apart in both ways, one changed and the
// other not. Numbers pushed far past either end parse to values the settings accept, so no key falls back to a range
// wider than its own.
void TestSettingKeysOwnTheirValues()
{
    const auto text = EveryDefaultKey();
    const auto keys = KeyValues(text);
    FO4HDR_CHECK(keys.size() > 100);
    const auto values = MovingValues(text, keys);
    for (std::size_t bit = 1; bit < keys.size(); bit *= 2)
        for (const bool set : {false, true}) CheckHalfMoves(text, keys, values, {bit, set});
    // Among them CurvePoints, in the HDR and SDR profiles.
    FO4HDR_CHECK(std::ranges::count_if(keys, [&text](const KeyValue& key) {
        return IsPointList(ValueOf(text, key));
    }) == 2);
    for (const auto* extreme : {"1000000000", "-1000000000"})
    {
        std::vector<std::string_view> extremes(keys.size());
        std::ranges::transform(keys, extremes.begin(), [&](const KeyValue& key) {
            return IsNumber(ValueOf(text, key)) ? std::string_view{extreme} : std::string_view{};
        });
        const auto parsed = ParsePluginConfiguration(WithValues(text, keys, extremes));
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

// Upscaling Custom's frame generation, from its own INI. The mod saves that with a byte order mark before the first
// section.
void TestUpscalingCustomFrameGeneration()
{
    const auto on = [](std::string_view keys) {
        const auto text = std::string("[Settings]\r\niQualityMode = 1\r\n").append(keys);
        const auto marked = UpscalingCustomGeneratesFrames("\xEF\xBB\xBF" + text);
        FO4HDR_CHECK(marked == UpscalingCustomGeneratesFrames(text));
        return marked;
    };
    FO4HDR_CHECK(on("iFrameGenerationMode = 1\r\n") && on("iFrameGenerationMode = 2\r\n"));
    FO4HDR_CHECK(on("iFrameGenerationMode = 0\r\nbDynamicMFGEnabled = 1\r\n"));
    FO4HDR_CHECK(!on("iFrameGenerationMode = 0\r\nbDynamicMFGEnabled = 0\r\n") && !on(""));
    FO4HDR_CHECK(!on("[DLSSNR]\r\niFrameGenerationMode = 1\r\n") && !UpscalingCustomGeneratesFrames(""));
}

}  // namespace fo4hdr::tests
