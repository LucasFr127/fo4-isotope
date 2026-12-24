// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <variant>

namespace fo4hdr::tests {

// The Lighting page in both profiles, with free sliders. Only HDR can brighten the Pip-Boy.
void TestLightingPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildLightingPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"pip-boy"}));
        FO4HDR_CHECK((page.RowIds("pip-boy") == Ids{"pip-boy-brightness"}));
        const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row("pip-boy-brightness").control);
        FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value());
        FO4HDR_CHECK(slider != nullptr && slider->range.has_value() && slider->range->maximum == (sdr ? 100.0 : 400.0));
        page.Row("pip-boy-brightness").binding.set(50.0);
        FO4HDR_CHECK(page.draft.lighting.pipBoyBrightnessPercent == 50.0);
        page.ResetAll();
        FO4HDR_CHECK(page.draft.lighting == LightingSettings{});
    }
}

}  // namespace fo4hdr::tests
