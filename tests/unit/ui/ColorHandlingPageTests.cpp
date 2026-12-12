// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

namespace fo4hdr::tests {
namespace {

using enum ColorHandlingMethod;

// One profile's page with GT7: Amount shows once a method replaces the tone mapper's color
// and Path to White only for MaxRGB, and Reset all restores all three.
void CheckColorHandlingRows(bool sdr)
{
    TestPage page(BuildColorHandlingPage, sdr);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK((page.RowIds("master") == Ids{"color-handling-method"}) && page.RowIds("status").empty());
    page.draft.colorHandling.method = evils;
    FO4HDR_CHECK((page.RowIds("master") == Ids{"color-handling-method", "color-handling-amount"}));
    page.draft.colorHandling.method = maxRgb;
    FO4HDR_CHECK((page.RowIds("master") == Ids{"color-handling-method", "color-handling-amount", "path-to-white"}));
    page.draft.colorHandling = {lpm, 40.0, 70.0};
    page.ResetAll();
    FO4HDR_CHECK(page.draft.colorHandling == ColorHandlingSettings{});
}

// Global Tone Mapping's Method notes a method that replaces the tone mapper's color.
void CheckMethodNote(bool sdr)
{
    TestPage global(BuildGlobalToneMappingPage, sdr);
    global.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(!global.Noted("method"));
    global.draft.colorHandling = {maxRgb, 40.0, 25.0};
    FO4HDR_CHECK(global.Noted("method"));
    const auto note = global.Row("method").resolveFeedback();
    FO4HDR_CHECK(note && note->message == "Color Handling uses MaxRGB at 40%.");
    global.draft.colorHandling.amountPercent = 0.0;
    FO4HDR_CHECK(!global.Noted("method"));
}

}  // namespace

// Color Handling's page in both profiles; SDR's Vanilla hides its rows, says why, and
// leaves Method without a note.
void TestColorHandlingPage()
{
    CheckColorHandlingRows(false);
    CheckColorHandlingRows(true);
    CheckMethodNote(false);
    CheckMethodNote(true);
    {
        TestPage vanilla(BuildColorHandlingPage, true);
        vanilla.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
        vanilla.draft.colorHandling.method = maxRgb;
        FO4HDR_CHECK(vanilla.RowIds("master").empty() && (vanilla.RowIds("status") == Ids{"status-messages"}));
    }
    TestPage global(BuildGlobalToneMappingPage, true);
    global.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    global.draft.colorHandling.method = maxRgb;
    FO4HDR_CHECK(!global.Noted("method"));
}

}  // namespace fo4hdr::tests
