// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr::tests {

namespace {

using enum ProductionToneMapperAlgorithm;

[[nodiscard]] Ids Prefixed(std::string_view prefix, std::initializer_list<std::string_view> suffixes)
{
    Ids ids;
    for (const auto suffix : suffixes) ids.push_back(std::string(prefix).append(suffix));
    return ids;
}

// A slider without steps; other controls pass.
[[nodiscard]] bool IsFree(const dmui::SettingDescriptor& row)
{
    const auto* slider = std::get_if<dmui::DoubleSettingControl>(&row.control);
    return slider == nullptr || !slider->quantization.has_value();
}

// Every slider is free, except HDR Headroom's 0.1 steps.
void CheckFreeRows(const TestPage& page, const Ids& ids)
{
    for (const auto& id : ids) FO4HDR_CHECK(id.ends_with("hdr-headroom") || IsFree(page.Row(id)));
}

[[nodiscard]] std::size_t LookCount(const TestPage& page, std::string_view id)
{
    return std::get<dmui::ChoiceSettingControl>(page.Row(id).control).options.size();
}

// The base curve's shared rows as Kinematic and Dynamic show them, and Cinematic DRT with
// its HDR Headroom pair in HDR, at Neutral, which has no Look Intensity.
[[nodiscard]] Ids BasecurveRows(bool cinematic, bool sdr)
{
    auto rows = Prefixed("base-curve-", {"highlight-gain", cinematic ? "contrast" : "shadow-correction",
        "saturation-boost", "saturation-balance", "highlight-hue-sat", "highlight-roll-off"});
    if (!cinematic || sdr) return rows;
    for (const auto& id : Prefixed("base-curve-", {"hdr-headroom-auto", "hdr-headroom"})) rows.push_back(id);
    return rows;
}

// The base curve's Gamut section, upstream's without its purity boost, which all three
// workflows show.
[[nodiscard]] Ids BasecurveGamutRows()
{
    return Prefixed("base-curve-", {"gamut-compression", "cyan-threshold", "magenta-threshold", "yellow-threshold",
        "cyan-limit", "magenta-limit", "yellow-limit"});
}

// Method lists the four.
void CheckMethodOptions(const TestPage& page)
{
    const auto& options = std::get<dmui::ChoiceSettingControl>(page.Row("method").control).options;
    for (const auto* value : {"kinematic", "dynamic", "cinematic-drt", "3dcf"})
        FO4HDR_CHECK(std::ranges::find(options, value, &dmui::ChoiceSettingOption::value) != options.end());
}

// While a base curve workflow is selected, the shared Look, settings and Gamut rows show,
// Look Intensity first while a look other than Neutral is selected, as upstream's look
// opacity.
void CheckWorkflowRows(TestPage& page, ProductionToneMapperAlgorithm algorithm, bool sdr)
{
    page.draft.productionAlgorithm = algorithm;
    auto rows = BasecurveRows(algorithm == cinematicDrt, sdr);
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == rows);
    FO4HDR_CHECK(page.RowIds("base-curve-gamut") == BasecurveGamutRows());
    CheckFreeRows(page, BasecurveGamutRows());
    auto& look = page.draft.toneMapperParameters.baseCurve.look;
    look = BasecurveLook::soft;
    rows.insert(rows.begin(), "base-curve-look-intensity");
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == rows);
    look = BasecurveLook::neutral;
    FO4HDR_CHECK(LookCount(page, "base-curve-look") == kBasecurveLookCount);
    CheckFreeRows(page, rows);
}

// Highlight Gain's, Saturation Boost's, Highlight Hue/Sat's and Highlight Roll-off's
// descriptions follow the workflow, where the same value means something else.
void CheckWorkflowDescriptions(TestPage& page)
{
    const auto description = [&page](ProductionToneMapperAlgorithm algorithm, std::string_view id) {
        page.draft.productionAlgorithm = algorithm;
        return page.Row(id).resolveDescription();
    };
    FO4HDR_CHECK(description(kinematic, "base-curve-highlight-gain").ends_with("0% leaves it unchanged."));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-gain").ends_with("Cinematic DRT's own."));
    FO4HDR_CHECK(description(dynamic, "base-curve-highlight-roll-off").contains("gray"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-roll-off").contains("to white"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-hue-sat").starts_with("How much color"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-saturation-boost").contains("mid-tones and muted colors"));
    FO4HDR_CHECK(!description(kinematic, "base-curve-saturation-boost").contains("mid-tones"));
}

// Cinematic DRT's HDR Headroom is greyed and shows the display's headroom while Auto HDR
// Headroom is on, and its own once it is off.
void CheckCinematicHeadroom(TestPage& page)
{
    page.draft.productionAlgorithm = cinematicDrt;
    const auto shown = [&page] { return std::get<double>(page.Row("base-curve-hdr-headroom").binding.get()); };
    FO4HDR_CHECK(!page.Enabled("base-curve-hdr-headroom"));
    FO4HDR_CHECK(std::abs(shown() - std::log2(1000.0 / 100.0)) < 1e-12);
    page.draft.toneMapperParameters.baseCurve.hdrHeadroomAuto = false;
    FO4HDR_CHECK(page.Enabled("base-curve-hdr-headroom"));
    FO4HDR_CHECK(shown() == 2.0);
}

// Both profiles list the four and show the shared rows while a workflow is selected.
void TestBasecurveRows()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildGlobalToneMappingPage, sdr);
        CheckMethodOptions(page);
        FO4HDR_CHECK(page.RowIds("base-curve-gamut").empty());
        FO4HDR_CHECK(!page.Group("base-curve-gamut").expanded);
        for (const auto algorithm : {kinematic, dynamic, cinematicDrt}) CheckWorkflowRows(page, algorithm, sdr);
        CheckWorkflowDescriptions(page);
    }
    TestPage hdr(BuildGlobalToneMappingPage);
    CheckCinematicHeadroom(hdr);
}

// Upstream's switching rules: moving Method into Cinematic DRT from Kinematic or Dynamic
// turns Highlight Roll-off off, and moving it out returns Shadow Correction to its
// default; between Kinematic and Dynamic, and from another tone mapper, every value stays.
void CheckWorkflowSwitch(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto& baseCurve = page.draft.toneMapperParameters.baseCurve;
    const auto select = [&page](const char* key) { (void)page.Row("method").binding.set(std::string{key}); };
    select("kinematic");
    baseCurve.highlightRollOffPercent = 40.0;
    baseCurve.shadowCorrectionPercent = 30.0;
    baseCurve.saturationBalancePercent = -10.0;
    select("dynamic");
    FO4HDR_CHECK(baseCurve.highlightRollOffPercent == 40.0 && baseCurve.shadowCorrectionPercent == 30.0);
    select("cinematic-drt");
    FO4HDR_CHECK(baseCurve.highlightRollOffPercent == 0.0 && baseCurve.shadowCorrectionPercent == 30.0);
    baseCurve.highlightRollOffPercent = 25.0;
    select("kinematic");
    FO4HDR_CHECK(baseCurve.shadowCorrectionPercent == 0.0 && baseCurve.highlightRollOffPercent == 25.0);
    FO4HDR_CHECK(baseCurve.saturationBalancePercent == -10.0);
    select("gt7");
    baseCurve.highlightRollOffPercent = 40.0;
    select("cinematic-drt");
    FO4HDR_CHECK(baseCurve.highlightRollOffPercent == 40.0);
}

void TestBasecurveWorkflowSwitch()
{
    for (const bool sdr : {false, true}) CheckWorkflowSwitch(sdr);
}

// 3DCF's Look, then its Tone, Colors and Advanced sections, upstream's tabs, the first two
// open and Advanced collapsed, every slider free; the tone mapper's settings group holds
// none of its rows. Look Intensity shows for a look other than Neutral, as upstream's,
// and is greyed at Monochrome, which has no look to blend.
void CheckDcfRows(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    for (const auto* group : {"3dcf-tone", "3dcf-colors", "3dcf-advanced"}) FO4HDR_CHECK(page.RowIds(group).empty());
    page.draft.productionAlgorithm = dcf;
    FO4HDR_CHECK(page.RowIds("base-curve-gamut").empty());
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings").empty());
    FO4HDR_CHECK(LookCount(page, "3dcf-look") == kDcfLookCount);
    auto& look = page.draft.toneMapperParameters.dcf.look;
    auto colors = Prefixed("3dcf-",
        {"vibrance", "chromatic-boost", "highlight-hue-rotation", "highlight-roll-off", "desaturation-threshold"});
    look = DcfLook::neutral;
    FO4HDR_CHECK(page.RowIds("3dcf-colors") == colors);
    colors.insert(colors.begin(), "3dcf-look-intensity");
    for (const auto shown : {DcfLook::monochrome, DcfLook::soft})
    {
        look = shown;
        FO4HDR_CHECK(page.RowIds("3dcf-colors") == colors);
        FO4HDR_CHECK(page.Enabled("3dcf-look-intensity") == (shown != DcfLook::monochrome));
    }
    const std::array sections{
        std::pair{"3dcf-tone",
            Prefixed("3dcf-", {"curve-peak", "contrast", "contrast-pivot", "shoulder-power", "toe-power", "gamma"})},
        std::pair{"3dcf-colors", colors},
        std::pair{"3dcf-advanced", Prefixed("3dcf-", {"gamut-knee", "gamut-steepness"})}};
    for (const auto& [group, rows] : sections)
    {
        FO4HDR_CHECK(page.RowIds(group) == rows);
        FO4HDR_CHECK(page.Group(group).expanded == (std::string_view(group) != "3dcf-advanced"));
        CheckFreeRows(page, rows);
    }
}

void TestDcfRows()
{
    for (const bool sdr : {false, true}) CheckDcfRows(sdr);
}

// Reset all restores only the selected tone mapper: for a workflow, the base curve's shared
// settings and, in SDR, its one Weather Response switch, which all three workflows share.
void CheckResetAll(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto defaults = sdr ? DefaultSdrSettings() : HdrSettings{};
    auto& parameters = page.draft.toneMapperParameters;
    page.draft.productionAlgorithm = dynamic;
    parameters.baseCurve.look = BasecurveLook::soft;
    parameters.baseCurve.shadowCorrectionPercent = 10.0;
    parameters.baseCurve.gamutCompressionPercent = 50.0;
    parameters.baseCurve.magentaLimitPercent = 60.0;
    parameters.dcf.contrastPercent = 30.0;
    OperatorWeatherResponse(page.draft, dynamic) = !sdr;
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, kinematic) == !sdr);
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, cinematicDrt) == !sdr);
    page.ResetAll();
    FO4HDR_CHECK(page.draft.productionAlgorithm == dynamic);
    FO4HDR_CHECK(parameters.baseCurve == defaults.toneMapperParameters.baseCurve);
    FO4HDR_CHECK(parameters.dcf.contrastPercent == 30.0);
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, cinematicDrt) == OperatorWeatherResponse(defaults, kinematic));
    page.draft.productionAlgorithm = dcf;
    parameters.baseCurve.highlightRollOffPercent = 40.0;
    page.ResetAll();
    FO4HDR_CHECK(parameters.dcf == defaults.toneMapperParameters.dcf);
    FO4HDR_CHECK(parameters.baseCurve.highlightRollOffPercent == 40.0);
}

void TestLibreDtLabResetAll()
{
    for (const bool sdr : {false, true}) CheckResetAll(sdr);
}

}  // namespace

void TestLibreDtLabSettingsPages()
{
    TestBasecurveRows();
    TestBasecurveWorkflowSwitch();
    TestDcfRows();
    TestLibreDtLabResetAll();
}

}  // namespace fo4hdr::tests
