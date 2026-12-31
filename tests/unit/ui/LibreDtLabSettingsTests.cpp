// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "FO4Isotope/tonemap/BasecurveCurve.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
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

// Presses Point's plus or minus; false where it is greyed.
[[nodiscard]] bool PressCount(std::size_t count)
{
    if (!BasecurveTakesPointCount(count)) return false;
    SetBasecurvePointCount(count);
    return true;
}
[[nodiscard]] bool PressPlus() { return PressCount(ShownBasecurveCurve().curvePointCount + 1U); }
[[nodiscard]] bool PressMinus() { return PressCount(ShownBasecurveCurve().curvePointCount - 1U); }

// A slider without steps; other controls pass.
[[nodiscard]] bool IsFree(const SettingRow& row)
{
    const auto* slider = std::get_if<SliderControl>(&row.control);
    return slider == nullptr || slider->step == 0.0;
}

// Every slider is free, except HDR Headroom's 0.1 steps.
void CheckFreeRows(const TestPage& page, const Ids& ids)
{
    for (const auto& id : ids) FO4HDR_CHECK(id.ends_with("hdr-headroom") || IsFree(page.Row(id)));
}

[[nodiscard]] std::size_t LookCount(const TestPage& page, std::string_view id)
{
    return std::get<ChoiceControl>(page.Row(id).control).options.size();
}

// The base curve's Tone section as Kinematic and Dynamic show it, or as Cinematic DRT does.
[[nodiscard]] Ids BasecurveToneRows(bool cinematic)
{
    return Prefixed("base-curve-", {"highlight-gain", cinematic ? "contrast" : "shadow-correction"});
}

// The settings group's own rows: Cinematic DRT's HDR Headroom pair, in HDR.
[[nodiscard]] Ids BasecurveHdrRows(bool cinematic, bool sdr)
{
    if (!cinematic || sdr) return {};
    return Prefixed("base-curve-", {"hdr-headroom-auto", "hdr-headroom"});
}

// The base curve's Gamut section, upstream's without its purity boost, which all three
// workflows show, then Kinematic's and Dynamic's Preserve Color.
[[nodiscard]] Ids BasecurveGamutRows(bool cinematic)
{
    auto rows = Prefixed("base-curve-", {"gamut-compression", "cyan-threshold", "magenta-threshold",
        "yellow-threshold", "cyan-limit", "magenta-limit", "yellow-limit"});
    if (!cinematic) rows.emplace_back("base-curve-preserve-color");
    return rows;
}

// Whether a group shows a row.
[[nodiscard]] bool ShowsRow(const TestPage& page, std::string_view group, std::string_view id)
{
    const auto rows = page.RowIds(group);
    return std::ranges::find(rows, id) != rows.end();
}

// The Curve section, open as upstream always shows its graph: under it Point, whose buttons
// carry plus and minus in place of Add Point and Remove Point rows, then Input and Output with
// free sliders and Resets of their own.
void CheckCurveRows(const TestPage& page)
{
    const auto inputs = Prefixed("base-curve-", {"point-input", "point-output"});
    FO4HDR_CHECK(page.RowIds("base-curve-curve") == Prefixed("base-curve-", {"point", "point-input", "point-output"}));
    FO4HDR_CHECK(page.Group("base-curve-curve").expanded);
    CheckFreeRows(page, inputs);
    FO4HDR_CHECK(page.Group("base-curve-curve").actionRows.empty());
    for (const auto& id : inputs) FO4HDR_CHECK(page.Row(id).hasReset);
}

// Method lists Basecurve once, for its three workflows, and 3DCF.
void CheckMethodOptions(const TestPage& page)
{
    const auto& options = std::get<ChoiceControl>(page.Row("method").control).options;
    const auto offers = [&options](std::string_view value) {
        return std::ranges::find(options, value, &ChoiceOption::key) != options.end();
    };
    FO4HDR_CHECK(offers("basecurve") && offers("3dcf"));
    for (const auto* workflow : {"kinematic", "dynamic", "cinematic-drt"}) FO4HDR_CHECK(!offers(workflow));
}

// While a base curve workflow is selected, Method shows Basecurve, and the Look group
// shows Workflow, with the workflow, the shared Look and its Look Intensity, upstream's look
// opacity, greyed at Neutral, whose matrix is the identity. The shared rows follow in the
// Tone, Colors and Gamut sections, Gamut collapsed, and the settings group holds only Cinematic
// DRT's HDR Headroom pair.
void CheckWorkflowRows(TestPage& page, ProductionToneMapperAlgorithm algorithm, bool sdr)
{
    const auto cinematic = algorithm == cinematicDrt;
    page.draft.productionAlgorithm = algorithm;
    page.draft.toneMapperParameters.baseCurve.workflow = BasecurveWorkflowOf(algorithm);
    FO4HDR_CHECK(std::get<std::string>(page.Row("method").binding.get()) == "basecurve");
    const Ids lookRows{"base-curve-workflow", "base-curve-look", "base-curve-look-intensity"};
    FO4HDR_CHECK(page.RowIds("tone-mapper-look") == lookRows && !page.Enabled("base-curve-look-intensity"));
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings") == BasecurveHdrRows(cinematic, sdr));
    CheckCurveRows(page);
    const std::array sections{std::pair{"base-curve-tone", BasecurveToneRows(cinematic)},
        std::pair{"base-curve-colors", Prefixed("base-curve-",
            {"saturation-boost", "saturation-balance", "highlight-hue-sat", "highlight-roll-off"})},
        std::pair{"base-curve-gamut", BasecurveGamutRows(cinematic)}};
    for (const auto& [group, rows] : sections)
    {
        FO4HDR_CHECK(page.RowIds(group) == rows);
        FO4HDR_CHECK(page.Group(group).expanded == (std::string_view(group) != "base-curve-gamut"));
        CheckFreeRows(page, rows);
    }
    auto& look = page.draft.toneMapperParameters.baseCurve.look;
    look = BasecurveLook::soft;
    FO4HDR_CHECK(page.RowIds("tone-mapper-look") == lookRows);
    FO4HDR_CHECK(page.Enabled("base-curve-look-intensity"));
    look = BasecurveLook::neutral;
    FO4HDR_CHECK(LookCount(page, "base-curve-look") == kBasecurveLookCount);
    CheckFreeRows(page, lookRows);
    CheckFreeRows(page, BasecurveHdrRows(cinematic, sdr));
}

// Highlight Gain's, Saturation Boost's, Highlight Hue/Sat's and Highlight Roll-off's
// descriptions follow the workflow, where the same value means something else.
void CheckWorkflowDescriptions(TestPage& page)
{
    const auto description = [&page](ProductionToneMapperAlgorithm algorithm, std::string_view id) {
        page.draft.productionAlgorithm = algorithm;
        return page.Row(id).descriptionNow();
    };
    FO4HDR_CHECK(description(kinematic, "base-curve-highlight-gain").ends_with("0% leaves it unchanged."));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-gain").ends_with("Cinematic DRT's own."));
    FO4HDR_CHECK(description(dynamic, "base-curve-highlight-roll-off").contains("gray"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-roll-off").contains("to white"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-highlight-hue-sat").starts_with("How much color"));
    FO4HDR_CHECK(description(cinematicDrt, "base-curve-saturation-boost").contains("midtones and muted colors"));
    FO4HDR_CHECK(!description(kinematic, "base-curve-saturation-boost").contains("midtones"));
}

// Workflow's description adds, below its own and the dots line, up to 200 characters on the
// selected workflow that never repeat its name, as its option does.
void CheckWorkflowTexts(TestPage& page)
{
    const std::string row = "How Basecurve fits scene colors and highlights to the display.\n\xEE\x88\x84\n";
    const auto& workflow = page.Row("base-curve-workflow");
    for (const auto& option : std::get<ChoiceControl>(workflow.control).options)
    {
        (void)workflow.binding.set(option.key);
        const auto description = workflow.descriptionNow();
        FO4HDR_CHECK(description.starts_with(row));
        const auto own = std::string_view{description}.substr(row.size());
        FO4HDR_CHECK(!own.empty() && own.size() <= 200U && own == option.description);
        FO4HDR_CHECK(!own.contains(option.label));
    }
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
        FO4HDR_CHECK(!ShowsRow(page, "tone-mapper-look", "base-curve-workflow"));
        FO4HDR_CHECK(page.RowIds("base-curve-gamut").empty());
        FO4HDR_CHECK(!page.Group("base-curve-gamut").expanded);
        for (const auto algorithm : {kinematic, dynamic, cinematicDrt}) CheckWorkflowRows(page, algorithm, sdr);
        CheckWorkflowDescriptions(page);
        CheckWorkflowTexts(page);
    }
    TestPage hdr(BuildGlobalToneMappingPage);
    CheckCinematicHeadroom(hdr);
}

// Choosing Basecurve runs its Workflow, Dynamic at first, and Workflow selects
// the workflow under upstream's switching rules: moving into Cinematic DRT from Kinematic
// or Dynamic turns Highlight Roll-off off, and moving out returns Shadow Correction to its
// default; between Kinematic and Dynamic every value stays. Leaving for another tone mapper
// and coming back returns to the same workflow with every value kept.
void CheckWorkflowSwitch(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto& baseCurve = page.draft.toneMapperParameters.baseCurve;
    const auto method = [&page](const char* key) { (void)page.Row("method").binding.set(std::string{key}); };
    const auto workflow = [&page](const char* key) {
        (void)page.Row("base-curve-workflow").binding.set(std::string{key});
    };
    method("basecurve");
    FO4HDR_CHECK(page.draft.productionAlgorithm == dynamic);
    workflow("kinematic");
    FO4HDR_CHECK(page.draft.productionAlgorithm == kinematic);
    FO4HDR_CHECK(page.Row("base-curve-workflow").descriptionNow().contains("Narkowicz"));
    baseCurve.highlightRollOffPercent = 40.0;
    baseCurve.shadowCorrectionPercent = 30.0;
    baseCurve.saturationBalancePercent = -10.0;
    workflow("dynamic");
    FO4HDR_CHECK(baseCurve.highlightRollOffPercent == 40.0 && baseCurve.shadowCorrectionPercent == 30.0);
    workflow("cinematic-drt");
    FO4HDR_CHECK(baseCurve.highlightRollOffPercent == 0.0 && baseCurve.shadowCorrectionPercent == 30.0);
    baseCurve.highlightRollOffPercent = 25.0;
    workflow("kinematic");
    FO4HDR_CHECK(baseCurve.shadowCorrectionPercent == 0.0 && baseCurve.highlightRollOffPercent == 25.0);
    FO4HDR_CHECK(baseCurve.saturationBalancePercent == -10.0);
    FO4HDR_CHECK(std::get<std::string>(page.Row("method").binding.get()) == "basecurve");
    method("gt7");
    baseCurve.highlightRollOffPercent = 40.0;
    method("basecurve");
    FO4HDR_CHECK(page.draft.productionAlgorithm == kinematic && baseCurve.highlightRollOffPercent == 40.0);
}

void TestBasecurveWorkflowSwitch()
{
    for (const bool sdr : {false, true}) CheckWorkflowSwitch(sdr);
}

// 3DCF's Look group, then its Tone, Colors and Gamut sections, upstream's tabs, the first
// two open and Gamut collapsed, ending with Preserve Color, every slider free; the tone
// mapper's settings group holds none of its rows. The Look group's Look Intensity, upstream's
// look opacity, is greyed at Neutral and Monochrome, which have no look to blend.
void CheckDcfRows(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    for (const auto* group : {"3dcf-tone", "3dcf-colors", "3dcf-gamut"}) FO4HDR_CHECK(page.RowIds(group).empty());
    page.draft.productionAlgorithm = dcf;
    FO4HDR_CHECK(page.RowIds("base-curve-gamut").empty());
    FO4HDR_CHECK(page.RowIds("tone-mapper-settings").empty());
    FO4HDR_CHECK(LookCount(page, "3dcf-look") == kDcfLookCount);
    auto& look = page.draft.toneMapperParameters.dcf.look;
    const auto colors = Prefixed("3dcf-",
        {"vibrance", "chromatic-boost", "highlight-hue-rotation", "highlight-roll-off", "desaturation-threshold"});
    const Ids lookRows{"3dcf-look", "3dcf-look-intensity"};
    for (const auto shown : {DcfLook::neutral, DcfLook::monochrome, DcfLook::soft})
    {
        look = shown;
        FO4HDR_CHECK(page.RowIds("tone-mapper-look") == lookRows);
        FO4HDR_CHECK(page.Enabled("3dcf-look-intensity") == (shown == DcfLook::soft));
    }
    CheckFreeRows(page, lookRows);
    const std::array sections{
        std::pair{"3dcf-tone",
            Prefixed("3dcf-", {"curve-peak", "contrast", "contrast-pivot", "shoulder-power", "toe-power", "gamma"})},
        std::pair{"3dcf-colors", colors},
        std::pair{"3dcf-gamut", Prefixed("3dcf-", {"gamut-knee", "gamut-steepness", "preserve-color"})}};
    for (const auto& [group, rows] : sections)
    {
        FO4HDR_CHECK(page.RowIds(group) == rows);
        FO4HDR_CHECK(page.Group(group).expanded == (std::string_view(group) != "3dcf-gamut"));
        CheckFreeRows(page, rows);
    }
}

void TestDcfRows()
{
    for (const bool sdr : {false, true}) CheckDcfRows(sdr);
}

// Reset all restores only the selected tone mapper: for a workflow, Basecurve's
// shared settings, its Workflow included, and, in SDR, its one Weather Response switch,
// which all three workflows share and show.
void CheckResetAll(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto defaults = sdr ? DefaultSdrSettings() : HdrSettings{};
    auto& parameters = page.draft.toneMapperParameters;
    page.draft.productionAlgorithm = cinematicDrt;
    parameters.baseCurve.workflow = BasecurveWorkflow::cinematicDrt;
    FO4HDR_CHECK(ShowsRow(page, "master", "sdr-weather-response-basecurve") == sdr);
    parameters.baseCurve.look = BasecurveLook::soft;
    parameters.baseCurve.shadowCorrectionPercent = 10.0;
    parameters.baseCurve.gamutCompressionPercent = 50.0;
    parameters.baseCurve.magentaLimitPercent = 60.0;
    parameters.baseCurve.preserveColor = true;
    parameters.dcf.contrastPercent = 30.0;
    OperatorWeatherResponse(page.draft, cinematicDrt) = !sdr;
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, kinematic) == !sdr);
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, dynamic) == !sdr);
    page.ResetAll();
    FO4HDR_CHECK(page.draft.productionAlgorithm == dynamic);
    FO4HDR_CHECK(parameters.baseCurve == defaults.toneMapperParameters.baseCurve);
    FO4HDR_CHECK(parameters.dcf.contrastPercent == 30.0);
    FO4HDR_CHECK(OperatorWeatherResponse(page.draft, dynamic) == OperatorWeatherResponse(defaults, kinematic));
    page.draft.productionAlgorithm = dcf;
    parameters.baseCurve.highlightRollOffPercent = 40.0;
    parameters.dcf.preserveColor = true;
    page.ResetAll();
    FO4HDR_CHECK(parameters.dcf == defaults.toneMapperParameters.dcf);
    FO4HDR_CHECK(parameters.baseCurve.highlightRollOffPercent == 40.0);
}

// Each section's Reset restores Preserve Color with its other rows: Basecurve's Gamut
// section for Kinematic and Dynamic, and 3DCF's Gamut section. The settings panel's Reset
// restores every subsection of the selected tone mapper and leaves the others' hidden rows.
void CheckPreserveColorResets(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    auto& parameters = page.draft.toneMapperParameters;
    for (const auto algorithm : {kinematic, dynamic})
    {
        page.draft.productionAlgorithm = algorithm;
        parameters.baseCurve.workflow = BasecurveWorkflowOf(algorithm);
        parameters.baseCurve.preserveColor = true;
        page.PressReset("base-curve-gamut");
        FO4HDR_CHECK(!parameters.baseCurve.preserveColor);
    }
    page.draft.productionAlgorithm = dcf;
    parameters.dcf.preserveColor = true;
    page.PressReset("3dcf-gamut");
    FO4HDR_CHECK(!parameters.dcf.preserveColor);
    parameters.dcf.contrastPercent = 30.0;
    parameters.dcf.vibrancePercent = 20.0;
    parameters.baseCurve.highlightGainPercent = 10.0;
    page.PressPanelReset("tone-mapper-settings");
    FO4HDR_CHECK(parameters.dcf == (sdr ? DefaultSdrSettings() : HdrSettings{}).toneMapperParameters.dcf);
    FO4HDR_CHECK(parameters.baseCurve.highlightGainPercent == 10.0);
}

void TestLibreDtLabResetAll()
{
    for (const bool sdr : {false, true})
    {
        CheckResetAll(sdr);
        CheckPreserveColorResets(sdr);
    }
}

[[nodiscard]] std::string Feedback(const TestPage& page, std::string_view id)
{
    const auto note = page.Row(id).noteNow();
    return note ? note->text : std::string{};
}

// Point selects the point Input and Output move; Input greys at the ends and reads its level in
// stops from middle gray.
void CheckCurveSelection(TestPage& page)
{
    auto& view = page.built;
    const auto& point = page.Row("base-curve-point");
    (void)point.binding.set(std::string{"2"});
    view.prepare(view);
    FO4HDR_CHECK(page.Enabled("base-curve-point-input"));
    FO4HDR_CHECK(Feedback(page, "base-curve-point-input") == "2.2 stops above middle gray.");
    (void)point.binding.set(std::string{"1"});
    FO4HDR_CHECK(!page.Enabled("base-curve-point-input"));
    FO4HDR_CHECK(Feedback(page, "base-curve-point-input") == "Black.");
}

// Plus adds a point and spaces the points evenly, keeping the selection, and publishes it;
// Output then stops where the curve would fall, the prepared range ending there, and minus goes
// back to three points at their places.
void CheckCurveEdits(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    (void)page.Row("base-curve-point").binding.set(std::string{"2"});
    (void)page.Row("base-curve-point-output").binding.set(60.0);
    FO4HDR_CHECK(curve.curvePoints[1].outputPercent == 60.0);
    page.commitRequested = false;
    FO4HDR_CHECK(PressPlus() && page.commitRequested);
    FO4HDR_CHECK(curve.curvePointCount == 4U && curve.curvePoints[1].inputPercent == 100.0 / 3.0);
    FO4HDR_CHECK(std::get<std::string>(page.Row("base-curve-point").binding.get()) == "2");
    const auto output = std::get<double>(page.Row("base-curve-point-output").binding.set(100.0));
    FO4HDR_CHECK(output < 100.0 && BasecurveCurveRises(curve));
    view.prepare(view);
    const auto& slider = std::get<SliderControl>(page.Row("base-curve-point-output").control);
    FO4HDR_CHECK(std::abs(slider.maximum - output) <= 1e-6);
    FO4HDR_CHECK(PressMinus());
    FO4HDR_CHECK(curve.curvePointCount == 3U && curve.curvePoints[1].inputPercent == 50.0);
}

// Point's own Reset goes back to three points read off the curve, and from three to the straight line.
// Each selects point 2.
void CheckPointReset(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    const auto& point = page.Row("base-curve-point");
    const auto key = [&point] { return std::get<std::string>(point.binding.get()); };
    (void)page.Row("base-curve-point-output").binding.set(70.0);
    FO4HDR_CHECK(PressPlus() && PressPlus() && curve.curvePointCount == 5U);
    (void)point.binding.set(std::string{"4"});
    ResetBasecurvePoint(point);
    FO4HDR_CHECK(key() == "2" && curve.curvePointCount == 3U && curve.curvePoints[1].inputPercent == 50.0);
    FO4HDR_CHECK(SettingChanged(point));
    (void)point.binding.set(std::string{"3"});
    ResetBasecurvePoint(point);
    FO4HDR_CHECK(key() == "2" && curve.curvePoints == straight.curvePoints && !SettingChanged(point));
}

// The section's and the panel's Reset restore the straight line and publish it. With another
// tone mapper the section hides and the panel's Reset leaves the curve, which Revert restores.
void CheckCurveResets(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    const auto bend = [&page] { (void)page.Row("base-curve-point-output").binding.set(70.0); };
    bend();
    page.commitRequested = false;
    FO4HDR_CHECK(page.ResetEnabled("base-curve-curve"));
    page.PressReset("base-curve-curve");
    FO4HDR_CHECK(curve.curvePoints == straight.curvePoints && curve.curvePointCount == straight.curvePointCount);
    FO4HDR_CHECK(page.commitRequested);
    FO4HDR_CHECK(std::get<std::string>(page.Row("base-curve-point").binding.get()) == "2");
    FO4HDR_CHECK(!page.ResetEnabled("base-curve-curve"));
    bend();
    page.PressPanelReset("tone-mapper-settings");
    FO4HDR_CHECK(curve.curvePoints == straight.curvePoints);
    bend();
    page.draft.productionAlgorithm = dcf;
    FO4HDR_CHECK(page.RowIds("base-curve-curve").empty());
    page.PressPanelReset("tone-mapper-settings");
    FO4HDR_CHECK(curve.curvePoints[1].outputPercent == 70.0);
    Revert(page.built);
    FO4HDR_CHECK(curve.curvePoints == straight.curvePoints);
}

[[nodiscard]] double Maximum(const TestPage& page, std::string_view id)
{
    return std::get<SliderControl>(page.Row(id).control).maximum;
}

// Opens or folds the Curve section, as its heading does.
void SetCurveOpen(TestPage& page, bool open)
{
    auto& groups = page.built.groups;
    const auto found = std::ranges::find(groups, std::string_view{"base-curve-curve"}, &SettingGroup::id);
    if (found != groups.end()) found->expanded = open;
}

// While a drag moves Output, its range stays as the drag found it, so it can't shift under the
// pointer; the release, or a page opening or closing, which ends any drag, brings it up to
// date. A folded section's limits stay current too, as a search shows its rows.
void CheckDragHoldsRange(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    const auto bend = [&curve, &view](double output) {
        curve.curvePoints[2].outputPercent = output;
        view.prepare(view);
    };
    curve.curvePoints = {{{0.0, 0.0}, {30.0, 30.0}, {60.0, 60.0}, {100.0, 100.0}}};
    curve.curvePointCount = 4;
    (void)page.Row("base-curve-point").binding.set(std::string{"2"});
    view.prepare(view);
    const double found = Maximum(page, "base-curve-point-output");
    const auto& output = page.Row("base-curve-point-output");
    output.afterEdit({found, true, false});
    bend(80.0);
    FO4HDR_CHECK(Maximum(page, "base-curve-point-output") == found);
    output.afterEdit({found, false, true});
    view.prepare(view);
    FO4HDR_CHECK(Maximum(page, "base-curve-point-output") != found);
    output.afterEdit({found, true, false});
    DropSlider(page.draft, page.commitRequested);
    EndBasecurveCurveDrag();
    bend(60.0);
    FO4HDR_CHECK(Maximum(page, "base-curve-point-output") == found);
    SetCurveOpen(page, false);
    bend(80.0);
    FO4HDR_CHECK(Maximum(page, "base-curve-point-output") != found);
    SetCurveOpen(page, true);
}

// Plus and minus take no count that would make a rising curve fall: the steep curve overshoots
// through four points and the toe dips through four. Minus stops at two points.
void CheckCountRefusals(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    curve.curvePoints = {{{0.0, 0.0}, {90.0, 10.0}, {100.0, 100.0}}};
    curve.curvePointCount = 3;
    const auto steep = curve;
    FO4HDR_CHECK(!PressPlus() && curve == steep);
    curve.curvePoints = {{{0.0, 0.0}, {25.0, 0.0}, {50.0, 5.0}, {75.0, 20.0}, {100.0, 100.0}}};
    curve.curvePointCount = 5;
    const auto toe = curve;
    FO4HDR_CHECK(!PressMinus() && curve == toe);
    curve.curvePoints = {{{0.0, 0.0}, {100.0, 100.0}}};
    curve.curvePointCount = 2;
    FO4HDR_CHECK(!PressMinus() && curve.curvePointCount == 2U);
}

// A curve shortened under the selection, as Revert leaves it, moves the selection to its last
// point, which stays selected as the curve grows back.
void CheckCurveSelectionKeepsCurve(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    curve.curvePoints = {{{0.0, 0.0}, {4.0, 6.0}, {6.0, 15.0}, {22.0, 38.0}, {52.0, 66.0}, {100.0, 100.0}}};
    curve.curvePointCount = 6;
    const auto longer = curve;
    (void)page.Row("base-curve-point").binding.set(std::string{"6"});
    curve.curvePoints = straight.curvePoints;
    curve.curvePointCount = straight.curvePointCount;
    view.prepare(view);
    curve = longer;
    FO4HDR_CHECK(std::get<std::string>(page.Row("base-curve-point").binding.get()) == "3");
}

// Output's and Input's own Resets each restore the selected point's default, whatever the other
// holds: its place on the straight line, a third of the range for the second of four.
void CheckValueResets(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    curve.curvePoints = {{{0.0, 0.0}, {40.0, 45.0}, {60.0, 60.0}, {100.0, 100.0}}};
    curve.curvePointCount = 4;
    (void)page.Row("base-curve-point").binding.set(std::string{"2"});
    view.prepare(view);
    const auto& input = page.Row("base-curve-point-input");
    const auto& output = page.Row("base-curve-point-output");
    FO4HDR_CHECK(input.isChanged() && output.isChanged());
    ResetStoredValue(output);
    FO4HDR_CHECK(curve.curvePoints[1].outputPercent == 100.0 / 3.0 && !output.isChanged());
    FO4HDR_CHECK(curve.curvePoints[1].inputPercent == 40.0);
    view.prepare(view);
    ResetStoredValue(input);
    FO4HDR_CHECK(curve.curvePoints[1].inputPercent == 100.0 / 3.0 && !input.isChanged());
}

// A Reset whose place lies past what the curve allows lands at the nearest value that keeps it
// rising, and greys there: Input stops at 19.99 short of point 3, Output short of a fall.
void CheckUnreachableResets(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    const auto& input = page.Row("base-curve-point-input");
    const auto& output = page.Row("base-curve-point-output");
    curve.curvePoints = {{{0.0, 0.0}, {10.0, 10.0}, {20.0, 20.0}, {100.0, 100.0}}};
    curve.curvePointCount = 4;
    (void)page.Row("base-curve-point").binding.set(std::string{"2"});
    view.prepare(view);
    ResetStoredValue(input);
    FO4HDR_CHECK(std::abs(curve.curvePoints[1].inputPercent - 19.99) <= 1e-9 && !input.isChanged());
    curve.curvePoints = {{{0.0, 0.0}, {20.0, 10.0}, {25.0, 12.0}, {100.0, 100.0}}};
    view.prepare(view);
    ResetStoredValue(output);
    const double reached = curve.curvePoints[1].outputPercent;
    FO4HDR_CHECK(reached > 10.0 && reached < 100.0 / 3.0 && !output.isChanged());
}

// Plus and minus keep the selection on its kind of point: white stays white, an inner point
// stays inner.
void CheckSelectionKeepsKind(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    const auto key = [&page] { return std::get<std::string>(page.Row("base-curve-point").binding.get()); };
    curve.curvePoints = straight.curvePoints;
    curve.curvePointCount = straight.curvePointCount;
    (void)page.Row("base-curve-point").binding.set(std::string{"3"});
    FO4HDR_CHECK(PressPlus() && key() == "4");
    (void)page.Row("base-curve-point").binding.set(std::string{"3"});
    FO4HDR_CHECK(PressMinus() && key() == "2");
    (void)page.Row("base-curve-point").binding.set(std::string{"1"});
    FO4HDR_CHECK(PressPlus() && key() == "1");
}

// A changed curve is one changed setting, whichever point is selected. Point has its Reset, so the section needs none.
void CheckCurveCount(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    curve.curvePoints = straight.curvePoints;
    curve.curvePointCount = straight.curvePointCount;
    const auto changed = [&page](const char* point) {
        (void)page.Row("base-curve-point").binding.set(std::string{point});
        page.built.prepare(page.built);
        return CountSettings(std::span{&page.Group("base-curve-curve"), 1}).changed;
    };
    FO4HDR_CHECK(changed("2") == 0U && changed("3") == 0U);
    curve.curvePoints[2].outputPercent = 90.0;
    FO4HDR_CHECK(changed("2") == 1U && changed("3") == 1U);
    FO4HDR_CHECK(page.Row("base-curve-point-output").isChanged() && !page.HasReset("base-curve-curve"));
}

// The graph drags the selected point as far as the curve allows, those at black and white only up and down.
void CheckPointMoves(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    curve.curvePoints = straight.curvePoints;
    curve.curvePointCount = straight.curvePointCount;
    page.commitRequested = false;
    SelectBasecurvePoint(1U);
    MoveBasecurvePoint(40.0, 60.0);
    FO4HDR_CHECK((curve.curvePoints[1] == BasecurvePoint{40.0, 60.0}) && page.commitRequested && SliderHeld());
    MoveBasecurvePoint(200.0, 200.0);
    FO4HDR_CHECK(curve.curvePoints[1].inputPercent < 100.0 && curve.curvePoints[1].outputPercent <= 100.0);
    FO4HDR_CHECK(BasecurveCurveRises(curve));
    SelectBasecurvePoint(0U);
    MoveBasecurvePoint(30.0, 5.0);
    FO4HDR_CHECK((curve.curvePoints[0] == BasecurvePoint{0.0, 5.0}));
    PublishWhileDragging({.completed = true});
    FO4HDR_CHECK(!SliderHeld());
}

// The section's Reset restores the straight line with another point selected too: Input's and
// Output's Resets, prepared for that point, leave the restored line's point 2 alone.
void CheckSectionResetKeepsLine(TestPage& page, const BasecurveParameters& straight)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    auto& view = page.built;
    curve.curvePoints = {{{0.0, 0.0}, {50.0, 50.0}, {75.0, 90.0}, {100.0, 100.0}}};
    curve.curvePointCount = 4;
    (void)page.Row("base-curve-point").binding.set(std::string{"3"});
    view.prepare(view);
    page.PressReset("base-curve-curve");
    FO4HDR_CHECK(curve.curvePoints == straight.curvePoints && curve.curvePointCount == straight.curvePointCount);
}

// Reset all restores the straight line with the middle point selected, as Point's Reset does.
void CheckResetAllSelection(TestPage& page)
{
    auto& curve = page.draft.toneMapperParameters.baseCurve;
    curve.curvePoints = {{{0.0, 0.0}, {25.0, 25.0}, {50.0, 50.0}, {75.0, 75.0}, {100.0, 100.0}}};
    curve.curvePointCount = 5;
    (void)page.Row("base-curve-point").binding.set(std::string{"4"});
    page.ResetAll();
    page.built.prepare(page.built);
    FO4HDR_CHECK(curve.curvePointCount == 3U);
    FO4HDR_CHECK(std::get<std::string>(page.Row("base-curve-point").binding.get()) == "2");
}

void TestBasecurveCurve()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildGlobalToneMappingPage, sdr);
        const auto straight = (sdr ? DefaultSdrSettings() : HdrSettings{}).toneMapperParameters.baseCurve;
        page.draft.productionAlgorithm = kinematic;
        page.draft.toneMapperParameters.baseCurve.workflow = BasecurveWorkflow::kinematic;
        SetCurveOpen(page, true);
        CheckCurveSelection(page);
        CheckCurveEdits(page);
        CheckPointReset(page, straight);
        CheckCurveResets(page, straight);
        page.draft.productionAlgorithm = kinematic;
        CheckDragHoldsRange(page);
        CheckCountRefusals(page);
        CheckCurveSelectionKeepsCurve(page, straight);
        CheckValueResets(page);
        CheckUnreachableResets(page);
        CheckSectionResetKeepsLine(page, straight);
        CheckSelectionKeepsKind(page, straight);
        CheckCurveCount(page, straight);
        CheckPointMoves(page, straight);
        CheckResetAllSelection(page);
    }
}

}  // namespace

void TestLibreDtLabSettingsPages()
{
    TestBasecurveRows();
    TestBasecurveWorkflowSwitch();
    TestDcfRows();
    TestLibreDtLabResetAll();
    TestBasecurveCurve();
}

}  // namespace fo4hdr::tests
