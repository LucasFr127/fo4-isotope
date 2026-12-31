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

struct SkyRow
{
    std::string_view id;
    double SkySettings::* value;
    double maximum;
};

constexpr std::array kSkyRows{SkyRow{"sky-brightness", &SkySettings::brightnessEv, 4.0},
    SkyRow{"sky-saturation", &SkySettings::saturationPercent, 200.0},
    SkyRow{"sky-temperature", &SkySettings::temperature, 100.0}, SkyRow{"sky-tint", &SkySettings::tint, 100.0},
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
        FO4HDR_CHECK(page.Messages().empty());
    }
    page.view.gameScene = &room;
    FO4HDR_CHECK(page.Messages().size() == 1U);
    page.view.gameScene = nullptr;
    page.view.skyStatus = {"Not found.", StatusSeverity::warning};
    FO4HDR_CHECK(page.Messages().size() == 1U);
}

}  // namespace

// The same page for HDR and SDR, with free sliders that no other row greys out.
void TestSkyPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildSkyPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"sky", "water"}));
        FO4HDR_CHECK((page.RowIds("sky") ==
            Ids{"sky-brightness", "sky-saturation", "sky-temperature", "sky-tint"}));
        FO4HDR_CHECK(!page.Group("sky").note.empty() && page.LineCount("sky") == 4);
        FO4HDR_CHECK((page.RowIds("water") == Ids{"water-brightness", "water-temperature", "water-tint"}));
        for (const auto& row : kSkyRows)
        {
            const auto* slider = std::get_if<SliderControl>(&page.Row(row.id).control);
            FO4HDR_CHECK(slider != nullptr && slider->step == 0.0 && page.Enabled(row.id));
            FO4HDR_CHECK(slider != nullptr && slider->maximum == row.maximum);
            page.Row(row.id).binding.set(2.0);
            FO4HDR_CHECK(page.draft.sky.*row.value == 2.0);
        }
        page.ResetAll();
        FO4HDR_CHECK(page.draft.sky == SkySettings{});
    }
    TestSkyPageMessages();
}

}  // namespace fo4hdr::tests
