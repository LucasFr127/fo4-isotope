// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageDrawing.hpp"

#include "DeclaredSettings.hpp"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

// What a section keeps from one frame to the next. Its texts and lines change only while no slider is held, so that
// nothing moves under the pointer.
struct SectionState
{
    std::uint32_t build{};
    std::uint32_t turn{};
    bool drawn{};
    bool open{};
    // How often Isotope opened it. The menu remembers a fold by the section's id, so each time takes a new one.
    std::uint32_t opened{};
    bool offersReset{};
    std::string detail;
};
std::unordered_map<std::string, SectionState> g_sections;

[[nodiscard]] SectionState& StateOf(const SettingGroup& group, const PageView& view)
{
    auto& state = g_sections[ListedId(view.id, group.id)];
    if (!std::exchange(state.drawn, true)) state.open = group.expanded;
    if (std::exchange(state.turn, view.turn) != view.turn) state.offersReset = false;
    const bool isNew = std::exchange(state.build, view.build) != view.build;
    const bool canOpen = isNew && !state.open;
    if (!canOpen || !HoldsChange(group)) return state;
    ++state.opened;
    state.open = true;
    return state;
}

[[nodiscard]] ui::Tone ToneOf(TextTone tone) noexcept
{
    constexpr std::array tones{ui::Tone::kInherit, ui::Tone::kMuted, ui::Tone::kInfo, ui::Tone::kSuccess,
        ui::Tone::kWarning, ui::Tone::kError};
    return tones[std::min<std::size_t>(static_cast<std::size_t>(tone), tones.size() - 1U)];
}

void DrawLine(const TextLine& line) { ui::Text(line.text, {.tone = ToneOf(line.tone), .wrap = true}); }

// Warnings and errors name their severity in words, so the meaning does not rest on color.
void DrawMessage(const RowNote& message)
{
    constexpr std::array prefixes{"", "Warning: ", "Error: "};
    constexpr std::array tones{TextTone::muted, TextTone::warning, TextTone::error};
    const auto severity = std::min<std::size_t>(static_cast<std::size_t>(message.severity), prefixes.size() - 1U);
    DrawLine({prefixes[severity] + message.text, tones[severity]});
}

// A button to the setting that decides, under the row or message that names it.
void DrawJump(const SettingLink& link, std::string_view under, const PageView& view)
{
    if (view.window || !view.declared.Contains(ListedId(link.page, link.row))) return;
    const ui::Field line{ListedId(view.id, under) + "-link", {.fullSpan = true}};
    if (line && ui::Button({.label = std::string{"Go to "} + link.name, .icon = "arrow-right",
                    .style = ui::ButtonStyle::kSubtle}))
        view.reveal(link);
}

// The row's note, as it was before the drag while a slider is held: one that came or went would move the rows under it.
[[nodiscard]] std::optional<RowNote> NoteOf(const SettingRow& row, const PageView& view)
{
    static std::unordered_map<std::string, std::optional<RowNote>> kept;
    auto& note = kept[ListedId(view.id, row.id)];
    if (!SliderHeld() || row.noteFollowsDrag) note = row.noteNow ? row.noteNow() : std::nullopt;
    const bool shown = note && !note->text.empty() && !(view.window && note->severity == StatusSeverity::info);
    return shown ? note : std::nullopt;
}

void DrawTextRow(const SettingRow& row, const std::string& id, const std::optional<RowNote>& note, bool window)
{
    const ui::Field field{id, {.label = row.label, .help = window ? std::string{} : RowDescription(row)}};
    if (!field) return;
    DrawLine(std::get<TextControl>(row.control).line());
    if (note) field.Feedback(SeverityOf(note->severity), note->text);
}

void DrawAction(const ActionRow& action, const PageView& view)
{
    if (!ActionShown(action)) return;
    const ui::Field field{ListedId(view.id, action.id), {.label = action.label, .help = action.description}};
    if (field && ui::Button({.label = action.button})) action.press();
}

// Settings on a line each, for as long as no other kind of row comes between them.
class SettingLines
{
public:
    void Draw(const SettingRow& row, const std::string& id, const std::optional<RowNote>& note)
    {
        static constexpr std::array columns{ui::Column{.cell = ui::Fill(2.0F)}, ui::Column{.cell = ui::Fill(3.0F)}};
        if (!table_) table_.emplace(id + "-lines", ui::TableOptions{.noHeader = true, .columns = columns});
        if (!*table_) return;
        table_->Next();
        {
            const ui::Disabled off{!RowEnabled(row)};
            ui::Text(row.label, {.wrap = true});
        }
        table_->Next();
        DrawDeclaredSetting(row, id, note, true);
    }
    void End() { table_.reset(); }

private:
    std::optional<ui::Table> table_;
};

// Neighboring rows whose notes name the same setting share one button, under the last of them.
class Jumps
{
public:
    explicit Jumps(const PageView& view) noexcept : view_(view) {}

    void Before(const SettingRow& row, const std::optional<RowNote>& note)
    {
        auto link = note ? note->link : std::nullopt;
        const bool same = link && link_ && link->row == link_->row;
        if (!same) Draw();
        link_ = std::move(link);
        row_ = row.id;
    }
    void Draw()
    {
        if (link_) DrawJump(*std::exchange(link_, std::nullopt), row_, view_);
    }

private:
    const PageView& view_;
    std::optional<SettingLink> link_;
    std::string_view row_;
};

void DrawRow(const SettingRow& row, const std::optional<RowNote>& note, const PageView& view, SettingLines& lines)
{
    const auto id = ListedId(view.id, row.id);
    const bool text = std::holds_alternative<TextControl>(row.control);
    const bool points = row.id == kBasecurvePointRow;
    if (text || points) lines.End();
    if (text) return DrawTextRow(row, id, note, view.window);
    // A row that came up during this frame is declared from the next one on.
    if (!view.declared.Contains(id)) return;
    if (points) DrawBasecurvePoints(row, id);
    else if (view.window) lines.Draw(row, id, note);
    else DrawDeclaredSetting(row, id, note);
}

void DrawRows(const SettingGroup& group, const PageView& view)
{
    SettingLines lines;
    Jumps jumps{view};
    for (const auto* const row : RowsUnderTable(group))
    {
        const auto note = NoteOf(*row, view);
        jumps.Before(*row, note);
        DrawRow(*row, note, view, lines);
    }
    lines.End();
    jumps.Draw();
    for (const auto& action : group.actionRows) DrawAction(action, view);
}

// The HSV color of a hue at full strength.
[[nodiscard]] std::uint32_t HueColor(double degrees) noexcept
{
    const auto channel = [sextant = degrees / 60.0](double offset) {
        const auto place = std::fmod(offset + sextant, 6.0);
        const auto share = 1.0 - std::clamp(std::min(place, 4.0 - place), 0.0, 1.0);
        return static_cast<std::uint32_t>(std::lround(255.0 * share));
    };
    return channel(5.0) << 24U | channel(3.0) << 16U | channel(1.0) << 8U | 0xFFU;
}

void DrawLineName(const SettingTable& table, std::size_t line)
{
    if (!table.hue) return ui::Text(table.lineNames[line]);
    constexpr std::string_view square{"\xE2\x96\xA0"};
    const std::array spans{ui::MakeSpan(0, square.size(), {.color = HueColor(table.hue(line))})};
    ui::Text(std::string{square} + " " + table.lineNames[line], {.spans = spans});
}

void DrawSettingTable(const SettingGroup& group, const PageView& view)
{
    const auto& table = *group.table;
    std::vector<ui::Column> columns{{.label = table.lineHeader, .cell = ui::Units(TableNameWidth(view))}};
    for (const auto& column : table.columns) columns.push_back({.label = column});
    const ui::Disabled off{table.enabled && !table.enabled()};
    ui::Table lines{group.id + "-table", {.columns = columns}};
    if (!lines) return;
    for (std::size_t cell = 0; cell < table.Cells(); ++cell)
    {
        lines.Next();
        if (cell % table.columns.size() == 0)
        {
            DrawLineName(table, cell / table.columns.size());
            lines.Next();
        }
        const auto& row = group.settings[cell];
        const auto id = ListedId(view.id, row.id);
        if (view.declared.Contains(id)) DrawDeclaredSetting(row, id, std::nullopt, true);
    }
}

void DrawTextTable(const SettingGroup& group)
{
    const auto& table = *group.textTable;
    if (const auto text = table.instead ? table.instead() : std::string{}; !text.empty())
        return DrawLine({text, TextTone::muted});
    std::vector<ui::Column> columns;
    for (const auto& column : table.columns) columns.push_back({.label = column});
    ui::Table lines{group.id + "-table", {.columns = columns}};
    if (!lines) return;
    for (const auto& line : table.lines())
        for (const auto& cell : line)
        {
            lines.Next();
            for (const auto& text : cell) DrawLine(text);
        }
}

void DrawGroup(const SettingGroup& group, const PageView& view)
{
    if (!group.note.empty()) DrawLine({group.note, TextTone::muted});
    if (group.id == kSplitToneGroup) DrawSplitToneWheels(group, view);
    if (group.id == kToneCurveGroup) DrawToneCurve(group, view);
    else if (group.table) DrawSettingTable(group, view);
    if (group.textTable) DrawTextTable(group);
    if (group.id == kBasecurveCurveGroup) DrawBasecurveGraph();
    DrawRows(group, view);
}

// What the heading says at its right end: a notice, the scene, what a closed section holds and what is changed in it.
[[nodiscard]] std::string HeadingDetail(std::span<const SettingGroup> groups, const PageView& view, bool open)
{
    const auto counts = CountSettings(groups);
    const auto& notice = groups.front().notice;
    std::string detail = notice ? notice() : std::string{};
    const auto add = [&detail](const std::string& part) { detail += (detail.empty() || part.empty() ? "" : ", ") + part; };
    add(view.scene);
    if (!open) add(counts.shown == 0 ? "closed" : SettingsText(counts.shown));
    if (counts.changed != 0) add(std::format("{} changed", counts.changed));
    return detail;
}

// A line under the settings that it restores, so that it never moves one in use. Once there, the line stays, because the
// next heading would come under the pointer after a press.
void DrawReset(std::span<const SettingGroup> groups, SectionState& state)
{
    if (!SliderHeld() && OffersCategoryReset(groups)) state.offersReset = true;
    if (!state.offersReset) return;
    const auto& first = groups.front();
    const bool changed = CategoryModified(groups);
    bool pressed = false;
    if (ui::Layout line{first.id + "-reset", {ui::Fill(), ui::Fit()}})
    {
        line.Next();
        line.Next();
        pressed = ui::Button({.label = "Reset " + first.label, .icon = "arrow-counter-clockwise",
            .tooltip = WithLineBreaks(SectionResetTooltip(changed)), .style = ui::ButtonStyle::kSubtle,
            .enabled = changed});
    }
    if (pressed) ResetCategory(groups);
}

template <class Content>
void DrawSection(std::span<const SettingGroup> groups, SectionState& state, const PageView& view, Content&& content)
{
    const auto& first = groups.front();
    if (!SliderHeld()) state.detail = HeadingDetail(groups, view, state.open);
    const auto id = state.opened == 0U ? first.id : std::format("{}-{}", first.id, state.opened);
    const ui::Section section{id, {.title = first.label, .icon = first.icon, .detail = state.detail,
        .collapsible = true, .collapsed = state.opened == 0U && !first.expanded}};
    state.open = static_cast<bool>(section);
    if (state.open) content();
}

// The section of a group that belongs to a panel.
void DrawSubsection(const SettingGroup& group, const PageView& view)
{
    if (LineCount(group) == 0U) return;
    const std::span own{&group, 1};
    auto& state = StateOf(group, view);
    DrawSection(own, state, view, [&] {
        DrawGroup(group, view);
        DrawReset(own, state);
    });
}

// A group's section and in it those of the groups that belong to it.
void DrawPanel(std::span<const SettingGroup> groups, const PageView& view)
{
    if (std::ranges::none_of(groups, [](const SettingGroup& group) { return LineCount(group) != 0U; })) return;
    auto& state = StateOf(groups.front(), view);
    DrawSection(groups, state, view, [&] {
        DrawGroup(groups.front(), view);
        for (const auto& group : groups.subspan(1)) DrawSubsection(group, view);
        DrawReset(groups, state);
    });
}

}  // namespace

void DrawPageMessages(const SettingsPage& page, const PageView& view)
{
    static std::vector<RowNote> shown;
    if (!SliderHeld())
    {
        shown.clear();
        for (const auto& message : PageMessages(page)) shown.push_back(fo4hdr::NoteOf(message));
    }
    if (shown.empty()) return;
    const ui::Section section{"status", {.title = "Status", .icon = "info", .collapsible = true}};
    if (!section) return;
    for (const auto& message : shown) DrawMessage(message);
    if (const auto link = page.messageLink ? page.messageLink() : std::nullopt) DrawJump(*link, "status", view);
}

void DrawPageSections(const SettingsPage& page, const PageView& view)
{
    const std::span groups{page.groups};
    for (std::size_t first = 0; first < groups.size();)
    {
        const auto count = PanelGroupCount(page, first);
        DrawPanel(groups.subspan(first, count), view);
        first += count;
    }
}

void DrawUnavailable(const StatusMessage& reason) { DrawMessage(fo4hdr::NoteOf(reason)); }

}  // namespace fo4hdr
