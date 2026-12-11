// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <string_view>

namespace fo4hdr::tests {
namespace {

[[nodiscard]] bool Shows(const TestPage& page, std::string_view id)
{
    const auto rows = page.RowIds("tone-mapper");
    return std::ranges::find(rows, id) != rows.end();
}

// One profile's rows with GT7: their order, visibility, Reset all and the group's Reset.
void CheckColorModeRows(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(Shows(page, "color-mode") && !Shows(page, "color-mode-amount") && !Shows(page, "path-to-white"));
    const auto rows = page.RowIds("tone-mapper");
    FO4HDR_CHECK(std::ranges::find(rows, "method") < std::ranges::find(rows, "color-mode"));
    page.draft.colorMode.mode = ColorMode::evils;
    FO4HDR_CHECK(Shows(page, "color-mode-amount") && !Shows(page, "path-to-white"));
    page.draft.colorMode.mode = ColorMode::maxRgb;
    FO4HDR_CHECK(Shows(page, "color-mode-amount") && Shows(page, "path-to-white"));
    page.draft.colorMode = {ColorMode::maxRgb, 40.0, 70.0};
    page.ResetAll();
    FO4HDR_CHECK(page.draft.colorMode == ColorModeSettings{});
    // The group's Reset restores the rows it shows, so LPM keeps its hidden Path to White.
    page.draft.colorMode = {ColorMode::lpm, 40.0, 70.0};
    FO4HDR_CHECK(page.ResetEnabled("tone-mapper"));
    page.PressReset("tone-mapper");
    FO4HDR_CHECK(page.draft.colorMode == (ColorModeSettings{ColorMode::toneMapper, 100.0, 70.0}));
    // That Reset returned SDR's Method to Vanilla, which hides the rows.
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    page.draft.colorMode = {ColorMode::maxRgb, 40.0, 70.0};
    page.PressReset("tone-mapper");
    FO4HDR_CHECK(page.draft.colorMode == ColorModeSettings{});
}

}  // namespace

// Color Mode follows the looks in the Tone Mapper group of both profiles, hidden only for
// SDR's Vanilla; Amount shows once a mode replaces the tone mapper's color and Path to White
// only for MaxRGB. Reset all restores all three, and the group's Reset those it shows.
void TestColorModeRows()
{
    CheckColorModeRows(false);
    CheckColorModeRows(true);
    TestPage vanilla(BuildGlobalToneMappingPage, true);
    vanilla.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    vanilla.draft.colorMode.mode = ColorMode::maxRgb;
    FO4HDR_CHECK(!Shows(vanilla, "color-mode") && !Shows(vanilla, "color-mode-amount") &&
        !Shows(vanilla, "path-to-white"));
}

}  // namespace fo4hdr::tests
