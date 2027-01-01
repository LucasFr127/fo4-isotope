// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the menu's pages are made of. Nothing here knows the program that draws them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {

// A choice's value is the key of its option.
using SettingValue = std::variant<bool, double, std::string>;

struct SettingEdit
{
    SettingValue value;
    bool changed{};
    // The slider was let go or the click is done.
    bool completed{};
};

struct ToggleControl
{};

struct SliderControl
{
    double minimum{};
    double maximum{};
    std::string format;
    // Values snap to multiples of this; 0 leaves the slider free.
    double step{};
    // Gives every doubling of the value the same room.
    bool logarithmic{};
    // For a slider in a table, which is dragged without a track: the change per pixel.
    float dragSpeed{};
};

struct ChoiceOption
{
    std::string key;
    std::string label;
    // What it does, for the player to read before choosing it.
    std::string description{};
};

struct ChoiceControl
{
    std::vector<ChoiceOption> options;
    // Shown while the value is none of the options.
    std::string otherLabel{};
};

enum class TextTone : std::uint8_t
{
    normal,
    muted,
    info,
    success,
    warning,
    error
};

struct TextLine
{
    std::string text;
    TextTone tone{};
};

// Text in place of a control.
struct TextControl
{
    std::function<TextLine()> line;
};

using SettingControl = std::variant<ToggleControl, SliderControl, ChoiceControl, TextControl>;

// A setting of another page by the ids of that page and its row, and what the button there calls it.
struct SettingLink
{
    const char* page{};
    std::string row;
    const char* name{};
};

// A message under a row, with the setting to go to where that one decides.
struct RowNote
{
    StatusSeverity severity{};
    std::string text;
    std::optional<SettingLink> link{};
};

struct SettingBinding
{
    std::function<SettingValue()> get;
    // Returns the value that the setting then has.
    std::function<SettingValue(SettingValue)> set;
};

// The binding of a setting that is always a switch, a number or a key, which get returns.
template <class Get, class Set>
[[nodiscard]] SettingBinding BindSetting(Get get, Set set)
{
    using Kind = decltype(get());
    static_assert(std::is_same_v<Kind, decltype(set(get()))>, "Set returns the value that the setting then has.");
    SettingBinding binding;
    binding.get = [get] { return SettingValue{get()}; };
    binding.set = [set](const SettingValue& value) { return SettingValue{set(std::get<Kind>(value))}; };
    return binding;
}

// How a scene can change a row's setting.
struct SceneUse
{
    // What these settings do there, such as "uses -40", after a scene's name.
    std::function<std::string(HdrSettings&)> text;
    // Night can change it: a number that is cheap to change in small steps.
    bool fades{};
    std::function<void(HdrSettings& to, HdrSettings& from)> copy;
    // For a setting whose text is the same for different values.
    std::function<bool(HdrSettings& one, HdrSettings& other)> differs{};
};

// A line of a page: a setting with its control, or a text.
struct SettingRow
{
    std::string id;
    std::string label;
    std::string description;
    SettingControl control;
    SettingValue defaultValue{false};
    SettingBinding binding;
    // Restores the value from when the menu opened. A row without it stores nothing: it shows what other rows store, and a
    // change of it counts there.
    std::function<void()> revert;
    std::function<bool()> changedInVisit;
    // By the stored value, where the row can show another one in its place.
    std::function<bool()> isChanged;
    bool hasReset{true};
    // Publishes what the binding has taken.
    std::function<void(const SettingEdit&)> afterEdit;

    std::function<bool()> isVisible;
    std::function<bool()> isEnabled;
    // In place of the description, where that changes with another setting.
    std::function<std::string()> descriptionNow;
    std::function<std::optional<RowNote>()> noteNow;
    // The note says what the value means, always on one line, so it goes along with a drag.
    bool noteFollowsDrag{};

    // What other programs call it. Only the search knows it.
    std::string otherNames;
    std::optional<SceneUse> scene;
};

// A line with a button.
struct ActionRow
{
    std::string id;
    std::string label;
    std::string description;
    std::string button;
    std::function<void()> press;
    std::function<bool()> isVisible;
};

// An editable table of a group's first settings, its cells, line by line. They are ordinary settings to every Reset and
// to Revert.
struct SettingTable
{
    std::string lineHeader;
    std::vector<std::string> lineNames;
    std::vector<std::string> columns;
    // The hue in degrees that a line is about; null where the names say enough.
    std::function<double(std::size_t)> hue;
    std::function<bool()> enabled;

    [[nodiscard]] std::size_t Cells() const noexcept { return lineNames.size() * columns.size(); }
};

// A table that only shows text: each cell is a few lines.
struct TextTable
{
    using Cell = std::vector<TextLine>;

    std::vector<std::string> columns;
    std::function<std::vector<std::vector<Cell>>()> lines;
    // Shown in place of the table while it returns any.
    std::function<std::string()> instead;
};

struct SettingGroup
{
    std::string id;
    std::string label;
    std::string icon;
    // Drawn inside the section of the group before it.
    bool joined{};
    bool expanded{true};
    // A short explanation above everything else in the group.
    std::string note;
    std::optional<SettingTable> table;
    std::optional<TextTable> textTable;
    std::vector<SettingRow> settings;
    std::vector<ActionRow> actionRows;
    // Shown at the right end of the group's heading while it returns any.
    std::function<std::string()> notice;
    std::string otherNames;
};

// Messages of a page; those without text show nothing.
using StatusList = std::array<StatusMessage, 6>;

struct SettingsPage
{
    std::vector<SettingGroup> groups;
    std::function<StatusList()> messages;
    // The setting to go to where a message leaves none to change here.
    std::function<std::optional<SettingLink>()> messageLink;
    // Runs before each draw, so the page can change a group with the draft.
    std::function<void(SettingsPage&)> prepare;
    // Pages without settings have no Reset all and no Revert.
    bool hasActions{};
    std::string resetTooltip;
    // The same while nothing is changed.
    std::string resetDoneTooltip;
    // Reset all runs this in place of every row's Reset, and resetEnabled says whether it would change anything.
    std::function<void()> resetOnly;
    std::function<bool()> resetEnabled;
};

}  // namespace fo4hdr
