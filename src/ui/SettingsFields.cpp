// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsPages.hpp"
#include "SettingsStatus.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <format>
#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

SettingsFrame g_frame;
bool g_sliderHeld{};

[[nodiscard]] bool HasText(const StatusMessage& message) noexcept
{
    return message.text != nullptr && message.text[0] != '\0';
}

// A shown row with its own Reset, the rows a category's Reset restores.
[[nodiscard]] bool HasRowReset(const SettingRow& row)
{
    return RowShown(row) && row.hasReset && row.binding.set;
}

// Whichever row stores the value.
[[nodiscard]] bool DiffersFromDefault(const SettingRow& row)
{
    return row.isChanged ? row.isChanged() : row.binding.get() != row.defaultValue;
}

// Of a choice the menu knows the place of the option, which is the same for all keys that are none.
[[nodiscard]] bool LookAlike(const SettingRow& row, const SettingValue& one, const SettingValue& other)
{
    const auto* const choice = std::get_if<ChoiceControl>(&row.control);
    if (choice == nullptr) return one == other;
    return OptionIndex(*choice, std::get<std::string>(one)) == OptionIndex(*choice, std::get<std::string>(other));
}

[[nodiscard]] SettingValue AnotherValue(const SettingRow& row, const SettingValue& value)
{
    if (const auto* const slider = std::get_if<SliderControl>(&row.control))
        return std::get<double>(value) > slider->minimum ? slider->minimum : slider->maximum;
    if (const auto* const choice = std::get_if<ChoiceControl>(&row.control))
        return OptionIndex(*choice, std::get<std::string>(value)) < 0 ? choice->options.front().key : std::string{};
    return !std::get<bool>(value);
}

// Without the later bytes of a letter outside ASCII.
[[nodiscard]] std::size_t LetterCount(std::string_view text) noexcept
{
    return static_cast<std::size_t>(std::ranges::count_if(
        text, [](char byte) { return (static_cast<unsigned char>(byte) & 0xC0U) != 0x80U; }));
}

template <class Test>
[[nodiscard]] bool AnyRow(const SettingsPage& page, Test&& test)
{
    return std::ranges::any_of(
        page.groups, [&test](const SettingGroup& group) { return std::ranges::any_of(group.settings, test); });
}

[[nodiscard]] SettingRow Describe(const FieldText& text)
{
    SettingRow row;
    row.id = text.id;
    row.label = text.label;
    if (text.description != nullptr) row.description = text.description;
    return row;
}

// Every edit publishes here, so lowering Peak Brightness takes the white levels along. On
// Auto only the renderer lowers them: the settings stay for a brighter display.
void RequestCommit(HdrSettings* draft, bool* requested) noexcept
{
    if (draft != nullptr && !draft->displayPeakAuto) LimitWhiteLevelsToPeak(*draft, draft->displayPeakNits);
    if (requested != nullptr) *requested = true;
}

}  // namespace

std::array<char, 4> IconText(char32_t glyph) noexcept
{
    return {static_cast<char>(0xE0 | (glyph >> 12)),
        static_cast<char>(0x80 | ((glyph >> 6) & 0x3F)), static_cast<char>(0x80 | (glyph & 0x3F)),
        '\0'};
}

std::string WithLineBreaks(std::string_view text)
{
    constexpr std::size_t kLetters{60};
    std::string broken{text};
    std::size_t line = 0;
    for (std::size_t start = 0; start < broken.size();)
    {
        const auto end = std::min(broken.find_first_of(" \n", start), broken.size());
        const auto word = LetterCount(std::string_view{broken}.substr(start, end - start));
        const auto longer = line == 0 ? word : line + 1 + word;
        const bool fits = line == 0 || longer <= kLetters;
        if (!fits) broken[start - 1] = '\n';
        line = fits ? longer : word;
        if (end < broken.size() && broken[end] == '\n') line = 0;
        start = end + 1;
    }
    return broken;
}

SettingsFrame& CurrentSettingsFrame() noexcept { return g_frame; }

RowNote NoteOf(const StatusMessage& status) { return {status.severity, status.text}; }

RowNote InfoNote(std::string text, std::optional<SettingLink> link)
{
    return {StatusSeverity::info, std::move(text), link};
}

StatusList ColorSettingsMessages() noexcept { return {ColorSettingsStatus(*g_frame.view)}; }

double DisplayPeakInUse() noexcept
{
    return PeakNitsInUse(*g_frame.draft, g_frame.view->display.usablePeakNits);
}

void RequestSettingsCommit() noexcept { RequestCommit(g_frame.draft, g_frame.commitRequested); }

std::vector<StatusMessage> PageMessages(const SettingsPage& page)
{
    const auto own = page.messages ? page.messages() : StatusList{};
    std::vector<StatusMessage> messages;
    std::ranges::copy_if(own, std::back_inserter(messages), HasText);
    std::ranges::copy_if(g_frame.problems, std::back_inserter(messages), HasText);
    std::ranges::stable_sort(messages, {}, &StatusMessage::severity);
    return messages;
}

std::string SectionResetTooltip(bool enabled)
{
    const auto& compared = g_frame.compared;
    if (!compared.followed)
        return enabled ? "Restores this section's settings to their defaults." : "This section already uses its defaults.";
    return enabled ? std::format("Restores this section to what {} uses.", compared.name) :
                     std::format("This section already uses what {} uses.", compared.name);
}

std::string ResetAllTooltip(const SettingsPage& page)
{
    const auto& compared = g_frame.compared;
    const bool enabled = ResetAllEnabled(page);
    if (!compared.followed) return enabled ? page.resetTooltip : page.resetDoneTooltip;
    return enabled ? std::format("Restores everything on this page to what {} uses.", compared.name) :
                     std::format("This page already uses what {} uses.", compared.name);
}

SettingGroup* FindGroup(SettingsPage& page, std::string_view id) noexcept
{
    const auto found = std::ranges::find(page.groups, id, &SettingGroup::id);
    return found == page.groups.end() ? nullptr : &*found;
}

bool RowShown(const SettingRow& row) { return !row.isVisible || row.isVisible(); }

bool ShowsSetting(const SettingRow& row)
{
    return !std::holds_alternative<TextControl>(row.control) && RowShown(row);
}

bool RowEnabled(const SettingRow& row) { return !row.isEnabled || row.isEnabled(); }

bool ActionShown(const ActionRow& action) { return !action.isVisible || action.isVisible(); }

std::string RowDescription(const SettingRow& row)
{
    return row.descriptionNow ? row.descriptionNow() : row.description;
}

SettingValue AllowedValue(const SettingRow& row, const SettingValue& value)
{
    const auto* const slider = std::get_if<SliderControl>(&row.control);
    if (slider == nullptr) return value;
    const double asked = std::get<double>(value);
    if (!std::isfinite(asked)) return row.defaultValue;
    const double stepped = slider->step > 0.0 ? slider->step * std::round(asked / slider->step) : asked;
    return std::clamp(stepped, slider->minimum, slider->maximum);
}

std::int32_t OptionIndex(const ChoiceControl& control, const std::string& key) noexcept
{
    const auto found = std::ranges::find(control.options, key, &ChoiceOption::key);
    return found == control.options.end() ? -1 : static_cast<std::int32_t>(found - control.options.begin());
}

SettingValue DefaultToCompare(const SettingRow& row, const SettingValue& shown, bool held)
{
    const bool changed = row.hasReset && (held || DiffersFromDefault(row));
    if (!changed) return shown;
    return LookAlike(row, shown, row.defaultValue) ? AnotherValue(row, shown) : row.defaultValue;
}

std::vector<const SettingRow*> RowsUnderTable(const SettingGroup& group)
{
    std::vector<const SettingRow*> rows;
    for (const auto& row : std::span{group.settings}.subspan(group.table ? group.table->Cells() : 0U))
        if (RowShown(row)) rows.push_back(&row);
    return rows;
}

std::size_t LineCount(const SettingGroup& group)
{
    const auto actions = std::ranges::count_if(group.actionRows, ActionShown);
    return RowsUnderTable(group).size() + static_cast<std::size_t>(actions) +
        (group.table ? group.table->lineNames.size() : 0U) + (group.textTable ? 1U : 0U);
}

bool CategoryModified(const SettingGroup& group)
{
    return std::ranges::any_of(
        group.settings, [](const SettingRow& row) { return HasRowReset(row) && DiffersFromDefault(row); });
}

void ResetCategory(const SettingGroup& group) { ResetCategory(std::span{&group, 1}); }

bool CategoryModified(std::span<const SettingGroup> groups)
{
    return std::ranges::any_of(groups, [](const SettingGroup& group) { return CategoryModified(group); });
}

void ResetCategory(std::span<const SettingGroup> groups)
{
    // The rows shown at the press: resetting one can hide the rows after it, as
    // Method's reset hides the selected tone mapper's Look.
    std::vector<const SettingRow*> rows;
    for (const auto& group : groups)
        for (const auto& row : group.settings)
            if (HasRowReset(row)) rows.push_back(&row);
    for (const auto* const row : rows) ResetStoredValue(*row);
}

bool OffersCategoryReset(std::span<const SettingGroup> groups)
{
    const auto counts = CountSettings(groups);
    if (counts.changed < 2U && !counts.greyedChange) return false;
    return std::ranges::none_of(groups.subspan(1), [&counts](const SettingGroup& subsection) {
        return CountSettings(std::span{&subsection, 1}).changed == counts.changed;
    });
}

void ResetStoredValue(const SettingRow& row)
{
    if (!row.binding.set || !DiffersFromDefault(row)) return;
    auto stored = row.binding.set(AllowedValue(row, row.defaultValue));
    if (row.afterEdit) row.afterEdit({std::move(stored), true, true});
}

void PublishOnRelease(const SettingEdit& edit)
{
    g_sliderHeld = !edit.completed;
    if (edit.completed) RequestSettingsCommit();
}

void PublishWhileDragging(const SettingEdit& edit)
{
    g_sliderHeld = !edit.completed;
    if (edit.changed || edit.completed) RequestSettingsCommit();
}

bool SliderHeld() noexcept { return g_sliderHeld; }

void DropSlider(HdrSettings& draft, bool& commitRequested) noexcept
{
    if (std::exchange(g_sliderHeld, false)) RequestCommit(&draft, &commitRequested);
}

bool SettingChanged(const SettingRow& row) { return row.binding.set && row.revert && DiffersFromDefault(row); }

SettingCounts CountSettings(std::span<const SettingGroup> groups)
{
    SettingCounts counts;
    const auto count = [&counts](const SettingRow& row) {
        ++counts.shown;
        if (!row.hasReset || !SettingChanged(row)) return;
        ++counts.changed;
        if (!RowEnabled(row)) counts.greyedChange = true;
    };
    for (const auto& group : groups) std::ranges::for_each(group.settings | std::views::filter(ShowsSetting), count);
    return counts;
}

bool HoldsChange(const SettingGroup& group) { return std::ranges::any_of(group.settings, SettingChanged); }

HdrSettings WithPageCopied(const SettingsPage& page, HdrSettings to, HdrSettings from)
{
    for (const auto& group : page.groups)
        for (const auto& row : group.settings)
            if (row.scene) row.scene->copy(to, from);
    return to;
}

bool ResetAllEnabled(const SettingsPage& page)
{
    return page.resetEnabled ? page.resetEnabled() : AnyRow(page, SettingChanged);
}

void ResetAll(const SettingsPage& page)
{
    if (page.resetOnly) page.resetOnly();
    else
        for (const auto& group : page.groups)
            for (const auto& row : group.settings) ResetStoredValue(row);
    RequestSettingsCommit();
}

bool RevertEnabled(const SettingsPage& page)
{
    return AnyRow(page, [](const SettingRow& row) { return row.changedInVisit && row.changedInVisit(); });
}

void Revert(const SettingsPage& page)
{
    for (const auto& group : page.groups)
        for (const auto& row : group.settings)
            if (row.revert) row.revert();
    RequestSettingsCommit();
}

std::size_t PanelGroupCount(const SettingsPage& page, std::size_t first)
{
    auto end = first + 1;
    while (end < page.groups.size() && page.groups[end].joined) ++end;
    return end - first;
}

SettingsPageBuilder::SettingsPageBuilder(SettingsPage& page, const HdrSettings& defaults, bool sdr) :
    page_(page), defaults_(defaults), sdr_(sdr)
{
    page_.hasActions = true;
    page_.resetTooltip = "Restores every setting on this page to its default.";
    page_.resetDoneTooltip = "This page already uses its defaults.";
}

void SettingsPageBuilder::WithoutPageActions() noexcept { page_.hasActions = false; }

void SettingsPageBuilder::ResetOnly(std::string tooltip, std::string doneTooltip, std::function<void()> reset,
    std::function<bool()> enabled)
{
    page_.resetOnly = std::move(reset);
    page_.resetTooltip = std::move(tooltip);
    page_.resetDoneTooltip = std::move(doneTooltip);
    page_.resetEnabled = std::move(enabled);
}

void SettingsPageBuilder::Table(SettingTable table)
{
    auto& group = CurrentGroup();
    if (table.enabled)
        for (auto& cell : group.settings) cell.isEnabled = table.enabled;
    group.table = std::move(table);
}

void SettingsPageBuilder::Table(TextTable table) { CurrentGroup().textTable = std::move(table); }

void SettingsPageBuilder::BeforeEachDraw(std::function<void(SettingsPage&)> prepare)
{
    page_.prepare = std::move(prepare);
}

void SettingsPageBuilder::Notice(std::function<std::string()> text) { CurrentGroup().notice = std::move(text); }

void SettingsPageBuilder::AlsoCalled(const char* row, const char* names)
{
    auto& rows = CurrentGroup().settings;
    const auto found = std::ranges::find(rows, std::string_view{row}, &SettingRow::id);
    if (found != rows.end()) found->otherNames = names;
}

void SettingsPageBuilder::GroupAlsoCalled(const char* names) { CurrentGroup().otherNames = names; }

void SettingsPageBuilder::Group(const char* id, const char* label, const char* icon, bool expanded)
{
    page_.groups.push_back({.id = id, .label = label, .icon = icon, .expanded = expanded});
}

void SettingsPageBuilder::Subsection(const char* id, const char* label, bool expanded)
{
    Group(id, label, "dot-outline", expanded);
    page_.groups.back().joined = true;
}

void SettingsPageBuilder::Status(std::function<StatusList()> messages) { page_.messages = std::move(messages); }

void SettingsPageBuilder::StatusLink(std::function<std::optional<SettingLink>()> link)
{
    page_.messageLink = std::move(link);
}

SettingGroup& SettingsPageBuilder::CurrentGroup()
{
    if (page_.groups.empty()) Group("settings", "Settings", "sliders");
    return page_.groups.back();
}

SettingRow& SettingsPageBuilder::Add(SettingRow setting)
{
    return CurrentGroup().settings.emplace_back(std::move(setting));
}

SettingRow& SettingsPageBuilder::Number(const FieldText& text,
    const SliderRange& range, SettingField<double> field)
{
    const auto scale = range.displayScale;
    const auto defaultValue = field(defaults_);
    auto setting = Describe(text);
    setting.control = SliderControl{.minimum = range.minimum * scale, .maximum = range.maximum * scale,
        .format = range.format, .step = range.step * scale, .logarithmic = range.logarithmic};
    setting.defaultValue = defaultValue * scale;
    setting.binding = BindSetting(
        [field, scale] { return field(*g_frame.draft) * scale; },
        [field, scale, defaultValue](double shown) {
            auto& value = field(*g_frame.draft);
            // A scaled Reset lands on the stored default exactly, not a rounding of it.
            value = shown == defaultValue * scale ? defaultValue : shown / scale;
            return value * scale;
        });
    setting.isChanged = [field, defaultValue] { return field(*g_frame.draft) != defaultValue; };
    setting.changedInVisit = [field] { return field(*g_frame.draft) != field(*g_frame.session); };
    setting.afterEdit = range.publish == Publish::whileDragging ? PublishWhileDragging : PublishOnRelease;
    setting.revert = [field] { field(*g_frame.draft) = field(*g_frame.session); };
    setting.scene = SceneUse{[field, scale, format = range.format](HdrSettings& settings) {
        std::array<char, 32> value{};
        std::snprintf(value.data(), value.size(), format, field(settings) * scale);
        return std::string("uses ").append(value.data());
    }, range.publish == Publish::whileDragging,
        [field](HdrSettings& to, HdrSettings& from) { field(to) = field(from); }};
    return Add(std::move(setting));
}

SettingRow& SettingsPageBuilder::Toggle(const FieldText& text, SettingField<bool> field)
{
    const auto defaultValue = field(defaults_);
    auto setting = Describe(text);
    setting.defaultValue = defaultValue;
    setting.binding = BindSetting(
        [field] { return field(*g_frame.draft); },
        [field](bool value) { return field(*g_frame.draft) = value; });
    setting.isChanged = [field, defaultValue] { return field(*g_frame.draft) != defaultValue; };
    setting.changedInVisit = [field] { return field(*g_frame.draft) != field(*g_frame.session); };
    setting.afterEdit = PublishOnRelease;
    setting.revert = [field] { field(*g_frame.draft) = field(*g_frame.session); };
    setting.scene = SceneUse{[field](HdrSettings& settings) {
        return std::string(field(settings) ? "has this on" : "has this off");
    }, false, [field](HdrSettings& to, HdrSettings& from) { field(to) = field(from); }};
    return Add(std::move(setting));
}

SettingRow& SettingsPageBuilder::Custom(SettingRow setting, std::function<void()> revert)
{
    setting.revert = std::move(revert);
    return Add(std::move(setting));
}

SettingRow& SettingsPageBuilder::Value(const FieldText& text, std::function<TextLine()> line)
{
    auto setting = Describe(text);
    setting.control = TextControl{std::move(line)};
    setting.hasReset = false;
    return Add(std::move(setting));
}

void SettingsPageBuilder::Note(std::string text) { CurrentGroup().note = std::move(text); }

ActionRow& SettingsPageBuilder::Action(const FieldText& text, const char* button,
    std::function<void()> press, std::function<bool()> visible)
{
    return CurrentGroup().actionRows.emplace_back(ActionRow{.id = text.id, .label = text.label,
        .description = text.description ? text.description : "", .button = button, .press = std::move(press),
        .isVisible = std::move(visible)});
}

}  // namespace fo4hdr
