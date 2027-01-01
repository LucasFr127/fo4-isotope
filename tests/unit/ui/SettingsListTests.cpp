// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "SettingsList.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr::tests {
namespace {

using Build = void (*)(SettingsPageBuilder&);
constexpr std::array<std::pair<const char*, Build>, 18> kPages{{{"output", BuildOutputPage},
    {"precision", BuildPrecisionPage}, {"compatibility", BuildCompatibilityPage},
    {"global-tone-mapping", BuildGlobalToneMappingPage}, {"color-processing", BuildColorProcessingPage},
    {"local-tone-mapping", BuildLocalToneMappingPage}, {"luminance", BuildLuminancePage},
    {"tone-curve", BuildToneCurvePage}, {"colors", BuildColorsPage}, {"per-hue", BuildPerHuePage},
    {"split-tone", BuildSplitTonePage}, {"effects", BuildEffectsPage},
    {"lighting", BuildLightingPage}, {"fog", BuildFogPage}, {"sky", BuildSkyPage}, {"grade", BuildGradePage},
    {"weather-response", BuildWeatherResponsePage}, {"renderer", BuildRendererPage}}};

[[nodiscard]] bool ReadPage(SettingsList& list, const char* id, const TestPage& page, std::uint32_t build = 1)
{
    return list.Read({id, &page.built, build});
}

// As the menu looks for a row: what was typed, in one piece, in any case.
[[nodiscard]] Ids Found(const char* id, const TestPage& page, std::string_view typed)
{
    const auto lower = [](std::string text) {
        std::ranges::transform(text, text.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
        return text;
    };
    SettingsList list;
    (void)ReadPage(list, id, page);
    Ids found;
    for (const auto& setting : list.Settings().at(id))
        if (lower(setting.row->label + "\n" + setting.help + "\n" + setting.words).contains(lower(std::string{typed})))
            found.push_back(setting.row->id);
    return found;
}

[[nodiscard]] bool IsAllowedId(const std::string& id)
{
    return id.size() <= 128 && std::ranges::all_of(id, [](unsigned char letter) {
        return std::isalnum(letter) != 0 || std::string_view{"._-/"}.contains(static_cast<char>(letter));
    });
}

[[nodiscard]] bool FitsMenu(const ListedSetting& setting)
{
    return !setting.row->label.empty() && setting.help.size() <= 4096 && setting.words.size() <= 4096;
}

// One output with one tone mapper.
struct Situation
{
    bool sdr{};
    ProductionToneMapperAlgorithm algorithm{};
};

// The menu refuses a list with two equal ids or a longer text, and then finds no setting at all.
void CheckListedPage(const std::pair<const char*, Build>& listed, const Situation& situation, std::set<std::string>& ids)
{
    TestPage page(listed.second, situation.sdr);
    page.draft.productionAlgorithm = situation.algorithm;
    if (page.built.prepare) page.built.prepare(page.built);
    SettingsList list;
    (void)ReadPage(list, listed.first, page);
    for (const auto& setting : list.Settings().at(listed.first))
    {
        FO4HDR_CHECK(ids.insert(setting.id).second && IsAllowedId(setting.id) && list.Contains(setting.id));
        FO4HDR_CHECK(FitsMenu(setting));
        FO4HDR_CHECK(RowShown(*setting.row) && !std::holds_alternative<TextControl>(setting.row->control));
    }
}

void CheckEveryList()
{
    for (const bool sdr : {false, true})
        for (std::size_t algorithm = 0; algorithm < kProductionToneMapperAlgorithmCount; ++algorithm)
        {
            std::set<std::string> ids;
            for (const auto& page : kPages)
                CheckListedPage(page, {sdr, static_cast<ProductionToneMapperAlgorithm>(algorithm)}, ids);
            FO4HDR_CHECK(ids.size() > 100);
        }
}

// The list is another one only after a change that it shows: other rows or texts, or a setting that is changed.
void CheckListChanges()
{
    constexpr auto id = "global-tone-mapping";
    TestPage page(BuildGlobalToneMappingPage);
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    SettingsList list;
    FO4HDR_CHECK(ReadPage(list, id, page));
    FO4HDR_CHECK(!ReadPage(list, id, page));
    FO4HDR_CHECK(!list.Contains(ListedId(id, "look")));
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
    FO4HDR_CHECK(ReadPage(list, id, page));
    FO4HDR_CHECK(list.Contains(ListedId(id, "look")));
    // Built again, the page has new rows.
    FO4HDR_CHECK(ReadPage(list, id, page, 2));
    page.draft.toneMapperParameters.agxContrast += 0.5;
    FO4HDR_CHECK(ReadPage(list, id, page, 2));
    FO4HDR_CHECK(!ReadPage(list, id, page, 2));
    page.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(ReadPage(list, id, page, 2) && !list.Contains(ListedId(id, "look")));
}

// The same for a page's last row, whose text changes and which then goes. The menu refuses a page that draws a row it
// was not told about.
void CheckLastRowListed()
{
    TestPage fog(BuildFogPage);
    auto& last = fog.built.groups.back().settings.back();
    std::string text{"One."};
    bool shown = true;
    last.descriptionNow = [&text] { return text; };
    last.isVisible = [&shown] { return shown; };
    SettingsList list;
    FO4HDR_CHECK(ReadPage(list, "fog", fog) && list.Contains(ListedId("fog", last.id)));
    text = "Two.";
    FO4HDR_CHECK(ReadPage(list, "fog", fog) && list.Settings().at("fog").back().help == text);
    shown = false;
    FO4HDR_CHECK(ReadPage(list, "fog", fog) && !list.Contains(ListedId("fog", last.id)));
}

// The pages stand in the list side by side, and it can be emptied.
void CheckListOfPages()
{
    const TestPage sky(BuildSkyPage);
    const TestPage fog(BuildFogPage);
    SettingsList list;
    FO4HDR_CHECK(ReadPage(list, "sky", sky) && ReadPage(list, "fog", fog));
    FO4HDR_CHECK(list.Contains("sky/water-tint") && list.Contains("fog/mist"));
    FO4HDR_CHECK(list.Clear() && list.Settings().empty() && !list.Contains("fog/mist"));
    FO4HDR_CHECK(!list.Clear());
}

// A setting is found by its section, its options and by what other programs call it.
void CheckSearchWords()
{
    const TestPage colors(BuildColorsPage);
    FO4HDR_CHECK((Found("colors", colors, "white balance") ==
        Ids{"temperature", "tint", "auto-white-balance", "light-source", "light-temperature", "light-tint"}));
    FO4HDR_CHECK((Found("colors", colors, "TUNGSTEN") == Ids{"light-source"}));
    FO4HDR_CHECK((Found("colors", colors, "vibrance") == Ids{"color-boost"}));
    for (const auto* text : {"lift", "gamma", "gain"}) FO4HDR_CHECK(Found("colors", colors, text).size() == 9);
    const TestPage splitTone(BuildSplitTonePage);
    for (const auto* text : {"split toning", "color toning", "color grading", "color wheels"})
        FO4HDR_CHECK(Found("split-tone", splitTone, text).size() == 17);
    FO4HDR_CHECK((Found("split-tone", splitTone, "midtones hue") == Ids{"split-tone-midtones-hue"}));
    const TestPage perHue(BuildPerHuePage);
    for (const auto* text : {"hsl", "hsv", "color mixer"}) FO4HDR_CHECK(Found("per-hue", perHue, text).size() == 23);
    FO4HDR_CHECK(Found("per-hue", perHue, "master").empty());
    const TestPage effects(BuildEffectsPage);
    for (const auto* text : {"depth of field", "DOF", "pipboy"})
        FO4HDR_CHECK((Found("effects", effects, text) == Ids{"distance-blur"}));
    FO4HDR_CHECK(Found("effects", effects, "eye adaptation") == effects.RowIds("auto-exposure"));
    FO4HDR_CHECK(Found("effects", effects, "glare") == effects.RowIds("bloom"));
    const TestPage output(BuildOutputPage);
    FO4HDR_CHECK((Found("output", output, "pipboy") == Ids{"pip-boy-brightness"}));
    TestPage toneMapping(BuildGlobalToneMappingPage);
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::dcf;
    for (const auto* text : {"roll-off", "roll off", "rolloff"})
        FO4HDR_CHECK(std::ranges::contains(Found("global-tone-mapping", toneMapping, text), "3dcf-highlight-roll-off"));
    for (const auto* text : {"view transform", "look", "profile", "film simulation"})
        FO4HDR_CHECK(std::ranges::contains(Found("global-tone-mapping", toneMapping, text), "method"));
    // Method describes the selected tone mapper.
    FO4HDR_CHECK(Found("global-tone-mapping", toneMapping, "gran turismo").empty());
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK((Found("global-tone-mapping", toneMapping, "gran turismo") == Ids{"method"}));
    const TestPage fog(BuildFogPage);
    for (const auto& [text, row] : {std::pair{"haze", "fog"}, {"dehaze", "fog"}, {"volumetric", "god-rays"},
             {"light shafts", "god-rays"}, {"sunbeams", "god-rays"}})
        FO4HDR_CHECK((Found("fog", fog, text) == Ids{row}));
}

void CheckCurveWords()
{
    const TestPage curves(BuildToneCurvePage);
    for (const auto* text : {"S-curve", "RGB curves", "point curve"})
        FO4HDR_CHECK(Found("tone-curve", curves, text).size() == 7);
    FO4HDR_CHECK((Found("tone-curve", curves, "green curve") == Ids{"tone-curve-green"}));
}

// "Changed" finds what differs from its default, on every page alike.
void CheckChangedWord()
{
    TestPage colors(BuildColorsPage);
    FO4HDR_CHECK(Found("colors", colors, "changed settings").empty());
    colors.draft.temperature = 12.0;
    colors.draft.lightTemperatureKelvin = 5000.0;
    colors.draft.colorBalance[2].slope = 1.2;
    FO4HDR_CHECK((Found("colors", colors, "changed settings") == Ids{"temperature", "light-temperature", "blue-slope"}));
}

// The menu hides a row under "Changed only" while the value it gets is the default it gets.
void CheckComparedDefaults()
{
    TestPage output(BuildOutputPage);
    const auto changed = [&output](const char* id, bool held = false) {
        const auto& row = output.Row(id);
        const auto shown = row.binding.get();
        return DefaultToCompare(row, shown, held) != shown;
    };
    FO4HDR_CHECK(!changed("display-peak") && !changed("display-peak-auto"));
    // Dragged through its default, a row stays until the release that saves it.
    FO4HDR_CHECK(changed("display-peak", true));
    // Under Auto it shows the peak in use, whatever its own is.
    output.view.display.usablePeakNits = 640.0;
    FO4HDR_CHECK(!changed("display-peak"));
    output.draft.displayPeakNits = 640.0;
    FO4HDR_CHECK(changed("display-peak"));
    output.draft.displayPeakAuto = false;
    FO4HDR_CHECK(changed("display-peak-auto"));
}

// What a slider takes: values on its steps, within its limits, and its default for what is no number.
void CheckAllowedValues()
{
    const SettingRow stepped{.control = SliderControl{.minimum = 0.5, .maximum = 4.0, .step = 0.1}, .defaultValue = 2.0};
    const auto taken = [](const SettingRow& row, double value) { return std::get<double>(AllowedValue(row, value)); };
    FO4HDR_CHECK(std::abs(taken(stepped, 1.234) - 1.2) < 1e-12 && taken(stepped, 9.0) == 4.0 && taken(stepped, 0.0) == 0.5);
    FO4HDR_CHECK(taken(stepped, std::numeric_limits<double>::quiet_NaN()) == 2.0);
    const SettingRow loose{.control = SliderControl{.minimum = 0.0, .maximum = 4.0}, .defaultValue = 2.0};
    FO4HDR_CHECK(taken(loose, 1.234) == 1.234);
}

// A category offers its Reset where no row's own does the same: for two changed settings, or for one that another
// setting greys together with its Reset.
void CheckCategoriesWithReset()
{
    TestPage output(BuildOutputPage);
    output.draft.displayPeakAuto = false;
    FO4HDR_CHECK(!output.HasReset("brightness"));
    output.draft.displayPeakNits = 800.0;
    FO4HDR_CHECK(output.HasReset("brightness"));
    output.draft.displayPeakAuto = true;
    FO4HDR_CHECK(!output.Enabled("display-peak") && output.HasReset("brightness"));
    // A table greys its cells with it.
    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.regions[3].hueDegrees = 5.0;
    FO4HDR_CHECK(perHue.HasReset("hues"));
    perHue.draft.perHue.enabled = true;
    FO4HDR_CHECK(!perHue.HasReset("hues"));
    // Light Source shows what the two sliders under it store, and counts as none.
    TestPage colors(BuildColorsPage);
    colors.draft.lightTemperatureKelvin = 5000.0;
    FO4HDR_CHECK(colors.Row("light-source").isChanged() && !SettingChanged(colors.Row("light-source")));
    FO4HDR_CHECK(!colors.HasReset("white-balance"));
    colors.draft.lightTint = 4.0;
    FO4HDR_CHECK(colors.HasReset("white-balance"));
}

// A closed section says how many settings it would show, not those of the other tone mappers.
void CheckCounts()
{
    TestPage toneMapping(BuildGlobalToneMappingPage);
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    const auto& group = toneMapping.Group("tone-mapper-settings");
    const auto shown = toneMapping.RowIds("tone-mapper-settings").size();
    FO4HDR_CHECK(shown != 0 && shown < group.settings.size() && CountSettings(std::span{&group, 1}).shown == shown);
}

// Revert is there for what differs from when the menu opened, and shows it in the picture.
void CheckRevert()
{
    TestPage sky(BuildSkyPage);
    FO4HDR_CHECK(!RevertEnabled(sky.built));
    sky.draft.sky.waterTint = 5.0;
    FO4HDR_CHECK(RevertEnabled(sky.built) && !sky.commitRequested);
    Revert(sky.built);
    FO4HDR_CHECK(sky.draft.sky.waterTint == HdrSettings{}.sky.waterTint && sky.commitRequested && !RevertEnabled(sky.built));
}

// A panel offers one for changes in more than one of its sections. A subsection that holds all of them has its own.
void CheckPanelsWithReset()
{
    TestPage flim(BuildGlobalToneMappingPage);
    flim.draft.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
    const auto panel = [&flim] {
        const auto& groups = flim.built.groups;
        return std::span{groups}.subspan(static_cast<std::size_t>(
            std::ranges::find(groups, "tone-mapper-settings", &SettingGroup::id) - groups.begin()));
    };
    auto& parameters = flim.draft.toneMapperParameters.flim;
    FO4HDR_CHECK(!OffersCategoryReset(panel()));
    parameters.printDensity = 45.0;
    parameters.filmDensity = 6.0;
    FO4HDR_CHECK(OffersCategoryReset(panel()) && !flim.HasReset("flim-print"));
    parameters.filmDensity = FlimParameters{}.filmDensity;
    parameters.printExposureEv = 5.0;
    FO4HDR_CHECK(!OffersCategoryReset(panel()) && flim.HasReset("flim-print"));
}

// Reset all says what it would do, or why it is greyed.
void CheckResetAllTexts()
{
    TestPage sky(BuildSkyPage);
    const auto text = [&sky] { return ResetAllTooltip(sky.built); };
    const auto unchanged = text();
    sky.draft.sky.waterTint = 5.0;
    FO4HDR_CHECK(unchanged.contains("already") && !text().contains("already"));
    CurrentSettingsFrame().compared = {sky.draft, {}, "Interior", true};
    FO4HDR_CHECK(text().ends_with("Interior uses."));
}

// Every button under a note leads to a setting that its page shows in that state.
void CheckLink(const std::optional<SettingLink>& link, const char* page, const TestPage& target)
{
    FO4HDR_CHECK(link && std::string_view{link->page} == page);
    if (!link) return;
    SettingsList list;
    (void)ReadPage(list, page, target);
    FO4HDR_CHECK(list.Contains(ListedId(link->page, link->row)));
}

void CheckLinks()
{
    const auto linkOf = [](TestPage& page, std::string_view row) {
        FO4HDR_CHECK(page.Noted(row));
        const auto note = page.Row(row).noteNow();
        return note ? note->link : std::nullopt;
    };
    {
        TestPage grade(BuildGradePage);
        grade.draft.weatherGradeResponse.enabled = false;
        CheckLink(linkOf(grade, "fallback-grade-color"), "weather-response", TestPage(BuildWeatherResponsePage));
        grade.view.hostedHdr = true;
        CheckLink(linkOf(grade, "grading-method"), "compatibility", TestPage(BuildCompatibilityPage));
        grade.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
        grade.draft.spektrafilmGradeSharePercent = 50.0;
        const auto link = linkOf(grade, "grade-color");
        TestPage toneMapping(BuildGlobalToneMappingPage);
        toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
        CheckLink(link, "global-tone-mapping", toneMapping);
    }
    for (std::size_t index = 0; index < kProductionToneMapperAlgorithmCount; ++index)
    {
        const auto algorithm = static_cast<ProductionToneMapperAlgorithm>(index);
        if (algorithm == ProductionToneMapperAlgorithm::native) continue;
        TestPage weather(BuildWeatherResponsePage, true);
        weather.draft.productionAlgorithm = algorithm;
        OperatorWeatherResponse(weather.draft, algorithm) = true;
        if (!OperatorForcesWeatherResponse(weather.draft)) continue;
        const auto link = linkOf(weather, "weather-enabled");
        TestPage toneMapping(BuildGlobalToneMappingPage, true);
        toneMapping.draft.productionAlgorithm = algorithm;
        CheckLink(link, "global-tone-mapping", toneMapping);
    }
    TestPage toneMapping(BuildGlobalToneMappingPage);
    toneMapping.draft.colorProcessing.method = ColorProcessingMethod::evils;
    CheckLink(linkOf(toneMapping, "method"), "color-processing", TestPage(BuildColorProcessingPage));
    TestPage processing(BuildColorProcessingPage, true);
    processing.draft.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(!processing.built.messageLink());
    processing.draft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    const auto link = processing.built.messageLink();
    CheckLink(link, "global-tone-mapping", TestPage(BuildGlobalToneMappingPage, true));
}

// A line has at most 60 letters, unless a word alone has more, and a letter may take several bytes.
void CheckLineBreaks()
{
    FO4HDR_CHECK(WithLineBreaks("Short.") == "Short." && WithLineBreaks("").empty());
    const std::string sixty(60, 'a');
    FO4HDR_CHECK(WithLineBreaks(sixty + " b") == sixty + "\nb" && WithLineBreaks(sixty + "a b") == sixty + "a\nb");
    FO4HDR_CHECK(WithLineBreaks("one\ntwo " + sixty) == "one\ntwo\n" + sixty);
    std::string wide;
    for (int letter = 0; letter < 58; ++letter) wide += "\xC3\xA4";
    FO4HDR_CHECK(WithLineBreaks(wide + " b") == wide + " b" && WithLineBreaks(wide + " bb") == wide + "\nbb");
    std::string words;
    for (int word = 0; word < 40; ++word) words += "words ";
    std::size_t start = 0;
    const auto broken = WithLineBreaks(words);
    for (std::size_t end = broken.find('\n'); end != std::string::npos; end = broken.find('\n', start))
    {
        FO4HDR_CHECK(end - start == 59);
        start = end + 1;
    }
    FO4HDR_CHECK(start == 180);
}

}  // namespace

void TestSettingsList()
{
    CheckEveryList();
    CheckListChanges();
    CheckLastRowListed();
    CheckListOfPages();
    CheckSearchWords();
    CheckCurveWords();
    CheckChangedWord();
    CheckComparedDefaults();
    CheckAllowedValues();
    CheckCategoriesWithReset();
    CheckPanelsWithReset();
    CheckCounts();
    CheckRevert();
    CheckResetAllTexts();
    CheckLinks();
    CheckLineBreaks();
}

}  // namespace fo4hdr::tests
