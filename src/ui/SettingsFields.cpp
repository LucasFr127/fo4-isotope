// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"
#include "SettingsStatus.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

SettingsFrame g_frame;

[[nodiscard]] bool HasText(const StatusMessage& message) noexcept
{
    return message.text != nullptr && message.text[0] != '\0';
}

[[nodiscard]] std::size_t SeverityIndex(StatusSeverity severity) noexcept
{
    return std::min<std::size_t>(static_cast<std::size_t>(severity), 2U);
}

// Like host field feedback, warnings and errors name their severity in words,
// so the meaning does not rest on color.
void DrawStatusMessage(const StatusMessage& message) noexcept
{
    constexpr std::array prefixes{"", "Warning: ", "Error: "};
    constexpr std::array tones{dmui::TextTone::kMuted, dmui::TextTone::kWarning,
        dmui::TextTone::kError};
    const auto severity = SeverityIndex(message.severity);
    std::array<char, 1024> text{};
    std::snprintf(text.data(), text.size(), "%s%s", prefixes[severity], message.text);
    (void)dmui::DrawStyledText(*g_frame.client, text.data(), {.tone = tones[severity], .wrapped = true});
}

// Info, then warnings, then errors; each severity lists the page's messages
// before the problems every page shares.
template <class Visit>
void ForEachMessage(const StatusList& messages, Visit&& visit)
{
    for (std::size_t severity = 0; severity < 3; ++severity)
    {
        for (const auto& list : {std::span<const StatusMessage>{messages},
                 std::span<const StatusMessage>{g_frame.problems}})
            for (const auto& message : list)
                if (HasText(message) && SeverityIndex(message.severity) == severity) visit(message);
    }
}

// A shown row with its own Reset, the rows a category's Reset restores.
[[nodiscard]] bool HasRowReset(const dmui::SettingDescriptor& setting)
{
    return (!setting.isVisible || setting.isVisible()) && setting.showReset &&
        dmui::ResolveSettingControlPresentation(setting.control).resetVisible &&
        setting.binding.get && setting.binding.set;
}

// As the host decides whether a row's Reset is enabled.
[[nodiscard]] bool RowModified(const dmui::SettingDescriptor& setting)
{
    return setting.isModified ? setting.isModified() :
                                !dmui::IsSettingDefault(setting, setting.binding.get());
}

// Shown or not, whether a row holds a setting that differs from its default.
[[nodiscard]] bool SettingChanged(const dmui::SettingDescriptor& row)
{
    return row.binding.get && row.binding.set && RowModified(row);
}

// A category's icon centered in its box, dimmed like a collapsed heading.
// shortcut: draws in the accent, the host's default icon color; follow the host's
// icon color setting once the API reports it.
void DrawCategoryIcon(char32_t glyph, dmui::ui::Vec2 origin, dmui::ui::Vec2 box, bool open) noexcept
{
    namespace ui = dmui::ui;
    namespace glyphs = DearModdingUI::PhosphorGlyph;
    if (glyph < glyphs::kFirstPrivateUse || glyph > glyphs::kLastPrivateUse) return;
    const auto text = IconText(glyph);
    const auto size = ui::CalcTextSize(text.data());
    const ui::Vec2 position{origin.x + (box.x - size.x) * 0.5F, origin.y + (box.y - size.y) * 0.5F};
    ui::WindowDrawList().AddText(position,
        ui::GetColorU32(&DMUI_ThemeColors::accent, open ? 1.0F : 0.7F), text.data());
}

[[nodiscard]] dmui::SettingDescriptor Describe(const FieldText& text)
{
    // applyTiming keeps its default: kImmediate only appends "Applies now.", which live edits don't need.
    dmui::SettingDescriptor setting;
    setting.id = text.id;
    setting.label = text.label;
    if (text.description != nullptr) setting.description = text.description;
    return setting;
}

}  // namespace

std::array<char, 4> IconText(char32_t glyph) noexcept
{
    return {static_cast<char>(0xE0 | (glyph >> 12)),
        static_cast<char>(0x80 | ((glyph >> 6) & 0x3F)), static_cast<char>(0x80 | (glyph & 0x3F)),
        '\0'};
}

SettingsFrame& CurrentSettingsFrame() noexcept { return g_frame; }

StatusList ColorSettingsMessages() noexcept { return {ColorSettingsStatus(*g_frame.view)}; }

std::optional<dmui::FieldFeedback> SceneLightFeedback()
{
    const auto& status = g_frame.view->sceneLightStatus;
    if (status.text == nullptr) return std::nullopt;
    return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
}

double DisplayPeakInUse() noexcept
{
    return PeakNitsInUse(*g_frame.draft, g_frame.view->display.usablePeakNits);
}

void RequestSettingsCommit() noexcept
{
    // Every edit publishes here, so lowering Peak Brightness takes the white levels along. On
    // Auto only the renderer lowers them: the settings stay for a brighter display.
    auto* draft = g_frame.draft;
    if (draft != nullptr && !draft->displayPeakAuto) LimitWhiteLevelsToPeak(*draft, draft->displayPeakNits);
    if (g_frame.commitRequested != nullptr) *g_frame.commitRequested = true;
}

float ResetButtonWidth() noexcept
{
    // Host rows size their Reset to the frame height.
    const auto height = dmui::ui::GetFrameHeight();
    return g_frame.client->SettingsActionButtonWidth(DMUI_SETTINGS_ACTION_RESET, "Reset", height)
        .value_or(height);
}

bool DrawResetButton(dmui::ui::Vec2 origin, bool enabled, const char* tooltip) noexcept
{
    return g_frame.client->DrawSettingsActionButton("##reset", origin,
        {ResetButtonWidth(), dmui::ui::GetFrameHeight()}, DMUI_SETTINGS_ACTION_RESET, "Reset",
        tooltip, enabled).value_or(false);
}

bool DrawIconButton(const IconButton& button, dmui::ui::Vec2 origin, dmui::ui::Vec2 size) noexcept
{
    namespace ui = dmui::ui;
    const dmui::DisabledScope off{!button.enabled};
    ui::SetCursorScreenPos(origin);
    ui::PushStyleColor(ui::Color::kButton, ui::Vec4{});
    ui::PushStyleColor(ui::Color::kBorder, ui::Vec4{});
    const auto pressed = ui::Button(button.id, size);
    ui::PopStyleColor(2);
    if (ui::IsItemHovered(ui::HoveredFlags::kForTooltip | ui::HoveredFlags::kAllowWhenDisabled))
        ui::SetTooltip("%s", button.tooltip);
    // Drawn over the button, whose own text would be cut at its padding.
    DrawCategoryIcon(button.glyph, origin, size, true);
    return pressed;
}

// The heading is drawn first, so its hover fill stays under the icon.
bool DrawCategoryHeading(const CategoryTitle& title, bool& expanded, std::size_t count) noexcept
{
    namespace ui = dmui::ui;
    auto& client = *g_frame.client;
    const auto style = client.GetStyleMetrics();
    if (!style) return false;
    const auto width = ResetButtonWidth();
    // No row padding keeps the heading at the panel's top; the outer padding
    // insets the icon as the host's settings table insets each row's Reset.
    ui::PushStyleVar(ui::StyleVar::kCellPadding, ui::Vec2{style->cellPadding.x, 0.0F});
    const auto open = ui::BeginTable("##heading", 3, ui::TableFlags::kPadOuterX);
    ui::PopStyleVar();
    if (!open) return true;
    ui::TableSetupColumn("##icon", ui::TableColumnFlags::kWidthFixed, width);
    ui::TableSetupColumn("##title", ui::TableColumnFlags::kWidthStretch);
    ui::TableSetupColumn("##balance", ui::TableColumnFlags::kWidthFixed, width);
    ui::TableNextRow();
    (void)ui::TableSetColumnIndex(1);
    const auto top = ui::GetCursorScreenPos().y;
    const auto drawn =
        client.DrawCollapsingSectionHeader(title.key, title.label, 0, expanded, count);
    const auto height = ui::GetCursorScreenPos().y - top - style->itemSpacing.y;
    (void)ui::TableSetColumnIndex(0);
    DrawCategoryIcon(title.glyph, {ui::GetCursorScreenPos().x, top}, {width, height}, expanded);
    ui::EndTable();
    return drawn;
}

std::array<char, 256> ResetTooltip(const char* part, bool enabled) noexcept
{
    const auto* const followed = g_frame.followed.c_str();
    std::array<char, 256> text{};
    if (g_frame.followed.empty())
        std::snprintf(text.data(), text.size(),
            enabled ? "Restores this %s's settings to their defaults." : "This %s already uses its defaults.", part);
    else
        std::snprintf(text.data(), text.size(),
            enabled ? "Sets this %s back to what %s uses." : "This %s already uses what %s uses.", part, followed);
    return text;
}

// The host's settings table puts each row's Reset at its right, inside the
// table's outer cell padding, and each row's label as far in at its left.
bool DrawCategoryReset(const char* key, bool enabled, std::string_view notice) noexcept
{
    namespace ui = dmui::ui;
    const auto style = g_frame.client->GetStyleMetrics();
    if (!style) return false;
    const auto start = ui::GetCursorScreenPos();
    const auto right = start.x + ui::GetContentRegionAvail().x - style->cellPadding.x;
    // Every Reset button's id is "##reset"; the key keeps those on one panel apart.
    ui::PushID(key);
    const auto pressed = DrawResetButton(
        {right - ResetButtonWidth(), start.y}, enabled, ResetTooltip("section", enabled).data());
    ui::PopID();
    if (!notice.empty())
    {
        // Centered on the button's line, as the host centers a row's label, and
        // cut short of the button in a narrow panel.
        const ui::ClipRectScope clip{ui::WindowDrawList(), start,
            {right - ResetButtonWidth() - style->itemSpacing.x, start.y + ui::GetFrameHeight()}};
        ui::SetCursorScreenPos({start.x + style->cellPadding.x, start.y + style->framePadding.y});
        (void)dmui::DrawStyledText(*g_frame.client, notice, {.tone = dmui::TextTone::kInfo});
    }
    // The button keeps the cursor where it was, so the line is taken here.
    ui::SetCursorScreenPos(start);
    ui::Dummy({0.0F, ui::GetFrameHeight()});
    return pressed;
}

bool HasCategoryReset(const dmui::SettingGroup& group)
{
    return HasCategoryReset(std::span{&group, 1});
}

bool CategoryModified(const dmui::SettingGroup& group)
{
    return std::ranges::any_of(group.settings, [](const dmui::SettingDescriptor& setting) {
        return HasRowReset(setting) && RowModified(setting);
    });
}

void ResetCategory(const dmui::SettingGroup& group)
{
    ResetCategory(std::span{&group, 1});
}

bool HasCategoryReset(std::span<const dmui::SettingGroup> groups)
{
    std::ptrdiff_t rows = 0;
    for (const auto& group : groups) rows += std::ranges::count_if(group.settings, HasRowReset);
    // A single row's own Reset does the same.
    return rows > 1;
}

bool CategoryModified(std::span<const dmui::SettingGroup> groups)
{
    return std::ranges::any_of(groups, [](const dmui::SettingGroup& group) { return CategoryModified(group); });
}

void ResetCategory(std::span<const dmui::SettingGroup> groups)
{
    // The rows shown at the press: resetting one can hide the rows after it, as
    // Method's reset hides the selected tone mapper's Look.
    std::vector<dmui::SettingDescriptor> rows;
    for (const auto& group : groups) std::ranges::copy_if(group.settings, std::back_inserter(rows), HasRowReset);
    for (auto& row : rows)
    {
        // The host's reset skips disabled rows; Reset all restores them too. It
        // decides from the stored value, which a row under an Auto switch shows
        // differently.
        row.isEnabled = {};
        row.binding.get = {};
        (void)dmui::ResetSettingToDefault(row);
    }
}

void PublishOnRelease(const dmui::SettingEditEvent& edit)
{
    if (edit.completed) RequestSettingsCommit();
}

void PublishWhileDragging(const dmui::SettingEditEvent& edit)
{
    if (edit.changed || edit.completed) RequestSettingsCommit();
}

SettingsPageBuilder::SettingsPageBuilder(BuiltSettingsPage& built,
    const HdrSettings& defaults, bool sdr) :
    built_(built), page_(built.page), reverts_(built.reverts), defaults_(defaults), sdr_(sdr)
{
    // The pages are short, so the header has no search or Modified only filter.
    page_.filterOptions = {.showSearch = false, .showModifiedOnly = false};
    // Edits apply live and save automatically, so the header needs no Apply.
    page_.actions.showReset = true;
    page_.actions.revert = [&reverts = reverts_] {
        for (const auto& revert : reverts) revert();
        RequestSettingsCommit();
    };
    page_.actionTooltips.reset = "Restores every setting on this page to its default.";
    page_.actionTooltips.revert = "Restores this page's values from when the menu opened.";
}

void SettingsPageBuilder::WithoutPageActions() noexcept
{
    page_.actions = {};
    page_.actionTooltips = {};
}

void SettingsPageBuilder::AlsoOnReset(std::function<void()> reset)
{
    page_.actions.reset = [&page = page_, reset = std::move(reset)] {
        page.ResetToDefaults();
        reset();
        RequestSettingsCommit();
    };
}

void SettingsPageBuilder::ResetOnly(std::string tooltip, std::function<void()> reset,
    std::function<bool()> enabled)
{
    page_.actions.reset = [reset = std::move(reset)] {
        reset();
        RequestSettingsCommit();
    };
    page_.actionTooltips.reset = std::move(tooltip);
    built_.resetEnabled = std::move(enabled);
}

void SettingsPageBuilder::Table(std::size_t lines, std::function<void()> draw)
{
    const auto& group = CurrentGroup();
    built_.tables.push_back({group.id, group.settings.size(), lines, std::move(draw)});
}

void SettingsPageBuilder::BeforeEachDraw(std::function<void(dmui::SettingsPage&)> prepare)
{
    page_.prepareView = std::move(prepare);
}

void SettingsPageBuilder::Notice(std::function<std::string()> text)
{
    built_.notices.push_back({CurrentGroup().id, std::move(text)});
}

std::string GroupNoticeText(const BuiltSettingsPage& built, std::string_view group)
{
    const auto found = std::ranges::find(built.notices, group, &GroupNotice::group);
    return found == built.notices.end() ? std::string{} : found->text();
}

const GroupTable* FindGroupTable(const BuiltSettingsPage& built, std::string_view group)
{
    const auto found = std::ranges::find(built.tables, group, &GroupTable::group);
    return found == built.tables.end() ? nullptr : &*found;
}

std::vector<dmui::setting_detail::EvaluatedRow> HostRows(
    const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    auto rows = dmui::setting_detail::MatchingRows(group, built.page.filter);
    if (const auto* table = FindGroupTable(built, group.id))
        std::erase_if(rows, [afterCells = group.settings.data() + table->cells](const auto& row) {
            const auto* setting = std::get_if<dmui::setting_detail::EvaluatedSetting>(&row);
            return setting != nullptr && setting->setting < afterCells;
        });
    return rows;
}

std::size_t ShownLineCount(const BuiltSettingsPage& built, const dmui::SettingGroup& group)
{
    const auto* table = FindGroupTable(built, group.id);
    const auto notes = std::ranges::count_if(group.settings, [&built](const dmui::SettingDescriptor& row) {
        return std::ranges::contains(built.notes, row.id);
    });
    return dmui::setting_detail::MatchingContentCount(HostRows(built, group)) -
        static_cast<std::size_t>(notes) + (table != nullptr ? table->lines : 0U);
}

void OpenChangedGroups(BuiltSettingsPage& built)
{
    for (auto& group : built.page.groups)
        group.expanded = group.expanded || std::ranges::any_of(group.settings, SettingChanged);
}

HdrSettings WithPageCopied(const BuiltSettingsPage& built, HdrSettings to, HdrSettings from)
{
    for (const auto& row : built.sceneRows) row.copy(to, from);
    return to;
}

bool ResetAllEnabled(const BuiltSettingsPage& built)
{
    if (built.resetEnabled) return built.resetEnabled();
    // The host's own Reset all passes over disabled rows, and a page with a reset of its own does not.
    const bool everyRow = static_cast<bool>(built.page.actions.reset);
    return std::ranges::any_of(built.page.groups, [everyRow](const dmui::SettingGroup& group) {
        return std::ranges::any_of(group.settings, [everyRow](const dmui::SettingDescriptor& row) {
            return SettingChanged(row) && (everyRow || !row.isEnabled || row.isEnabled());
        });
    });
}

std::size_t PanelGroupCount(const BuiltSettingsPage& built, std::size_t first)
{
    const auto& groups = built.page.groups;
    const auto joined = [&built](const dmui::SettingGroup& group) {
        return std::ranges::find(built.joinedGroups, group.id) != built.joinedGroups.end();
    };
    auto end = first + 1;
    while (end < groups.size() && joined(groups[end])) ++end;
    return end - first;
}

void SettingsPageBuilder::Group(const char* id, const char* label, const char* icon, bool expanded)
{
    dmui::SettingGroup group{.id = id, .label = label, .expanded = expanded};
    // The host's glyph for the icon name, drawn at the heading's left.
    if (g_frame.client != nullptr)
        group.glyph = g_frame.client->ResolveIconGlyph(label, icon).value_or(0);
    page_.groups.push_back(std::move(group));
}

void SettingsPageBuilder::Subsection(const char* id, const char* label, bool expanded)
{
    Group(id, label, "dot-outline", expanded);
    built_.joinedGroups.push_back(id);
}

void SettingsPageBuilder::Status(std::function<StatusList()> messages)
{
    Group("status", "Status", "info");
    Messages(std::move(messages));
}

dmui::SettingGroup& SettingsPageBuilder::CurrentGroup()
{
    if (page_.groups.empty()) Group("settings", "Settings", "sliders");
    return page_.groups.back();
}

dmui::SettingDescriptor& SettingsPageBuilder::Add(dmui::SettingDescriptor setting)
{
    auto& settings = CurrentGroup().settings;
    settings.push_back(std::move(setting));
    return settings.back();
}

dmui::SettingDescriptor& SettingsPageBuilder::Number(const FieldText& text,
    const SliderRange& range, SettingField<double> field)
{
    const auto scale = range.displayScale;
    const auto defaultValue = field(defaults_);
    auto setting = Describe(text);
    std::optional<dmui::NumericQuantization<double>> quantization;
    if (range.step > 0.0) quantization = dmui::NumericQuantization<double>{range.step * scale, 0.0};
    setting.control = dmui::DoubleSettingControl{
        .range = dmui::NumericSettingRange<double>{range.minimum * scale, range.maximum * scale},
        .quantization = quantization, .format = range.format};
    setting.defaultValue = defaultValue * scale;
    setting.binding = dmui::BindSetting(
        [field, scale] { return field(*g_frame.draft) * scale; },
        [field, scale, defaultValue](double shown) {
            auto& value = field(*g_frame.draft);
            // A scaled Reset lands on the stored default exactly, not a rounding of it.
            value = shown == defaultValue * scale ? defaultValue : shown / scale;
            return value * scale;
        });
    setting.isModified = [field, defaultValue] { return field(*g_frame.draft) != defaultValue; };
    setting.isDirty = [field] { return field(*g_frame.draft) != field(*g_frame.session); };
    setting.onEdit = range.publish == Publish::whileDragging ? PublishWhileDragging : PublishOnRelease;
    reverts_.push_back([field] { field(*g_frame.draft) = field(*g_frame.session); });
    built_.sceneRows.push_back({text.id, [field, scale, format = range.format](HdrSettings& settings) {
        std::array<char, 32> value{};
        std::snprintf(value.data(), value.size(), format, field(settings) * scale);
        return std::string("uses ").append(value.data());
    }, range.publish == Publish::whileDragging,
        [field](HdrSettings& to, HdrSettings& from) { field(to) = field(from); },
        [field, minimum = range.minimum, maximum = range.maximum](HdrSettings& settings) {
            field(settings) = std::clamp(field(settings), minimum, maximum);
        }});
    return Add(std::move(setting));
}

dmui::SettingDescriptor& SettingsPageBuilder::Toggle(const FieldText& text, SettingField<bool> field)
{
    const auto defaultValue = field(defaults_);
    auto setting = Describe(text);
    setting.control = dmui::CheckboxSettingControl{};
    setting.defaultValue = defaultValue;
    setting.binding = dmui::BindSetting(
        [field] { return field(*g_frame.draft); },
        [field](bool value) { return field(*g_frame.draft) = value; });
    setting.isModified = [field, defaultValue] { return field(*g_frame.draft) != defaultValue; };
    setting.isDirty = [field] { return field(*g_frame.draft) != field(*g_frame.session); };
    setting.onEdit = PublishOnRelease;
    reverts_.push_back([field] { field(*g_frame.draft) = field(*g_frame.session); });
    built_.sceneRows.push_back({text.id, [field](HdrSettings& settings) {
        return std::string(field(settings) ? "has this on" : "has this off");
    }, false, [field](HdrSettings& to, HdrSettings& from) { field(to) = field(from); }});
    return Add(std::move(setting));
}

dmui::SettingDescriptor& SettingsPageBuilder::Custom(dmui::SettingDescriptor setting,
    std::function<void()> revert)
{
    if (revert) reverts_.push_back(std::move(revert));
    return Add(std::move(setting));
}

dmui::SettingDescriptor& SettingsPageBuilder::Value(const FieldText& text, std::function<void()> draw)
{
    auto setting = Describe(text);
    setting.control = dmui::ReadOnlySettingControl{std::move(draw)};
    setting.showReset = false;
    return Add(std::move(setting));
}

void SettingsPageBuilder::Note(const char* id, const char* text)
{
    auto& note = Value({id, ""}, [text] {
        (void)dmui::DrawStyledText(*g_frame.client, text, {.tone = dmui::TextTone::kMuted, .wrapped = true});
    });
    note.presentation = {dmui::RowPresentation::LabelMode::kHidden,
        dmui::RowPresentation::Layout::kFullSpan};
    built_.notes.emplace_back(id);
}

void SettingsPageBuilder::Messages(std::function<StatusList()> messages)
{
    const auto list = [messages = std::move(messages)] {
        return messages ? messages() : StatusList{};
    };
    auto& row = Value({"status-messages", ""}, [list] {
        ForEachMessage(list(), DrawStatusMessage);
    });
    row.presentation = {dmui::RowPresentation::LabelMode::kHidden,
        dmui::RowPresentation::Layout::kFullSpan};
    row.isVisible = [list] {
        auto any = false;
        ForEachMessage(list(), [&any](const StatusMessage&) { any = true; });
        return any;
    };
}

dmui::SettingsActionRow& SettingsPageBuilder::Action(const FieldText& text, const char* button,
    std::function<void()> activate, std::function<bool()> visible)
{
    return CurrentGroup().actionRows.emplace_back(dmui::SettingsActionRow{.id = text.id,
        .label = text.label, .buttonLabel = button,
        .description = text.description ? text.description : "",
        .activate = std::move(activate), .isVisible = std::move(visible)});
}

}  // namespace fo4hdr
