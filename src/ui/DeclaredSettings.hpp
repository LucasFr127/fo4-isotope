// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
// The connection to the menu, the settings that it knows, finds and draws, and what the wheels and the Tone Curve's graph
// draw alike.
#pragma once

#include "SettingsList.hpp"

#include <DearModdingUI/Client.h>
#include <DearModdingUI/Draw.h>
#include <DearModdingUI/UI.h>

#include <cstdint>
#include <optional>
#include <string>

namespace fo4hdr {

[[nodiscard]] dmui::Result ConnectMenu(dmui::Client& client);
// The client that it connects.
[[nodiscard]] dmui::Client& MenuClient() noexcept;
// Replaces the settings that the menu's search finds. A page can draw no other. With helpInTooltips their help gets line
// breaks, for the window over the game, which shows it in tooltips only.
[[nodiscard]] dmui::Result DeclareSettings(const SettingsList& list, bool helpInTooltips);
// Draws a setting that is declared under this id, with its note, and runs what the player does with it.
void DrawDeclaredSetting(
    const SettingRow& row, const std::string& id, const std::optional<RowNote>& note, bool noLabel = false);

[[nodiscard]] dmui::Severity SeverityOf(StatusSeverity severity) noexcept;

// Whether a key such as VK_SHIFT is down, which the menu does not tell a page.
[[nodiscard]] bool KeyHeld(int key) noexcept;

inline constexpr std::uint32_t kCanvasWhite{0xFFFFFFFFU};
inline constexpr std::uint32_t kCanvasShade{0x000000B0U};

// A dot that stands out from anything under it. Its radius is in lines of text.
inline void DrawDot(dmui::ui::Shapes& shapes, const dmui::ui::Vec2& at, float radius, std::uint32_t color)
{
    constexpr float outline{0.06F};
    const float unit = dmui::ui::Metrics().unit;
    shapes.CircleFilled(at, unit * (radius + outline), kCanvasShade);
    shapes.CircleFilled(at, unit * radius, color);
}

// Whether the menu lost the image with a render device, so that it has to be made again.
[[nodiscard]] inline bool ImageGone(const dmui::Image& image) noexcept
{
    return image && image.Info().status == DMUI_IMAGE_STATUS_INVALIDATED;
}

// Null where the menu has none to draw.
[[nodiscard]] inline const dmui::Image* DrawnImage(const dmui::Image& image) noexcept
{
    return image && image.Info().status == DMUI_IMAGE_STATUS_READY ? &image : nullptr;
}

}  // namespace fo4hdr
