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

// Kinematic's and Dynamic's rows, and Cinematic DRT's, with its HDR Headroom pair in HDR,
// at Neutral, which has no Look Intensity.
[[nodiscard]] Ids BasecurveRows(std::string_view prefix, bool cinematic, bool sdr)
{
    if (!cinematic)
        return Prefixed(prefix,
            {"saturation-balance", "shadow-correction", "highlight-hue-sat", "highlight-roll-off"});
    auto rows = Prefixed(prefix, {"contrast", "highlight-gain", "saturation-balance",
        "highlight-hue-sat", "highlight-roll-off"});
    if (sdr) return rows;
    for (const auto& id : Prefixed(prefix, {"hdr-headroom-auto", "hdr-headroom"})) rows.push_back(id);
    return rows;
}

// Method lists the four.
void CheckMethodOptions(const TestPage& page)
{
    const auto& options = std::get<dmui::ChoiceSettingControl>(page.Row("method").control).options;
    for (const auto* value : {"kinematic", "dynamic", "cinematic-drt", "3dcf"})
        FO4HDR_CHECK(std::ranges::find(options, value, &dmui::ChoiceSettingOption::value) != options.end());
}

// While a base curve workflow is selected, its Look and settings rows show, Look
// Intensity first while a look other than Neutral is selected, as upstream's look opacity.
void CheckWorkflowRows(TestPage& page, ProductionToneMapperAlgorithm algorithm, std::string_view prefix, bool sdr)
{
    page.draft.productionAlgorithm = algorithm;
    auto rows = BasecurveRows(prefix, algorithm == cinematicDrt, sdr);
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == rows);
    auto& look = BasecurveWorkflowParameters(page.draft.toneMapperParameters, algorithm).look;
    look = BasecurveLook::soft;
    rows.insert(rows.begin(), std::string(prefix).append("look-intensity"));
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == rows);
    look = BasecurveLook::neutral;
    FO4HDR_CHECK(LookCount(page, std::string(prefix).append("look")) == kBasecurveLookCount);
    CheckFreeRows(page, rows);
}

// Cinematic DRT's HDR Headroom is greyed and shows the display's headroom while Auto HDR
// Headroom is on, and its own once it is off.
void CheckCinematicHeadroom(TestPage& page)
{
    page.draft.productionAlgorithm = cinematicDrt;
    const auto shown = [&page] { return std::get<double>(page.Row("cinematic-drt-hdr-headroom").binding.get()); };
    FO4HDR_CHECK(!page.Enabled("cinematic-drt-hdr-headroom"));
    FO4HDR_CHECK(std::abs(shown() - std::log2(1000.0 / 100.0)) < 1e-12);
    page.draft.toneMapperParameters.cinematicDrt.hdrHeadroomAuto = false;
    FO4HDR_CHECK(page.Enabled("cinematic-drt-hdr-headroom"));
    FO4HDR_CHECK(shown() == 2.0);
}

// Both profiles list the four and show each workflow's rows while it is selected.
void TestBasecurveRows()
{
    struct Workflow
    {
        ProductionToneMapperAlgorithm algorithm;
        std::string_view prefix;
    };
    constexpr std::array workflows{
        Workflow{kinematic, "kinematic-"}, Workflow{dynamic, "dynamic-"}, Workflow{cinematicDrt, "cinematic-drt-"}};
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildGlobalToneMappingPage, sdr);
        CheckMethodOptions(page);
        for (const auto& [algorithm, prefix] : workflows) CheckWorkflowRows(page, algorithm, prefix, sdr);
    }
    TestPage hdr(BuildGlobalToneMappingPage);
    CheckCinematicHeadroom(hdr);
}

// 3DCF's Look, settings group and Curve, Color and Gamut sections, every slider free;
// Look Intensity shows for a look other than Neutral, as upstream's, and is greyed at
// Monochrome, which has no look to blend.
void CheckDcfRows(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    for (const auto* group : {"3dcf-curve", "3dcf-color", "3dcf-gamut"}) FO4HDR_CHECK(page.RowIds(group).empty());
    page.draft.productionAlgorithm = dcf;
    FO4HDR_CHECK(LookCount(page, "3dcf-look") == kDcfLookCount);
    auto& look = page.draft.toneMapperParameters.dcf.look;
    const auto withoutLookIntensity = Prefixed("3dcf-", {"contrast", "curve-peak", "highlight-roll-off"});
    look = DcfLook::neutral;
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == withoutLookIntensity);
    for (const auto shown : {DcfLook::monochrome, DcfLook::soft})
    {
        look = shown;
        FO4HDR_CHECK(page.RowIds("tone-mapper-settings").front() == "3dcf-look-intensity");
        FO4HDR_CHECK(page.Enabled("3dcf-look-intensity") == (shown != DcfLook::monochrome));
    }
    const std::array sections{
        std::pair{"tone-mapper-settings",
            Prefixed("3dcf-", {"look-intensity", "contrast", "curve-peak", "highlight-roll-off"})},
        std::pair{"3dcf-curve", Prefixed("3dcf-", {"toe-power", "shoulder-power", "contrast-pivot", "gamma"})},
        std::pair{"3dcf-color",
            Prefixed("3dcf-", {"desaturation-threshold", "highlight-hue-rotation", "chromatic-boost", "vibrance"})},
        std::pair{"3dcf-gamut", Prefixed("3dcf-", {"gamut-knee", "gamut-steepness"})}};
    for (const auto& [group, rows] : sections)
    {
        FO4HDR_CHECK(page.RowIds(group) == rows);
        CheckFreeRows(page, rows);
    }
}

void TestDcfRows()
{
    for (const bool sdr : {false, true}) CheckDcfRows(sdr);
}

// Reset all restores only the selected workflow, and, in SDR, its own Weather Response.
void CheckResetAll(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto defaults = sdr ? DefaultSdrSettings() : HdrSettings{};
    auto& parameters = page.draft.toneMapperParameters;
    page.draft.productionAlgorithm = dynamic;
    parameters.dynamic.look = BasecurveLook::soft;
    parameters.dynamic.shadowCorrectionPercent = 110.0;
    parameters.kinematic.highlightRollOffPercent = 40.0;
    parameters.dcf.contrastPercent = 30.0;
    OperatorWeatherResponse(page.draft, dynamic) = !sdr;
    page.ResetAll();
    FO4HDR_CHECK(page.draft.productionAlgorithm == dynamic);
    FO4HDR_CHECK(parameters.dynamic == defaults.toneMapperParameters.dynamic);
    FO4HDR_CHECK(parameters.kinematic.highlightRollOffPercent == 40.0);
    FO4HDR_CHECK(parameters.dcf.contrastPercent == 30.0);
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, dynamic) == OperatorWeatherResponse(defaults, dynamic));
    page.draft.productionAlgorithm = dcf;
    page.ResetAll();
    FO4HDR_CHECK(parameters.dcf == defaults.toneMapperParameters.dcf);
    FO4HDR_CHECK(parameters.kinematic.highlightRollOffPercent == 40.0);
}

void TestLibreDtLabResetAll()
{
    for (const bool sdr : {false, true}) CheckResetAll(sdr);
}

}  // namespace

void TestLibreDtLabSettingsPages()
{
    TestBasecurveRows();
    TestDcfRows();
    TestLibreDtLabResetAll();
}

}  // namespace fo4hdr::tests
