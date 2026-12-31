// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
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
    const auto* slider = std::get_if<SliderControl>(&page.Row(row.id).control);
    FO4HDR_CHECK(slider != nullptr && slider->step == 0.0 && page.Enabled(row.id));
    FO4HDR_CHECK(slider != nullptr && slider->minimum == row.minimum && slider->maximum == row.maximum);
    page.Row(row.id).binding.set(row.maximum / 2.0);
    FO4HDR_CHECK(page.draft.fog.*row.value == row.maximum / 2.0);
}

// Each part of the page has a message of its own, and an interior adds one, all at once if need be.
void TestFogPageMessages()
{
    TestPage page(BuildFogPage);
    FO4HDR_CHECK(page.Messages().empty());
    const GameScene street{.night = 1.0}, room{.interior = true};
    page.view.gameScene = &street;
    FO4HDR_CHECK(page.Messages().empty());
    page.view.gameScene = &room;
    FO4HDR_CHECK(page.Messages().size() == 1U);
    page.view.gameScene = nullptr;
    for (auto& status : page.view.fogStatus)
    {
        status = {"Not found.", StatusSeverity::warning};
        FO4HDR_CHECK(page.Messages().size() == 1U);
        status = {};
    }
    page.view.gameScene = &room;
    page.view.fogStatus.fill({"Not found.", StatusSeverity::warning});
    const auto messages = page.Messages();
    FO4HDR_CHECK(messages.size() == page.view.fogStatus.size() + 1U && messages.front().severity == StatusSeverity::info);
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
        FO4HDR_CHECK((page.RowIds("fog-color") ==
            Ids{"fog-brightness", "fog-saturation", "fog-temperature", "fog-tint", "sun-glow"}));
        FO4HDR_CHECK(!page.Group("fog-color").note.empty() && page.LineCount("fog-color") == 5);
        FO4HDR_CHECK((page.RowIds("mist-and-god-rays") == Ids{"mist", "god-rays"}));
        for (const auto& row : kFogRows) CheckFogRow(page, row);
        page.ResetAll();
        FO4HDR_CHECK(page.draft.fog == FogSettings{});
    }
    TestFogPageMessages();
}

}  // namespace fo4hdr::tests
