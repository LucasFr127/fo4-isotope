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

[[nodiscard]] double Shown(const TestPage& page, std::string_view row)
{
    return std::get<double>(page.Row(row).binding.get());
}

[[nodiscard]] const dmui::SettingsActionRow& Action(const TestPage& page, std::string_view id)
{
    return *std::ranges::find(page.Group("display-info").actionRows, id, &dmui::SettingsActionRow::id);
}

// Auto greys Peak Brightness, which then shows the display's peak and keeps its own value.
void TestAutoPeakRow()
{
    TestPage output(BuildOutputPage);
    FO4HDR_CHECK(!output.Enabled("display-peak") && Shown(output, "display-peak") == 1000.0);
    output.view.display.usablePeakNits = 430.0;
    FO4HDR_CHECK(Shown(output, "display-peak") == 430.0 && output.draft.displayPeakNits == 1000.0);
    output.draft.displayPeakAuto = false;
    FO4HDR_CHECK(output.Enabled("display-peak") && Shown(output, "display-peak") == 1000.0);

    // Reset all restores the greyed slider too.
    output.draft.displayPeakAuto = true;
    output.draft.displayPeakNits = 700.0;
    output.ResetAll();
    FO4HDR_CHECK(output.draft.displayPeakAuto && output.draft.displayPeakNits == 1000.0);
}

// The note is for a display that reports no usable peak, once HDR is shown: with HDR off in
// Windows no report counts.
void TestAutoPeakNote()
{
    TestPage output(BuildOutputPage);
    output.view.display.known = true;
    FO4HDR_CHECK(!output.Noted("display-peak-auto"));
    output.view.hdrActive = true;
    FO4HDR_CHECK(output.Noted("display-peak-auto"));
    output.view.display.usablePeakNits = 430.0;
    FO4HDR_CHECK(!output.Noted("display-peak-auto"));
    output.view.display.usablePeakNits.reset();
    output.draft.displayPeakAuto = false;
    FO4HDR_CHECK(!output.Noted("display-peak-auto"));
}

// Use Reported Peak sets the slider, so it shows only while the slider is in use.
void TestUseReportedPeak()
{
    TestPage output(BuildOutputPage);
    const auto& action = Action(output, "use-reported-peak");
    output.view.display.usablePeakNits = 430.0;
    FO4HDR_CHECK(!action.isVisible());
    output.draft.displayPeakAuto = false;
    FO4HDR_CHECK(action.isVisible());
    action.activate();
    FO4HDR_CHECK(output.draft.displayPeakNits == 430.0 && output.commitRequested);
    output.view.display.usablePeakNits.reset();
    FO4HDR_CHECK(!action.isVisible());
}

// A white level stops at the peak in use. On Auto another edit leaves a higher one alone, for a
// brighter display; without Auto, lowering the peak takes it along.
void TestWhiteLevelsAtPeak()
{
    TestPage output(BuildOutputPage);
    output.view.display.usablePeakNits = 430.0;
    output.draft.uiPaperWhiteNits = 500.0;
    RequestSettingsCommit();
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 500.0 && Shown(output, "ui-white") == 430.0);
    (void)output.Row("ui-white").binding.set(480.0);
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 430.0);
    output.view.display.sdrWhiteNits = 480.0F;
    Action(output, "use-windows-sdr-white").activate();
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 430.0);

    output.draft.displayPeakAuto = false;
    output.draft.displayPeakNits = 400.0;
    RequestSettingsCommit();
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 400.0);
}

}  // namespace

void TestOutputPage()
{
    TestAutoPeakRow();
    TestAutoPeakNote();
    TestUseReportedPeak();
    TestWhiteLevelsAtPeak();
}

}  // namespace fo4hdr::tests
