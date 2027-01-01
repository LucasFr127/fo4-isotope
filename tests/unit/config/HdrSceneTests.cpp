// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "SceneKeys.hpp"
#include "SettingsPersistence.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr::tests {
namespace {

constexpr std::string_view kPlaces =
    "[Place1]\nName=The Institute\nRecord=Fallout4.esm|21A0F5\nExposureEV=-0.7\nShadows=0\nPerHueEnabled=1\n"
    "[Place2]\nName=Institute Reactor, The Institute\nRecord=Fallout4.esm|B36AE\nWithin=Fallout4.esm|21A0F5\n"
    "Exposure=1\n[SdrPlace1]\nShadows=-5\n";

[[nodiscard]] SceneSettings Scenes(std::string_view extra)
{
    return ParseWith(extra).stored.scenes;
}

// The HDR profile's scenes over everyday settings, edited in one level as a page does.
struct EditedScenes
{
    HdrSettings everyday{};
    SceneSettings scenes{};
    SceneSelection selection{};
    // The selected level's values when the menu opened.
    SceneValueList opened{};

    [[nodiscard]] HdrSettings Shown() const
    {
        return SettingsInScene(everyday, scenes, SceneOf(scenes, selection), false);
    }
    [[nodiscard]] HdrSettings Above() const
    {
        return SettingsInScene(everyday, scenes, SceneAbove(scenes, selection), false);
    }
    [[nodiscard]] SceneValueList& Values()
    {
        if (selection.level == SceneLevel::place) return scenes.places[selection.place].values.hdr;
        return selection.level == SceneLevel::night ? scenes.night.hdr : scenes.interior.hdr;
    }
    void Set(double HdrSettings::* member, double value)
    {
        const auto before = Shown();
        auto after = before;
        after.*member = value;
        KeepSceneEdit(Values(), {before, after, Above(), opened});
    }
};

// Every scene section reads back as written, places in the order of their numbers, and an unchanged scene
// adds nothing to the file.
void CheckSceneFile()
{
    const auto parsed = ParseWith(std::string("[Night]\nShadows=-80\n[SdrNight]\nBloomStrength=150\n"
        "[Interior]\nFilmGrain=1\nSaturationMethod=Perceptual\n").append(kPlaces));
    const auto& scenes = parsed.stored.scenes;
    FO4HDR_CHECK(scenes.night.hdr.size() == 1 && scenes.night.sdr.size() == 1 && scenes.interior.hdr.size() == 2);
    FO4HDR_CHECK(scenes.places.size() == 2 && scenes.places[0].name == "The Institute");
    FO4HDR_CHECK((scenes.places[0].record == GameRecord{"Fallout4.esm", 0x21A0F5}));
    FO4HDR_CHECK(scenes.places[1].within == scenes.places[0].record && !scenes.places[0].within.Known());
    FO4HDR_CHECK(scenes.places[0].values.hdr.size() == 3 && scenes.places[0].values.sdr.size() == 1);
    // Exposure is no key's name, so the reactor's line is dropped.
    FO4HDR_CHECK(scenes.places[1].values == SceneValues{});
    FO4HDR_CHECK(ExtraRepairs(kPlaces, ConfigurationRepairKind::dropped) == 1);
    const auto text = RenderPluginConfiguration(parsed.stored);
    FO4HDR_CHECK(ParsePluginConfiguration(text).stored == parsed.stored);
    FO4HDR_CHECK(HasIniLine(IniSection(text, "Interior"), "SaturationMethod=Perceptual"));
    FO4HDR_CHECK(HasIniLine(IniSection(text, "Place1"), "PerHueEnabled=1"));
    FO4HDR_CHECK(HasIniLine(IniSection(text, "Place2"), "Within=Fallout4.esm|21A0F5"));
    FO4HDR_CHECK(HasIniLine(IniSection(text, "SdrPlace1"), "Shadows=-5"));
    FO4HDR_CHECK(!RenderPluginConfiguration(ParseWith("").stored).contains("Night"));
    // Saving keeps the scenes the menu holds.
    HdrSettingsProfiles profiles{.hdr = parsed.stored, .sdr = parsed.stored.sdrSettings, .scenes = scenes};
    profiles.scenes.places.pop_back();
    FO4HDR_CHECK(ParsePluginConfiguration(RewriteHdrSettingsIni(text, profiles, {})).stored.scenes == profiles.scenes);
}

// Turned off, scenes keep their sections through a save. On is the default, which leaves no key.
void CheckScenesTurnedOff()
{
    const auto off = ParseWith(std::string("[General]\nNightAndInterior=0\n[Night]\nShadows=-80\n[SdrNight]\n"
        "Shadows=-9\n[Interior]\nFilmGrain=1\n").append(kPlaces));
    FO4HDR_CHECK(!off.value.interfaceSettings.nightAndInterior && off.value.scenes == off.stored.scenes);
    FO4HDR_CHECK(off.stored.scenes.night.sdr.size() == 1 && off.stored.scenes.places.size() == 2);
    const HdrSettingsProfiles profiles{.hdr = off.stored, .sdr = off.stored.sdrSettings, .scenes = off.stored.scenes};
    const auto saved = RewriteHdrSettingsIni("", profiles, off.value.interfaceSettings);
    FO4HDR_CHECK(HasIniLine(IniSection(saved, "General"), "NightAndInterior=0"));
    const auto on = RewriteHdrSettingsIni(saved, profiles, {});
    FO4HDR_CHECK(!on.contains("NightAndInterior"));
    FO4HDR_CHECK(ParsePluginConfiguration(on).value.interfaceSettings.nightAndInterior);
    for (const auto& text : {saved, on})
        FO4HDR_CHECK(ParsePluginConfiguration(text).stored.scenes == off.stored.scenes);
}

void CheckSceneRepairs()
{
    FO4HDR_CHECK(ExtraRepairs("[Night]\nShadows=-900\n", ConfigurationRepairKind::clamped) == 1);
    FO4HDR_CHECK(ExtraRepairs("[Interior]\nShadows=dark\n", ConfigurationRepairKind::defaulted) == 1);
    FO4HDR_CHECK(Scenes("[Interior]\nShadows=dark\n") == SceneSettings{});
    FO4HDR_CHECK(ExtraRepairs("[Place1]\nRecord=Mod.esp|1\nWithin=nowhere\n", ConfigurationRepairKind::defaulted) == 1);
    // The Output page's settings are the same in every scene.
    FO4HDR_CHECK(Scenes("[Interior]\nPipBoyBrightness=60\n") == SceneSettings{});
    // What cannot fade has no place in Night.
    constexpr std::string_view steps = "[Night]\nFilmGrain=1\nFilmGrainSize=200\nSplitToneColorize=1\n";
    FO4HDR_CHECK(Scenes(steps) == SceneSettings{});
    FO4HDR_CHECK(ExtraRepairs(steps, ConfigurationRepairKind::dropped) == 3);
    // A place needs a record of its own.
    for (const auto* place : {"[Place1]\nName=Nowhere\nShadows=1\n", "[Place1]\nRecord=Fallout4.esm|xyz\nShadows=1\n",
             "[Place1]\nRecord=|12\nShadows=1\n", "[Placebo]\nRecord=Fallout4.esm|12\n"})
        FO4HDR_CHECK(Scenes(place) == SceneSettings{});
    const auto twice = Scenes("[Place7]\nRecord=Mod.esp|12\nShadows=7\n[Place3]\nRecord=mod.ESP|12\nShadows=3\n");
    FO4HDR_CHECK(twice.places.size() == 1 && twice.places[0].values.hdr.front().value == 3.0);
    // Two sections of one number keep the file's order, and saving numbers all of them again.
    const auto same = ParseWith(
        "[Place9]\nRecord=Mod.esp|9\n[Place2]\nRecord=Mod.esp|1\n[Place02]\nRecord=Mod.esp|2\n");
    const auto text = RenderPluginConfiguration(same.stored);
    for (const auto& [section, record] : {std::pair{"Place1", "Record=Mod.esp|1"},
             std::pair{"Place2", "Record=Mod.esp|2"}, std::pair{"Place3", "Record=Mod.esp|9"}})
        FO4HDR_CHECK(HasIniLine(IniSection(text, section), record));
}

// A level keeps what was set in it, and everything else follows the level above.
void CheckLevels()
{
    constexpr SceneSelection kInterior{SceneLevel::interior}, kInstitute{SceneLevel::place, 0},
        kReactor{SceneLevel::place, 1};
    constexpr auto shadows = &HdrSettings::shadows;
    EditedScenes edited{.selection = kInterior};
    edited.everyday.contrast = 10.0;
    edited.Set(shadows, -40.0);
    const GameRecord place{"Fallout4.esm", 0x21A0F5}, room{"Fallout4.esm", 0xB36AE};
    edited.scenes.places = {
        {.record = place, .name = "The Institute"}, {.record = room, .within = place, .name = "Reactor"}};
    const auto shown = [&edited](const SceneSelection& selection, double HdrSettings::* member) {
        edited.selection = selection;
        return edited.Shown().*member;
    };
    FO4HDR_CHECK(shown(kInstitute, shadows) == -40.0);
    edited.Set(shadows, 0.0);
    edited.Set(&HdrSettings::exposureEv, -0.7);
    // A room starts from its place, so nothing jumps when it is added.
    FO4HDR_CHECK(shown(kReactor, shadows) == 0.0 && shown(kReactor, &HdrSettings::exposureEv) == -0.7);
    edited.selection = kInterior;
    edited.Set(shadows, -60.0);
    FO4HDR_CHECK(shown(kInstitute, shadows) == 0.0);
    edited.everyday.contrast = 20.0;
    FO4HDR_CHECK(shown(kReactor, &HdrSettings::contrast) == 20.0);
    // Everyday values that pass a scene's own on their way do not take it along.
    for (const double passing : {-60.0, -90.0}) edited.everyday.shadows = passing;
    FO4HDR_CHECK(shown(kInterior, shadows) == -60.0);
    // Back at the level above's value, the setting follows it again.
    edited.selection = kInstitute;
    edited.Set(shadows, -60.0);
    edited.selection = kInterior;
    edited.Set(shadows, -20.0);
    FO4HDR_CHECK(shown(kInstitute, shadows) == -20.0 && edited.Values().size() == 1);
    // A room's own value wins over its place's.
    edited.selection = kInstitute;
    edited.Set(shadows, 10.0);
    edited.selection = kReactor;
    edited.Set(shadows, 30.0);
    FO4HDR_CHECK(shown(kReactor, shadows) == 30.0 && shown(kInstitute, shadows) == 10.0);
}

// A value the level above has come to hold too is no change to see, but Revert keeps it the scene's own.
void CheckValuesAboveCatchesUpWith()
{
    EditedScenes edited{.selection = {SceneLevel::night}};
    constexpr auto exposure = &HdrSettings::exposureEv;
    edited.Set(exposure, -1.0);
    FO4HDR_CHECK(edited.Shown() != edited.Above());
    edited.opened = edited.Values();
    edited.everyday.exposureEv = -1.0;
    FO4HDR_CHECK(edited.Shown() == edited.Above());
    edited.Set(exposure, -2.0);
    edited.Set(exposure, -1.0);
    edited.everyday.exposureEv = 0.0;
    FO4HDR_CHECK(edited.Shown().exposureEv == -1.0);
}

// The nearest chosen place decides, in any case of its plugin's name, and Night only counts outdoors.
void CheckActiveScene()
{
    auto scenes = Scenes(kPlaces);
    const GameRecord institute{"fallout4.ESM", 0x21A0F5}, reactor{"Fallout4.esm", 0xB36AE};
    const GameRecord other{"Fallout4.esm", 0x153797};
    // The hour changes nothing while Night holds nothing, in either profile.
    FO4HDR_CHECK(FindActiveScene(scenes, {.night = 0.25}) == ActiveScene{});
    scenes.night.sdr = {{0, 1.0}};
    FO4HDR_CHECK((FindActiveScene(scenes, {.night = 0.25}) == ActiveScene{.night = 0.25}));
    FO4HDR_CHECK((FindActiveScene(scenes, {.interior = true, .night = 1.0}) == ActiveScene{.interior = true}));
    FO4HDR_CHECK((FindActiveScene(scenes, {.interior = true, .room = other, .place = institute}) ==
        ActiveScene{.interior = true, .place = 0}));
    // The sky lights some interiors; a chosen place counts there too.
    FO4HDR_CHECK((FindActiveScene(scenes, {.night = 1.0, .room = reactor, .place = institute}) ==
        ActiveScene{.interior = true, .place = 0, .room = 1}));
    FO4HDR_CHECK((SceneAbove(scenes, {SceneLevel::place, 1}) == ActiveScene{.interior = true, .place = 0}));
    FO4HDR_CHECK((SceneAbove(scenes, {SceneLevel::place, 0}) == ActiveScene{.interior = true}));
    FO4HDR_CHECK(SceneAbove(scenes, {SceneLevel::interior}) == ActiveScene{});
    // Without the place it was added with, a room follows Interior in the game as it does in the menu.
    scenes.places[1].within = {};
    FO4HDR_CHECK((FindActiveScene(scenes, {.interior = true, .room = reactor, .place = institute}) ==
        ActiveScene{.interior = true, .room = 1}));
    // Night's values stay outdoors.
    scenes.night.hdr = {{0, 1.0}};
    FO4HDR_CHECK(SettingsInScene({}, scenes, {.night = 1.0}, false) != HdrSettings{});
    FO4HDR_CHECK(SettingsInScene({}, scenes, {.night = 1.0, .interior = true}, false) == HdrSettings{});
    // A place that is gone changes nothing.
    FO4HDR_CHECK(SettingsInScene({}, scenes, {.interior = true, .room = 9}, false) == HdrSettings{});
}

// Night fades every number evenly, a light's temperature in mired and a tint through no third color.
void CheckNightFade()
{
    const auto scenes = Scenes("[Night]\nShadows=-80\nLightTemperature=3250\nSplitToneShadowHue=230\n"
        "SplitToneShadowStrength=40\nSplitToneShadowBrightnessEV=-0.5\n");
    HdrSettings day{};
    day.splitTone.tints[0] = {.hueDegrees = 30.0, .strengthPercent = 40.0, .brightnessEv = 0.25};
    const auto at = [&](double night) { return SettingsInScene(day, scenes, {.night = night}, false); };
    FO4HDR_CHECK(at(0.0) == day);
    FO4HDR_CHECK(at(1.0).shadows == -80.0 && at(1.0).lightTemperatureKelvin == 3250.0);
    FO4HDR_CHECK(at(1.0).splitTone.tints[0].hueDegrees == 230.0 && at(1.0).splitTone.tints[0].brightnessEv == -0.5);
    const auto dusk = at(0.5);
    FO4HDR_CHECK(dusk.shadows == -40.0 && dusk.splitTone.tints[0].brightnessEv == -0.125);
    FO4HDR_CHECK(test::Approx(dusk.lightTemperatureKelvin, 6500.0 / 1.5, 1.0e-6));
    // Halfway, two equal tints 160 degrees apart leave a weak one between them, away from green.
    FO4HDR_CHECK(test::Approx(dusk.splitTone.tints[0].hueDegrees, 310.0, 1.0e-6));
    const double halfway = 40.0 * std::cos(std::acos(-1.0) * 80.0 / 180.0);
    FO4HDR_CHECK(test::Approx(dusk.splitTone.tints[0].strengthPercent, halfway, 1.0e-6));
}

// Tints that Amount hides by day neither color the dusk nor change its brightness.
void CheckHiddenTintsStayHidden()
{
    const auto scenes = Scenes("[Night]\nSplitToneAmount=100\nSplitToneShadowHue=230\nSplitToneShadowBrightnessEV=0\n");
    HdrSettings day{};
    day.splitTone.amountPercent = 0.0;
    day.splitTone.tints[0] = {.hueDegrees = 30.0, .strengthPercent = 40.0, .brightnessEv = 1.0};
    for (const double night : {1.0 / 256.0, 0.5, 1.0})
    {
        const auto tone = SettingsInScene(day, scenes, {.night = night}, false).splitTone;
        FO4HDR_CHECK(test::Approx(tone.amountPercent, 100.0 * night, 1.0e-9));
        FO4HDR_CHECK(test::Approx(tone.tints[0].hueDegrees, 230.0, 1.0e-6) && tone.tints[0].brightnessEv == 0.0);
    }
}

// A setting as something that can be measured: a tint is the color it makes.
[[nodiscard]] std::vector<double> Measured(const HdrSettings& settings, std::size_t setting)
{
    if (SceneSettingFade(setting) != SceneFade::tint) return {SceneSettingValue(settings, setting)};
    std::vector<double> colors;
    for (const auto& tint : settings.splitTone.tints)
    {
        const double turn = tint.hueDegrees * std::acos(-1.0) / 180.0;
        colors.insert(colors.end(), {tint.strengthPercent * std::cos(turn), tint.strengthPercent * std::sin(turn),
            tint.brightnessEv});
    }
    return colors;
}

[[nodiscard]] double LargestStep(const std::vector<double>& from, const std::vector<double>& to)
{
    double largest = 0.0;
    for (std::size_t index = 0; index < from.size(); ++index)
        largest = std::max(largest, std::abs(to[index] - from[index]));
    return largest;
}

// Each step of dusk moves a setting that fades by a small part of its way, and leaves the others alone.
void CheckEveryFade()
{
    HdrSettings day{};
    for (auto& tint : day.splitTone.tints) tint.strengthPercent = 40.0;
    std::size_t fixed = 0;
    for (std::size_t setting = 0; setting < SceneSettingCount(); ++setting)
    {
        const bool fades = SceneSettingFade(setting) != SceneFade::fixed;
        fixed += !fades;
        const double value = SceneSettingValue(day, setting);
        const double other = fades ? value / 2.0 : 0.0;
        SceneSettings scenes{};
        scenes.night.hdr = {{setting, value == 0.0 ? 1.0 : other}};
        const auto at = [&](int step) {
            return Measured(SettingsInScene(day, scenes, {.night = step / 256.0}, false), setting);
        };
        // At night in full even a setting that cannot fade would change, so the file and the menu keep it out.
        auto before = at(0);
        const double way = LargestStep(before, at(256));
        FO4HDR_CHECK(way > 0.0);
        for (int step = 1; step <= (fades ? 256 : 255); ++step)
        {
            const auto now = at(step);
            FO4HDR_CHECK(LargestStep(before, now) <= (fades ? 3.0 * way / 256.0 : 0.0));
            before = now;
        }
    }
    FO4HDR_CHECK(fixed == 15);
}

// Every setting a scene can hold has a value of its own: writing one changes no other.
void CheckSceneSettingsAreApart()
{
    FO4HDR_CHECK(SceneSettingCount() == 124);
    for (std::size_t setting = 0; setting < SceneSettingCount(); ++setting)
    {
        HdrSettings changed{};
        const auto value = SceneSettingValue(changed, setting) == 0.0 ? 1.0 : 0.0;
        SetSceneSettingValue(changed, setting, value);
        for (std::size_t other = 0; other < SceneSettingCount(); ++other)
            FO4HDR_CHECK(
                (SceneSettingValue(changed, other) != SceneSettingValue(HdrSettings{}, other)) == (other == setting));
    }
}

// The hours of the game's default climate, 5 to 9 and 17 to 21, with the two hours that its master file sets and with
// another margin, and of climates whose margin would pass midnight, where the game stops.
void CheckNightShare()
{
    constexpr std::array sun{5.0, 9.0, 17.0, 21.0};
    for (const auto& [hour, share] : {std::pair{0.0, 1.0}, {3.0, 1.0}, {4.5, 0.75}, {6.0, 0.5}, {9.0, 0.0},
             {12.0, 0.0}, {17.0, 0.0}, {20.0, 0.5}, {21.5, 0.75}, {23.0, 1.0}, {23.9, 1.0}})
        FO4HDR_CHECK(test::Approx(NightShare(hour, sun, 2.0), share, 1.0e-9));
    for (const auto& [hour, share] : {std::pair{4.5, 1.0}, {6.75, 0.5}, {9.0, 0.0}, {17.0, 0.0}, {19.25, 0.5},
             {21.5, 1.0}})
        FO4HDR_CHECK(test::Approx(NightShare(hour, sun, 0.5), share, 1.0e-9));
    constexpr std::array late{5.0, 9.0, 21.0, 22.5};
    FO4HDR_CHECK(test::Approx(NightShare(22.495, late, 2.0), 0.5, 1.0e-9) && NightShare(23.99, late, 2.0) == 1.0);
    FO4HDR_CHECK(NightShare(0.25, late, 2.0) == 1.0);
    constexpr std::array early{1.0, 3.0, 17.0, 21.0};
    FO4HDR_CHECK(NightShare(23.75, early, 2.0) == 1.0 && NightShare(0.0, early, 2.0) == 1.0);
    FO4HDR_CHECK(test::Approx(NightShare(1.5, early, 2.0), 0.5, 1.0e-9));
}

}  // namespace

void TestScenes()
{
    CheckSceneFile();
    CheckScenesTurnedOff();
    CheckSceneRepairs();
    CheckLevels();
    CheckValuesAboveCatchesUpWith();
    CheckActiveScene();
    CheckNightFade();
    CheckHiddenTintsStayHidden();
    CheckEveryFade();
    CheckSceneSettingsAreApart();
    CheckNightShare();
}

}  // namespace fo4hdr::tests
