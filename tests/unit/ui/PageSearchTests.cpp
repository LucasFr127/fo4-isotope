// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "PageSearch.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace fo4hdr::tests {
namespace {

constexpr dmui::PageDescriptor kColors{
    .displayName = "Colors", .summary = "White balance (warmer or cooler) and more."};
constexpr dmui::PageDescriptor kSky{
    .displayName = "Sky & Water", .summary = "The sky's color, fog or haze, and water."};

void Search(TestPage& page, std::string_view text, bool modifiedOnly = false, const dmui::PageDescriptor& named = {})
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
    // "ones" is only inside words such as tones.
    FO4HDR_CHECK(found("ones").empty() && found("no such setting").empty());
    FO4HDR_CHECK(FoundCount(colors.built) == 0);
    // Another alphabet finds nothing, and with no letter or digit nothing is asked for.
    FO4HDR_CHECK(found("\xD1\x86\xD0\xB2\xD0\xB5\xD1\x82").empty());
    FO4HDR_CHECK(!Filtering({.search = " -"}) && Filtering({.search = " -a"}) && Filtering({.modifiedOnly = true}));
    // The host's rows, and with them the nine cells each of two tables.
    FO4HDR_CHECK(found("").size() == 21 && FoundCount(colors.built) == 39);

    TestPage lighting(BuildLightingPage);
    Search(lighting, "pipboy");
    FO4HDR_CHECK((LeftRows(lighting) == Ids{"pip-boy-brightness"}));
}

// A table stays whole while one of its cells is found, and each found cell counts.
void CheckFoundTables()
{
    TestPage colors(BuildColorsPage);
    Search(colors, "midtones");
    const auto& tones = colors.Group("split-tone");
    FO4HDR_CHECK(ShownTable(colors.built, tones) != nullptr && ShownLineCount(colors.built, tones) == 3);
    FO4HDR_CHECK(colors.HostRowIds("split-tone").empty() && FoundCount(colors.built) == 3);
    FO4HDR_CHECK(ShownTable(colors.built, colors.Group("color-balance")) == nullptr);
    Search(colors, "smoothness");
    FO4HDR_CHECK(ShownTable(colors.built, tones) == nullptr && ShownLineCount(colors.built, tones) == 1);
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

// Where only the page's own name or summary has the text, all its rows are found; Modified only still counts.
void CheckNamedPage()
{
    TestPage sky(BuildSkyPage);
    Search(sky, "haze", false, kSky);
    FO4HDR_CHECK(FoundCount(sky.built) == 8);
    Search(sky, "haze", true, kSky);
    FO4HDR_CHECK(FoundCount(sky.built) == 0);
    sky.draft.sky.fogPercent = 50.0;
    Search(sky, "haze", true, kSky);
    FO4HDR_CHECK((LeftRows(sky) == Ids{"fog"}));
    TestPage colors(BuildColorsPage);
    Search(colors, "warmer", false, kColors);
    FO4HDR_CHECK((LeftRows(colors) == Ids{"temperature"}));
}

// Explanations are no settings, and problems stay on the page whatever is asked for.
void CheckOtherRows()
{
    TestPage sky(BuildSkyPage);
    sky.view.skyStatus = {"Not hooked.", StatusSeverity::warning};
    sky.draft.sky.fogPercent = 50.0;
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
    FO4HDR_CHECK(std::string_view{FoundPagesText(true, true)} == "Also on these pages:");
    FO4HDR_CHECK(std::string_view{FoundPagesText(false, true)} == "Only on these pages:");
    FO4HDR_CHECK(std::string_view{FoundPagesText(true, false)} == "On no other page.");
    FO4HDR_CHECK(std::string_view{FoundPagesText(false, false)} == "No setting matches.");
}

}  // namespace

void TestPageSearch()
{
    CheckFoundRows();
    CheckFoundTables();
    CheckModifiedOnly();
    CheckDraggedRow();
    CheckNamedPage();
    CheckOtherRows();
    CheckFoundPagesText();
}

}  // namespace fo4hdr::tests
