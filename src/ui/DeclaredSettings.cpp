// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "DeclaredSettings.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

// The library's client keeps its handle to itself and declares only lists that never change. Isotope's settings change
// with the output and the tone mapper, so the handle is taken as the client registers.
struct Connection
{
    DMUI_HostAPI table{};
    decltype(DMUI_HostAPI::registerClient) registerClient{};
    DMUI_ClientHandle client{DMUI_INVALID_CLIENT_HANDLE};
};
Connection g_connection;

DMUI_Result DMUI_CALL RegisterAndKeep(const DMUI_ClientDescriptor* descriptor, DMUI_ClientHandle* handle) noexcept
{
    const auto result = g_connection.registerClient(descriptor, handle);
    if (result == DMUI_RESULT_OK) g_connection.client = *handle;
    return result;
}

// The menu's table does not say its size, and one of version 3.0 ends before closeMenu.
static_assert(DMUI_ABI_MAJOR == 3U && DMUI_ABI_MINOR == 1U, "Say where the tables of the versions in between end.");
[[nodiscard]] constexpr std::size_t TableSize(std::uint32_t version) noexcept
{
    return DMUI_ABI_VERSION_MINOR(version) == 0U ? offsetof(DMUI_HostAPI, closeMenu) : sizeof(DMUI_HostAPI);
}

const DMUI_HostAPI* DMUI_CALL HostTable(std::uint32_t version) noexcept
{
    const auto original = dmui::detail::ResolveHostSymbol<dmui::detail::GetAPI>("DMUI_GetAPI");
    const auto* const table = original != nullptr ? original(version) : nullptr;
    if (table == nullptr) return nullptr;
    std::memcpy(&g_connection.table, table, TableSize(version));
    g_connection.registerClient = std::exchange(g_connection.table.registerClient, &RegisterAndKeep);
    return &g_connection.table;
}

// A row's control as the library takes it.
struct NativeControl
{
    DMUI_FieldKind kind{DMUI_FIELD_KIND_TOGGLE};
    std::variant<DMUI_ToggleDescriptor, DMUI_NumericDescriptor, DMUI_ChoiceDescriptor> descriptor;
    std::vector<DMUI_ChoiceOption> options;
    std::vector<std::string> tooltips;

    [[nodiscard]] const void* Data() const noexcept
    {
        return std::visit([](const auto& native) { return static_cast<const void*>(&native); }, descriptor);
    }
};

[[nodiscard]] DMUI_NumericDescriptor NativeSlider(const SliderControl& slider, double value)
{
    ui::NumericOptions<double> options{.min = slider.minimum, .max = slider.maximum, .format = slider.format,
        .clamp = true, .logarithmic = slider.logarithmic, .dragSpeed = slider.dragSpeed};
    if (slider.step > 0.0) options.step = slider.step;
    if (slider.dragSpeed > 0.0F) options.style = ui::NumericStyle::kDrag;
    return ui::detail::NativeNumeric("value", value, options);
}

// Two options are seen at once side by side, more would not fit in every window. A row named Look stays a list whichever
// tone mapper it belongs to.
[[nodiscard]] bool ShowsButtons(const SettingRow& row, const ChoiceControl& choice)
{
    return choice.options.size() == 2U && row.label != "Look";
}

void DescribeChoice(NativeControl& native, const SettingRow& row, const ChoiceControl& choice, const std::string& key)
{
    for (const auto& option : choice.options) native.tooltips.push_back(WithLineBreaks(option.description));
    for (std::size_t index = 0; index < choice.options.size(); ++index)
        native.options.push_back(ui::detail::Native(
            ui::ChoiceOption<int>{.label = choice.options[index].label, .tooltip = native.tooltips[index]}));
    auto descriptor = ui::detail::Sized<DMUI_ChoiceDescriptor>();
    descriptor.options = native.options.data();
    descriptor.optionCount = static_cast<std::uint32_t>(native.options.size());
    descriptor.unmatchedLabel = choice.otherLabel.c_str();
    descriptor.selected = OptionIndex(choice, key);
    if (ShowsButtons(row, choice)) descriptor.presentation = DMUI_CHOICE_PRESENTATION_BUTTONS;
    native.kind = DMUI_FIELD_KIND_CHOICE;
    native.descriptor = descriptor;
}

[[nodiscard]] NativeControl Describe(const SettingRow& row, const SettingValue& value)
{
    NativeControl native;
    if (const auto* const slider = std::get_if<SliderControl>(&row.control))
    {
        native.kind = DMUI_FIELD_KIND_NUMERIC;
        native.descriptor = NativeSlider(*slider, std::get<double>(value));
    }
    else if (const auto* const choice = std::get_if<ChoiceControl>(&row.control))
        DescribeChoice(native, row, *choice, std::get<std::string>(value));
    else
    {
        auto descriptor = ui::detail::Sized<DMUI_ToggleDescriptor>();
        descriptor.value = std::get<bool>(value) ? 1U : 0U;
        native.descriptor = descriptor;
    }
    return native;
}

// The id of the row whose slider is held.
std::string g_heldRow;

// The value where the menu can edit it.
struct EditedValue
{
    double number{};
    std::uint32_t on{};
    std::int32_t option{-1};

    EditedValue(const SettingRow& row, const SettingValue& value)
    {
        if (const auto* const real = std::get_if<double>(&value)) number = *real;
        else if (const auto* const toggle = std::get_if<bool>(&value)) on = *toggle ? 1U : 0U;
        else option = OptionIndex(std::get<ChoiceControl>(row.control), std::get<std::string>(value));
    }

    [[nodiscard]] std::pair<void*, std::uint32_t> Memory(DMUI_FieldKind kind) noexcept
    {
        if (kind == DMUI_FIELD_KIND_NUMERIC) return {&number, static_cast<std::uint32_t>(sizeof(number))};
        if (kind == DMUI_FIELD_KIND_CHOICE) return {&option, static_cast<std::uint32_t>(sizeof(option))};
        return {&on, static_cast<std::uint32_t>(sizeof(on))};
    }

    [[nodiscard]] SettingValue Read(const SettingRow& row) const
    {
        if (std::holds_alternative<SliderControl>(row.control)) return number;
        if (const auto* const choice = std::get_if<ChoiceControl>(&row.control))
            return option >= 0 ? choice->options[static_cast<std::size_t>(option)].key : std::string{};
        return on != 0U;
    }
};

void Apply(const SettingRow& row, const DMUI_FieldResult& result, const EditedValue& edited)
{
    const bool changed = result.changed != 0U;
    const bool completed = result.completed != 0U;
    if (result.reset != 0U) return ResetStoredValue(row);
    if (!changed && !completed) return;
    auto value = changed ? row.binding.set(AllowedValue(row, edited.Read(row))) : row.binding.get();
    if (row.afterEdit) row.afterEdit({std::move(value), changed, completed});
}

}  // namespace

dmui::Result ConnectMenu(dmui::Client& client)
{
    const bool present = dmui::detail::ResolveHostSymbol<dmui::detail::GetAPI>("DMUI_GetAPI") != nullptr;
    return client.Connect(present ? &HostTable : nullptr);
}

dmui::Result DeclareSettings(const SettingsList& list, bool helpInTooltips)
{
    std::vector<DMUI_FieldDeclaration> declarations;
    // What a declaration points to must stay where it is.
    std::deque<NativeControl> controls;
    std::deque<DMUI_FieldSection> sections;
    std::deque<std::string> helps;
    for (const auto& [page, settings] : list.Settings())
        for (const auto& setting : settings)
        {
            const auto& control = controls.emplace_back(Describe(*setting.row, setting.row->defaultValue));
            auto& section = sections.emplace_back(ui::detail::Sized<DMUI_FieldSection>());
            section.title = setting.section.c_str();
            auto declaration = ui::detail::Sized<DMUI_FieldDeclaration>();
            declaration.kind = control.kind;
            declaration.id = setting.id.c_str();
            declaration.label = setting.row->label.c_str();
            declaration.help = helps.emplace_back(helpInTooltips ? WithLineBreaks(setting.help) : setting.help).c_str();
            declaration.pageId = page.c_str();
            declaration.sections = &section;
            declaration.sectionCount = 1U;
            declaration.searchWords = setting.words.c_str();
            declaration.descriptor = control.Data();
            declarations.push_back(declaration);
        }
    return g_connection.table.declareFields(
        g_connection.client, declarations.data(), static_cast<std::uint32_t>(declarations.size()));
}

void DrawDeclaredSetting(
    const SettingRow& row, const std::string& id, const std::optional<RowNote>& note, bool noLabel)
{
    const ui::Disabled off{!RowEnabled(row)};
    const auto shown = row.binding.get();
    const auto native = Describe(row, DefaultToCompare(row, shown, SliderHeld() && g_heldRow == id));
    EditedValue value{row, shown};
    const auto [memory, size] = value.Memory(native.kind);
    auto options = ui::detail::Sized<DMUI_FieldOptions>();
    options.flags = noLabel ? DMUI_FIELD_OPTION_NO_LABEL : 0U;
    options.descriptor = native.Data();
    auto feedback = ui::detail::Sized<DMUI_FieldFeedback>();
    if (note)
    {
        feedback.severity = static_cast<DMUI_Severity>(SeverityOf(note->severity));
        feedback.message = note->text.c_str();
        options.feedback = &feedback;
    }
    auto result = ui::detail::Sized<DMUI_FieldResult>();
    // The library reads the name of a failed row after the page is drawn.
    ui::detail::Record(ui::checked::Field(id.c_str(), memory, size, &options, &result), "field", row.id.c_str());
    Apply(row, result, value);
    // A wheel's or a graph's drag is none of this row's, wherever its own last one was.
    if (!SliderHeld()) g_heldRow.clear();
    else if (result.changed != 0U) g_heldRow = id;
}

bool KeyHeld(int key) noexcept { return (GetAsyncKeyState(key) & 0x8000) != 0; }

dmui::Severity SeverityOf(StatusSeverity severity) noexcept
{
    constexpr std::array severities{dmui::Severity::kInfo, dmui::Severity::kWarning, dmui::Severity::kError};
    return severities[std::min<std::size_t>(static_cast<std::size_t>(severity), severities.size() - 1U)];
}

}  // namespace fo4hdr
