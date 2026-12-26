// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageSearch.hpp"
#include "SettingsPages.hpp"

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
// Every row of every page is compared with each word in each frame, so a text pasted by mistake must end early.
constexpr std::size_t kMaximumSearchBytes{64};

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

// Takes what stands before the next letter or digit off the text; false where that ends a clause.
[[nodiscard]] bool SkipGap(std::string_view& text) noexcept
{
    const auto gap = text.substr(0, static_cast<std::size_t>(std::ranges::find_if(text, LetterOrDigit) - text.begin()));
    text.remove_prefix(gap.size());
    return gap.find_first_of(",.;:") == std::string_view::npos || !gap.ends_with(' ');
}

// Whether the text goes on with the search in the same clause, whatever else stands between their letters and digits.
[[nodiscard]] bool GoesOnWith(std::string_view text, std::string_view search) noexcept
{
    for ((void)SkipGap(search); !search.empty(); (void)SkipGap(search))
    {
        if (!SkipGap(text) || text.empty()) return false;
        if (Folded(text.front()) != Folded(search.front())) return false;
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

void AppendOtherNames(std::vector<std::string>& texts, const BuiltSettingsPage& built, const std::string& group,
    const std::string& row)
{
    if (!built.searchesOtherNames) return;
    for (const auto& [id, names] : built.otherNames)
        if (id == row || id == group) texts.emplace_back(names);
}

// What a row can be found by: its label, text and unit, its group's title and its options, and what other programs
// call it.
[[nodiscard]] std::vector<std::string> RowTexts(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group, const declarative::EvaluatedRow& row)
{
    if (const auto* const action = std::get_if<declarative::EvaluatedAction>(&row))
        return {action->label, action->action->description, group.label};
    const auto* const shown = std::get_if<declarative::EvaluatedSetting>(&row);
    if (shown == nullptr) return {};
    const auto& setting = *shown->setting;
    std::vector<std::string> texts{shown->label, dmui::ResolveSettingDescription(setting), group.label};
    // The unit follows the number, as in "%+.2f EV".
    if (const auto* const number = std::get_if<dmui::DoubleSettingControl>(&setting.control))
        texts.push_back(number->format.substr(number->format.find('f') + 1));
    if (const auto* const choice = std::get_if<dmui::ChoiceSettingControl>(&setting.control))
        std::ranges::transform(choice->options, std::back_inserter(texts), dmui::ResolveChoiceOptionLabel);
    AppendOtherNames(texts, built, group.id, setting.id);
    return texts;
}

// How many of these a row has.
[[nodiscard]] std::size_t TermsIn(const std::vector<std::string>& texts, const std::vector<std::string>& terms)
{
    return static_cast<std::size_t>(std::ranges::count_if(terms, [&texts](std::string_view term) {
        return std::ranges::any_of(texts, [term](std::string_view text) { return HasText(text, term); });
    }));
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
    return built.searchTerms.empty() || TermsIn(RowTexts(built, group, row), built.searchTerms) == built.termsInRow;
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

[[nodiscard]] std::vector<std::string> Words(std::string_view search)
{
    std::vector<std::string> words;
    for (const auto part : std::views::split(search, ' '))
        if (std::ranges::any_of(part, LetterOrDigit)) words.emplace_back(std::string_view{part});
    return words;
}

// A page is meant by its full name and by two or more words of it. One word, as in "water", asks for its rows.
[[nodiscard]] bool Names(const char* page, const std::string& search, std::size_t words) noexcept
{
    return HasText(page, search) && (words > 1 || GoesOnWith(search, page));
}

// The most searched words that one setting of the page has.
[[nodiscard]] std::size_t MostTerms(const BuiltSettingsPage& built)
{
    std::size_t most = 0;
    for (const auto& group : built.page.groups)
        for (const auto& row : declarative::MatchingRows(group, {}))
            if (CountsAsSetting(built, row))
                most = std::max(most, TermsIn(RowTexts(built, group, row), built.searchTerms));
    return most;
}

// The search as it was typed where a row has it, or else those of its words that the page's own texts do not have. If
// they have all, the rows with the most words are the closest, and without any such row all of the page is meant.
void ChooseTerms(BuiltSettingsPage& built, const PageTexts& page, const std::string& search)
{
    auto words = Words(search);
    auto& terms = built.searchTerms;
    terms.clear();
    if (words.empty() || Names(page.name, search, words.size())) return;
    terms = {search};
    built.termsInRow = 1;
    if (MostTerms(built) != 0) return;
    terms = words;
    std::erase_if(terms, [&page](std::string_view word) {
        return HasText(page.name, word) || HasText(page.summary, word) || HasText(page.scenes, word);
    });
    built.termsInRow = terms.size();
    if (!terms.empty()) return;
    terms = std::move(words);
    built.termsInRow = MostTerms(built);
    if (built.termsInRow == 0) terms.clear();
}

// Whether the chosen words leave the page a row. Without any, nothing is asked for.
[[nodiscard]] bool FindsRow(const BuiltSettingsPage& built)
{
    return built.searchTerms.empty() || MostTerms(built) >= built.termsInRow;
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

void ApplyFilter(BuiltSettingsPage& built, const PageTexts& page, const dmui::SettingFilter& filter)
{
    built.searchesOtherNames = false;
    ChooseTerms(built, page, filter.search);
    // Other names only count where that finds nothing, or "color mixer" would add rows to a search for "color".
    if (!built.otherNames.empty() && !FindsRow(built))
    {
        built.searchesOtherNames = true;
        ChooseTerms(built, page, filter.search);
    }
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
        if (group.id != "status") count += HeadingCount(built, group);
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
    if (!client.DrawSearchInput(
            "##isotope.settings.search", "Search Isotope's settings...", filter.search, kMaximumSearchBytes))
        return false;
    ui::SameLine();
    (void)ui::Checkbox(kModifiedOnly, &filter.modifiedOnly);
    return true;
}

std::string FoundPagesText(const FoundPages& found)
{
    if (found.elsewhere) return found.here ? "Also on these pages:" : "Only on these pages:";
    if (found.here) return {};
    if (found.searched) return "No setting matches. Only the selected tone mapper's settings are searched.";
    return found.scene.empty() ? "No setting is modified." : std::format("{} changes no setting.", found.scene);
}

std::optional<std::size_t> DrawFoundPages(
    dmui::Client& client, const std::string& text, std::span<const PageCount> pages)
{
    namespace ui = dmui::ui;
    std::optional<std::size_t> pressed;
    const ui::PanelScope panel{"found-pages"};
    if (!panel) return pressed;
    (void)dmui::DrawStyledText(client, text.c_str(), {.tone = dmui::TextTone::kMuted, .wrapped = true});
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
