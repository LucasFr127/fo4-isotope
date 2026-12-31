// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
// The switch over the color pages, which chooses the scene they edit.
#pragma once

#include "SettingsPages.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace fo4hdr {

inline constexpr std::size_t kMaximumScenePlaces{64};
inline constexpr auto kSceneNames = "Night, Interior and Places";

// A scene's settings in one profile, as a color page shows and edits them.
struct ScenePage
{
    SceneSelection selection;
    bool sdr{};
    HdrSettings draft;
    // What Revert restores: the scene as it was when the menu opened, over today's levels above it.
    HdrSettings session;
    SceneValueList sessionValues;
    // What the scene follows, and its Resets return to.
    HdrSettings above;
};

[[nodiscard]] ScenePage OpenScenePage(const HdrSettingsProfiles& draft, const SceneSettings& session,
    const SceneSelection& selection, bool sdr);
// Keeps in the scene what the page changed since it was opened.
void KeepScenePage(SceneSettings& scenes, const ScenePage& opened, const HdrSettings& drawn);

// What a color page takes over for a selected level: on Everywhere the other output's settings, and in a scene only
// what that scene changes there, over what it follows here.
[[nodiscard]] OtherOutput OtherOutputOf(const HdrSettingsProfiles& profiles, const SceneSelection& selection, bool sdr);
struct PageCopy
{
    // The draft with the page's settings as the other output has them.
    HdrSettings settings;
    // Something is changed there that is different here.
    bool offered{};
    std::string text;
};
[[nodiscard]] PageCopy CopyFromOtherOutput(
    const BuiltSettingsPage& built, const HdrSettings& draft, const OtherOutput& other);

// The level a selected one follows, and the one the player is in.
[[nodiscard]] SceneSelection SelectionAbove(const SceneSettings& scenes, const SceneSelection& selection) noexcept;
[[nodiscard]] SceneSelection SelectionOf(const ActiveScene& scene) noexcept;
[[nodiscard]] std::string SceneName(const SceneSettings& scenes, const SceneSelection& selection);

// Whether the menu goes on editing the same scene, which it does only from one color page to another. No edit may
// land in a scene that was chosen earlier and forgotten.
[[nodiscard]] bool KeepsScene(const dmui::PageActivity& activity, std::span<const DMUI_PageHandle> colorPages) noexcept;

enum class SceneAction : std::uint8_t
{
    none,
    select,
    addRoom,
    addPlace,
    remove
};

// What a press on the switch asks for.
struct SceneCommand
{
    SceneAction action{};
    SceneSelection selection{};
};
// Whether the list can take this room or place: the game named it, it is new, and there is space.
[[nodiscard]] bool OffersPlace(const SceneSettings& scenes, const GameRecord& record) noexcept;
// Runs it and returns the scene to edit from now on.
[[nodiscard]] SceneSelection RunSceneCommand(
    SceneSettings& scenes, const SceneSelection& current, const SceneCommand& command, const GameScene& game);

struct SceneSwitchView
{
    const SceneSettings& scenes;
    const SceneSelection& selection;
    const GameScene& game;
    StatusMessage status;
    // How many settings the scene changes on each color page, this one first.
    std::span<const PageCount> changed{};
    // Night greys some rows of this page, and with their switches off also those that depend on them.
    bool holdsRows{};
    bool sdr{};
    // No setting changes the picture right now, as while Community Shaders' own tone mapping shows.
    bool idle{};
};
// The line under the switch: why scenes do nothing, what the page edits and whether the picture shows it, or where the
// player is and what is different there.
[[nodiscard]] std::string SceneSwitchText(const SceneSwitchView& view);
[[nodiscard]] SceneCommand DrawSceneSwitch(dmui::Client& client, const SceneSwitchView& view);

// The checkbox in a color page's header that turns scenes on and off, and what it takes up beside another item.
[[nodiscard]] float SceneCheckboxWidth(dmui::Client& client);
void DrawSceneCheckbox();

// Sets what the page's rows are compared with, before any of them can be edited. While a slider moves the last
// comparison stays, as a note that comes or goes moves the rows below it.
void CompareRows(ComparedScene compared);
// Lets each row say what the scene it is compared with uses in its place, and counts such cells beside a table's Reset.
void AddSceneNotes(BuiltSettingsPage& built);
// Greys the rows that Night leaves alone; false when the page has none.
[[nodiscard]] bool HoldRowsAtNight(BuiltSettingsPage& built);
// The page's settings that are different in the scene it is compared with.
[[nodiscard]] std::size_t ChangedSettingCount(const BuiltSettingsPage& built);

}  // namespace fo4hdr
