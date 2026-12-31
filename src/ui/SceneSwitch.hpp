// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The switch over the color pages, which chooses the scene they edit.
#pragma once

#include "SettingsPages.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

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
    const SettingsPage& page, const HdrSettings& draft, const OtherOutput& other);

// The levels that a page always offers, before the places.
inline constexpr std::array<std::pair<SceneLevel, const char*>, 3> kSceneLevels{{{SceneLevel::everywhere, "Everywhere"},
    {SceneLevel::night, "Night"}, {SceneLevel::interior, "Interior"}}};
// Whether the selection is one of the listed rooms and places.
[[nodiscard]] bool PlaceSelected(const SceneSettings& scenes, const SceneSelection& selection) noexcept;
// A room's or place's name as one line.
[[nodiscard]] std::string PlaceName(std::string_view name);
// Such as "3 settings".
[[nodiscard]] std::string SettingsText(std::size_t count);
// The level a selected one follows, and the one the player is in.
[[nodiscard]] SceneSelection SelectionAbove(const SceneSettings& scenes, const SceneSelection& selection) noexcept;
[[nodiscard]] SceneSelection SelectionOf(const ActiveScene& scene) noexcept;
[[nodiscard]] std::string SceneName(const SceneSettings& scenes, const SceneSelection& selection);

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
// Sets what the page's rows are compared with, before any of them can be edited. While a slider moves the last
// comparison stays, as a note that comes or goes moves the rows below it.
void CompareRows(ComparedScene compared);
// Lets each row say what the scene it is compared with uses in its place, and a table's heading count such cells. On a
// scene's page the heading's own count of changes says it already.
void AddSceneNotes(SettingsPage& page);
// Greys the rows that Night leaves alone; false when the page has none.
[[nodiscard]] bool HoldRowsAtNight(SettingsPage& page);
// The page's settings that are different in the scene it is compared with.
[[nodiscard]] std::size_t ChangedSettingCount(const SettingsPage& page);

}  // namespace fo4hdr
