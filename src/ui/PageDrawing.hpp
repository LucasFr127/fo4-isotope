// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Draws a page's messages, sections, tables and rows, and the bar with its scenes.
#pragma once

#include "SceneSwitch.hpp"
#include "SettingsList.hpp"
#include "SettingsPages.hpp"

#include <cstdint>
#include <string>

namespace fo4hdr {

// How the menu shows a page.
struct PageView
{
    const char* id{};
    // The settings declared to the menu. Drawing another one would make it give up the page.
    const SettingsList& declared;
    // The scene that the page edits; empty on Everywhere.
    std::string scene;
    // Another one after each time that the page was built or taken over from the other output. Folded sections with a changed
    // setting then open. After that they stay as the player leaves them.
    std::uint32_t build{};
    // Another one after each time that the page was entered too. The Reset under a section then goes.
    std::uint32_t turn{};
    // In the window over the game each setting takes a line, with its help in a tooltip.
    bool window{};
    void (*reveal)(const SettingLink& link){};
};

// The first column of a table, in lines of text, over which a table's wheels leave the same room.
[[nodiscard]] constexpr float TableNameWidth(const PageView& view) noexcept { return view.window ? 4.75F : 6.0F; }

void DrawPageMessages(const SettingsPage& page, const PageView& view);
void DrawPageSections(const SettingsPage& page, const PageView& view);
// Why no setting can act.
void DrawUnavailable(const StatusMessage& reason);

// The checkbox that puts the scenes on their pages, and its tooltip. The box and its words are two pieces to the menu until
// the cell that holds them is closed, so the tooltip is asked for right after that.
void DrawSceneCheckbox();
void DrawSceneCheckboxHelp();
// The bar itself; returns what a press on it asks for.
[[nodiscard]] SceneCommand DrawSceneSwitch(const SceneSwitchView& view);

// The graph on which Basecurve's points are dragged, and the row that selects, adds and removes them
// (BasecurveGraph.cpp).
void DrawBasecurveGraph();
void DrawBasecurvePoints(const SettingRow& row, const std::string& id);

// A wheel over each column of Split Tone's table, which edits the hue and the strength under it
// (ColorWheelDrawing.cpp).
void DrawSplitToneWheels(const SettingGroup& group, const PageView& view);

// The Tone Curve's graph, and beside it the settings of its table (ToneCurveGraph.cpp).
void DrawToneCurve(const SettingGroup& group, const PageView& view);

}  // namespace fo4hdr
