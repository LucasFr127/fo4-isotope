// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "PageSearch.hpp"
#include "SceneSwitch.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace fo4hdr::tests {
namespace {

constexpr PageTexts kColors{"Colors", "White balance (warmer or cooler) and more.", kSceneNames};
constexpr PageTexts kSky{"Sky & Water", "The sky's color and the water.", kSceneNames};
constexpr PageTexts kFog{"Fog", "The game's fog or haze, and its color.", kSceneNames};
constexpr PageTexts kLighting{"Lighting", "Lamps, neon and light contrast."};
constexpr PageTexts kLocal{"Local Tone Mapping", "Dynamic range compression per area of the scene."};

void Search(TestPage& page, std::string_view text, bool modifiedOnly = false, const PageTexts& named = {})
{
    ApplyFilter(page.built, named, {.search = std::string(text), .modifiedOnly = modifiedOnly});
}

// The rows left on the page, without those a table draws.
[[nodiscard]] Ids LeftRows(const TestPage& page)
{
    Ids rows;
    for (const auto& group : page.GroupIds())
        for (const auto& row : page.HostRowIds(group)) rows.push_back(row);
    return rows;
}

// A row is found by a word that begins what is searched for, in its label, description or group's title or in a
// choice's options, whatever its case and whatever stands between the letters.
void CheckFoundRows()
{
    TestPage colors(BuildColorsPage);
    const auto found = [&colors](std::string_view text) {
        Search(colors, text);
        return LeftRows(colors);
    };
    FO4HDR_CHECK((found("neon") == Ids{"neon-colors"}));
    FO4HDR_CHECK((found("TUNGSTEN") == Ids{"light-source"}));
    FO4HDR_CHECK((found("film dye") == Ids{"film-saturation", "density"}));
    FO4HDR_CHECK((found("whitebalance") ==
        Ids{"temperature", "tint", "auto-white-balance", "light-source", "light-temperature", "light-tint"}));
    FO4HDR_CHECK((found("light temp") == Ids{"light-source", "light-temperature"}));
    // Where no row has the words together, they may stand apart.
    FO4HDR_CHECK((found("dull saturated") == Ids{"color-boost"}));
    // Words are only together in one clause: Method's text has "Saturation, Color Boost".
    FO4HDR_CHECK(found("saturation intensity").front() == "saturation" && found("saturation color").size() > 1);
    // "ones" is only inside words such as tones.
    FO4HDR_CHECK(found("ones").empty() && found("no such setting").empty());
    FO4HDR_CHECK(FoundCount(colors.built) == 0);
    // Another alphabet finds nothing, and with no letter or digit nothing is asked for.
    FO4HDR_CHECK(found("\xD1\x86\xD0\xB2\xD0\xB5\xD1\x82").empty());
    FO4HDR_CHECK(!Filtering({.search = " -"}) && Filtering({.search = " -a"}) && Filtering({.modifiedOnly = true}));
    // The host's rows, and with them the three lines each of two tables.
    FO4HDR_CHECK(found("").size() == 21 && FoundCount(colors.built) == 27);

    TestPage output(BuildOutputPage);
    Search(output, "pipboy");
    FO4HDR_CHECK((LeftRows(output) == Ids{"pip-boy-brightness"}));
}

// What a row shows counts, such as its unit and the selected tone mapper's text, and an id, which it does not show,
// counts nothing.
void CheckShownTexts()
{
    TestPage output(BuildOutputPage);
    Search(output, "nits");
    FO4HDR_CHECK((LeftRows(output) == Ids{"display-peak", "ui-white", "video-white"}));
    Search(output, "0f");
    FO4HDR_CHECK(LeftRows(output).empty());
    TestPage toneMapping(BuildGlobalToneMappingPage);
    Search(toneMapping, "gran turismo");
    FO4HDR_CHECK((LeftRows(toneMapping) == Ids{"method"}));
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
    Search(toneMapping, "gran turismo");
    FO4HDR_CHECK(LeftRows(toneMapping).empty());
    TestPage local(BuildLocalToneMappingPage);
    Search(local, "local");
    FO4HDR_CHECK((LeftRows(local) == Ids{"local-tone-mapping-enabled"}));
}

// A table stays whole while one of its cells is found, and each found cell counts.
void CheckFoundTables()
{
    TestPage colors(BuildColorsPage);
    Search(colors, "midtones");
    const auto& tones = colors.Group("split-tone");
    FO4HDR_CHECK(ShownTable(colors.built, tones) != nullptr && HeadingCount(colors.built, tones) == 3);
    FO4HDR_CHECK(colors.HostRowIds("split-tone").empty() && FoundCount(colors.built) == 3);
    FO4HDR_CHECK(ShownTable(colors.built, colors.Group("color-balance")) == nullptr);
    Search(colors, "midtones hue");
    FO4HDR_CHECK(ShownTable(colors.built, tones) != nullptr && FoundCount(colors.built) == 1);
    FO4HDR_CHECK(HeadingCount(colors.built, tones) == 1);
    Search(colors, "");
    FO4HDR_CHECK(HeadingCount(colors.built, tones) == 8);
    Search(colors, "smoothness");
    FO4HDR_CHECK(ShownTable(colors.built, tones) == nullptr && HeadingCount(colors.built, tones) == 1);
}

// Modified only leaves what differs from its default, a disabled row included, and a search narrows it further.
void CheckModifiedOnly()
{
    TestPage colors(BuildColorsPage);
    Search(colors, "", true);
    FO4HDR_CHECK(FoundCount(colors.built) == 0 && LeftRows(colors).empty());
    colors.draft.temperature = 12.0;
    colors.draft.colorBoostPercent = 20.0;
    colors.draft.colorBalance[2].slope = 1.2;
    Search(colors, "", true);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"temperature", "color-boost"}) && FoundCount(colors.built) == 3);
    Search(colors, "boost", true);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"color-boost"}));

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.strengthPercent = 50.0;
    Search(perHue, "", true);
    FO4HDR_CHECK((LeftRows(perHue) == Ids{"per-hue-strength"}));
}

// A slider dragged through its default stays on the page until it is released.
void CheckDraggedRow()
{
    TestPage colors(BuildColorsPage);
    const auto& temperature = colors.Row("temperature");
    colors.draft.temperature = 12.0;
    Search(colors, "", true);
    temperature.onEdit({0.0, true, false});
    colors.draft.temperature = 0.0;
    Search(colors, "", true);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"temperature"}));
    temperature.onEdit({0.0, false, true});
    Search(colors, "", true);
    FO4HDR_CHECK(LeftRows(colors).empty());
}

// A page's full name, or several words of it, finds the whole page, also where a row has them. One word finds rows.
void CheckPageNames()
{
    TestPage local(BuildLocalToneMappingPage);
    for (const auto* text : {"local tone mapping", "Tone Mapping"})
    {
        Search(local, text, false, kLocal);
        FO4HDR_CHECK(!Filtering(local.built) && FoundCount(local.built) == 7);
    }
    TestPage sky(BuildSkyPage);
    Search(sky, "sky water", false, kSky);
    FO4HDR_CHECK(!Filtering(sky.built));
    Search(sky, "water", false, kSky);
    FO4HDR_CHECK((LeftRows(sky) == Ids{"water-brightness", "water-temperature", "water-tint"}));
}

// The page's own texts answer for their words: a row needs only the others, and where they have all, the rows with the
// most are found, or without any the whole page. Modified only still counts, and does not turn a page that has the
// setting into a named one.
void CheckNamedPage()
{
    TestPage fog(BuildFogPage);
    Search(fog, "haze", false, kFog);
    FO4HDR_CHECK(FoundCount(fog.built) == 12);
    Search(fog, "haze", true, kFog);
    FO4HDR_CHECK(FoundCount(fog.built) == 0);
    fog.draft.fog.fogPercent = 50.0;
    Search(fog, "haze", true, kFog);
    FO4HDR_CHECK((LeftRows(fog) == Ids{"fog"}));
    TestPage sky(BuildSkyPage);
    Search(sky, "night water", false, kSky);
    FO4HDR_CHECK((LeftRows(sky) == Ids{"water-brightness", "water-temperature", "water-tint"}));
    Search(sky, "color temperature", false, kSky);
    FO4HDR_CHECK((LeftRows(sky) == Ids{"sky-temperature", "water-temperature"}));
    TestPage colors(BuildColorsPage);
    Search(colors, "warmer", false, kColors);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"temperature"}));
    Search(colors, "color temperature", false, kColors);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"temperature", "light-source", "light-temperature"}));
    Search(colors, "night", false, kColors);
    FO4HDR_CHECK(FoundCount(colors.built) == 27 && !Filtering(colors.built));
    TestPage lighting(BuildLightingPage);
    lighting.draft.lighting.lampBrightnessPercent = 150.0;
    Search(lighting, "neon", true, kLighting);
    FO4HDR_CHECK(FoundCount(lighting.built) == 0);
}

// What other programs call a setting or a group finds it, but only on a page whose own texts do not have the words.
void CheckOtherNames()
{
    TestPage colors(BuildColorsPage);
    const Ids splitTone{"split-tone-amount", "split-tone-balance", "split-tone-smoothness", "split-tone-colorize",
        "split-tone-preserve-luminance"};
    Search(colors, "vibrance", false, kColors);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"color-boost"}));
    for (const auto* text : {"split toning", "color toning"})
    {
        Search(colors, text, false, kColors);
        FO4HDR_CHECK(LeftRows(colors) == splitTone && FoundCount(colors.built) == 14);
    }
    for (const auto* text : {"lift", "gamma", "gain"})
    {
        Search(colors, text, false, kColors);
        FO4HDR_CHECK(LeftRows(colors).empty() && FoundCount(colors.built) == 9);
    }
    Search(colors, "color", false, kColors);
    FO4HDR_CHECK(!std::ranges::contains(LeftRows(colors), "split-tone-amount"));

    TestPage perHue(BuildPerHuePage);
    for (const auto* text : {"HSL", "hsv", "color mixer"})
    {
        Search(perHue, text);
        FO4HDR_CHECK((LeftRows(perHue) == Ids{"per-hue-enabled", "per-hue-strength"}));
        FO4HDR_CHECK(ShownTable(perHue.built, perHue.Group("hues")) != nullptr);
    }
    TestPage effects(BuildEffectsPage);
    for (const auto* text : {"depth of field", "DOF"})
    {
        Search(effects, text);
        FO4HDR_CHECK((LeftRows(effects) == Ids{"distance-blur"}));
    }
    Search(effects, "glare");
    FO4HDR_CHECK(
        (LeftRows(effects) == Ids{"bloom", "bloom-threshold", "bloom-saturation", "soft-glow", "soft-glow-size"}));
    Search(effects, "eye adaptation");
    FO4HDR_CHECK(LeftRows(effects) == effects.RowIds("auto-exposure"));
    TestPage fog(BuildFogPage);
    for (const auto& [text, row] : {std::pair{"haze", "fog"}, {"dehaze", "fog"}, {"volumetric", "god-rays"},
             {"light shafts", "god-rays"}, {"sunbeams", "god-rays"}})
    {
        Search(fog, text);
        FO4HDR_CHECK((LeftRows(fog) == Ids{row}));
    }

    TestPage toneMapping(BuildGlobalToneMappingPage);
    for (const auto* text : {"view transform", "look", "profile", "film simulation"})
    {
        Search(toneMapping, text);
        FO4HDR_CHECK((LeftRows(toneMapping) == Ids{"method"}));
    }
    toneMapping.draft.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
    Search(toneMapping, "look");
    FO4HDR_CHECK((LeftRows(toneMapping) == Ids{"look", "look-intensity-standard"}));
}

// Explanations are no settings, and problems stay on the page whatever is asked for.
void CheckOtherRows()
{
    TestPage sky(BuildSkyPage);
    sky.view.skyStatus = {"Not hooked.", StatusSeverity::warning};
    Search(sky, "mirrors");
    FO4HDR_CHECK(FoundCount(sky.built) == 1 && sky.HostRowIds("water") == Ids{"water-brightness"});
    Search(sky, "no such setting");
    FO4HDR_CHECK(FoundCount(sky.built) == 0 && !sky.HostRowIds("status").empty());

    TestPage output(BuildOutputPage);
    output.view.display.known = true;
    output.view.display.sdrWhiteNits = 240.0F;
    // The value and the button that uses it.
    Search(output, "windows sdr");
    FO4HDR_CHECK(FoundCount(output.built) == 2);
    Search(output, "", true);
    FO4HDR_CHECK(FoundCount(output.built) == 0);
}

void CheckFoundPagesText()
{
    FO4HDR_CHECK(FoundPagesText({.here = true, .elsewhere = true}) == "Also on these pages:");
    FO4HDR_CHECK(FoundPagesText({.elsewhere = true, .scene = "Night"}) == "Only on these pages:");
    FO4HDR_CHECK(FoundPagesText({.here = true, .searched = true}).empty());
    FO4HDR_CHECK(FoundPagesText({.searched = true, .scene = "Night"}) ==
        "No setting matches. Only the selected tone mapper's settings are searched.");
    FO4HDR_CHECK(FoundPagesText({}) == "No setting is modified.");
    FO4HDR_CHECK(FoundPagesText({.scene = "Night"}) == "Night changes no setting.");
}

}  // namespace

void TestPageSearch()
{
    CheckFoundRows();
    CheckShownTexts();
    CheckFoundTables();
    CheckModifiedOnly();
    CheckDraggedRow();
    CheckPageNames();
    CheckNamedPage();
    CheckOtherNames();
    CheckOtherRows();
    CheckFoundPagesText();
}

}  // namespace fo4hdr::tests
