// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Color Management settings that differ at night, in interiors and in places the user chose.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr {

struct HdrSettings;

// A value a scene sets, for the setting at this place in the INI's order: a number as it is, a switch as 0 or 1
// and a choice as its index.
struct SceneValue
{
    std::size_t setting{};
    double value{};
    bool operator==(const SceneValue&) const = default;
};

// In the settings' order. A setting without a value here follows the level above.
using SceneValueList = std::vector<SceneValue>;

struct SceneValues
{
    SceneValueList hdr;
    SceneValueList sdr;

    [[nodiscard]] const SceneValueList& Of(bool sdrProfile) const noexcept { return sdrProfile ? sdr : hdr; }
    [[nodiscard]] SceneValueList& Of(bool sdrProfile) noexcept { return sdrProfile ? sdr : hdr; }
    bool operator==(const SceneValues&) const = default;
};

// A game record by the plugin that adds it and its number in that plugin, which hold in any load order.
struct GameRecord
{
    std::string plugin;
    std::uint32_t number{};

    [[nodiscard]] bool Known() const noexcept { return !plugin.empty(); }
    // Windows file names ignore case.
    [[nodiscard]] bool Matches(const GameRecord& other) const noexcept;
    bool operator==(const GameRecord&) const = default;
};

// Interiors with settings of their own: one room, or every room of a place.
struct ScenePlace
{
    GameRecord record;
    // The place a room belongs to; unknown for a place and for a room without one.
    GameRecord within;
    // As the game named it when it was added.
    std::string name;
    SceneValues values;
    bool operator==(const ScenePlace&) const = default;
};

struct SceneSettings
{
    SceneValues night;
    SceneValues interior;
    std::vector<ScenePlace> places;
    bool operator==(const SceneSettings&) const = default;
};

// Where the player is, as the game layer reports it.
struct GameScene
{
    // An interior lights the scene, not the sky.
    bool interior{};
    // 0 by day to 1 at night, following the hours over which the game changes its own colors.
    double night{};
    // The interior and the place it belongs to; unknown outdoors, or where the game has none.
    GameRecord room;
    GameRecord place;
    std::string roomName;
    std::string placeName;
    bool operator==(const GameScene&) const = default;
};

// The levels over the everyday settings. Indoors the later ones win: Interior, then the place, then the room.
struct ActiveScene
{
    // How far Night has faded in, which counts only outdoors.
    double night{};
    bool interior{};
    // Among SceneSettings::places.
    std::optional<std::size_t> place;
    std::optional<std::size_t> room;
    bool operator==(const ActiveScene&) const = default;
};

enum class SceneLevel : std::uint8_t
{
    everywhere,
    night,
    interior,
    place
};

// A level the menu edits.
struct SceneSelection
{
    SceneLevel level{};
    // Among SceneSettings::places, for a place or room.
    std::size_t place{};
    bool operator==(const SceneSelection&) const = default;
};

// 0 by day to 1 at night at this hour, given when sunrise begins and ends and when sunset begins and ends, in
// hours. The game changes its colors in even steps from half an hour before sunrise to its end, and from sunset
// to half an hour after its end, but not past midnight.
[[nodiscard]] double NightShare(double hour, const std::array<double, 4>& sunTimes) noexcept;

[[nodiscard]] std::optional<std::size_t> FindScenePlace(
    const SceneSettings& scenes, const GameRecord& record) noexcept;
// The scene the game shows. A place the user chose counts even where the sky lights the interior.
[[nodiscard]] ActiveScene FindActiveScene(const SceneSettings& scenes, const GameScene& game) noexcept;
// A selected level in full, and the levels it follows where it sets nothing.
[[nodiscard]] ActiveScene SceneOf(const SceneSettings& scenes, const SceneSelection& selection) noexcept;
[[nodiscard]] ActiveScene SceneAbove(const SceneSettings& scenes, const SceneSelection& selection) noexcept;
// The scene the picture shows: the level the menu edits, and on Everywhere the one the game shows.
[[nodiscard]] ActiveScene SceneInPicture(
    const SceneSettings& scenes, const SceneSelection& edited, const GameScene& game) noexcept;
// One profile's settings with the scene's values over the everyday ones.
[[nodiscard]] HdrSettings SettingsInScene(
    const HdrSettings& everyday, const SceneSettings& scenes, const ActiveScene& scene, bool sdr) noexcept;

// How the pages showed a scene before and after an edit, the levels above it, and the scene's own values when the
// menu opened.
struct SceneEdit
{
    const HdrSettings& before;
    const HdrSettings& after;
    const HdrSettings& above;
    const SceneValueList& opened;
};
// Takes over what the edit changed. A setting put back to what it follows loses its own value, except the one it
// had when the menu opened, which Revert would lose where the level above has come to hold the same.
void KeepSceneEdit(SceneValueList& values, const SceneEdit& edit);
// How many of a scene's values differ from what it follows.
[[nodiscard]] std::size_t DifferingValueCount(const SceneValueList& values, const HdrSettings& above) noexcept;

// "Plugin.esm|1A2B3C", the record's number in hexadecimal; empty for an unknown one.
[[nodiscard]] std::string FormatGameRecord(const GameRecord& record);
[[nodiscard]] std::optional<GameRecord> ParseGameRecord(std::string_view text);

}  // namespace fo4hdr
