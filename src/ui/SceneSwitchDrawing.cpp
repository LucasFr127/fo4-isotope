// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageDrawing.hpp"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

constexpr auto kRemove = "Remove";
// The question before a place with settings is removed.
bool g_asksRemoval{};

// The places and what the list can take, in the order of their labels.
struct PlaceEntries
{
    std::vector<std::string> labels;
    std::vector<SceneCommand> commands;
    std::vector<bool> enabled;
    std::size_t chosen{};

    void Add(std::string label, const SceneCommand& command, bool canChoose)
    {
        labels.push_back(std::move(label));
        commands.push_back(command);
        enabled.push_back(canChoose);
    }
};

// The room and the place around the player can be added unless they are there already or the list is full.
void AddSurroundings(const SceneSwitchView& view, PlaceEntries& entries)
{
    const auto& game = view.game;
    if (game.room.Known())
        entries.Add(std::format("Add this room only: {}", PlaceName(game.roomName)), {SceneAction::addRoom, {}},
            OffersPlace(view.scenes, game.room));
    if (game.place.Known())
        entries.Add(std::format("Add all rooms of {}", PlaceName(game.placeName)), {SceneAction::addPlace, {}},
            OffersPlace(view.scenes, game.place));
    if (!game.room.Known()) entries.Add("Go into an interior to add it.", {}, false);
}

[[nodiscard]] PlaceEntries EntriesOf(const SceneSwitchView& view)
{
    const auto here = SelectionOf(FindActiveScene(view.scenes, view.game));
    PlaceEntries entries;
    for (std::size_t index = 0; index < view.scenes.places.size(); ++index)
    {
        const SceneSelection place{SceneLevel::place, index};
        const bool named = place == here && place != view.selection;
        entries.Add(SceneName(view.scenes, place) + (named ? " (you are here)" : ""), {SceneAction::select, place}, true);
    }
    AddSurroundings(view, entries);
    // One past the last while none is chosen, which leaves the list's own name in its place.
    entries.chosen = PlaceSelected(view.scenes, view.selection) ? view.selection.place : entries.labels.size();
    return entries;
}

void DrawPlaces(const SceneSwitchView& view, SceneCommand& command)
{
    const auto entries = EntriesOf(view);
    std::vector<ui::ChoiceOption<std::size_t>> options;
    for (std::size_t index = 0; index < entries.labels.size(); ++index)
        options.push_back({.value = index, .label = entries.labels[index], .enabled = entries.enabled[index]});
    auto chosen = entries.chosen;
    if (ui::Choice("places", chosen, options, {.unmatchedLabel = "Places"})) command = entries.commands[chosen];
}

// Removing a place loses its settings, so one that has any asks first.
void DrawRemoval(const SceneSwitchView& view, SceneCommand& command)
{
    const auto& values = view.scenes.places[view.selection.place].values;
    const auto count = values.hdr.size() + values.sdr.size();
    if (ui::Button({.label = kRemove}))
    {
        g_asksRemoval = count != 0U;
        if (!g_asksRemoval) command.action = SceneAction::remove;
    }
    ui::Popup popup{"remove-place", g_asksRemoval};
    if (!popup) return;
    ui::Text(std::format("Removes {} and the {} it changes in HDR and SDR.", SceneName(view.scenes, view.selection),
        SettingsText(count)));
    if (!ui::Button({.label = kRemove, .id = "confirmed"})) return;
    command.action = SceneAction::remove;
    g_asksRemoval = false;
}

void DrawLevels(const SceneSwitchView& view, SceneCommand& command)
{
    std::array<ui::ChoiceOption<SceneLevel>, kSceneLevels.size()> levels;
    std::ranges::transform(kSceneLevels, levels.begin(), [](const auto& level) {
        return ui::ChoiceOption<SceneLevel>{.value = level.first, .label = level.second};
    });
    auto level = view.selection.level;
    if (ui::Choice("level", level, levels, {.style = ui::ChoiceStyle::kButtons}))
        command = {SceneAction::select, {level}};
}

struct SwitchText
{
    std::string text;
    ui::Tone tone{};
};

[[nodiscard]] SwitchText TextOf(const SceneSwitchView& view)
{
    const auto calm = view.selection.level == SceneLevel::everywhere ? ui::Tone::kMuted : ui::Tone::kInfo;
    return {SceneSwitchText(view), view.status.text != nullptr ? ui::Tone::kWarning : calm};
}

}  // namespace

SceneCommand DrawSceneSwitch(const SceneSwitchView& view)
{
    // In the window over the game time goes on, and a text of another length would move the slider in use.
    static SwitchText shown;
    if (!SliderHeld()) shown = TextOf(view);
    SceneCommand command{};
    const ui::Panel panel{"scene-switch"};
    if (!panel) return command;
    // As wide as the three buttons side by side. In a narrow page the list then goes under them, instead of each button
    // under the other.
    constexpr std::array cells{ui::Units(17.0F), ui::Fill(), ui::Fit()};
    const bool removable = PlaceSelected(view.scenes, view.selection);
    // Closed by a key while it asks, the menu would ask again at the next place that is chosen.
    if (!removable) g_asksRemoval = false;
    if (ui::Layout line{"line", std::span{cells}.first(removable ? 3U : 2U)})
    {
        line.Next();
        DrawLevels(view, command);
        line.Next();
        DrawPlaces(view, command);
        if (removable)
        {
            line.Next();
            DrawRemoval(view, command);
        }
    }
    ui::Text(shown.text, {.tone = shown.tone, .wrap = true});
    return command;
}

void DrawSceneCheckbox()
{
    if (ui::Toggle("scenes", CurrentSettingsFrame().interfaceDraft->nightAndInterior, {.label = "Night & Interior"}))
        RequestSettingsCommit();
}

void DrawSceneCheckboxHelp()
{
    if (ui::Tooltip tip{})
        ui::Text(WithLineBreaks(
            "Lets Night, Interior and places you choose have settings of their own, on all color and world pages.\n"
            "When off, only the settings for Everywhere apply, and the others are kept."));
}

}  // namespace fo4hdr
