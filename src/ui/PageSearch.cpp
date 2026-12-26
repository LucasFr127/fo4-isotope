// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageSearch.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <variant>

namespace fo4hdr {
namespace {

namespace declarative = dmui::setting_detail;

constexpr auto kModifiedOnly = "Modified only";

// Counts every byte of other alphabets, which the menu's texts leave out, so that a word in one finds nothing.
[[nodiscard]] bool LetterOrDigit(char character) noexcept
{
    const auto byte = static_cast<unsigned char>(character);
    return byte >= 0x80 || std::isalnum(byte) != 0;
}

[[nodiscard]] char Folded(char character) noexcept
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
}

// Whether the text goes on with the search, whatever stands between their letters and digits.
[[nodiscard]] bool GoesOnWith(std::string_view text, std::string_view search) noexcept
{
    const auto skip = [](std::string_view& rest) {
        rest.remove_prefix(static_cast<std::size_t>(std::ranges::find_if(rest, LetterOrDigit) - rest.begin()));
    };
    for (skip(search); !search.empty(); skip(search))
    {
        skip(text);
        if (text.empty() || Folded(text.front()) != Folded(search.front())) return false;
        text.remove_prefix(1);
        search.remove_prefix(1);
    }
    return true;
}

// Whether a word of the text begins what is searched for, so that "aces" finds no faces and "pipboy" the Pip-Boy.
[[nodiscard]] bool HasText(std::string_view text, std::string_view search) noexcept
{
    for (std::size_t at = 0; at < text.size(); ++at)
    {
        const bool begins = LetterOrDigit(text[at]) && (at == 0 || !LetterOrDigit(text[at - 1]));
        if (begins && GoesOnWith(text.substr(at), search)) return true;
    }
    return false;
}

[[nodiscard]] bool OffersOption(const dmui::SettingDescriptor& setting, std::string_view search)
{
    const auto* const choice = std::get_if<dmui::ChoiceSettingControl>(&setting.control);
    return choice != nullptr && std::ranges::any_of(choice->options, [search](const dmui::ChoiceSettingOption& option) {
        return HasText(dmui::ResolveChoiceOptionLabel(option), search);
    });
}

// Whether the filter leaves a row of this group. A table's cells have their row's name only in their id.
[[nodiscard]] bool Finds(const BuiltSettingsPage& built, const dmui::SettingGroup& group,
    const dmui::SettingDescriptor& setting, std::string_view label)
{
    const auto& filter = built.page.filter;
    if (filter.modifiedOnly && !std::ranges::contains(built.changedRows, setting.id)) return false;
    if (filter.search.empty()) return true;
    const std::array<std::string_view, 4> texts{setting.id, label, setting.description, group.label};
    return std::ranges::any_of(texts, [&](std::string_view text) { return HasText(text, filter.search); }) ||
        OffersOption(setting, filter.search);
}

[[nodiscard]] bool Finds(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group, const declarative::EvaluatedRow& row)
{
    const auto& filter = built.page.filter;
    // Problems stay whatever is asked for.
    if (!Filtering(filter) || group.id == "status") return true;
    if (const auto* const setting = std::get_if<declarative::EvaluatedSetting>(&row))
        return Finds(built, group, *setting->setting, setting->label);
    const auto* const action = std::get_if<declarative::EvaluatedAction>(&row);
    return action != nullptr && !filter.modifiedOnly &&
        (HasText(action->label, filter.search) || HasText(action->action->description, filter.search));
}

// A group's rows that the filter leaves, a table's cells among them.
[[nodiscard]] std::vector<declarative::EvaluatedRow> FoundRows(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    auto rows = declarative::MatchingRows(group, {});
    std::erase_if(rows, [&](const auto& row) { return !Finds(built, group, row); });
    return rows;
}

[[nodiscard]] std::vector<std::string> ChangedRows(const BuiltSettingsPage& built)
{
    std::vector<std::string> ids;
    for (const auto& group : built.page.groups)
        for (const auto& setting : group.settings)
            if (SettingChanged(setting)) ids.push_back(setting.id);
    return ids;
}

[[nodiscard]] std::size_t SettingCount(
    const BuiltSettingsPage& built, const std::vector<declarative::EvaluatedRow>& rows)
{
    return static_cast<std::size_t>(std::ranges::count_if(rows, [&built](const auto& row) {
        const auto* const setting = std::get_if<declarative::EvaluatedSetting>(&row);
        return setting == nullptr || !std::ranges::contains(built.notes, setting->setting->id);
    }));
}

// Whether a row is one of the group's first settings, which its table draws.
[[nodiscard]] bool TableCell(
    const GroupTable* table, const dmui::SettingGroup& group, const declarative::EvaluatedRow& row) noexcept
{
    const auto* const setting = std::get_if<declarative::EvaluatedSetting>(&row);
    return table != nullptr && setting != nullptr && setting->setting < group.settings.data() + table->cells;
}

[[nodiscard]] const GroupTable* TableOf(const BuiltSettingsPage& built, const dmui::SettingGroup& group) noexcept
{
    const auto found = std::ranges::find(built.tables, group.id, &GroupTable::group);
    return found == built.tables.end() ? nullptr : &*found;
}

}  // namespace

bool Filtering(const dmui::SettingFilter& filter) noexcept
{
    return filter.modifiedOnly || std::ranges::any_of(filter.search, LetterOrDigit);
}

void ApplyFilter(BuiltSettingsPage& built, const dmui::PageDescriptor& page, const dmui::SettingFilter& filter)
{
    auto& applied = built.page.filter;
    applied = filter;
    // A slider dragged through its default would otherwise vanish under the pointer.
    if (filter.modifiedOnly && !SliderHeld()) built.changedRows = ChangedRows(built);
    if (filter.search.empty() || FoundCount(built) != 0) return;
    const std::array<const char*, 2> texts{page.displayName, page.summary};
    const bool named = std::ranges::any_of(
        texts, [&](const char* text) { return text != nullptr && HasText(text, filter.search); });
    if (named) applied.search.clear();
}

const GroupTable* ShownTable(const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    const auto* const table = TableOf(built, group);
    const auto rows = FoundRows(built, group);
    const bool found = std::ranges::any_of(rows, [&](const auto& row) { return TableCell(table, group, row); });
    return found ? table : nullptr;
}

std::vector<declarative::EvaluatedRow> HostRows(const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    auto rows = FoundRows(built, group);
    const auto* const table = TableOf(built, group);
    std::erase_if(rows, [table, &group](const auto& row) { return TableCell(table, group, row); });
    return rows;
}

std::size_t ShownLineCount(const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    const auto* const table = ShownTable(built, group);
    return SettingCount(built, HostRows(built, group)) + (table != nullptr ? table->lines : 0U);
}

std::size_t FoundCount(const BuiltSettingsPage& built)
{
    std::size_t count = 0;
    for (const auto& group : built.page.groups)
        if (group.id != "status") count += SettingCount(built, FoundRows(built, group));
    return count;
}

bool DrawSearch(dmui::Client& client, dmui::SettingFilter& filter, float width)
{
    namespace ui = dmui::ui;
    const auto style = client.GetStyleMetrics();
    if (!style) return false;
    const auto modified = ui::GetFrameHeight() + style->itemInnerSpacing.x + ui::CalcTextSize(kModifiedOnly).x;
    const auto em = ui::GetFontSize();
    ui::SetNextItemWidth(std::clamp(width - modified - 2.0F * style->itemSpacing.x, 2.0F * em, 24.0F * em));
    if (!client.DrawSearchInput("##isotope.settings.search", "Search Isotope's settings...", filter.search))
        return false;
    ui::SameLine();
    (void)ui::Checkbox(kModifiedOnly, &filter.modifiedOnly);
    return true;
}

const char* FoundPagesText(bool here, bool elsewhere) noexcept
{
    if (elsewhere) return here ? "Also on these pages:" : "Only on these pages:";
    return here ? "On no other page." : "No setting matches.";
}

std::optional<std::size_t> DrawFoundPages(dmui::Client& client, std::span<const PageCount> pages, bool here)
{
    namespace ui = dmui::ui;
    std::optional<std::size_t> pressed;
    const ui::PanelScope panel{"found-pages"};
    if (!panel) return pressed;
    (void)dmui::DrawStyledText(
        client, FoundPagesText(here, !pages.empty()), {.tone = dmui::TextTone::kMuted, .wrapped = true});
    const auto style = client.GetStyleMetrics();
    const auto padding = style ? 2.0F * style->framePadding.x : 0.0F;
    for (std::size_t index = 0; index < pages.size(); ++index)
    {
        const auto label = std::format("{} ({})", pages[index].page, pages[index].count);
        if (index != 0) ui::SameLine();
        if (index != 0 && ui::GetContentRegionAvail().x < ui::CalcTextSize(label.c_str()).x + padding) ui::NewLine();
        if (ui::Button(label.c_str())) pressed = index;
    }
    return pressed;
}

}  // namespace fo4hdr
