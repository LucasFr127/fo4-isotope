// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <array>
#include <string_view>
#include <variant>

namespace fo4hdr::tests {

namespace {

struct SkyRow
{
    std::string_view id;
    double SkySettings::* value;
    double maximum;
};

constexpr std::array kSkyRows{SkyRow{"sky-brightness", &SkySettings::brightnessEv, 4.0},
    SkyRow{"sky-saturation", &SkySettings::saturationPercent, 200.0},
    SkyRow{"sky-temperature", &SkySettings::temperature, 100.0}, SkyRow{"sky-tint", &SkySettings::tint, 100.0},
    SkyRow{"fog", &SkySettings::fogPercent, 400.0},
    SkyRow{"water-brightness", &SkySettings::waterBrightnessEv, 4.0},
    SkyRow{"water-temperature", &SkySettings::waterTemperature, 100.0},
    SkyRow{"water-tint", &SkySettings::waterTint, 100.0}};

// The page says when the game's sky is out of reach, and in a room that has none.
void TestSkyPageMessages()
{
    TestPage page(BuildSkyPage);
    const GameScene street{.night = 1.0}, room{.interior = true};
    for (const auto* scene : {static_cast<const GameScene*>(nullptr), &street})
    {
        page.view.gameScene = scene;
        FO4HDR_CHECK(page.RowIds("status").empty());
    }
    page.view.gameScene = &room;
    FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
    page.view.gameScene = nullptr;
    page.view.skyStatus = {"Not found.", StatusSeverity::warning};
    FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
}

}  // namespace

// The same page for HDR and SDR, with free sliders that no other row greys out.
void TestSkyPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildSkyPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"sky", "fog", "water"}));
        FO4HDR_CHECK((page.RowIds("sky") ==
            Ids{"sky-note", "sky-brightness", "sky-saturation", "sky-temperature", "sky-tint"}));
        // The heading counts settings, not the note.
        FO4HDR_CHECK(page.LineCount("sky") == 4);
        FO4HDR_CHECK((page.RowIds("fog") == Ids{"fog"}));
        FO4HDR_CHECK((page.RowIds("water") == Ids{"water-brightness", "water-temperature", "water-tint"}));
        for (const auto& row : kSkyRows)
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(row.id).control);
            FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value() && page.Enabled(row.id));
            FO4HDR_CHECK(slider != nullptr && slider->range.has_value() && slider->range->maximum == row.maximum);
            page.Row(row.id).binding.set(2.0);
            FO4HDR_CHECK(page.draft.sky.*row.value == 2.0);
        }
        page.ResetAll();
        FO4HDR_CHECK(page.draft.sky == SkySettings{});
    }
    TestSkyPageMessages();
}

}  // namespace fo4hdr::tests
