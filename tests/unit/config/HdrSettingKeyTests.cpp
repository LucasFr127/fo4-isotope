// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"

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
        else if (!line.starts_with(';') && separator != std::string_view::npos)
            values.push_back({start + separator + 1, end, std::string(section).append(line.substr(0, separator))});
        start = end + 2;
    }
    return values;
}

[[nodiscard]] bool IsNumber(std::string_view value)
{
    return value.find_first_of("-0123456789") == 0;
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

// The INI rendered after turning a 0 or 1 value to the other. A switch shows the flip and a
// number its clamp of it; a number at the end of its range clamps the flip back, so it steps
// the other way.
[[nodiscard]] std::string RenderedAfterFlip(const std::string& text, const KeyValue& key)
{
    const bool zero = text[key.begin] == '0';
    auto flipped = text;
    flipped[key.begin] = zero ? '1' : '0';
    auto rendered = ParsePluginConfiguration(flipped).text;
    if (rendered != text) return rendered;
    flipped.replace(key.begin, 1, zero ? "-1" : "2");
    return ParsePluginConfiguration(flipped).text;
}

// The rendered INI differs from the original in the key's own line alone.
[[nodiscard]] bool OnlyLineMoved(std::string_view original, std::string_view rendered, const KeyValue& key)
{
    const auto after = original.substr(key.end);
    return rendered != original && rendered.starts_with(original.substr(0, key.begin)) &&
        rendered.ends_with(after) && rendered.size() > key.begin + after.size();
}

}  // namespace

// Every INI line owns its setting. A 0 or 1 turned to the other moves that line and no
// other, so each key has a target of its own; numbers pushed far past either end parse
// to values the settings accept, so no key falls back to a range wider than its own.
void TestSettingKeysOwnTheirValues()
{
    const auto text = ParsePluginConfiguration("").text;
    const auto values = KeyValues(text);
    FO4HDR_CHECK(values.size() > 100);
    for (const auto& key : values)
    {
        const auto value = std::string_view(text).substr(key.begin, key.end - key.begin);
        if (value == "0" || value == "1")
            test::Check(OnlyLineMoved(text, RenderedAfterFlip(text, key), key), key.name, __FILE__, __LINE__);
    }
    for (const auto* extreme : {"1000000000", "-1000000000"})
    {
        const auto parsed = ParsePluginConfiguration(WithNumbers(text, values, extreme));
        FO4HDR_CHECK(parsed.valid && ProfilesValid(parsed.value));
    }
}

}  // namespace fo4hdr::tests
