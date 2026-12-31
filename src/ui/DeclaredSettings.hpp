// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
// The connection to the menu, and the settings that it knows, finds and draws.
#pragma once

#include "SettingsList.hpp"

#include <DearModdingUI/Client.h>

#include <optional>
#include <string>

namespace fo4hdr {

[[nodiscard]] dmui::Result ConnectMenu(dmui::Client& client);
// Replaces the settings that the menu's search finds. A page can draw no other. With helpInTooltips their help gets line
// breaks, for the window over the game, which shows it in tooltips only.
[[nodiscard]] dmui::Result DeclareSettings(const SettingsList& list, bool helpInTooltips);
// Draws a setting that is declared under this id, with its note, and runs what the player does with it.
void DrawDeclaredSetting(
    const SettingRow& row, const std::string& id, const std::optional<RowNote>& note, bool noLabel = false);

[[nodiscard]] dmui::Severity SeverityOf(StatusSeverity severity) noexcept;

}  // namespace fo4hdr
