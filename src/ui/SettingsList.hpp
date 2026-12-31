// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings that the menu's search finds: every row with a value that a page shows now.
#pragma once

#include "SettingsPages.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace fo4hdr {

struct ListedPage
{
    const char* id{};
    const SettingsPage* page{};
    // Counts how often the page was built, each time with new rows.
    std::uint32_t build{};
};

struct ListedSetting
{
    std::string id;
    std::string section;
    std::string help;
    // What else finds it. The menu looks for a search as it was typed, so the words of a name stand together.
    std::string words;
    const SettingRow* row{};
    std::uint32_t build{};
    bool changed{};
};

// A row's id among those of all pages.
[[nodiscard]] std::string ListedId(std::string_view page, std::string_view row);

class SettingsList
{
public:
    using Pages = std::map<std::string, std::vector<ListedSetting>, std::less<>>;

    // Reads a page again; true when something of it is different in the list. The page's rows must read their settings.
    [[nodiscard]] bool Read(const ListedPage& page);
    // True when there was something in the list.
    bool Clear();
    [[nodiscard]] const Pages& Settings() const noexcept { return pages_; }
    [[nodiscard]] bool Contains(const std::string& id) const { return ids_.contains(id); }

private:
    Pages pages_;
    std::unordered_set<std::string> ids_;
};

}  // namespace fo4hdr
