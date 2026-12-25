// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SceneConfiguration.hpp"

#include "ConfigurationText.hpp"
#include "SceneKeys.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>

namespace fo4hdr {
namespace {

constexpr std::string_view kPlaceSection{"Place"};

// The number of a place's section, or none for any other.
[[nodiscard]] std::optional<unsigned> PlaceNumber(std::string_view section) noexcept
{
    if (!EqualsIgnoreCase(section.substr(0, kPlaceSection.size()), kPlaceSection)) return std::nullopt;
    const auto digits = section.substr(kPlaceSection.size());
    unsigned number{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    if (error != std::errc{} || end != digits.data() + digits.size()) return std::nullopt;
    return number;
}

class SceneReader
{
public:
    explicit SceneReader(const IniText& ini) : ini_(ini) {}

    [[nodiscard]] SceneSectionsRead Read()
    {
        auto& [night, interior, places] = read_.scenes;
        ReadValues(night.hdr, {"Night", false, true});
        ReadValues(night.sdr, {"SdrNight", true, true});
        ReadValues(interior.hdr, {"Interior"});
        ReadValues(interior.sdr, {"SdrInterior", true});
        for (const auto* section : PlaceSections()) ReadPlace(section);
        return std::move(read_);
    }

private:
    struct Section
    {
        const char* name;
        bool sdr{};
        bool night{};
    };

    [[nodiscard]] const char* Take(const char* section, const char* key)
    {
        const auto* text = ini_.find(section, key);
        if (text != nullptr) read_.taken.emplace_back(section, key);
        return text;
    }

    void ReadValues(SceneValueList& values, const Section& section)
    {
        for (std::size_t setting = 0; setting < SceneSettingCount(); ++setting)
            if (!section.night || SceneSettingFade(setting) != SceneFade::fixed) ReadValue(values, section, setting);
    }

    void ReadValue(SceneValueList& values, const Section& section, std::size_t setting)
    {
        const auto& key = SceneSettingName(setting);
        const auto* text = Take(section.name, key.c_str());
        if (text == nullptr) return;
        const auto [value, clamped] = ReadSceneSetting(setting, section.sdr, text);
        const auto repaired = [&](ConfigurationRepairKind kind) {
            read_.repairs.push_back({kind, section.name, key, text});
        };
        if (clamped) repaired(ConfigurationRepairKind::clamped);
        if (value) values.push_back({setting, *value});
        else repaired(ConfigurationRepairKind::defaulted);
    }

    // By their numbers.
    [[nodiscard]] std::vector<const char*> PlaceSections() const
    {
        std::vector<std::pair<unsigned, const char*>> numbered;
        for (const auto* section : ini_.sections)
            if (const auto number = PlaceNumber(section)) numbered.emplace_back(*number, section);
        std::ranges::stable_sort(numbered, {}, &std::pair<unsigned, const char*>::first);
        std::vector<const char*> sections;
        std::ranges::copy(numbered | std::views::values, std::back_inserter(sections));
        return sections;
    }

    [[nodiscard]] std::string_view TakeText(const char* section, const char* key)
    {
        const auto* text = Take(section, key);
        return text == nullptr ? std::string_view{} : text;
    }

    void ReadPlace(const char* section)
    {
        const auto* text = ini_.find(section, "Record");
        const auto record = ParseGameRecord(text == nullptr ? "" : text);
        if (!record || FindScenePlace(read_.scenes, *record)) return;
        (void)Take(section, "Record");
        ScenePlace place{.record = *record};
        const auto within = TakeText(section, "Within");
        place.within = ParseGameRecord(within).value_or(GameRecord{});
        if (!within.empty() && !place.within.Known())
            read_.repairs.push_back({ConfigurationRepairKind::defaulted, section, "Within", std::string(within)});
        place.name = TakeText(section, "Name");
        ReadValues(place.values.hdr, {section});
        const auto sdrName = std::string("Sdr").append(section);
        const auto sdr = std::ranges::find_if(
            ini_.sections, [&sdrName](const char* name) { return EqualsIgnoreCase(name, sdrName); });
        if (sdr != ini_.sections.end()) ReadValues(place.values.sdr, {*sdr, true});
        read_.scenes.places.push_back(std::move(place));
    }

    const IniText& ini_;
    SceneSectionsRead read_;
};

void AddValues(std::vector<SceneEntry>& entries, const std::string& section, const SceneValues& scene, bool sdr)
{
    for (const auto& value : scene.Of(sdr))
        entries.push_back({section, SceneSettingName(value.setting), FormatSceneSetting(value, sdr)});
}

void AddPlace(std::vector<SceneEntry>& entries, const std::string& section, const ScenePlace& place)
{
    entries.push_back({section, "Name", place.name});
    entries.push_back({section, "Record", FormatGameRecord(place.record)});
    if (place.within.Known()) entries.push_back({section, "Within", FormatGameRecord(place.within)});
}

}  // namespace

SceneSectionsRead ReadSceneSections(const IniText& ini) { return SceneReader(ini).Read(); }

std::vector<SceneEntry> SceneEntries(const SceneSettings& scenes, bool sdr)
{
    std::vector<SceneEntry> entries;
    const std::string prefix{sdr ? "Sdr" : ""};
    AddValues(entries, prefix + "Night", scenes.night, sdr);
    AddValues(entries, prefix + "Interior", scenes.interior, sdr);
    for (std::size_t index = 0; index < scenes.places.size(); ++index)
    {
        const auto section = std::format("{}{}{}", prefix, kPlaceSection, index + 1);
        if (!sdr) AddPlace(entries, section, scenes.places[index]);
        AddValues(entries, section, scenes.places[index].values, sdr);
    }
    return entries;
}

}  // namespace fo4hdr
