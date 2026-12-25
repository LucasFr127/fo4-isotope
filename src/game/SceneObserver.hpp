// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Tells the renderer where the player is, for the settings that scenes change.
#pragma once

namespace fo4hdr::game {

// Whether the game's sky, rooms and places can be read.
[[nodiscard]] bool InitializeSceneObserver(bool requested) noexcept;
// Once a frame, from an engine pass on the thread that draws.
void ObserveScene() noexcept;

}  // namespace fo4hdr::game
