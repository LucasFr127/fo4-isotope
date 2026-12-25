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

struct LightingRow
{
    std::string_view id;
    double LightingSettings::* value;
    double hdrMaximum;
    double sdrMaximum;
};

constexpr std::array kLightingRows{
    LightingRow{"lamp-brightness", &LightingSettings::lampBrightnessPercent, 400.0, 400.0},
    LightingRow{"light-effects-brightness", &LightingSettings::lightEffectsPercent, 400.0, 400.0},
    LightingRow{"neon-roundness", &LightingSettings::neonRoundnessPercent, 100.0, 100.0},
    LightingRow{"light-contrast", &LightingSettings::lightContrastPercent, 100.0, 100.0},
    LightingRow{"highlight-strength", &LightingSettings::highlightStrengthPercent, 400.0, 400.0},
    LightingRow{"rim-light", &LightingSettings::rimLightPercent, 400.0, 400.0},
    LightingRow{"fill-light", &LightingSettings::fillLightPercent, 200.0, 200.0},
    LightingRow{"pip-boy-brightness", &LightingSettings::pipBoyBrightnessPercent, 400.0, 100.0}};

// Each warning about a setting that cannot act shows by itself.
void TestLightingPageWarnings()
{
    TestPage page(BuildLightingPage);
    FO4HDR_CHECK(page.RowIds("status").empty());
    for (const auto status : {&SettingsMenuView::sceneLightStatus, &SettingsMenuView::lightEffectsStatus,
             &SettingsMenuView::characterLightStatus})
    {
        page.view.*status = {"Not found.", StatusSeverity::warning};
        FO4HDR_CHECK((page.RowIds("status") == Ids{"status-messages"}));
        page.view.*status = {};
    }
}

}  // namespace

// The Lighting page in both profiles, with free sliders that no other row greys out. Only HDR can
// brighten the Pip-Boy.
void TestLightingPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildLightingPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"scene-light", "character-light", "pip-boy"}));
        FO4HDR_CHECK((page.RowIds("scene-light") == Ids{"lamp-brightness", "light-effects-brightness",
            "neon-roundness", "light-contrast", "highlight-strength"}));
        FO4HDR_CHECK((page.RowIds("character-light") == Ids{"rim-light", "fill-light", "fade-in-the-dark"}));
        FO4HDR_CHECK((page.RowIds("pip-boy") == Ids{"pip-boy-brightness"}));
        for (const auto& row : kLightingRows)
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(row.id).control);
            FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value() && page.Enabled(row.id));
            FO4HDR_CHECK(slider != nullptr && slider->range.has_value() &&
                slider->range->maximum == (sdr ? row.sdrMaximum : row.hdrMaximum));
            page.Row(row.id).binding.set(50.0);
            FO4HDR_CHECK(page.draft.lighting.*row.value == 50.0);
        }
        FO4HDR_CHECK(page.Enabled("fade-in-the-dark"));
        page.Row("fade-in-the-dark").binding.set(true);
        FO4HDR_CHECK(page.draft.lighting.characterLightFades);
        page.ResetAll();
        FO4HDR_CHECK(page.draft.lighting == LightingSettings{});
    }
    TestLightingPageWarnings();
}

}  // namespace fo4hdr::tests
