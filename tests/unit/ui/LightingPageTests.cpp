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
    double maximum;
};

constexpr std::array kLightingRows{
    LightingRow{"lamp-brightness", &LightingSettings::lampBrightnessPercent, 400.0},
    LightingRow{"light-effects-brightness", &LightingSettings::lightEffectsPercent, 400.0},
    LightingRow{"neon-brightness", &LightingSettings::neonBrightnessPercent, 400.0},
    LightingRow{"neon-roundness", &LightingSettings::neonRoundnessPercent, 100.0},
    LightingRow{"neon-surface-light", &LightingSettings::neonSurfaceLightPercent, 100.0},
    LightingRow{"light-contrast", &LightingSettings::lightContrastPercent, 100.0},
    LightingRow{"highlight-strength", &LightingSettings::highlightStrengthPercent, 400.0},
    LightingRow{"rim-light", &LightingSettings::rimLightPercent, 400.0},
    LightingRow{"fill-light", &LightingSettings::fillLightPercent, 200.0}};

struct LightingSwitch
{
    std::string_view id;
    bool LightingSettings::* value;
};

constexpr std::array kLightingSwitches{
    LightingSwitch{"neon-hide-overlaps", &LightingSettings::neonHidesOverlaps},
    LightingSwitch{"neon-smooth-bends", &LightingSettings::neonSmoothsBends},
    LightingSwitch{"fade-in-the-dark", &LightingSettings::characterLightFades}};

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

// The Lighting page in both profiles, with free sliders that no other row greys out.
void TestLightingPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildLightingPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"scene-light", "neon", "character-light"}));
        FO4HDR_CHECK((page.RowIds("scene-light") == Ids{"lamp-brightness", "light-effects-brightness",
            "light-contrast", "highlight-strength"}));
        FO4HDR_CHECK((page.RowIds("neon") ==
            Ids{"neon-brightness", "neon-roundness", "neon-hide-overlaps", "neon-smooth-bends",
                "neon-surface-light"}));
        FO4HDR_CHECK((page.RowIds("character-light") == Ids{"rim-light", "fill-light", "fade-in-the-dark"}));
        for (const auto& row : kLightingRows)
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(row.id).control);
            FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value() && page.Enabled(row.id));
            FO4HDR_CHECK(slider != nullptr && slider->range.has_value() && slider->range->maximum == row.maximum);
            page.Row(row.id).binding.set(50.0);
            FO4HDR_CHECK(page.draft.lighting.*row.value == 50.0);
        }
        for (const auto& [id, member] : kLightingSwitches)
        {
            FO4HDR_CHECK(page.Enabled(id));
            page.Row(id).binding.set(!(LightingSettings{}.*member));
            FO4HDR_CHECK(page.draft.lighting.*member != LightingSettings{}.*member);
        }
        page.ResetAll();
        FO4HDR_CHECK(page.draft.lighting == LightingSettings{});
    }
    TestLightingPageWarnings();
}

}  // namespace fo4hdr::tests
