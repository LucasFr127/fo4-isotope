// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <string>
#include <string_view>
#include <variant>

namespace fo4hdr::tests {
namespace {

using enum ColorProcessingMethod;

// One profile's page with GT7: Master holds Method and, in HDR, Gamut Expansion, and the
// method's own group, named after it, holds that method's own Amount once a method replaces the
// tone mapper's color, Path to White and Cross Saturation only for MaxRGB and the crosstalk only
// for LPM; Reset all restores every row, the other methods' hidden Amounts included.
void CheckColorProcessingRows(bool sdr)
{
    TestPage page(BuildColorProcessingPage, sdr);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    const auto master = sdr ? Ids{"color-processing-method"} : Ids{"color-processing-method", "gamut-expansion"};
    const auto settings = [&page, &master](ColorProcessingMethod method, std::string_view label) {
        page.draft.colorProcessing.method = method;
        auto& view = page.built.page;
        view.prepareView(view);
        FO4HDR_CHECK(page.RowIds("master") == master);
        FO4HDR_CHECK(page.Group("method-settings").label == label);
        return page.RowIds("method-settings");
    };
    FO4HDR_CHECK(settings(toneMapper, "Tone Mapper Settings").empty() && page.RowIds("status").empty());
    FO4HDR_CHECK((settings(evils, "EVILS Settings") == Ids{"evils-amount"}));
    FO4HDR_CHECK((settings(maxRgb, "MaxRGB Settings") == Ids{"maxrgb-amount", "path-to-white", "cross-saturation"}));
    FO4HDR_CHECK((settings(lpm, "LPM Settings") ==
        Ids{"lpm-amount", "crosstalk-red", "crosstalk-green", "crosstalk-blue"}));
    page.draft.colorProcessing = {lpm, 10.0, 40.0, 20.0, 70.0, 2.0, 0.5, 0.25, 1.0, sdr ? 100.0 : 50.0};
    page.ResetAll();
    FO4HDR_CHECK(page.draft.colorProcessing == ColorProcessingSettings{});
}

// Method lists Tone Mapper first and the methods alphabetically. Its description adds,
// below its own and the dots line, up to 200 characters on the selected method that never
// repeat its name; MaxRGB's names SDR white in SDR, where there is no peak.
void CheckMethodOptions(bool sdr)
{
    TestPage page(BuildColorProcessingPage, sdr);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    const auto& method = page.Row("color-processing-method");
    const std::string row = "Color handling used in place of the tone mapper's own. The methods take only "
                            "how the tone mapper renders gray and set each color's hue and saturation "
                            "themselves.\n\xEE\x88\x84\n";
    Ids labels;
    for (const auto& option : std::get<dmui::ChoiceSettingControl>(method.control).options)
    {
        labels.emplace_back(option.label);
        method.binding.set(option.value);
        const auto description = method.resolveDescription();
        FO4HDR_CHECK(description.starts_with(row));
        const auto own = std::string_view{description}.substr(row.size());
        FO4HDR_CHECK(!own.empty() && own.size() <= 200U);
        FO4HDR_CHECK(!own.contains(option.label));
    }
    FO4HDR_CHECK((labels == Ids{"Tone Mapper", "EVILS", "LPM", "MaxRGB"}));
    FO4HDR_CHECK(method.resolveDescription().contains(sdr ? "near SDR white," : "near the peak,"));
}

// Global Tone Mapping's Method notes a method that replaces the tone mapper's color, at its
// own Amount.
void CheckMethodNote(bool sdr)
{
    TestPage global(BuildGlobalToneMappingPage, sdr);
    global.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(!global.Noted("method"));
    global.draft.colorProcessing = {.method = maxRgb, .evilsAmountPercent = 0.0, .maxRgbAmountPercent = 40.0};
    FO4HDR_CHECK(global.Noted("method"));
    const auto note = global.Row("method").resolveFeedback();
    FO4HDR_CHECK(note && note->message == "Color Processing replaces the tone mapper's color handling with MaxRGB at 40%.");
    global.draft.colorProcessing.maxRgbAmountPercent = 0.0;
    FO4HDR_CHECK(!global.Noted("method"));
}

// Hosted Presentation greys Gamut Expansion with a note, and Reset all restores it even then.
void CheckHostedGamutExpansion()
{
    TestPage page(BuildColorProcessingPage);
    FO4HDR_CHECK(page.Enabled("gamut-expansion") && !page.Noted("gamut-expansion"));
    page.view.hostedHdr = true;
    page.draft.colorProcessing.gamutExpansionPercent = 40.0;
    FO4HDR_CHECK(!page.Enabled("gamut-expansion") && page.Noted("gamut-expansion"));
    page.ResetAll();
    FO4HDR_CHECK(page.draft.colorProcessing.gamutExpansionPercent == 100.0);
}

}  // namespace

// Color Processing's page in both profiles; SDR's Vanilla hides its rows, says why, and
// leaves Method without a note.
void TestColorProcessingPage()
{
    for (const bool sdr : {false, true})
    {
        CheckColorProcessingRows(sdr);
        CheckMethodOptions(sdr);
        CheckMethodNote(sdr);
    }
    CheckHostedGamutExpansion();
    {
        TestPage vanilla(BuildColorProcessingPage, true);
        vanilla.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
        vanilla.draft.colorProcessing.method = maxRgb;
        FO4HDR_CHECK(vanilla.RowIds("master").empty() && vanilla.RowIds("method-settings").empty() &&
            (vanilla.RowIds("status") == Ids{"status-messages"}));
    }
    TestPage global(BuildGlobalToneMappingPage, true);
    global.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    global.draft.colorProcessing.method = maxRgb;
    FO4HDR_CHECK(!global.Noted("method"));
}

}  // namespace fo4hdr::tests
