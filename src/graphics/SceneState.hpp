// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The scene whose settings the picture shows. Present's thread only.
#pragma once

#include "FO4Isotope/config/SceneSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

namespace fo4hdr {

inline constexpr StatusMessage kGameSceneMissingStatus{
    "Isotope cannot tell the game's hour or where you are, so Night, Interior and Places have no effect. "
    "FO4Isotope.log says why.",
    StatusSeverity::warning};

// Where the game layer last saw the player. It holds until the next call.
[[nodiscard]] const GameScene& ReadGameScene() noexcept;
// No text while the game layer sees the player.
[[nodiscard]] StatusMessage GameSceneStatus() noexcept;
// The scene the player is in, whichever one the menu edits. While scenes are off, neither Night nor a place counts.
[[nodiscard]] ActiveScene SceneToShow() noexcept;

}  // namespace fo4hdr
