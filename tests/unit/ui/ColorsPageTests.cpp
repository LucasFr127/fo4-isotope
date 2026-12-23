// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

namespace fo4hdr::tests {
namespace {

// A panel's Reset covers its table, and only its own; Hues' works while Per Hue is off.
void TestTablePanelResets()
{
    TestPage colors(BuildColorsPage);
    FO4HDR_CHECK(colors.HasReset("color-balance") && !colors.ResetEnabled("color-balance"));
    colors.draft.densityPercent = 40.0;
    colors.draft.colorBalance[1].offset = 0.01;
    colors.PressReset("color-balance");
    FO4HDR_CHECK((colors.draft.colorBalance == HdrSettings{}.colorBalance));
    FO4HDR_CHECK(colors.draft.densityPercent == 40.0 && colors.commitRequested);

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.regions[3].hueDegrees = 5.0;
    FO4HDR_CHECK(!perHue.draft.perHue.enabled && perHue.ResetEnabled("hues"));
    perHue.PressReset("hues");
    FO4HDR_CHECK((perHue.draft == HdrSettings{}));
}

}  // namespace

void TestColorsPage()
{
    TestTablePanelResets();
}

}  // namespace fo4hdr::tests
