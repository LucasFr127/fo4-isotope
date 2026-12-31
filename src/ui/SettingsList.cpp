// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsList.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace fo4hdr {
namespace {

template <class Visit>
void ForEachSetting(const ListedPage& page, Visit&& visit)
{
    for (const auto& group : page.page->groups)
        for (const auto& row : group.settings)
            if (ShowsSetting(row)) visit(group, row);
}

// Putting the texts of a page together costs far more than this, and the menu asks in every frame.
[[nodiscard]] bool IsSame(
    const ListedSetting& listed, std::uint32_t build, const SettingGroup& group, const SettingRow& row)
{
    return listed.row == &row && listed.build == build && listed.section == group.label &&
        listed.changed == SettingChanged(row) &&
        (row.descriptionNow ? listed.help == row.descriptionNow() : listed.help == row.description);
}

void Add(std::string& words, std::string_view more)
{
    if (more.empty()) return;
    if (!words.empty()) words += ", ";
    words += more;
}

// The menu looks for exactly what is typed, and "Roll-off" is typed in three ways.
void AddWithoutHyphens(std::string& words, std::string name)
{
    if (!name.contains('-')) return;
    auto apart = name;
    std::ranges::replace(apart, '-', ' ');
    Add(words, apart);
    std::erase(name, '-');
    Add(words, name);
}

[[nodiscard]] std::string SearchWords(const SettingGroup& group, const SettingRow& row)
{
    std::string words;
    AddWithoutHyphens(words, row.label);
    Add(words, row.otherNames);
    Add(words, group.otherNames);
    if (const auto* const choice = std::get_if<ChoiceControl>(&row.control))
        for (const auto& option : choice->options) Add(words, option.label);
    if (group.id != "master") Add(words, group.label);
    // Typed in the search over the whole menu, this lists every change on every page.
    if (SettingChanged(row)) Add(words, "changed settings");
    return words;
}

}  // namespace

std::string ListedId(std::string_view page, std::string_view row)
{
    return std::string{page}.append("/").append(row);
}

bool SettingsList::Read(const ListedPage& page)
{
    auto& settings = pages_[page.id];
    std::size_t place = 0;
    bool same = true;
    ForEachSetting(page, [&](const SettingGroup& group, const SettingRow& row) {
        same = same && place < settings.size() && IsSame(settings[place], page.build, group, row);
        ++place;
    });
    if (same && place == settings.size()) return false;
    for (const auto& setting : settings) ids_.erase(setting.id);
    settings.clear();
    ForEachSetting(page, [&](const SettingGroup& group, const SettingRow& row) {
        settings.push_back({ListedId(page.id, row.id), group.label, RowDescription(row), SearchWords(group, row), &row,
            page.build, SettingChanged(row)});
        ids_.insert(settings.back().id);
    });
    return true;
}

bool SettingsList::Clear()
{
    pages_.clear();
    return !std::exchange(ids_, {}).empty();
}

}  // namespace fo4hdr
