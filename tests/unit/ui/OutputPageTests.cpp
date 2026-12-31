// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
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

[[nodiscard]] const ActionRow& Action(const TestPage& page, std::string_view id)
{
    return *std::ranges::find(page.Group("display-info").actionRows, id, &ActionRow::id);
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
    action.press();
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
    Action(output, "use-windows-sdr-white").press();
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 430.0);

    output.draft.displayPeakAuto = false;
    output.draft.displayPeakNits = 400.0;
    RequestSettingsCommit();
    FO4HDR_CHECK(output.draft.uiPaperWhiteNits == 400.0);
}

// The menu drops a held slider that is no longer drawn. That publishes as the release would have, once.
void TestDroppedSlider()
{
    TestPage output(BuildOutputPage);
    output.draft.displayPeakAuto = false;
    output.draft.uiPaperWhiteNits = 500.0;
    const auto& peak = output.Row("display-peak");
    (void)peak.binding.set(400.0);
    peak.afterEdit({400.0, true, false});
    FO4HDR_CHECK(SliderHeld() && !output.commitRequested);
    DropSlider(output.draft, output.commitRequested);
    FO4HDR_CHECK(!SliderHeld() && output.commitRequested && output.draft.uiPaperWhiteNits == 400.0);
    output.commitRequested = false;
    DropSlider(output.draft, output.commitRequested);
    FO4HDR_CHECK(!output.commitRequested);
}

// Pip-Boy Brightness ends the Brightness group in HDR and is all of it in SDR, which can only dim the screen. While
// another's tone map is shown, the row says that it has no effect.
void TestPipBoyRow(bool sdr)
{
    TestPage output(BuildOutputPage, sdr);
    FO4HDR_CHECK((output.GroupIds() == (sdr ? Ids{"presentation", "brightness"} :
                                              Ids{"presentation", "brightness", "display-info"})));
    FO4HDR_CHECK(output.RowIds("brightness").back() == "pip-boy-brightness" &&
        output.RowIds("brightness").size() == (sdr ? 1U : 5U));
    const auto& row = output.Row("pip-boy-brightness");
    const auto& slider = std::get<SliderControl>(row.control);
    FO4HDR_CHECK(slider.minimum == 25.0 && slider.maximum == (sdr ? 100.0 : 400.0) && slider.logarithmic == !sdr);
    (void)row.binding.set(60.0);
    FO4HDR_CHECK(output.draft.pipBoyBrightnessPercent == 60.0);
    output.ResetAll();
    FO4HDR_CHECK(output.draft.pipBoyBrightnessPercent == 100.0 && !output.Noted("pip-boy-brightness"));
    output.view.sdrModeReason = SdrModeReason::hostPresentsHdr;
    FO4HDR_CHECK(output.Noted("pip-boy-brightness"));
}

// High Precision and Dithering share one group. Dithering alone applies at once, so
// its reset asks the renderer to commit; Enable HDR's waits for the next start. SDR has
// no HDR10 output, so its Dithering text names only the buffers. A saved Hosted Presentation
// greys High Precision, which a hosted start ignores.
void TestPrecisionPage()
{
    TestPage precision(BuildPrecisionPage);
    FO4HDR_CHECK((precision.RowIds("bit-depth") == Ids{"high-precision", "dithering"}));
    FO4HDR_CHECK(precision.Enabled("high-precision") && !precision.Noted("high-precision"));
    FO4HDR_CHECK(precision.Row("dithering").description.contains("HDR10"));
    FO4HDR_CHECK(!TestPage(BuildPrecisionPage, true).Row("dithering").description.contains("HDR10"));
    FO4HDR_CHECK(precision.Enabled("dithering") && !precision.Noted("dithering"));
    precision.interfaceDraft.dithering = false;
    precision.interfaceDraft.highPrecision = true;
    FO4HDR_CHECK(precision.Noted("high-precision"));
    precision.ResetAll();
    FO4HDR_CHECK(precision.interfaceDraft.dithering && precision.commitRequested);
    FO4HDR_CHECK(!precision.interfaceDraft.highPrecision);
    precision.interfaceDraft.hostedPresentation = true;
    FO4HDR_CHECK(!precision.Enabled("high-precision") && precision.Noted("high-precision"));
    // Reset all takes it along all the same.
    precision.interfaceDraft.highPrecision = true;
    precision.ResetAll();
    FO4HDR_CHECK(!precision.interfaceDraft.highPrecision);

    TestPage output(BuildOutputPage);
    output.interfaceDraft.hdrEnabled = false;
    output.ResetRows({"hdr-enabled"});
    FO4HDR_CHECK(output.interfaceDraft.hdrEnabled && !output.commitRequested);
}

}  // namespace

void TestOutputPage()
{
    TestAutoPeakRow();
    TestAutoPeakNote();
    TestUseReportedPeak();
    TestWhiteLevelsAtPeak();
    TestDroppedSlider();
    TestPipBoyRow(false);
    TestPipBoyRow(true);
    TestPrecisionPage();
}

}  // namespace fo4hdr::tests
