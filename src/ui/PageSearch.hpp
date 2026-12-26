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

[[nodiscard]] bool Filtering(const dmui::SettingFilter& filter) noexcept;
// Leaves of the page the rows that have the filter's text at the beginning of a word: in their own texts, a choice's
// options or their group's title. Where no row has it but the page's name or summary does, every row counts as found.
void ApplyFilter(BuiltSettingsPage& built, const dmui::PageDescriptor& page, const dmui::SettingFilter& filter);

// A group's table; null while it has none or the filter finds none of its cells.
[[nodiscard]] const GroupTable* ShownTable(const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The rows the host draws in a group: those it shows, without its table's cells.
[[nodiscard]] std::vector<dmui::setting_detail::EvaluatedRow> HostRows(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The settings a group shows, by the lines of its table and of the host.
[[nodiscard]] std::size_t ShownLineCount(const BuiltSettingsPage& built, const dmui::SettingGroup& group);
// The settings of the page that the filter finds, each cell of a table included.
[[nodiscard]] std::size_t FoundCount(const BuiltSettingsPage& built);

// The search box and Modified only, in this width of the header's line; false when the host refused one.
[[nodiscard]] bool DrawSearch(dmui::Client& client, dmui::SettingFilter& filter, float width);
// The line over the buttons to the other pages, which says whether this one and any other have what was asked for.
[[nodiscard]] const char* FoundPagesText(bool here, bool elsewhere) noexcept;
// A button for each page; the one that was pressed.
[[nodiscard]] std::optional<std::size_t> DrawFoundPages(
    dmui::Client& client, std::span<const PageCount> pages, bool here);

}  // namespace fo4hdr
