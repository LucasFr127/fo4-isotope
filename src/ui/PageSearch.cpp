// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageSearch.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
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

// What a row can be found by: its label, text and unit, its group's title and its options.
[[nodiscard]] std::vector<std::string> RowTexts(
    const dmui::SettingGroup& group, const declarative::EvaluatedRow& row)
{
    if (const auto* const action = std::get_if<declarative::EvaluatedAction>(&row))
        return {action->label, action->action->description, group.label};
    const auto* const shown = std::get_if<declarative::EvaluatedSetting>(&row);
    if (shown == nullptr) return {};
    const auto& setting = *shown->setting;
    std::vector<std::string> texts{shown->label, dmui::ResolveSettingDescription(setting), group.label};
    if (const auto* const number = std::get_if<dmui::DoubleSettingControl>(&setting.control))
        texts.push_back(number->format);
    if (const auto* const choice = std::get_if<dmui::ChoiceSettingControl>(&setting.control))
        std::ranges::transform(choice->options, std::back_inserter(texts), dmui::ResolveChoiceOptionLabel);
    return texts;
}

// How many of the searched words a row has, if the page's own texts have the others.
[[nodiscard]] std::optional<std::size_t> TermsIn(
    const std::vector<std::string>& texts, const std::vector<SearchTerm>& terms)
{
    std::size_t count = 0;
    for (const auto& term : terms)
    {
        const auto has = [&term](std::string_view text) { return HasText(text, term.text); };
        if (std::ranges::any_of(texts, has)) ++count;
        else if (!term.onPage) return std::nullopt;
    }
    return count;
}

[[nodiscard]] bool Changed(const BuiltSettingsPage& built, const declarative::EvaluatedRow& row)
{
    const auto* const setting = std::get_if<declarative::EvaluatedSetting>(&row);
    return setting != nullptr && std::ranges::contains(built.changedRows, setting->setting->id);
}

// Whether the filter leaves a row of this group.
[[nodiscard]] bool Finds(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group, const declarative::EvaluatedRow& row)
{
    // Problems stay whatever is asked for.
    if (group.id == "status") return true;
    if (built.page.filter.modifiedOnly && !Changed(built, row)) return false;
    return built.searchTerms.empty() || TermsIn(RowTexts(group, row), built.searchTerms) == built.termsInRow;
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

[[nodiscard]] bool CountsAsSetting(const BuiltSettingsPage& built, const declarative::EvaluatedRow& row)
{
    const auto* const setting = std::get_if<declarative::EvaluatedSetting>(&row);
    return setting == nullptr || !std::ranges::contains(built.notes, setting->setting->id);
}

[[nodiscard]] std::size_t SettingCount(
    const BuiltSettingsPage& built, const std::vector<declarative::EvaluatedRow>& rows)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(rows, [&built](const auto& row) { return CountsAsSetting(built, row); }));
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

[[nodiscard]] std::vector<SearchTerm> Words(std::string_view search, std::span<const char* const> pageTexts)
{
    std::vector<SearchTerm> words;
    for (const auto part : std::views::split(search, ' '))
    {
        const std::string_view word{part};
        const auto has = [word](const char* text) { return text != nullptr && HasText(text, word); };
        if (std::ranges::any_of(word, LetterOrDigit))
            words.push_back({std::string{word}, std::ranges::any_of(pageTexts, has)});
    }
    return words;
}

// The most searched words that one setting of the page has.
[[nodiscard]] std::size_t MostTerms(const BuiltSettingsPage& built)
{
    std::size_t most = 0;
    for (const auto& group : built.page.groups)
        for (const auto& row : declarative::MatchingRows(group, {}))
            if (CountsAsSetting(built, row))
                most = std::max(most, TermsIn(RowTexts(group, row), built.searchTerms).value_or(0));
    return most;
}

// The search as it was typed where a row has it, or else its words, of which the rows with the most are the closest.
// Where no row has any and the page's own texts have all, nothing is left to search for on this page.
void ChooseTerms(BuiltSettingsPage& built, std::span<const char* const> pageTexts, const std::string& search)
{
    auto words = Words(search, pageTexts);
    built.searchTerms.clear();
    built.termsInRow = 1;
    if (words.empty()) return;
    built.searchTerms.push_back({search});
    if (MostTerms(built) != 0) return;
    built.searchTerms = std::move(words);
    built.termsInRow = MostTerms(built);
    if (built.termsInRow == 0 && std::ranges::all_of(built.searchTerms, &SearchTerm::onPage))
        built.searchTerms.clear();
}

}  // namespace

bool Filtering(const dmui::SettingFilter& filter) noexcept
{
    return filter.modifiedOnly || std::ranges::any_of(filter.search, LetterOrDigit);
}

bool Filtering(const BuiltSettingsPage& built) noexcept
{
    return built.page.filter.modifiedOnly || !built.searchTerms.empty();
}

void ApplyFilter(
    BuiltSettingsPage& built, std::span<const char* const> pageTexts, const dmui::SettingFilter& filter)
{
    ChooseTerms(built, pageTexts, filter.search);
    built.page.filter = filter;
    // A slider dragged through its default would otherwise vanish under the pointer.
    if (filter.modifiedOnly && !SliderHeld()) built.changedRows = ChangedRows(built);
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

std::size_t HeadingCount(const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    if (Filtering(built)) return SettingCount(built, FoundRows(built, group));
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

const char* FoundPagesText(const dmui::SettingFilter& filter, bool here, bool elsewhere) noexcept
{
    if (elsewhere) return here ? "Also on these pages:" : "Only on these pages:";
    if (here) return nullptr;
    return filter.search.empty() ? "No setting is modified." :
                                   "No setting matches. Only the selected tone mapper's settings are searched.";
}

std::optional<std::size_t> DrawFoundPages(
    dmui::Client& client, const char* text, std::span<const PageCount> pages)
{
    namespace ui = dmui::ui;
    std::optional<std::size_t> pressed;
    const ui::PanelScope panel{"found-pages"};
    if (!panel) return pressed;
    (void)dmui::DrawStyledText(client, text, {.tone = dmui::TextTone::kMuted, .wrapped = true});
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
