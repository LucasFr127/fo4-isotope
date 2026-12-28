// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace fo4hdr::tests {

namespace {

// The groups and rows on the Luminance, Colors, Per Hue, Effects and Grade pages.
void TestColorPageStructure()
{
    const TestPage luminance(BuildLuminancePage);
    FO4HDR_CHECK((luminance.GroupIds() == Ids{"exposure-contrast", "highlights-shadows"}));
    FO4HDR_CHECK((luminance.RowIds("exposure-contrast") == Ids{"exposure", "contrast",
        "contrast-preserve-color", "shadow-contrast", "highlight-contrast", "contrast-midpoint"}));
    FO4HDR_CHECK((luminance.RowIds("highlights-shadows") == Ids{"highlights", "shadows", "blacks"}));

    const TestPage colors(BuildColorsPage);
    FO4HDR_CHECK((colors.GroupIds() ==
        Ids{"white-balance", "saturation", "split-tone", "density", "color-balance"}));
    FO4HDR_CHECK((colors.RowIds("saturation") == Ids{"saturation-method", "saturation",
        "color-boost", "highlight-saturation", "shadow-saturation", "film-saturation", "neon-colors"}));
    FO4HDR_CHECK((colors.RowIds("density") ==
        Ids{"density", "density-range", "density-preserve-luminance"}));
    // The tints' table leads Split Tone's panel, above the rows the host draws, and Colorize stands
    // above the row it disables.
    FO4HDR_CHECK((colors.HostRowIds("split-tone") == Ids{"split-tone-amount", "split-tone-balance",
        "split-tone-smoothness", "split-tone-colorize", "split-tone-preserve-luminance"}));
    FO4HDR_CHECK(colors.RowIds("split-tone").size() == 14 && colors.LineCount("split-tone") == 8);
    FO4HDR_CHECK(colors.HostRowIds("color-balance").empty() && colors.LineCount("color-balance") == 3);
    FO4HDR_CHECK(colors.RowIds("color-balance").size() == 9);

    const TestPage perHue(BuildPerHuePage);
    FO4HDR_CHECK((perHue.GroupIds() == Ids{"master", "selection", "hues"}));
    FO4HDR_CHECK((perHue.RowIds("master") == Ids{"per-hue-enabled", "per-hue-strength"}));
    FO4HDR_CHECK((perHue.RowIds("selection") ==
        Ids{"per-hue-hue-range", "per-hue-saturation-mask", "per-hue-value-mask"}));
    FO4HDR_CHECK(perHue.HostRowIds("hues").empty() && perHue.LineCount("hues") == 7);
    FO4HDR_CHECK(perHue.RowIds("hues").size() == 21);

    const TestPage effects(BuildEffectsPage);
    FO4HDR_CHECK((effects.GroupIds() ==
        Ids{"auto-exposure", "bloom", "distance-blur", "film-grain", "halation"}));
    FO4HDR_CHECK((effects.RowIds("auto-exposure") == Ids{"auto-exposure-dark-places",
        "auto-exposure-bright-places", "auto-exposure-speed", "steady-exposure"}));
    FO4HDR_CHECK((effects.RowIds("distance-blur") == Ids{"distance-blur"}));
    const TestPage grade(BuildGradePage);
    FO4HDR_CHECK((grade.GroupIds() == Ids{"master", "fallback-grade", "hdr-conversion"}));
    FO4HDR_CHECK((grade.RowIds("master") == Ids{"grade-luminance", "grade-color"}));
    FO4HDR_CHECK(!grade.Group("fallback-grade").expanded);
    // SDR has no HDR conversion.
    const TestPage sdrGrade(BuildGradePage, true);
    FO4HDR_CHECK((sdrGrade.GroupIds() == Ids{"master", "fallback-grade"}));
}

// Weather Response's Master group holds its switch and, while the response is
// on or the grading is bypassed, Current Scene.
void TestWeatherResponseStructure()
{
    TestPage weather(BuildWeatherResponsePage);
    FO4HDR_CHECK((weather.GroupIds() == Ids{"master", "luminance", "color", "advanced-luminance",
        "advanced-color", "contributors"}));
    FO4HDR_CHECK((weather.RowIds("master") == Ids{"weather-enabled", "current-scene"}));
    FO4HDR_CHECK(weather.HasReset("luminance") && !weather.HasReset("contributors"));
    weather.draft.weatherGradeResponse.enabled = false;
    FO4HDR_CHECK((weather.RowIds("master") == Ids{"weather-enabled"}));
    weather.view.weatherLutResponse.gradingBypassed = true;
    FO4HDR_CHECK((weather.RowIds("master") == Ids{"weather-enabled", "current-scene"}));
}

// The settings panel reads "<Method> (<Look>) Settings" for a tone mapper whose looks keep
// their own settings, Standard included, and ACES 2.0's contrast look, and "<Method> Settings"
// for the others, Basecurve's three workflows sharing its name. The Look group reads
// "<Method> Look", without the look.
void TestOperatorGroupLabel()
{
    TestPage toneMapping(BuildGlobalToneMappingPage);
    const auto label = [&](ProductionToneMapperAlgorithm algorithm, AgxLook look,
                           std::string_view group = "tone-mapper-settings") {
        toneMapping.draft.productionAlgorithm = algorithm;
        toneMapping.draft.toneMapperParameters.agxLook = look;
        auto& page = toneMapping.built.page;
        page.prepareView(page);
        return toneMapping.Group(group).label;
    };
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::agX, AgxLook::punchy) ==
        "AgX (Punchy) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::agX, AgxLook::standard) == "AgX (Standard) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::aces2, AgxLook::punchy) ==
        "ACES 2.0 (Contrast) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::gt7, AgxLook::standard) == "GT7 Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::openDrt, AgxLook::standard) == "OpenDRT (Standard) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::spektrafilm, AgxLook::standard) == "spektrafilm Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::sigmoid, AgxLook::standard) == "Sigmoid (Standard) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::flim, AgxLook::standard) == "flim (Standard) Settings");
    for (const auto algorithm : {ProductionToneMapperAlgorithm::kinematic, ProductionToneMapperAlgorithm::dynamic,
             ProductionToneMapperAlgorithm::cinematicDrt})
        FO4HDR_CHECK(label(algorithm, AgxLook::standard) == "Basecurve Settings" &&
            label(algorithm, AgxLook::standard, "tone-mapper-look") == "Basecurve Look");
    toneMapping.draft.toneMapperParameters.openDrtLook = OpenDrtLook::umbra;
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::openDrt, AgxLook::punchy) ==
        "OpenDRT (Umbra) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::agX, AgxLook::standard) == "AgX (Standard) Settings");
    toneMapping.draft.toneMapperParameters.sigmoidLook = SigmoidLook::smooth;
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::sigmoid, AgxLook::standard) == "Sigmoid (Smooth) Settings");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::agX, AgxLook::punchy, "tone-mapper-look") == "AgX Look");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::aces2, AgxLook::standard, "tone-mapper-look") ==
        "ACES 2.0 Look");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::spektrafilm, AgxLook::standard, "tone-mapper-look") ==
        "spektrafilm Look");
    FO4HDR_CHECK(label(ProductionToneMapperAlgorithm::dcf, AgxLook::standard, "tone-mapper-look") == "3DCF Look");
}

// GT7's settings panel holds its seven rows in this order, Shoulder Hardness names SDR white in
// SDR, and the panel's Reset restores the four upstream values with the others.
void CheckGt7Rows(bool sdr)
{
    TestPage page(BuildGlobalToneMappingPage, sdr);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK((page.RowIds("tone-mapper-settings") == Ids{"gt7-toe", "gt7-toe-end",
        "gt7-shoulder", "gt7-shoulder-hardness", "gt7-color-blend", "gt7-fade-start",
        "gt7-fade-end"}));
    const auto* white = sdr ? "How the shoulder meets SDR white." :
        "How the shoulder meets the peak.";
    FO4HDR_CHECK(page.Row("gt7-shoulder-hardness").description.starts_with(white));
    auto& parameters = page.draft.toneMapperParameters;
    parameters.gt7ShoulderHardness = 0.5;
    parameters.gt7ToeEnd = 0.3;
    parameters.gt7FadeStart = 1.2;
    parameters.gt7FadeEnd = 1.8;
    page.PressPanelReset("tone-mapper-settings");
    const auto defaults = sdr ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    FO4HDR_CHECK(std::tie(parameters.gt7ShoulderHardness, parameters.gt7ToeEnd,
        parameters.gt7FadeStart, parameters.gt7FadeEnd) == std::tie(defaults.gt7ShoulderHardness,
        defaults.gt7ToeEnd, defaults.gt7FadeStart, defaults.gt7FadeEnd));
}

void TestGt7Rows()
{
    CheckGt7Rows(false);
    CheckGt7Rows(true);
}

// The Look group holds the selected tone mapper's Look and Look Intensity: ACES 2.0's only
// look, Contrast, greyed out, and AgX's Punchy with its own, which the settings group does
// not hold. AgX's Standard, which has no look to blend, shows a greyed-out 100%. GT7
// and Vanilla have no look, so the group shows no row and hides.
void TestLookGroups()
{
    using enum ProductionToneMapperAlgorithm;
    TestPage toneMapping(BuildGlobalToneMappingPage, true);
    const auto rows = [&toneMapping](ProductionToneMapperAlgorithm algorithm) {
        toneMapping.draft.productionAlgorithm = algorithm;
        return toneMapping.RowIds("tone-mapper-look");
    };
    FO4HDR_CHECK((rows(aces2) == Ids{"look-unavailable", "aces-look-intensity"}));
    const auto& only = toneMapping.Row("look-unavailable");
    const auto& options = std::get<dmui::ChoiceSettingControl>(only.control).options;
    FO4HDR_CHECK(std::get<std::string>(only.binding.get()) == "contrast" && options.size() == 1U &&
        options.front().label == "Contrast" && !toneMapping.Enabled("look-unavailable"));
    FO4HDR_CHECK(rows(gt7).empty() && rows(native).empty());
    FO4HDR_CHECK((rows(agX) == Ids{"look", "look-intensity-standard"}));
    FO4HDR_CHECK(!toneMapping.Enabled("look-intensity-standard"));
    FO4HDR_CHECK(std::get<double>(toneMapping.Row("look-intensity-standard").binding.get()) == 100.0);
    toneMapping.draft.toneMapperParameters.agxLook = AgxLook::punchy;
    FO4HDR_CHECK((rows(agX) == Ids{"look", "agx-punchy-look-intensity"}));
    const auto settings = toneMapping.RowIds("tone-mapper-settings");
    FO4HDR_CHECK(std::ranges::find(settings, "agx-punchy-shadow-lift") != settings.end());
    FO4HDR_CHECK(std::ranges::none_of(settings,
        [](const std::string& id) { return id.ends_with("look-intensity"); }));
    // The Look group is a subsection on Master's panel, and every tone mapper's sections are
    // subsections on the settings group's, which closes the page.
    const auto& groups = toneMapping.built.page.groups;
    const auto index = [&groups](std::string_view id) {
        return static_cast<std::size_t>(std::ranges::find(groups, id, &dmui::SettingGroup::id) - groups.begin());
    };
    FO4HDR_CHECK(index("tone-mapper-look") == index("master") + 1);
    FO4HDR_CHECK(index("tone-mapper-settings") == index("master") + 2);
    FO4HDR_CHECK(PanelGroupCount(toneMapping.built, index("master")) == 2U);
    FO4HDR_CHECK(PanelGroupCount(toneMapping.built, index("tone-mapper-settings")) ==
        groups.size() - index("tone-mapper-settings"));
}

// Method's description adds, below its own and a line with the host's
// dots-three-outline icon (Phosphor U+E204 in UTF-8), up to 200 characters on the selected
// tone mapper that never repeat its name; GT7's ends at SDR white in SDR, where there is no peak.
void TestMethodDescriptions()
{
    const std::string row = "How scene colors and highlights fit the display.\n\xEE\x88\x84\n";
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        const auto& method = toneMapping.Row("method");
        for (const auto& option : std::get<dmui::ChoiceSettingControl>(method.control).options)
        {
            method.binding.set(option.value);
            const auto description = method.resolveDescription();
            FO4HDR_CHECK(description.starts_with(row));
            const auto own = std::string_view{description}.substr(row.size());
            FO4HDR_CHECK(!own.empty() && own.size() <= 200U);
            FO4HDR_CHECK(!own.contains(option.label));
        }
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
        const auto gt7 = method.resolveDescription();
        FO4HDR_CHECK(gt7.ends_with(sdr ? "until near SDR white." : "until near the peak."));
    }
}

// Under hosted HDR the host owns the white levels: their rows are hidden, not
// disabled, and Host Paper White shows instead.
void TestHostedWhiteRows()
{
    TestPage output(BuildOutputPage);
    FO4HDR_CHECK((output.RowIds("brightness") ==
        Ids{"display-peak-auto", "display-peak", "ui-white", "video-white", "pip-boy-brightness"}));
    output.view.hostedHdr = true;
    FO4HDR_CHECK((output.RowIds("brightness") ==
        Ids{"display-peak-auto", "display-peak", "host-paper-white", "pip-boy-brightness"}));
}

// spektrafilm's five sections, in page order.
const Ids kSpektrafilmGroups{"film", "couplers", "print", "print-chemistry", "scanner"};

[[nodiscard]] std::size_t OptionCount(const dmui::SettingDescriptor& row)
{
    return std::get<dmui::ChoiceSettingControl>(row.control).options.size();
}

// spektrafilm's settings group holds, in HDR only, Auto HDR Headroom, off by
// default and with no note, and HDR Headroom on 0.1 steps, enabled while the
// switch is off; greyed, it shows the switch's headroom at Peak Brightness,
// though its own setting stays.
void CheckSpektrafilmSettingsGroup(TestPage& toneMapping, bool sdr)
{
    const auto rows = toneMapping.RowIds("tone-mapper-settings");
    if (sdr)
    {
        FO4HDR_CHECK(rows.empty());
        return;
    }
    FO4HDR_CHECK((rows == Ids{"spektrafilm-hdr-headroom-auto", "spektrafilm-hdr-headroom"}));
    const auto& headroom =
        std::get<dmui::DoubleSettingControl>(toneMapping.Row("spektrafilm-hdr-headroom").control);
    FO4HDR_CHECK(headroom.quantization.has_value() && headroom.quantization->interval == 0.1);
    auto& film = toneMapping.draft.toneMapperParameters.spektrafilm;
    const auto shown = [&toneMapping] {
        return std::get<double>(toneMapping.Row("spektrafilm-hdr-headroom").binding.get());
    };
    FO4HDR_CHECK(toneMapping.Enabled("spektrafilm-hdr-headroom") && shown() == film.hdrHeadroomEv);
    film.hdrHeadroomAuto = true;
    FO4HDR_CHECK(!toneMapping.Enabled("spektrafilm-hdr-headroom") &&
        !toneMapping.Noted("spektrafilm-hdr-headroom-auto"));
    FO4HDR_CHECK(std::abs(shown() - std::log2(1000.0 / 203.0)) < 1e-12 && film.hdrHeadroomEv == 2.0);
    film.hdrHeadroomAuto = false;
}

// While a table is prepared, the Master group names it left of its Reset,
// at the peak in HDR, and Method has no note.
void TestPendingOperatorNotice()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        FO4HDR_CHECK(toneMapping.Notice("master").empty());
        toneMapping.view = {.lutPending = true, .sdrMode = sdr,
            .pendingAlgorithm = ProductionToneMapperAlgorithm::spektrafilm, .pendingPeakNits = 1000.0};
        FO4HDR_CHECK(toneMapping.Notice("master") ==
            (sdr ? "Applying spektrafilm..." : "Applying spektrafilm at 1000 nits..."));
        FO4HDR_CHECK(!toneMapping.Noted("method") && toneMapping.Notice("tone-mapper-settings").empty());
    }
}

// spektrafilm's Look group holds Film, then Auto Print, on by default and with no note,
// then Print and Grade Share. Print is enabled while Auto Print is off; greyed, it shows
// the film's recommended paper, though its own choice stays.
void CheckAutoPrint(TestPage& toneMapping)
{
    FO4HDR_CHECK((toneMapping.RowIds("tone-mapper-look") ==
        Ids{"spektrafilm-film", "spektrafilm-print-auto", "spektrafilm-print", "spektrafilm-grade-share"}));
    auto& parameters = toneMapping.draft.toneMapperParameters.spektrafilm;
    const auto saved = parameters;
    const auto shown = [&toneMapping] {
        return std::get<std::string>(toneMapping.Row("spektrafilm-print").binding.get());
    };
    FO4HDR_CHECK(!toneMapping.Enabled("spektrafilm-print") && !toneMapping.Noted("spektrafilm-print-auto"));
    FO4HDR_CHECK(shown() == "kodak_portra_endura");
    parameters.film = SpektrafilmFilm::kodakGold200;
    FO4HDR_CHECK(shown() == "kodak_supra_endura" && parameters.print == saved.print);
    parameters.printAuto = false;
    FO4HDR_CHECK(toneMapping.Enabled("spektrafilm-print") && shown() == "kodak_portra_endura");
    parameters = saved;
}

// The five sections' sliders move freely, as the menu's others do.
void CheckSpektrafilmSlidersFree(TestPage& toneMapping)
{
    for (const auto& group : kSpektrafilmGroups)
        for (const auto& row : toneMapping.Group(group).settings)
            if (const auto* slider = std::get_if<dmui::DoubleSettingControl>(&row.control))
                FO4HDR_CHECK(!slider->quantization.has_value());
}

// A row greys out, with no note, while its switch leaves it without effect:
// the coupler sliders while Enabled is off and each level while its correction
// is off. The other rows stay enabled, none greyed at the defaults.
void CheckSpektrafilmGreyedRows(TestPage& toneMapping)
{
    auto& film = toneMapping.draft.toneMapperParameters.spektrafilm;
    const auto saved = film;
    const auto greyed = [&toneMapping] {
        Ids ids;
        for (const auto& group : kSpektrafilmGroups)
            for (const auto& id : toneMapping.RowIds(group))
                if (!toneMapping.Enabled(id)) ids.push_back(id);
        return ids;
    };
    FO4HDR_CHECK(greyed().empty());
    film.couplersEnabled = false;
    FO4HDR_CHECK((greyed() == Ids{"couplers-amount", "couplers-same-layer", "couplers-inter-layer"}));
    film.couplersEnabled = true;
    film.whiteCorrection = false;
    FO4HDR_CHECK((greyed() == Ids{"white-level"}));
    film.whiteCorrection = true;
    film.blackCorrection = false;
    FO4HDR_CHECK((greyed() == Ids{"black-level"}));
    film.couplersEnabled = false;
    film.whiteCorrection = false;
    const auto all = greyed();
    FO4HDR_CHECK(all.size() == 5U);
    for (const auto& id : all) FO4HDR_CHECK(!toneMapping.Noted(id));
    film = saved;
}

// Both profiles list spektrafilm. While it is selected, its Look group holds Film and
// Print, its settings group shows HDR Headroom in HDR only, and its five sections show
// their rows, Advanced Print Chemistry collapsed.
void TestSpektrafilmRows()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        const auto& rows = toneMapping.Group("master").settings;
        const auto method = std::ranges::find(rows, "method", &dmui::SettingDescriptor::id);
        FO4HDR_CHECK(method != rows.end());
        if (method == rows.end()) continue;
        const auto& options = std::get<dmui::ChoiceSettingControl>(method->control).options;
        FO4HDR_CHECK(std::ranges::find(options, "spektrafilm", &dmui::ChoiceSettingOption::value) !=
            options.end());
        for (const auto& group : kSpektrafilmGroups) FO4HDR_CHECK(toneMapping.RowIds(group).empty());
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
        CheckSpektrafilmSettingsGroup(toneMapping, sdr);
        FO4HDR_CHECK(OptionCount(toneMapping.Row("spektrafilm-film")) == kSpektrafilmFilmCount);
        FO4HDR_CHECK(OptionCount(toneMapping.Row("spektrafilm-print")) == kSpektrafilmPrintCount);
        CheckAutoPrint(toneMapping);
        FO4HDR_CHECK((toneMapping.RowIds("film") == Ids{"film-exposure"}));
        FO4HDR_CHECK((toneMapping.RowIds("couplers") == Ids{"couplers-enabled", "couplers-amount",
            "couplers-same-layer", "couplers-inter-layer"}));
        FO4HDR_CHECK((toneMapping.RowIds("print") == Ids{"print-auto-compensation", "print-exposure",
            "print-y-filter", "print-m-filter", "preflash-exposure", "preflash-y-filter", "preflash-m-filter"}));
        FO4HDR_CHECK(toneMapping.RowIds("print-chemistry").size() == 7);
        FO4HDR_CHECK((toneMapping.RowIds("scanner") ==
            Ids{"white-correction", "white-level", "black-correction", "black-level"}));
        for (const auto& group : kSpektrafilmGroups)
            FO4HDR_CHECK(toneMapping.Group(group).expanded == (group != "couplers" && group != "print-chemistry"));
        CheckSpektrafilmSlidersFree(toneMapping);
        CheckSpektrafilmGreyedRows(toneMapping);
    }
}

// Each section but Film, which has one row, has a category Reset and no reset row. A reset returns its own
// rows to the profile's defaults, greyed ones included, enabled only while one
// differs; Film, Print and the other sections keep their values.
void TestSpektrafilmSectionResets()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
        FO4HDR_CHECK(!toneMapping.HasReset("film"));
        for (const auto* section : {"couplers", "print", "print-chemistry", "scanner"})
        {
            FO4HDR_CHECK(toneMapping.HasReset(section) && !toneMapping.ResetEnabled(section));
            FO4HDR_CHECK(toneMapping.Group(section).actionRows.empty());
        }
        const auto defaults = toneMapping.draft.toneMapperParameters.spektrafilm;
        auto& film = toneMapping.draft.toneMapperParameters.spektrafilm;
        film.film = SpektrafilmFilm::kodakVision3_500t;
        film.couplersEnabled = false;
        film.couplersAmount = 0.5;
        film.printExposure = 1.5;
        FO4HDR_CHECK(toneMapping.ResetEnabled("couplers"));
        toneMapping.PressReset("couplers");
        FO4HDR_CHECK(film.couplersEnabled == defaults.couplersEnabled);
        FO4HDR_CHECK(film.couplersAmount == defaults.couplersAmount);
        FO4HDR_CHECK(film.film == SpektrafilmFilm::kodakVision3_500t && film.printExposure == 1.5);
        FO4HDR_CHECK(!toneMapping.ResetEnabled("couplers"));
        toneMapping.PressReset("print");
        FO4HDR_CHECK(film.printExposure == defaults.printExposure);
        FO4HDR_CHECK(film.film == SpektrafilmFilm::kodakVision3_500t);
    }
}

// A category that shows more than one row Reset has its own Reset. Status and read-only categories have none.
void TestCategoriesWithReset()
{
    TestPage output(BuildOutputPage);
    FO4HDR_CHECK((output.RowIds("presentation") == Ids{"hdr-enabled"}));
    FO4HDR_CHECK(!output.HasReset("status") && !output.HasReset("display-info"));
    FO4HDR_CHECK(!output.HasReset("presentation") && output.HasReset("brightness"));
    TestPage compatibility(BuildCompatibilityPage);
    FO4HDR_CHECK((compatibility.RowIds("community-shaders") == Ids{"hosted-presentation"}));
    FO4HDR_CHECK(!compatibility.HasReset("community-shaders") && !compatibility.HasReset("status"));
    // What a group shows decides: GT7 has no look, and with one Method is no longer alone.
    TestPage method(BuildGlobalToneMappingPage);
    const auto panel = [&method] { return std::span{method.built.page.groups}.subspan(1, 2); };
    FO4HDR_CHECK(panel()[0].id == "master" && panel()[1].id == "tone-mapper-look" && !HasCategoryReset(panel()));
    method.draft.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
    FO4HDR_CHECK(HasCategoryReset(panel()) && !method.HasReset("tone-mapper-look"));
}

// A category's Reset restores the rows another row disables too, and only the shown rows, each from
// its stored value: greyed under Auto Print, Print shows the recommended paper, the default here, but
// still resets its own.
void TestCategoryResets()
{
    TestPage spektrafilm(BuildGlobalToneMappingPage);
    spektrafilm.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    auto& film = spektrafilm.draft.toneMapperParameters.spektrafilm;
    film.print = SpektrafilmPrint::kodak2383;
    spektrafilm.ResetRows({"spektrafilm-print"});
    FO4HDR_CHECK(film.printAuto && film.print == SpektrafilmParameters{}.print);

    TestPage perHue(BuildPerHuePage);
    const HdrSettings defaults{};
    perHue.draft.perHue.hueRangePercent = 70.0;
    FO4HDR_CHECK(!perHue.Enabled("per-hue-hue-range") && perHue.ResetEnabled("selection"));
    perHue.PressReset("selection");
    FO4HDR_CHECK(perHue.draft.perHue.hueRangePercent == defaults.perHue.hueRangePercent);
    FO4HDR_CHECK(!perHue.ResetEnabled("selection"));

    // GT7 is shown, so the reset leaves AgX's hidden rows as they are.
    TestPage toneMapping(BuildGlobalToneMappingPage);
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    toneMapping.draft.toneMapperParameters.agxContrast = 2.0;
    FO4HDR_CHECK(!toneMapping.ResetEnabled("tone-mapper-settings"));
    toneMapping.PressReset("tone-mapper-settings");
    FO4HDR_CHECK(toneMapping.draft.toneMapperParameters.agxContrast == 2.0);
}

// Both profiles list OpenDRT, and its rows show only while it is selected; SDR
// has no Purity row. Its Look group adds each look's own Look Intensity, Standard's
// greyed out, and each look shows its own copy of the settings rows.
void TestOpenDrtRows()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        const auto& rows = toneMapping.Group("master").settings;
        const auto method = std::ranges::find(rows, "method", &dmui::SettingDescriptor::id);
        FO4HDR_CHECK(method != rows.end());
        if (method == rows.end()) continue;
        const auto& options = std::get<dmui::ChoiceSettingControl>(method->control).options;
        FO4HDR_CHECK(std::ranges::find(options, "opendrt", &dmui::ChoiceSettingOption::value) != options.end());
        FO4HDR_CHECK(std::ranges::none_of(toneMapping.RowIds("tone-mapper-settings"),
            [](const std::string& id) { return id.starts_with("opendrt"); }));
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::openDrt;
        Ids expected{"opendrt-middle-gray", "opendrt-contrast", "opendrt-toe"};
        if (!sdr) expected.push_back("opendrt-purity");
        FO4HDR_CHECK(toneMapping.RowIds("tone-mapper-settings") == expected);
        FO4HDR_CHECK((toneMapping.RowIds("tone-mapper-look") == Ids{"opendrt-look", "look-intensity-standard"}));
        FO4HDR_CHECK(toneMapping.Enabled("opendrt-look") == IsSelectableOpenDrtLook(OpenDrtLook::arriba, sdr));
        FO4HDR_CHECK(!toneMapping.Enabled("look-intensity-standard"));
        toneMapping.draft.toneMapperParameters.openDrtLook = OpenDrtLook::umbra;
        FO4HDR_CHECK((toneMapping.RowIds("tone-mapper-look") ==
            Ids{"opendrt-look", "opendrt-umbra-look-intensity"}));
        Ids umbra{"opendrt-umbra-middle-gray", "opendrt-umbra-contrast", "opendrt-umbra-toe"};
        if (!sdr) umbra.push_back("opendrt-umbra-purity");
        FO4HDR_CHECK(toneMapping.RowIds("tone-mapper-settings") == umbra);
    }
}

// Both profiles list Sigmoid and its five looks, and each look's rows, the same in
// both, show only while it and Sigmoid are selected. Its sliders move freely;
// Preserve Hue and the primaries rows grey out, with no note, under RGB Ratio, where
// they do nothing, and the group's Reset restores the look's own defaults.
void TestSigmoidRows()
{
    using enum ProductionToneMapperAlgorithm;
    const auto rows = [](std::string_view prefix) {
        Ids ids;
        for (const std::string_view suffix : {"channel-mode", "contrast", "skew", "preserve-hue",
                 "target-black", "red-attenuation", "green-attenuation", "blue-attenuation", "red-rotation",
                 "green-rotation", "blue-rotation", "recover-purity"})
            ids.push_back(std::string(prefix).append(suffix));
        return ids;
    };
    const auto smooth = SigmoidLookSlot(SigmoidLook::smooth);
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        const auto& options = std::get<dmui::ChoiceSettingControl>(toneMapping.Row("method").control).options;
        FO4HDR_CHECK(std::ranges::find(options, "sigmoid", &dmui::ChoiceSettingOption::value) != options.end());
        FO4HDR_CHECK(std::ranges::none_of(toneMapping.RowIds("tone-mapper-settings"),
            [](const std::string& id) { return id.starts_with("sigmoid"); }));
        toneMapping.draft.productionAlgorithm = sigmoid;
        FO4HDR_CHECK(std::get<dmui::ChoiceSettingControl>(toneMapping.Row("sigmoid-look").control)
                .options.size() == kSigmoidLookCount);
        FO4HDR_CHECK(toneMapping.RowIds("tone-mapper-settings") == rows("sigmoid-"));
        for (const auto& id : rows("sigmoid-"))
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&toneMapping.Row(id).control);
            FO4HDR_CHECK(toneMapping.Enabled(id) && (slider == nullptr || !slider->quantization.has_value()));
        }
        auto& parameters = toneMapping.draft.toneMapperParameters;
        parameters.sigmoid.channelMode = SigmoidChannelMode::rgbRatio;
        parameters.sigmoid.contrast = 2.0;
        for (const std::string_view suffix : {"preserve-hue", "red-attenuation", "blue-rotation", "recover-purity"})
        {
            const auto id = std::string("sigmoid-").append(suffix);
            FO4HDR_CHECK(!toneMapping.Enabled(id) && !toneMapping.Noted(id));
        }
        FO4HDR_CHECK(toneMapping.Enabled("sigmoid-target-black"));
        toneMapping.PressReset("tone-mapper-settings");
        FO4HDR_CHECK(parameters.sigmoid == SigmoidParameters{});
        parameters.sigmoidLook = SigmoidLook::smooth;
        FO4HDR_CHECK(toneMapping.RowIds("tone-mapper-settings") == rows("sigmoid-smooth-"));
        // A look's rows follow its own Channel Mode.
        FO4HDR_CHECK(toneMapping.Enabled("sigmoid-smooth-red-attenuation"));
        parameters.sigmoidLooks[smooth].channelMode = SigmoidChannelMode::rgbRatio;
        FO4HDR_CHECK(!toneMapping.Enabled("sigmoid-smooth-red-attenuation"));
        parameters.sigmoidLooks[smooth].attenuationPercent[2] = 30.0;
        toneMapping.PressReset("tone-mapper-settings");
        FO4HDR_CHECK(parameters.sigmoidLooks[smooth] == kDefaultSigmoidLooks[smooth]);
    }
}

// flim's sections in page order, with whether each starts expanded and its rows' suffixes.
struct FlimSection
{
    const char* group;
    bool expanded;
    std::vector<std::string_view> suffixes;
};

const std::array<FlimSection, 6> kFlimSections{{
    {"flim-pre-formation", false,
        {"pre-exposure", "pre-filter-red", "pre-filter-green", "pre-filter-blue", "pre-filter-strength"}},
    {"flim-extended-gamut", false,
        {"red-attenuation", "green-attenuation", "blue-attenuation", "red-rotation", "green-rotation",
            "blue-rotation", "red-multiplier", "green-multiplier", "blue-multiplier"}},
    {"flim-film", true, {"film-exposure", "film-density"}},
    {"flim-print", true, {"print-exposure", "print-density", "backlight-red", "backlight-green", "backlight-blue"}},
    {"flim-curve", true,
        {"contrast", "toe-x", "toe-y", "shoulder-x", "shoulder-y", "log2-minimum", "log2-maximum"}},
    {"flim-post-formation", false,
        {"target-black", "midtone-saturation", "post-filter-red", "post-filter-green", "post-filter-blue",
            "post-filter-strength", "luminance-weight-red", "luminance-weight-green", "luminance-weight-blue"}}}};

[[nodiscard]] Ids PrefixedIds(std::string_view prefix, const std::vector<std::string_view>& suffixes)
{
    Ids ids;
    for (const auto suffix : suffixes) ids.push_back(std::string(prefix).append(suffix));
    return ids;
}

// The settings group holds only the HDR Headroom rows, in HDR only; its
// slider steps by 0.1 and, with Auto HDR Headroom on by default, is greyed and shows the
// display's headroom.
void CheckFlimSettingsGroup(TestPage& toneMapping, bool sdr)
{
    const auto rows = toneMapping.RowIds("tone-mapper-settings");
    if (sdr)
    {
        FO4HDR_CHECK(rows.empty());
        return;
    }
    FO4HDR_CHECK((rows == Ids{"flim-hdr-headroom-auto", "flim-hdr-headroom"}));
    const auto shown = [&toneMapping] {
        return std::get<double>(toneMapping.Row("flim-hdr-headroom").binding.get());
    };
    FO4HDR_CHECK(!toneMapping.Enabled("flim-hdr-headroom") && !toneMapping.Noted("flim-hdr-headroom-auto"));
    FO4HDR_CHECK(std::abs(shown() - std::log2(1000.0 / 203.0)) < 1e-12);
    toneMapping.draft.toneMapperParameters.flim.hdrHeadroomAuto = false;
    FO4HDR_CHECK(toneMapping.Enabled("flim-hdr-headroom") && shown() == 2.0);
    const auto& slider = std::get<dmui::DoubleSettingControl>(toneMapping.Row("flim-hdr-headroom").control);
    FO4HDR_CHECK(slider.quantization.has_value() && slider.quantization->interval == 0.1);
}

// Both profiles list flim and its three looks. While flim is selected its settings group and
// six sections show the selected look's rows, Pre-Formation and Extended Gamut collapsed,
// every slider free.
void TestFlimRows()
{
    using enum ProductionToneMapperAlgorithm;
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        const auto& options = std::get<dmui::ChoiceSettingControl>(toneMapping.Row("method").control).options;
        FO4HDR_CHECK(std::ranges::find(options, "flim", &dmui::ChoiceSettingOption::value) != options.end());
        for (const auto& section : kFlimSections) FO4HDR_CHECK(toneMapping.RowIds(section.group).empty());
        toneMapping.draft.productionAlgorithm = flim;
        FO4HDR_CHECK(OptionCount(toneMapping.Row("flim-look")) == kFlimLookCount);
        CheckFlimSettingsGroup(toneMapping, sdr);
        for (const auto& section : kFlimSections)
        {
            FO4HDR_CHECK(toneMapping.RowIds(section.group) == PrefixedIds("flim-", section.suffixes));
            FO4HDR_CHECK(toneMapping.Group(section.group).expanded == section.expanded);
            for (const auto& id : PrefixedIds("flim-", section.suffixes))
                FO4HDR_CHECK(toneMapping.Enabled(id) &&
                    !std::get<dmui::DoubleSettingControl>(toneMapping.Row(id).control).quantization.has_value());
        }
        toneMapping.draft.toneMapperParameters.flimLook = FlimLook::silver;
        FO4HDR_CHECK(toneMapping.RowIds("flim-print") == PrefixedIds("flim-silver-", kFlimSections[3].suffixes));
        auto& page = toneMapping.built.page;
        page.prepareView(page);
        FO4HDR_CHECK(toneMapping.Group("tone-mapper-settings").label == "flim (Silver) Settings");
        if (sdr) continue;
        // Each look keeps its own Auto HDR Headroom: Standard's is off, Silver's
        // greys its row.
        FO4HDR_CHECK(!toneMapping.Enabled("flim-silver-hdr-headroom"));
        auto& silver = toneMapping.draft.toneMapperParameters.flimLooks[FlimLookSlot(FlimLook::silver)];
        silver.hdrHeadroomAuto = false;
        FO4HDR_CHECK(toneMapping.Enabled("flim-silver-hdr-headroom"));
    }
}

// Each flim section has a category Reset over the selected look's rows only: Silver's
// Print Reset restores Silver's Print and keeps Standard's Print and Silver's Film.
void TestFlimSectionResets()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        auto& parameters = toneMapping.draft.toneMapperParameters;
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
        parameters.flimLook = FlimLook::silver;
        for (const auto& section : kFlimSections)
            FO4HDR_CHECK(
                toneMapping.HasReset(section.group) && !toneMapping.ResetEnabled(section.group));
        const auto slot = FlimLookSlot(FlimLook::silver);
        auto& silver = parameters.flimLooks[slot];
        silver.printDensity = 40.0;
        silver.filmDensity = 6.0;
        parameters.flim.printDensity = 45.0;
        FO4HDR_CHECK(toneMapping.ResetEnabled("flim-print"));
        toneMapping.PressReset("flim-print");
        FO4HDR_CHECK(silver.printDensity == kDefaultFlimLooks[slot].printDensity);
        FO4HDR_CHECK(silver.filmDensity == 6.0 && parameters.flim.printDensity == 45.0);
        FO4HDR_CHECK(!toneMapping.ResetEnabled("flim-print"));
    }
}

// Reset all with flim restores only its settings, the look and every look's included,
// and, in SDR, its own Weather Response.
void TestFlimResetAll()
{
    using enum ProductionToneMapperAlgorithm;
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildGlobalToneMappingPage, sdr);
        auto& parameters = page.draft.toneMapperParameters;
        page.draft.productionAlgorithm = flim;
        parameters.flim.printDensity = 45.0;
        parameters.flimLook = FlimLook::nostalgia;
        parameters.flimLooks[FlimLookSlot(FlimLook::silver)].toeX = 0.4;
        parameters.sigmoid.contrast = 2.0;
        if (sdr) OperatorWeatherResponse(page.draft, flim) = false;
        page.ResetAll();
        FO4HDR_CHECK(page.draft.productionAlgorithm == flim && parameters.flimLook == FlimLook::standard);
        FO4HDR_CHECK(parameters.flim == FlimParameters{} && parameters.flimLooks == kDefaultFlimLooks);
        FO4HDR_CHECK(parameters.sigmoid.contrast == 2.0);
        FO4HDR_CHECK(!sdr || OperatorWeatherResponse(page.draft, flim));
    }
}

// A row that depends on a switch stays visible and is disabled while the switch
// turns it off.
void TestDisabledDependents()
{
    // Per Hue's Strength and Selection are disabled without a note.
    TestPage perHue(BuildPerHuePage);
    constexpr std::string_view perHueRows[]{"per-hue-strength",
        "per-hue-hue-range", "per-hue-saturation-mask", "per-hue-value-mask"};
    FO4HDR_CHECK(std::ranges::none_of(perHueRows,
        [&](auto id) { return perHue.Enabled(id) || perHue.Noted(id); }));
    perHue.draft.perHue.enabled = true;
    FO4HDR_CHECK(std::ranges::all_of(perHueRows, [&](auto id) { return perHue.Enabled(id); }));

    // The Fallback Grade rows say why they are disabled.
    TestPage grade(BuildGradePage);
    constexpr std::string_view fallback[]{"fallback-grade-luminance", "fallback-grade-color"};
    grade.draft.weatherGradeResponse.enabled = false;
    FO4HDR_CHECK(std::ranges::none_of(fallback, [&](auto id) { return grade.Enabled(id); }));
    FO4HDR_CHECK(std::ranges::all_of(fallback, [&](auto id) { return grade.Noted(id); }));
    grade.draft.weatherGradeResponse.enabled = true;
    FO4HDR_CHECK(std::ranges::all_of(fallback,
        [&](auto id) { return grade.Enabled(id) && !grade.Noted(id); }));
}

// Sliders disable no other row: Preserve Color and the rows that shape Density and
// Split Tone stay enabled, without a note, while Contrast, Density and both strengths
// are 0, so they can be set first; Reset all restores them.
void TestSliderDependentsStayEnabled()
{
    TestPage luminance(BuildLuminancePage);
    luminance.draft.contrastPreserveColor = false;
    FO4HDR_CHECK(luminance.Enabled("contrast-preserve-color"));
    luminance.ResetAll();
    FO4HDR_CHECK((luminance.draft == HdrSettings{}));
    TestPage colors(BuildColorsPage);
    constexpr std::string_view shaping[]{"density-range", "density-preserve-luminance",
        "split-tone-balance", "split-tone-smoothness", "split-tone-preserve-luminance"};
    FO4HDR_CHECK(std::ranges::all_of(shaping,
        [&](auto id) { return colors.Enabled(id) && !colors.Noted(id); }));
    colors.draft.densityRange = 40.0;
    colors.draft.densityPreserveLuminance = true;
    colors.draft.splitTone.balance = -30.0;
    colors.draft.splitTone.smoothnessPercent = 85.0;
    colors.draft.splitTone.preserveLuminance = true;
    colors.ResetAll();
    FO4HDR_CHECK((colors.draft == HdrSettings{}));
}

// Weather Response's sliders are disabled without a note while it is off, but
// not while an SDR tone mapper holds it on.
void TestWeatherResponseDependents()
{
    TestPage weather(BuildWeatherResponsePage);
    Ids response;
    for (const auto* group : {"luminance", "color", "advanced-luminance", "advanced-color"})
        for (const auto& row : weather.Group(group).settings)
            if (std::holds_alternative<dmui::DoubleSettingControl>(row.control))
                response.push_back(row.id);
    FO4HDR_CHECK(response.size() == 18);
    // The note on the formula does not count.
    FO4HDR_CHECK(weather.LineCount("advanced-luminance") == 6 && weather.LineCount("advanced-color") == 6);
    FO4HDR_CHECK(std::ranges::all_of(response,
        [&](const auto& id) { return weather.Enabled(id); }));
    weather.draft.weatherGradeResponse.enabled = false;
    FO4HDR_CHECK(std::ranges::none_of(response,
        [&](const auto& id) { return weather.Enabled(id) || weather.Noted(id); }));
    TestPage sdrWeather(BuildWeatherResponsePage, true);
    sdrWeather.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(!sdrWeather.draft.weatherGradeResponse.enabled &&
        sdrWeather.Enabled("luminance-base"));
}

// Steady Exposure starts off and greys nothing. It says why the renderer does not go by it.
void TestSteadyExposureRow()
{
    for (const bool sdr : {false, true})
    {
        TestPage effects(BuildEffectsPage, sdr);
        const auto& steady = effects.Row("steady-exposure");
        FO4HDR_CHECK(!std::get<bool>(steady.binding.get()));
        (void)steady.binding.set(true);
        FO4HDR_CHECK(effects.draft.steadyExposure && !effects.Noted("steady-exposure"));
        for (const auto& row : effects.RowIds("auto-exposure")) FO4HDR_CHECK(effects.Enabled(row));
        effects.view.steadyExposureStatus = {"Not found.", StatusSeverity::warning};
        FO4HDR_CHECK(effects.Noted("steady-exposure"));
    }
}

// Only the switch greys the other rows, and Hosted Presentation leaves the group as it is.
void TestHalationRows()
{
    constexpr std::array dependents{"halation-amount", "remove-anti-halation-layer"};
    for (const bool sdr : {false, true})
    {
        TestPage effects(BuildEffectsPage, sdr);
        const auto enabled = [&effects](const char* row) { return effects.Enabled(row); };
        FO4HDR_CHECK((effects.RowIds("halation") ==
            Ids{"halation", "halation-amount", "remove-anti-halation-layer"}));
        FO4HDR_CHECK(!effects.draft.halation);
        FO4HDR_CHECK(effects.Enabled("halation"));
        FO4HDR_CHECK(std::ranges::none_of(dependents, enabled));
        effects.Row("halation").binding.set(true);
        FO4HDR_CHECK(effects.draft.halation);
        FO4HDR_CHECK(!effects.draft.antiHalationLayerRemoved);
        effects.Row("remove-anti-halation-layer").binding.set(true);
        effects.Row("halation-amount").binding.set(0.0);
        FO4HDR_CHECK(effects.draft.antiHalationLayerRemoved);
        FO4HDR_CHECK(effects.draft.halationAmountPercent == 0.0);
        FO4HDR_CHECK(std::ranges::all_of(dependents, enabled));
        effects.view.hostedHdr = true;
        FO4HDR_CHECK(effects.Enabled("halation"));
        FO4HDR_CHECK(!effects.Noted("halation"));
        FO4HDR_CHECK(std::ranges::all_of(dependents, enabled));
    }
}

// Only the switch greys the sliders. In a hosted HDR session it notes what the grain needs there.
void TestFilmGrainRows()
{
    constexpr std::array sliders{"film-grain-amount", "film-grain-size", "film-grain-color"};
    for (const bool sdr : {false, true})
    {
        TestPage effects(BuildEffectsPage, sdr);
        const auto enabled = [&effects](const char* row) { return effects.Enabled(row); };
        FO4HDR_CHECK((effects.RowIds("film-grain") ==
            Ids{"film-grain", "film-grain-amount", "film-grain-size", "film-grain-color"}));
        FO4HDR_CHECK(!effects.draft.filmGrain);
        FO4HDR_CHECK(effects.Enabled("film-grain") && !effects.Noted("film-grain"));
        FO4HDR_CHECK(std::ranges::none_of(sliders, enabled));
        effects.draft.filmGrain = true;
        FO4HDR_CHECK(std::ranges::all_of(sliders, enabled));
        effects.draft.filmGrainAmountPercent = 0.0;
        FO4HDR_CHECK(std::ranges::all_of(sliders, enabled));
        effects.view.hostedHdr = true;
        FO4HDR_CHECK(effects.Enabled("film-grain") && effects.Noted("film-grain"));
        FO4HDR_CHECK(std::ranges::all_of(sliders, enabled));
        effects.draft.filmGrain = false;
        FO4HDR_CHECK(std::ranges::none_of(sliders, enabled));
    }
}

// Reset all also resets the rows another row disables and the tables' cells.
void TestResetAllReachesDisabledRows()
{
    const HdrSettings defaults{};
    TestPage grade(BuildGradePage);
    grade.draft.weatherGradeResponse.enabled = false;
    grade.draft.fallbackGradeLuminancePercent = 30.0;
    grade.draft.fallbackGradeColorPercent = 20.0;
    grade.draft.vanillaColorGradingLuminancePercent = 50.0;
    // Hosted Presentation disables Grading Method.
    grade.view.hostedHdr = true;
    grade.draft.colorGradingMethod = ColorGradingMethod::affine;
    FO4HDR_CHECK(!grade.Enabled("grading-method"));
    grade.ResetAll();
    FO4HDR_CHECK(grade.draft.fallbackGradeLuminancePercent == defaults.fallbackGradeLuminancePercent);
    FO4HDR_CHECK(grade.draft.fallbackGradeColorPercent == defaults.fallbackGradeColorPercent);
    FO4HDR_CHECK(grade.draft.vanillaColorGradingLuminancePercent ==
        defaults.vanillaColorGradingLuminancePercent);
    FO4HDR_CHECK(grade.draft.colorGradingMethod == defaults.colorGradingMethod);

    TestPage effects(BuildEffectsPage);
    effects.view.hostedHdr = true;
    effects.draft.distanceBlurStrengthPercent = 40.0;
    FO4HDR_CHECK(effects.Enabled("distance-blur"));
    effects.draft.halationAmountPercent = 150.0;
    effects.draft.antiHalationLayerRemoved = true;
    effects.draft.filmGrainAmountPercent = 150.0;
    effects.draft.filmGrainSizePercent = 150.0;
    effects.draft.filmGrainColorPercent = 50.0;
    effects.ResetAll();
    FO4HDR_CHECK(effects.draft.distanceBlurStrengthPercent == defaults.distanceBlurStrengthPercent);
    FO4HDR_CHECK(effects.draft.halationAmountPercent == defaults.halationAmountPercent);
    FO4HDR_CHECK(!effects.draft.antiHalationLayerRemoved);
    FO4HDR_CHECK(effects.draft.filmGrainAmountPercent == defaults.filmGrainAmountPercent);
    FO4HDR_CHECK(effects.draft.filmGrainSizePercent == defaults.filmGrainSizePercent);
    FO4HDR_CHECK(effects.draft.filmGrainColorPercent == defaults.filmGrainColorPercent);

    TestPage colors(BuildColorsPage);
    colors.draft.colorBalance[0].slope = 1.2;
    colors.ResetAll();
    FO4HDR_CHECK((colors.draft.colorBalance == defaults.colorBalance));
}

// Tone Mapping's Reset all restores only the selected tone mapper: every look's
// settings, the look itself and, in SDR, its own Weather Response. Method, Color
// Handling and the other tone mappers stay. Vanilla has nothing to reset, so it is
// greyed out.
void TestToneMappingResetAll()
{
    const HdrSettings defaults{};
    TestPage hdr(BuildGlobalToneMappingPage);
    auto& parameters = hdr.draft.toneMapperParameters;
    hdr.draft.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
    hdr.draft.colorProcessing.method = ColorProcessingMethod::maxRgb;
    parameters.agxLook = AgxLook::punchy;
    parameters.agxContrast = 2.6;
    parameters.agxLooks[AgxLookSlot(AgxLook::punchy)].contrast = 2.3;
    parameters.gt7ToeStrength = 1.4;
    parameters.spektrafilm.filmExposureEv = 1.5;
    FO4HDR_CHECK(hdr.ResetAllEnabled());
    hdr.ResetAll();
    FO4HDR_CHECK(!hdr.ResetAllEnabled());
    FO4HDR_CHECK(hdr.draft.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_CHECK(hdr.draft.colorProcessing.method == ColorProcessingMethod::maxRgb);
    FO4HDR_CHECK(parameters.agxLook == AgxLook::standard);
    FO4HDR_CHECK(parameters.agxContrast == defaults.toneMapperParameters.agxContrast);
    FO4HDR_CHECK((parameters.agxLooks == defaults.toneMapperParameters.agxLooks));
    FO4HDR_CHECK(parameters.gt7ToeStrength == 1.4 && parameters.spektrafilm.filmExposureEv == 1.5);

    using enum ProductionToneMapperAlgorithm;
    const auto sdrDefaults = DefaultSdrSettings();
    TestPage sdr(BuildGlobalToneMappingPage, true);
    sdr.draft.productionAlgorithm = gt7;
    sdr.draft.toneMapperParameters.gt7ToeStrength = 1.4;
    OperatorWeatherResponse(sdr.draft, gt7) = false;
    OperatorWeatherResponse(sdr.draft, agX) = false;
    // Only the selected tone mapper's switch shows.
    FO4HDR_CHECK((sdr.RowIds("master") == Ids{"method", "sdr-weather-response-gt7"}));
    sdr.ResetAll();
    FO4HDR_CHECK(sdr.draft.toneMapperParameters.gt7ToeStrength ==
        sdrDefaults.toneMapperParameters.gt7ToeStrength);
    FO4HDR_CHECK(OperatorWeatherResponse(sdr.draft, gt7) && !OperatorWeatherResponse(sdr.draft, agX));
    sdr.draft.productionAlgorithm = native;
    FO4HDR_CHECK(!sdr.ResetAllEnabled());
}

[[nodiscard]] Ids FoldedGroups(const TestPage& page)
{
    Ids ids;
    for (const auto& group : page.built.page.groups)
        if (!group.expanded) ids.push_back(group.id);
    return ids;
}

// The groups of the color pages all start open.
void TestOpenColorPages()
{
    for (const auto build : {BuildLuminancePage, BuildColorsPage, BuildPerHuePage, BuildLightingPage, BuildFogPage,
             BuildSkyPage, BuildEffectsPage})
        FO4HDR_CHECK(FoldedGroups(TestPage(build)).empty());
}

// A folded group opens with the page when one of its settings is changed, shown or not, and an open one stays open.
void TestChangedGroupsOpen()
{
    TestPage toneMapping(BuildGlobalToneMappingPage);
    auto& parameters = toneMapping.draft.toneMapperParameters;
    const auto folded = FoldedGroups(toneMapping);
    OpenChangedGroups(toneMapping.built);
    parameters.flim.printDensity = 45.0;
    OpenChangedGroups(toneMapping.built);
    FO4HDR_CHECK(FoldedGroups(toneMapping) == folded && std::ranges::contains(folded, "flim-post-formation"));
    parameters.flim.midtoneSaturationPercent = 90.0;
    FO4HDR_CHECK(toneMapping.RowIds("flim-post-formation").empty());
    OpenChangedGroups(toneMapping.built);
    FO4HDR_CHECK(toneMapping.Group("flim-post-formation").expanded && !toneMapping.Group("couplers").expanded);
    FO4HDR_CHECK(FoldedGroups(toneMapping).size() == folded.size() - 1U);
}

// Reset all takes a press only while it would change something, a row another one disables included.
void TestResetAllEnabled()
{
    for (const auto build : {BuildOutputPage, BuildPrecisionPage, BuildCompatibilityPage, BuildGlobalToneMappingPage,
             BuildColorProcessingPage, BuildLocalToneMappingPage, BuildLuminancePage, BuildColorsPage, BuildPerHuePage,
             BuildLightingPage, BuildFogPage, BuildSkyPage, BuildEffectsPage, BuildGradePage,
             BuildWeatherResponsePage})
        for (const bool sdr : {false, true}) FO4HDR_CHECK(!TestPage(build, sdr).ResetAllEnabled());

    TestPage colors(BuildColorsPage);
    colors.draft.colorBalance[1].slope = 1.1;
    FO4HDR_CHECK(colors.ResetAllEnabled());
    colors.ResetAll();
    FO4HDR_CHECK(!colors.ResetAllEnabled() && colors.draft == HdrSettings{});

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.strengthPercent = 40.0;
    FO4HDR_CHECK(!perHue.Enabled("per-hue-strength") && perHue.ResetAllEnabled());
    perHue.ResetAll();
    FO4HDR_CHECK(!perHue.ResetAllEnabled());
}

// Reset all with ACES 2.0, then with OpenDRT, restores only that tone mapper, every
// OpenDRT look's settings and the look itself included.
void TestToneMappingResetAllOtherOperators()
{
    using enum ProductionToneMapperAlgorithm;
    const ToneMapperParameters defaults{};
    TestPage page(BuildGlobalToneMappingPage);
    auto& parameters = page.draft.toneMapperParameters;
    page.draft.productionAlgorithm = aces2;
    parameters.acesLookIntensity = 0.5;
    parameters.acesShadowLift = 0.2;
    parameters.openDrtContrast = 1.2;
    parameters.openDrtLook = OpenDrtLook::umbra;
    parameters.openDrtLooks[OpenDrtLookSlot(OpenDrtLook::umbra)].contrast = 1.3;
    page.ResetAll();
    FO4HDR_CHECK(parameters.acesLookIntensity == defaults.acesLookIntensity);
    FO4HDR_CHECK(parameters.acesShadowLift == defaults.acesShadowLift);
    FO4HDR_CHECK(parameters.openDrtContrast == 1.2 && parameters.openDrtLook == OpenDrtLook::umbra);
    page.draft.productionAlgorithm = openDrt;
    parameters.acesShadowLift = 0.2;
    page.ResetAll();
    FO4HDR_CHECK(page.draft.productionAlgorithm == openDrt);
    FO4HDR_CHECK(parameters.openDrtContrast == defaults.openDrtContrast);
    FO4HDR_CHECK(parameters.openDrtLook == OpenDrtLook::standard);
    FO4HDR_CHECK((parameters.openDrtLooks == defaults.openDrtLooks));
    FO4HDR_CHECK(parameters.acesShadowLift == 0.2);
}

// Reset all with Sigmoid restores only its settings, the look and every look's
// settings included, and, in SDR, its own Weather Response, which shows only while
// it is selected.
void TestSigmoidResetAll()
{
    using enum ProductionToneMapperAlgorithm;
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildGlobalToneMappingPage, sdr);
        auto& parameters = page.draft.toneMapperParameters;
        page.draft.productionAlgorithm = sigmoid;
        parameters.sigmoid = {SigmoidChannelMode::rgbRatio, 2.0, -0.5, 50.0, 0.0};
        parameters.sigmoidLook = SigmoidLook::smooth;
        parameters.sigmoidLooks[SigmoidLookSlot(SigmoidLook::reinhard)].recoverPurityPercent = 40.0;
        parameters.openDrtContrast = 1.2;
        if (sdr)
        {
            OperatorWeatherResponse(page.draft, sigmoid) = false;
            FO4HDR_CHECK((page.RowIds("master") == Ids{"method", "sdr-weather-response-sigmoid"}));
        }
        page.ResetAll();
        FO4HDR_CHECK(page.draft.productionAlgorithm == sigmoid && parameters.sigmoidLook == SigmoidLook::standard);
        FO4HDR_CHECK(parameters.sigmoid == SigmoidParameters{} && parameters.sigmoidLooks == kDefaultSigmoidLooks);
        FO4HDR_CHECK(parameters.openDrtContrast == 1.2);
        FO4HDR_CHECK(!sdr || OperatorWeatherResponse(page.draft, sigmoid));
    }
}

// Global Tone Mapping's Look subsection Reset restores the selected tone mapper's look, its
// Look Intensity and spektrafilm's Film. Master's panel Reset restores every row its panel
// showed at the press, the look included, also those its Method reset hides: in SDR, the
// selected tone mapper's Weather Response.
void TestToneMappingSectionResets()
{
    using enum ProductionToneMapperAlgorithm;
    const HdrSettings defaults{};
    TestPage hdr(BuildGlobalToneMappingPage);
    auto& parameters = hdr.draft.toneMapperParameters;
    const auto punchy = AgxLookSlot(AgxLook::punchy);
    hdr.draft.productionAlgorithm = agX;
    parameters.agxLook = AgxLook::punchy;
    parameters.agxLooks[punchy].lookIntensity = 0.5;
    hdr.PressReset("tone-mapper-look");
    FO4HDR_CHECK(parameters.agxLook == AgxLook::standard &&
        parameters.agxLooks[punchy].lookIntensity == defaults.toneMapperParameters.agxLooks[punchy].lookIntensity);
    parameters.agxLook = AgxLook::punchy;
    hdr.PressPanelReset("master");
    FO4HDR_CHECK(hdr.draft.productionAlgorithm == defaults.productionAlgorithm);
    FO4HDR_CHECK(parameters.agxLook == AgxLook::standard);
    hdr.draft.productionAlgorithm = spektrafilm;
    parameters.spektrafilm.film = SpektrafilmFilm::kodakVision3_500t;
    hdr.PressReset("tone-mapper-look");
    FO4HDR_CHECK(parameters.spektrafilm.film == defaults.toneMapperParameters.spektrafilm.film);

    TestPage sdr(BuildGlobalToneMappingPage, true);
    sdr.draft.productionAlgorithm = agX;
    OperatorWeatherResponse(sdr.draft, agX) = false;
    sdr.PressPanelReset("master");
    FO4HDR_CHECK(sdr.draft.productionAlgorithm == gt7 && OperatorWeatherResponse(sdr.draft, agX));
}

// Reset all reaches the rows a switch disables: Per Hue's and Weather Response's
// while they are off, Weather Response's Enabled while an SDR tone mapper holds it
// on, and Print, which Auto Print disables, with the rest of spektrafilm's settings.
void TestResetAllReachesSwitchedRows()
{
    TestPage toneMapping(BuildGlobalToneMappingPage);
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    auto& film = toneMapping.draft.toneMapperParameters.spektrafilm;
    film.printAuto = false;
    film.print = SpektrafilmPrint::kodak2383;
    toneMapping.ResetAll();
    FO4HDR_CHECK(film.printAuto && film.print == SpektrafilmParameters{}.print);

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.strengthPercent = 40.0;
    perHue.draft.perHue.valueMask = 30.0;
    perHue.draft.perHue.regions[3].brightness = 20.0;
    perHue.ResetAll();
    FO4HDR_CHECK((perHue.draft.perHue == HdrSettings{}.perHue));

    TestPage weatherOff(BuildWeatherResponsePage);
    auto& response = weatherOff.draft.weatherGradeResponse;
    response.enabled = false;
    response.luminance.gain = 2.0;
    response.color.coefficients[2] = 0.5;
    weatherOff.ResetAll();
    FO4HDR_CHECK((response == HdrSettings{}.weatherGradeResponse));

    const auto sdrDefaults = DefaultSdrSettings();
    TestPage weather(BuildWeatherResponsePage, true);
    weather.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    weather.draft.weatherGradeResponse.enabled = !sdrDefaults.weatherGradeResponse.enabled;
    FO4HDR_CHECK(!weather.Enabled("weather-enabled"));
    weather.ResetAll();
    FO4HDR_CHECK(weather.draft.weatherGradeResponse.enabled ==
        sdrDefaults.weatherGradeResponse.enabled);
}

// Grade Share ends spektrafilm's Look group, while Master keeps Method and SDR's Weather
// Response switch: a free slider from 0% to 100%, 50% by default, enabled with the response
// off too, and restored by Reset all.
void TestGradeShareRow()
{
    for (const bool sdr : {false, true})
    {
        TestPage toneMapping(BuildGlobalToneMappingPage, sdr);
        auto& draft = toneMapping.draft;
        const auto hidden = toneMapping.RowIds("tone-mapper-look");
        FO4HDR_CHECK(std::ranges::find(hidden, "spektrafilm-grade-share") == hidden.end());
        draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
        FO4HDR_CHECK((toneMapping.RowIds("tone-mapper-look") ==
            Ids{"spektrafilm-film", "spektrafilm-print-auto", "spektrafilm-print", "spektrafilm-grade-share"}));
        Ids master{"method"};
        if (sdr) master.emplace_back("sdr-weather-response-spektrafilm");
        FO4HDR_CHECK(toneMapping.RowIds("master") == master);
        const auto& slider =
            std::get<dmui::DoubleSettingControl>(toneMapping.Row("spektrafilm-grade-share").control);
        FO4HDR_CHECK(slider.range && slider.range->minimum == 0.0 && slider.range->maximum == 100.0);
        FO4HDR_CHECK(!slider.quantization.has_value());
        draft.weatherGradeResponse.enabled = false;
        OperatorWeatherResponse(draft, ProductionToneMapperAlgorithm::spektrafilm) = false;
        FO4HDR_CHECK(toneMapping.Enabled("spektrafilm-grade-share") &&
            !toneMapping.Noted("spektrafilm-grade-share"));
        draft.spektrafilmGradeSharePercent = 80.0;
        toneMapping.ResetAll();
        FO4HDR_CHECK(draft.spektrafilmGradeSharePercent == 50.0);
    }
}

// A row Grade Share scales, saved at saved: it stays editable and shows its saved
// value, with a note naming Grade Share while spektrafilm keeps less than 100%.
void CheckGradeShareRow(TestPage& page, std::string_view id, double saved)
{
    auto& draft = page.draft;
    const auto shown = [&page, id] { return std::get<double>(page.Row(id).binding.get()); };
    FO4HDR_CHECK(page.Enabled(id) && !page.Noted(id) && shown() == saved);
    draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    FO4HDR_CHECK(page.Enabled(id) && page.Noted(id) && shown() == saved);
    draft.spektrafilmGradeSharePercent = 100.0;
    FO4HDR_CHECK(page.Enabled(id) && !page.Noted(id));
    draft.spektrafilmGradeSharePercent = 50.0;
    draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
}

// Grade Share notes Grade Luminance and Grade Color, also with the response off,
// and neither the Fallback Grade rows nor the Baselines, which it leaves alone.
void TestGradeShareDependents()
{
    TestPage grade(BuildGradePage);
    grade.draft.vanillaColorGradingLuminancePercent = 80.0;
    CheckGradeShareRow(grade, "grade-luminance", 80.0);
    CheckGradeShareRow(grade, "grade-color", 100.0);
    grade.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    FO4HDR_CHECK(!grade.Noted("fallback-grade-luminance"));
    grade.draft.weatherGradeResponse.enabled = false;
    FO4HDR_CHECK(grade.Noted("grade-luminance"));
    TestPage weather(BuildWeatherResponsePage);
    weather.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    FO4HDR_CHECK(!weather.Noted("luminance-base"));
}

// Render Precision and Dithering share one group. Dithering alone applies at once, so
// its reset asks the renderer to commit; Enable HDR's waits for the next start. SDR has
// no HDR10 output, so its Dithering text names only the buffers.
void TestPrecisionPage()
{
    TestPage precision(BuildPrecisionPage);
    FO4HDR_CHECK((precision.RowIds("bit-depth") == Ids{"render-precision", "dithering"}));
    FO4HDR_CHECK(precision.Row("dithering").description.contains("HDR10"));
    FO4HDR_CHECK(!TestPage(BuildPrecisionPage, true).Row("dithering").description.contains("HDR10"));
    FO4HDR_CHECK(precision.Enabled("dithering") && !precision.Noted("dithering"));
    precision.interfaceDraft.dithering = false;
    precision.interfaceDraft.renderPrecision = RenderPrecision::low;
    precision.ResetAll();
    FO4HDR_CHECK(precision.interfaceDraft.dithering && precision.commitRequested);
    FO4HDR_CHECK(precision.interfaceDraft.renderPrecision == RenderPrecision::high);

    TestPage output(BuildOutputPage);
    output.interfaceDraft.hdrEnabled = false;
    output.ResetRows({"hdr-enabled"});
    FO4HDR_CHECK(output.interfaceDraft.hdrEnabled && !output.commitRequested);
}

}  // namespace

void TestSettingsPages()
{
    TestColorPageStructure();
    TestWeatherResponseStructure();
    TestOperatorGroupLabel();
    TestGt7Rows();
    TestLookGroups();
    TestMethodDescriptions();
    TestHostedWhiteRows();
    TestOpenDrtRows();
    TestSigmoidRows();
    TestFlimRows();
    TestSpektrafilmRows();
    TestPendingOperatorNotice();
    TestSpektrafilmSectionResets();
    TestFlimSectionResets();
    TestCategoriesWithReset();
    TestCategoryResets();
    TestPrecisionPage();
    TestDisabledDependents();
    TestSliderDependentsStayEnabled();
    TestWeatherResponseDependents();
    TestHalationRows();
    TestSteadyExposureRow();
    TestFilmGrainRows();
    TestResetAllReachesDisabledRows();
    TestToneMappingResetAll();
    TestResetAllEnabled();
    TestOpenColorPages();
    TestChangedGroupsOpen();
    TestToneMappingResetAllOtherOperators();
    TestSigmoidResetAll();
    TestFlimResetAll();
    TestToneMappingSectionResets();
    TestResetAllReachesSwitchedRows();
    TestGradeShareRow();
    TestGradeShareDependents();
}

}  // namespace fo4hdr::tests
