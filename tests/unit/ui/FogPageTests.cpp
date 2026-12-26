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

struct FogRow
{
    std::string_view id;
    double FogSettings::* value;
    double minimum;
    double maximum;
};

constexpr std::array kFogRows{FogRow{"fog", &FogSettings::fogPercent, 0.0, 400.0},
    FogRow{"near-fog", &FogSettings::nearFogPercent, 0.0, 400.0},
    FogRow{"ground-fog", &FogSettings::groundFogPercent, 0.0, 400.0},
    FogRow{"ground-fog-height", &FogSettings::groundFogHeightMeters, 10.0, 300.0},
    FogRow{"fog-on-the-sky", &FogSettings::fogOnSkyPercent, 0.0, 100.0},
    FogRow{"fog-brightness", &FogSettings::brightnessEv, -4.0, 4.0},
    FogRow{"fog-saturation", &FogSettings::saturationPercent, 0.0, 200.0},
    FogRow{"fog-temperature", &FogSettings::temperature, -100.0, 100.0},
    FogRow{"fog-tint", &FogSettings::tint, -100.0, 100.0},
    FogRow{"sun-glow", &FogSettings::sunGlowPercent, 0.0, 400.0}, FogRow{"mist", &FogSettings::mistPercent, 0.0, 200.0},
    FogRow{"god-rays", &FogSettings::godRaysPercent, 0.0, 400.0}};

void CheckFogRow(TestPage& page, const FogRow& row)
{
    const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(row.id).control);
    FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value() && page.Enabled(row.id));
    FO4HDR_CHECK(slider != nullptr && slider->range.has_value() && slider->range->minimum == row.minimum &&
        slider->range->maximum == row.maximum);
    page.Row(row.id).binding.set(row.maximum / 2.0);
    FO4HDR_CHECK(page.draft.fog.*row.value == row.maximum / 2.0);
}

// Each part of the page has a message of its own, and an interior adds one, all at once if need be.
void TestFogPageMessages()
{
    TestPage page(BuildFogPage);
    FO4HDR_CHECK(page.RowIds("status").empty());
    const GameScene street{.night = 1.0}, room{.interior = true};
    page.view.gameScene = &street;
    FO4HDR_CHECK(page.RowIds("status").empty());
    page.view.gameScene = &room;
    FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
    page.view.gameScene = nullptr;
    for (auto& status : page.view.fogStatus)
    {
        status = {"Not found.", StatusSeverity::warning};
        FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
        status = {};
    }
    page.view.gameScene = &room;
    page.view.fogStatus.fill({"Not found.", StatusSeverity::warning});
    FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
}

}  // namespace

// The same page for HDR and SDR, with free sliders that no other row greys out.
void TestFogPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildFogPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"fog-amount", "fog-color", "mist-and-god-rays"}));
        FO4HDR_CHECK((page.RowIds("fog-amount") ==
            Ids{"fog", "near-fog", "ground-fog", "ground-fog-height", "fog-on-the-sky"}));
        FO4HDR_CHECK((page.RowIds("fog-color") == Ids{"fog-color-note", "fog-brightness", "fog-saturation",
            "fog-temperature", "fog-tint", "sun-glow"}));
        // The heading counts settings, not the note.
        FO4HDR_CHECK(page.LineCount("fog-color") == 5);
        FO4HDR_CHECK((page.RowIds("mist-and-god-rays") == Ids{"mist", "god-rays"}));
        for (const auto& row : kFogRows) CheckFogRow(page, row);
        page.ResetAll();
        FO4HDR_CHECK(page.draft.fog == FogSettings{});
    }
    TestFogPageMessages();
}

}  // namespace fo4hdr::tests
