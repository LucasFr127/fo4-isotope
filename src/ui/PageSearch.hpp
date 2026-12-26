// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
// The search box and Modified only in the pages' header: what they leave of a page, and on which other pages they find
// something.
#pragma once

#include "SettingsPages.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace fo4hdr {

// Whether the search or Modified only asks for anything, and whether that leaves rows out of a page.
[[nodiscard]] bool Filtering(const dmui::SettingFilter& filter) noexcept;
[[nodiscard]] bool Filtering(const BuiltSettingsPage& built) noexcept;
// Leaves of the page the rows with the searched text at the beginning of a word: in what they show, a choice's options
// or their group's title. Where none has it as typed, its words may stand apart, and the page's own texts, some of them
// null, answer for those a row does not have, so that a page's name alone finds all of it. Modified only does not
// change which words count.
void ApplyFilter(
    BuiltSettingsPage& built, std::span<const char* const> pageTexts, const dmui::SettingFilter& filter);

// A group's table; null while it has none or the filter finds none of its cells.
[[nodiscard]] const GroupTable* ShownTable(const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The rows the host draws in a group: those it shows, without its table's cells.
[[nodiscard]] std::vector<dmui::setting_detail::EvaluatedRow> HostRows(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The number in a group's heading: its lines, a table's and the host's, or the settings that the filter finds, each cell
// of a table included, as the numbers beside the other pages count them.
[[nodiscard]] std::size_t HeadingCount(const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The settings of the page that the filter finds.
[[nodiscard]] std::size_t FoundCount(const BuiltSettingsPage& built);

// The search box and Modified only, in this width of the header's line; false when the host refused one.
[[nodiscard]] bool DrawSearch(dmui::Client& client, dmui::SettingFilter& filter, float width);
// The line over the buttons to the other pages, by whether this one and any other have what was asked for; null where
// this one alone does, which needs no word.
[[nodiscard]] const char* FoundPagesText(const dmui::SettingFilter& filter, bool here, bool elsewhere) noexcept;
// That line and a button for each page; the one that was pressed.
[[nodiscard]] std::optional<std::size_t> DrawFoundPages(
    dmui::Client& client, const char* text, std::span<const PageCount> pages);

}  // namespace fo4hdr
