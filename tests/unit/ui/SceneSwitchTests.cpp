// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "SceneKeys.hpp"
#include "SceneSwitch.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"
#include "ToneCurveLanes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr::tests {
namespace {

constexpr SceneSelection kNight{SceneLevel::night};
constexpr SceneSelection kInterior{SceneLevel::interior};
constexpr std::array kColorPages{
    BuildLuminancePage, BuildToneCurvePage, BuildColorsPage, BuildPerHuePage, BuildSplitTonePage, BuildLightingPage,
    BuildFogPage, BuildSkyPage, BuildEffectsPage};

[[nodiscard]] GameScene InstituteBioScience()
{
    return {.interior = true, .night = 0.0, .room = {"Fallout4.esm", 0x153797}, .place = {"Fallout4.esm", 0x21A0F5},
        .roomName = "Institute BioScience", .placeName = "The Institute"};
}

// A color page as the menu draws it for a scene, until Done keeps its edits.
class ScenePageVisit
{
public:
    struct Session
    {
        SceneSettings scenes;
        bool sdr{};
    };

    ScenePageVisit(HdrSettingsProfiles& profiles, const Session& session, SceneSelection scene,
        void (*build)(SettingsPageBuilder&)) :
        profiles_(profiles), session_(session), opened_(OpenScenePage(profiles, session.scenes, scene, session.sdr)),
        drawn_(opened_.draft)
    {
        auto& frame = CurrentSettingsFrame();
        frame = {};
        frame.draft = &drawn_;
        frame.session = &opened_.session;
        frame.view = &view_;
        frame.commitRequested = &commitRequested_;
        Compare();
        SettingsPageBuilder builder{built, opened_.above, session.sdr};
        build(builder);
        AddSceneNotes(built);
        holdsRows = scene.level == SceneLevel::night && HoldRowsAtNight(built);
    }
    ScenePageVisit(const ScenePageVisit&) = delete;
    ScenePageVisit& operator=(const ScenePageVisit&) = delete;
    ~ScenePageVisit()
    {
        KeepScenePage(profiles_.scenes, opened_, drawn_);
        CurrentSettingsFrame() = {};
    }

    [[nodiscard]] const SettingRow& Row(std::string_view id) const
    {
        for (const auto& group : built.groups)
            for (const auto& row : group.settings)
                if (row.id == id) return row;
        throw std::runtime_error("missing row " + std::string(id));
    }
    // The rows whose settings a scene can change.
    [[nodiscard]] std::vector<const SettingRow*> SceneRows() const
    {
        std::vector<const SettingRow*> rows;
        for (const auto& group : built.groups)
            for (const auto& row : group.settings)
                if (row.scene) rows.push_back(&row);
        return rows;
    }
    [[nodiscard]] std::string Notice(std::string_view groupId) const
    {
        const auto group = std::ranges::find(built.groups, groupId, &SettingGroup::id);
        return group->notice ? group->notice() : std::string{};
    }
    // Edits a row and shows the page again.
    void Set(std::string_view id, SettingValue value)
    {
        (void)Row(id).binding.set(std::move(value));
        NextFrame();
    }
    // Keeps the edits so far and shows the scene again.
    void NextFrame()
    {
        KeepScenePage(profiles_.scenes, opened_, drawn_);
        opened_ = OpenScenePage(profiles_, session_.scenes, opened_.selection, opened_.sdr);
        drawn_ = opened_.draft;
        Compare();
    }
    [[nodiscard]] std::string Note(std::string_view id) const
    {
        const auto& row = Row(id);
        const auto note = row.noteNow ? row.noteNow() : std::nullopt;
        return note ? note->text : std::string{};
    }
    void ResetAll()
    {
        fo4hdr::ResetAll(built);
    }

    SettingsPage built;
    bool holdsRows{};

private:
    void Compare()
    {
        const auto& scenes = profiles_.scenes;
        CompareRows({opened_.draft, opened_.above, SceneName(scenes, SelectionAbove(scenes, opened_.selection)), true});
    }

    HdrSettingsProfiles& profiles_;
    Session session_;
    ScenePage opened_;
    HdrSettings drawn_;
    SettingsMenuView view_{};
    bool commitRequested_{};
};

[[nodiscard]] SceneSelection Add(SceneSettings& scenes, SceneAction action, const GameScene& game)
{
    return RunSceneCommand(scenes, {}, {action, {}}, game);
}

// Each page edits the scene through its own rows, keeps only what changed, and its Resets return to the level
// above.
void CheckScenePages()
{
    HdrSettingsProfiles profiles{};
    profiles.hdr.contrast = 10.0;
    { ScenePageVisit(profiles, {}, kInterior, BuildLuminancePage).Set("shadows", -40.0); }
    const auto place = Add(profiles.scenes, SceneAction::addPlace, InstituteBioScience());
    const auto& values = profiles.scenes.places[place.place].values;
    {
        ScenePageVisit luminance(profiles, {}, place, BuildLuminancePage);
        FO4HDR_CHECK(std::get<double>(luminance.Row("shadows").binding.get()) == -40.0);
        FO4HDR_CHECK(ChangedSettingCount(luminance.built) == 0 && luminance.Note("shadows").empty());
        luminance.Set("exposure", -0.7);
        luminance.Set("shadows", 0.0);
        luminance.Set("contrast-preserve-color", false);
        FO4HDR_CHECK(ChangedSettingCount(luminance.built) == 3);
        FO4HDR_CHECK(luminance.Note("shadows") == "Interior uses -40.");
        FO4HDR_CHECK(luminance.Note("contrast-preserve-color") == "Interior has this on.");
        FO4HDR_CHECK(luminance.Note("contrast").empty());
    }
    {
        ScenePageVisit colors(profiles, {}, place, BuildColorsPage);
        colors.Set("blue-slope", 1.2);
        // Light Source stores nothing of its own, so only its sliders count.
        colors.Set("light-source", std::string{"tungsten"});
        colors.Set("saturation-method", std::string{"perceptual"});
        FO4HDR_CHECK(ChangedSettingCount(colors.built) == 3);
        FO4HDR_CHECK(colors.Note("saturation-method") == "Interior uses Luminance.");
    }
    FO4HDR_CHECK(values.hdr.size() == 6 && values.sdr.empty());
    { ScenePageVisit(profiles, {}, place, BuildColorsPage).ResetAll(); }
    FO4HDR_CHECK(values.hdr.size() == 3);
    { ScenePageVisit(profiles, {}, place, BuildLuminancePage).ResetAll(); }
    FO4HDR_CHECK(values.hdr.empty() && profiles.scenes.interior.hdr.size() == 1);
}

// Revert restores what the scene changed when the menu opened, also for a place that moved in the list since.
void CheckSceneRevert()
{
    HdrSettingsProfiles profiles{};
    auto game = InstituteBioScience();
    (void)Add(profiles.scenes, SceneAction::addPlace, game);
    const auto room = Add(profiles.scenes, SceneAction::addRoom, game);
    { ScenePageVisit(profiles, {}, room, BuildLuminancePage).Set("exposure", -1.0); }
    const ScenePageVisit::Session session{profiles.scenes};
    { ScenePageVisit(profiles, session, room, BuildLuminancePage).Set("exposure", 2.0); }
    { ScenePageVisit(profiles, session, room, BuildLuminancePage).Set("blacks", 30.0); }
    profiles.scenes.places.erase(profiles.scenes.places.begin());
    { Revert(ScenePageVisit(profiles, session, {SceneLevel::place, 0}, BuildLuminancePage).built); }
    FO4HDR_CHECK(profiles.scenes.places[0].values.hdr == session.scenes.places[1].values.hdr);
    // One added since then had nothing.
    game.room = {"Fallout4.esm", 0x153796};
    const auto added = Add(profiles.scenes, SceneAction::addRoom, game);
    { ScenePageVisit(profiles, session, added, BuildLuminancePage).Set("blacks", 30.0); }
    { Revert(ScenePageVisit(profiles, session, added, BuildLuminancePage).built); }
    FO4HDR_CHECK(profiles.scenes.places[added.place].values.hdr.empty());
}

// Takes a scene's page over from the other output, as its button does, and returns what the button says.
std::string TakeOver(HdrSettingsProfiles& profiles, bool sdr, SceneSelection scene, void (*build)(SettingsPageBuilder&))
{
    const auto other = OtherOutputOf(profiles, scene, sdr);
    ScenePageVisit visit(profiles, {{}, sdr}, scene, build);
    auto& draft = *CurrentSettingsFrame().draft;
    const auto copy = CopyFromOtherOutput(visit.built, draft, other);
    if (copy.offered) draft = copy.settings;
    return copy.text;
}

// On a scene's page only what the scene itself changes in the other output comes over; the rest follows as before,
// and so do the rows Night cannot change.
void CheckSceneTakenOver()
{
    HdrSettingsProfiles profiles{};
    profiles.hdr.contrast = 25.0;
    profiles.hdr.contrastPreserveColor = false;
    profiles.sdr.exposureEv = 0.5;
    { ScenePageVisit(profiles, {}, kNight, BuildLuminancePage).Set("shadows", -40.0); }
    { ScenePageVisit(profiles, {}, kNight, BuildColorsPage).Set("temperature", -20.0); }
    { ScenePageVisit(profiles, {{}, true}, kNight, BuildLuminancePage).Set("blacks", 15.0); }
    FO4HDR_CHECK(TakeOver(profiles, true, kNight, BuildLuminancePage) ==
        "Copies this page's settings from HDR. Revert restores the values from when the menu opened.");
    const auto night = SettingsInScene(profiles.sdr, profiles.scenes, SceneOf(profiles.scenes, kNight), true);
    FO4HDR_CHECK(night.shadows == -40.0 && night.blacks == 0.0);
    FO4HDR_CHECK(night.contrast == 0.0 && night.contrastPreserveColor && night.exposureEv == 0.5);
    // Another page's settings stay where they are.
    FO4HDR_CHECK(night.temperature == 0.0 && profiles.scenes.night.sdr.size() == 1);
    FO4HDR_CHECK(TakeOver(profiles, true, kNight, BuildLuminancePage) == "HDR has nothing else for this page.");
    FO4HDR_CHECK(TakeOver(profiles, true, kNight, BuildEffectsPage) == "HDR has no changed settings on this page.");
}

// HDR's curve for a scene comes over with white as it is on HDR's own display.
void CheckSceneCurveTakenOver()
{
    HdrSettingsProfiles profiles{};
    profiles.hdr.displayPeakAuto = false;
    profiles.hdr.displayPeakNits = 400.0;
    {
        ScenePageVisit visit(profiles, {}, kNight, BuildToneCurvePage);
        auto& curve = CurrentSettingsFrame().draft->toneCurve.curves[0];
        curve = CurveOf({{0.0, 0.0}, {50.0, 40.0}, {200.0, 200.0}});
    }
    (void)TakeOver(profiles, true, kNight, BuildToneCurvePage);
    const auto taken = SettingsInScene(profiles.sdr, profiles.scenes, {.night = 1.0}, true).toneCurve.curves[0];
    FO4HDR_CHECK(taken.count == 3);
    FO4HDR_CHECK(std::abs(taken.points[2].outputPercent - 92.8) < 0.1);
}

// The same on Everywhere; false where the button is disabled.
bool TakeOver(HdrSettingsProfiles& profiles, bool sdr, void (*build)(SettingsPageBuilder&))
{
    auto& draft = sdr ? profiles.sdr : profiles.hdr;
    TestPage page(build, sdr);
    const auto copy = CopyFromOtherOutput(page.built, draft, OtherOutputOf(profiles, {}, sdr));
    if (copy.offered) draft = copy.settings;
    return copy.offered;
}

// On Everywhere the page takes every setting over, within its own output's limits, and leaves other pages alone.
void CheckPageTakenOver()
{
    HdrSettingsProfiles profiles{};
    for (const auto build : kColorPages)
        FO4HDR_CHECK(!TakeOver(profiles, false, build) && !TakeOver(profiles, true, build));
    profiles.sdr.saturationPercent = 120.0;
    profiles.sdr.colorBalance[1].power = 1.2;
    profiles.sdr.saturationMethod = SaturationMethod::perceptual;
    profiles.sdr.exposureEv = 1.0;
    // Nothing is changed in HDR, so SDR keeps what it has.
    FO4HDR_CHECK(!TakeOver(profiles, true, BuildColorsPage) && profiles.sdr.saturationPercent == 120.0);
    FO4HDR_CHECK(TakeOver(profiles, false, BuildColorsPage) && !TakeOver(profiles, false, BuildColorsPage));
    FO4HDR_CHECK(profiles.hdr.saturationPercent == 120.0 && profiles.hdr.colorBalance == profiles.sdr.colorBalance);
    FO4HDR_CHECK(profiles.hdr.saturationMethod == SaturationMethod::perceptual && profiles.hdr.exposureEv == 0.0);
    // The window over the game has a Revert of its own.
    const TestPage colors(BuildColorsPage);
    CurrentSettingsFrame().opened = "the small window";
    profiles.sdr.tint = 3.0;
    FO4HDR_CHECK(CopyFromOtherOutput(colors.built, profiles.hdr, OtherOutputOf(profiles, {}, false))
                     .text.ends_with("from when the small window opened."));
}

// Revert returns the page to when the menu opened, and with it loses what was changed there before the copy.
void CheckTakenOverReverts()
{
    HdrSettingsProfiles profiles{};
    profiles.hdr.contrast = 20.0;
    TestPage page(BuildLuminancePage, true);
    auto& opened = *CurrentSettingsFrame().session;
    opened.shadows = 10.0;
    page.draft = opened;
    page.draft.exposureEv = 2.5;
    page.draft = CopyFromOtherOutput(page.built, page.draft, OtherOutputOf(profiles, {}, true)).settings;
    FO4HDR_CHECK(page.draft.contrast == 20.0 && page.draft.exposureEv == 0.0 && page.draft.shadows == 0.0);
    Revert(page.built);
    FO4HDR_CHECK(page.draft == opened);
}

// Night greys exactly the settings that cannot fade, on every page, whatever switches are on.
void CheckNightRows()
{
    HdrSettingsProfiles profiles{};
    profiles.hdr.perHue.enabled = true;
    profiles.hdr.halation = profiles.hdr.filmGrain = true;
    std::size_t held = 0, rows = 0;
    for (const auto build : kColorPages)
    {
        const ScenePageVisit night(profiles, {}, kNight, build);
        const ScenePageVisit interior(profiles, {}, kInterior, build);
        const auto greyed = [](const ScenePageVisit& page) {
            return static_cast<std::size_t>(std::ranges::count_if(page.SceneRows(),
                [](const SettingRow* row) { return row->isEnabled && !row->isEnabled(); }));
        };
        rows += night.SceneRows().size();
        held += greyed(night);
        FO4HDR_CHECK(night.holdsRows == (greyed(night) != 0) && greyed(interior) == 0);
    }
    FO4HDR_CHECK(rows == 129 && held == 15);
}

// Another value the row takes than the one it has.
[[nodiscard]] SettingValue OtherValue(const SettingRow& row)
{
    const auto value = row.binding.get();
    if (const auto* on = std::get_if<bool>(&value)) return !*on;
    if (const auto* choice = std::get_if<ChoiceControl>(&row.control))
        return std::ranges::find_if(choice->options, [&value](const auto& option) {
            return option.key != std::get<std::string>(value);
        })->key;
    const auto& slider = std::get<SliderControl>(row.control);
    return std::get<double>(value) == slider.minimum ? slider.maximum : slider.minimum;
}

// Every row of every page edits its own setting of the scene, says of Night what the file and the fade do with it,
// and gives it back with its Reset.
void CheckEveryRow(bool sdr)
{
    std::vector<std::size_t> settings;
    for (const auto build : kColorPages)
    {
        HdrSettingsProfiles profiles{};
        const auto& values = profiles.scenes.interior.Of(sdr);
        ScenePageVisit page(profiles, {{}, sdr}, kInterior, build);
        for (const auto* const row : page.SceneRows())
        {
            auto setting = *row;
            (void)setting.binding.set(OtherValue(setting));
            page.NextFrame();
            FO4HDR_CHECK(values.size() == 1);
            if (values.empty()) continue;
            settings.push_back(values[0].setting);
            FO4HDR_CHECK(setting.scene->fades == (SceneSettingFade(values[0].setting) != SceneFade::fixed));
            ResetStoredValue(setting);
            page.NextFrame();
            FO4HDR_CHECK(values.empty());
        }
    }
    // Every setting a scene can hold has exactly one row.
    std::ranges::sort(settings);
    FO4HDR_CHECK(settings.size() == SceneSettingCount() && std::ranges::adjacent_find(settings) == settings.end());
}

// Reset all gives a page's settings back, those behind a switch that is off too, and no other page's.
void CheckResetAllOnEveryPage()
{
    for (const auto build : kColorPages)
    {
        HdrSettingsProfiles profiles{};
        profiles.scenes.interior.hdr = {{0, 1.0}};
        {
            ScenePageVisit page(profiles, {}, kInterior, build);
            for (const auto* const row : page.SceneRows()) (void)row->binding.set(OtherValue(*row));
        }
        const auto changed = profiles.scenes.interior.hdr.size();
        { ScenePageVisit(profiles, {}, kInterior, build).ResetAll(); }
        const bool own = build == BuildLuminancePage;
        FO4HDR_CHECK(changed > 5 && profiles.scenes.interior.hdr.size() == (own ? 0U : 1U));
    }
}

// Light Source stores nothing, so on a scene's page its Reset returns both sliders to the level above, whose
// light it may have no name for.
void CheckLightSourceFollows()
{
    HdrSettingsProfiles profiles{};
    for (const auto& [kelvin, tint] : {std::pair{2856.0, 0.0}, std::pair{4000.0, 3.0}})
    {
        profiles.hdr.lightTemperatureKelvin = kelvin;
        profiles.hdr.lightTint = tint;
        {
            ScenePageVisit colors(profiles, {}, kInterior, BuildColorsPage);
            const auto& source = colors.Row("light-source");
            FO4HDR_CHECK(!source.isChanged());
            colors.Set("light-source", std::string{"shade"});
            FO4HDR_CHECK(source.isChanged() && std::get<std::string>(source.binding.get()) == "shade");
            colors.Set("light-tint", 9.0);
            FO4HDR_CHECK(source.isChanged());
            // Neither light has a name then, and the menu must still see that they differ.
            const auto shown = source.binding.get();
            const auto place = [&control = std::get<ChoiceControl>(source.control)](const SettingValue& value) {
                return OptionIndex(control, std::get<std::string>(value));
            };
            FO4HDR_CHECK(place(DefaultToCompare(source, shown, false)) != place(shown));
            ResetStoredValue(source);
            FO4HDR_CHECK(!source.isChanged());
            FO4HDR_CHECK(std::get<double>(colors.Row("light-temperature").binding.get()) == kelvin);
        }
        FO4HDR_CHECK(profiles.scenes.interior.hdr.empty());
    }
}

// A scene keeps SDR's values apart from HDR's, over SDR's own everyday ones.
void CheckSdrScene()
{
    HdrSettingsProfiles profiles{.sdr = DefaultSdrSettings()};
    profiles.sdr.bloomStrengthPercent = 80.0;
    const ScenePageVisit::Session session{{}, true};
    {
        ScenePageVisit effects(profiles, session, kInterior, BuildEffectsPage);
        FO4HDR_CHECK(std::get<double>(effects.Row("bloom").binding.get()) == 80.0);
        effects.Set("bloom", 40.0);
        FO4HDR_CHECK(effects.Note("bloom") == "Everywhere uses 80%.");
    }
    FO4HDR_CHECK(profiles.scenes.interior.sdr.size() == 1 && profiles.scenes.interior.hdr.empty());
}

// As the menu does on Everywhere before it draws the page, with the player in this scene.
void CompareEverywhere(const TestPage& page, const SceneSettings& scenes, const SceneSelection& here)
{
    CompareRows({page.draft, SettingsInScene(page.draft, scenes, SceneOf(scenes, here), false),
        SceneName(scenes, here)});
}

// A table's cells have no notes, so on Everywhere its group counts those that the scene around the player changes. On that
// scene's own page they count as changed settings.
void CheckTableNotes()
{
    HdrSettingsProfiles profiles{};
    const auto edit = [&profiles](std::string_view cell, double value) {
        ScenePageVisit colors(profiles, {}, kInterior, BuildColorsPage);
        colors.Set(cell, value);
        FO4HDR_CHECK(colors.Notice("color-balance").empty() && SettingChanged(colors.Row(cell)));
    };
    TestPage page(BuildColorsPage);
    AddSceneNotes(page.built);
    const auto notice = [&page, &profiles](std::string_view group) {
        CompareEverywhere(page, profiles.scenes, kInterior);
        return page.Group(group).notice();
    };
    FO4HDR_CHECK(notice("color-balance").empty());
    edit("red-offset", 0.02);
    FO4HDR_CHECK(notice("color-balance") == "1 value is different in Interior");
    edit("blue-power", 1.2);
    FO4HDR_CHECK(notice("color-balance") == "2 values are different in Interior");
}

// On Everywhere a row says what the scene the player is in uses instead.
void CheckEverywhereNotes()
{
    HdrSettingsProfiles profiles{};
    { ScenePageVisit(profiles, {}, kNight, BuildLuminancePage).Set("shadows", -80.0); }
    TestPage page(BuildLuminancePage);
    AddSceneNotes(page.built);
    FO4HDR_CHECK(!page.Noted("shadows") && ChangedSettingCount(page.built) == 0);
    CompareEverywhere(page, profiles.scenes, kNight);
    const auto note = page.Row("shadows").noteNow();
    FO4HDR_CHECK(note && note->text == "Night uses -80." && ChangedSettingCount(page.built) == 1);
    FO4HDR_CHECK(!page.Row("highlights").noteNow());
}

// Interior follows each edit of Contrast, though only from the next frame, and has its own Shadows. Neither slider's
// note comes or goes while it is dragged, not even as Shadows passes Interior's value.
void CheckNotesDuringEdits()
{
    HdrSettingsProfiles profiles{};
    { ScenePageVisit(profiles, {}, kInterior, BuildLuminancePage).Set("shadows", -40.0); }
    TestPage page(BuildLuminancePage);
    AddSceneNotes(page.built);
    // One frame with this edit, and whether the row then has a note.
    const auto noted = [&](std::string_view id, const SettingEdit& edit) {
        CompareEverywhere(page, profiles.scenes, kInterior);
        const auto& row = page.Row(id);
        if (edit.changed) (void)row.binding.set(edit.value);
        row.afterEdit(edit);
        return row.noteNow().has_value();
    };
    FO4HDR_CHECK(!noted("contrast", {10.0, true, false}) && !noted("contrast", {20.0, true, false}));
    FO4HDR_CHECK(!noted("contrast", {20.0, false, true}) && !noted("contrast-preserve-color", {false, true, true}));
    for (const double value : {-20.0, -40.0, -60.0, -40.0})
        FO4HDR_CHECK(noted("shadows", {value, true, false}) && ChangedSettingCount(page.built) == 1);
    FO4HDR_CHECK(noted("shadows", {-40.0, false, true}));
    CompareEverywhere(page, profiles.scenes, kInterior);
    FO4HDR_CHECK(!page.Row("shadows").noteNow() && ChangedSettingCount(page.built) == 0);
}

// A place without values of its own still uses Interior's, which the line on Everywhere counts.
void CheckPlaceUsesInterior()
{
    HdrSettingsProfiles profiles{};
    { ScenePageVisit(profiles, {}, kInterior, BuildLuminancePage).Set("shadows", -40.0); }
    const auto game = InstituteBioScience();
    const auto place = Add(profiles.scenes, SceneAction::addPlace, game);
    TestPage page(BuildLuminancePage);
    AddSceneNotes(page.built);
    CompareEverywhere(page, profiles.scenes, place);
    const std::array<PageCount, 1> changed{{{"Luminance", ChangedSettingCount(page.built)}}};
    const SceneSelection everywhere{};
    FO4HDR_CHECK(SceneSwitchText({profiles.scenes, everywhere, game, {}, changed}) ==
        "You are in Institute BioScience, The Institute. The Institute uses other values for 1 setting here.");
}

// The switch adds the room or its place once, names both, and forgets a removed one.
void CheckSwitchCommands()
{
    SceneSettings scenes{};
    const auto game = InstituteBioScience();
    const auto room = Add(scenes, SceneAction::addRoom, game);
    const auto place = Add(scenes, SceneAction::addPlace, game);
    FO4HDR_CHECK(SceneName(scenes, room) == "Institute BioScience, The Institute");
    FO4HDR_CHECK(SceneName(scenes, place) == "The Institute");
    FO4HDR_CHECK(Add(scenes, SceneAction::addPlace, game) == place && scenes.places.size() == 2);
    FO4HDR_CHECK(SelectionAbove(scenes, room) == place && SelectionAbove(scenes, place) == kInterior);
    FO4HDR_CHECK(SelectionAbove(scenes, kNight) == SceneSelection{} && SceneName(scenes, {}) == "Everywhere");
    FO4HDR_CHECK(SelectionOf(FindActiveScene(scenes, game)) == room);
    FO4HDR_CHECK(SelectionOf(FindActiveScene({}, game)) == kInterior);
    FO4HDR_CHECK(SelectionOf(FindActiveScene({.night = {.hdr = {{0, 1.0}}}}, {.night = 0.1})) == kNight);
    FO4HDR_CHECK(RunSceneCommand(scenes, {}, {SceneAction::select, kNight}, game) == kNight);
    FO4HDR_CHECK(RunSceneCommand(scenes, room, {}, game) == room);
    auto withoutPlace = scenes;
    FO4HDR_CHECK(RunSceneCommand(withoutPlace, place, {SceneAction::remove}, game) == SceneSelection{});
    FO4HDR_CHECK(withoutPlace.places.size() == 1 && withoutPlace.places[0].record == game.room);
    FO4HDR_CHECK(RunSceneCommand(scenes, room, {SceneAction::remove}, game) == SceneSelection{});
    FO4HDR_CHECK(scenes.places.size() == 1 && scenes.places[0].name == "The Institute");
    // A room named like its place, and a place without a name.
    auto vault = game;
    vault.roomName = vault.placeName = "Vault 81";
    vault.room.number = 0x1;
    FO4HDR_CHECK(SceneName(scenes, Add(scenes, SceneAction::addRoom, vault)) == "Vault 81, one room");
    vault.room.number = 0x2;
    vault.roomName = vault.placeName = "";
    FO4HDR_CHECK(SceneName(scenes, Add(scenes, SceneAction::addRoom, vault)) == "Unnamed place");
    // The INI has a line for a name.
    vault.room.number = 0x3;
    vault.roomName = "Vault\r\nShadows=-80";
    vault.placeName = "Hills\nContrast=9";
    FO4HDR_CHECK(SceneName(scenes, Add(scenes, SceneAction::addRoom, vault)) == "Vault  Shadows=-80, Hills Contrast=9");
    // The menu refuses what is not UTF-8: a letter of another code page, and one that is cut.
    FO4HDR_CHECK(PlaceName("Caf\xE9 Diem") == "Caf? Diem" && PlaceName("Caf\xC3") == "Caf?");
    FO4HDR_CHECK(PlaceName("Caf\xC3\xA9 \xE9\xBB\x91") == "Caf\xC3\xA9 \xE9\xBB\x91");
}

// On Everywhere the line under the switch says where the player is, and that scenes can have settings.
void CheckSwitchPlaceText()
{
    const SceneSettings scenes{};
    const SceneSelection everywhere{};
    const auto where = [&](const GameScene& game) {
        const auto text = SceneSwitchText({scenes, everywhere, game});
        constexpr std::string_view rest{" Night, Interior and Places can have settings of their own."};
        FO4HDR_CHECK(text.ends_with(rest));
        return text.substr(0, text.size() - rest.size());
    };
    FO4HDR_CHECK(where(InstituteBioScience()) == "You are in Institute BioScience, The Institute.");
    auto vault = InstituteBioScience();
    vault.roomName = vault.placeName = "Vault 81";
    FO4HDR_CHECK(where(vault) == "You are in Vault 81.");
    FO4HDR_CHECK(where({}) == "It is day." && where({.night = 1.0}) == "It is night.");
    FO4HDR_CHECK(where({.night = 0.63}) == "It is 63% night." && where({.night = 0.004}) == "It is 1% night.");
    FO4HDR_CHECK(where({.interior = true}) == "You are in an interior.");
    const GameScene game{};
    FO4HDR_CHECK(SceneSwitchText({scenes, everywhere, game, {"No clock.", StatusSeverity::warning}})
        == "Warning: No clock.");
}

// It counts what the scene changes, this page's first, and points to Everywhere for what Night cannot change.
void CheckSwitchCountText()
{
    const SceneSettings scenes{.night = {.hdr = {{0, 1.0}}}};
    const GameScene night{.night = 1.0};
    const auto text = [&](const SceneSelection& selection, std::array<std::size_t, 3> counts, bool holdsRows = false) {
        const std::array<PageCount, 3> pages{
            {{"Luminance", counts[0]}, {"Colors", counts[1]}, {"Sky & Water", counts[2]}}};
        return SceneSwitchText({scenes, selection, night, {}, pages, holdsRows});
    };
    FO4HDR_CHECK(text({}, {2, 0, 1}) ==
        "It is night. Night uses other values for 2 settings here and 1 on Sky & Water.");
    FO4HDR_CHECK(text({}, {0, 1, 0}) == "It is night. Night uses other values for 1 setting on Colors.");
    FO4HDR_CHECK(text({}, {}) == "It is night. Night, Interior and Places can have settings of their own.");
    FO4HDR_CHECK(text(kNight, {1, 3, 2}, true) == "You are changing Night, and the picture shows it now. It differs in "
        "1 setting here, 3 on Colors and 2 on Sky & Water. Gray settings can only be changed on Everywhere.");
    FO4HDR_CHECK(text(kInterior, {}) == "You are changing Interior, but it does not apply right now, so you will not "
        "see a change yet. It has no settings of its own yet.");
}

// The picture stays as the game is, so with a scene chosen the line says whether that scene is in it.
void CheckSwitchShownText()
{
    SceneSettings scenes{};
    const auto game = InstituteBioScience();
    const auto place = Add(scenes, SceneAction::addPlace, game);
    const auto room = Add(scenes, SceneAction::addRoom, game);
    struct Case
    {
        SceneSelection chosen;
        GameScene where;
        std::string_view shown;
        std::string_view nearer{};
        bool sdr{};
        bool idle{};
    };
    const auto check = [&scenes](const std::vector<Case>& cases) {
        for (const auto& [chosen, where, shown, nearer, sdr, idle] : cases)
            FO4HDR_CHECK(SceneSwitchText({scenes, chosen, where, {}, {}, false, sdr, idle}) ==
                std::format("You are changing {}, {}. It has no settings of its own yet.{}", SceneName(scenes, chosen),
                    shown, nearer));
    };
    constexpr std::string_view hidden{"but it does not apply right now, so you will not see a change yet"};
    constexpr std::string_view now{"and the picture shows it now"};
    const GameScene day{}, night{.night = 1.0};
    check({{kNight, day, hidden}, {kNight, night, now}, {kNight, game, hidden},
        {kNight, {.night = 0.63}, "and the picture shows 63% of it now"},
        {kNight, {.night = 0.004}, "and the picture shows 1% of it now"},
        {kNight, {.night = 0.996}, "and the picture shows 99% of it now"}});
    check({{kInterior, game, now}, {kInterior, night, hidden}, {place, game, now}, {place, day, hidden}});
    auto otherRoom = game;
    otherRoom.room.number = 0x1;
    check({{room, game, now}, {room, otherRoom, hidden}, {place, otherRoom, now}});
    // The sky lights this one, so it follows the outdoors until it is one of the user's places.
    const GameScene hotel{.night = 1.0, .room = {"Fallout4.esm", 0x2}};
    check({{kInterior, hotel, "but the sky lights this interior, so it counts as outdoors"}, {kNight, hotel, now},
        {place, hotel, hidden}});
    scenes.places.push_back({.record = hotel.room});
    check({{kInterior, hotel, now}, {kNight, hotel, hidden}});
    // In the output it was made for, a nearer place's setting wins over the chosen scene's, but a place's does not
    // over its room's.
    constexpr std::string_view roomFirst{" Where this room has settings of its own, those come first."};
    scenes.places[room.place].values.sdr = {{1, 1.0}};
    check({{kInterior, game, now, roomFirst, true}, {place, game, now, roomFirst, true}, {room, game, now, "", true},
        {kInterior, game, now}, {place, game, now}});
    scenes.places[place.place].values = {.hdr = {{0, 1.0}}, .sdr = {{0, 1.0}}};
    check({{kInterior, game, now, " Where The Institute has settings of its own, those come first."},
        {kInterior, game, now, " Where this room or The Institute has settings of its own, those come first.", true},
        {place, game, now}, {place, game, now, roomFirst, true}, {room, game, now, "", true},
        {room, otherRoom, hidden, "", true}});
    // While Community Shaders' own tone mapping shows, no scene does.
    check({{kNight, night, hidden, "", false, true}, {kInterior, game, hidden, "", true, true}});
}

// The list of places ends at its limit.
void CheckSwitchLimits()
{
    SceneSettings scenes{};
    auto game = InstituteBioScience();
    FO4HDR_CHECK(OffersPlace(scenes, game.room) && !OffersPlace(scenes, {}));
    for (std::size_t count = 0; count < kMaximumScenePlaces; ++count)
    {
        game.room.number = static_cast<std::uint32_t>(count + 1);
        FO4HDR_CHECK(OffersPlace(scenes, game.room));
        (void)Add(scenes, SceneAction::addRoom, game);
        FO4HDR_CHECK(!OffersPlace(scenes, game.room));
    }
    game.room.number = 0xFFFF;
    FO4HDR_CHECK(!OffersPlace(scenes, game.room));
}

}  // namespace

void TestSceneSwitch()
{
    CheckScenePages();
    CheckSceneRevert();
    CheckSceneTakenOver();
    CheckSceneCurveTakenOver();
    CheckPageTakenOver();
    CheckTakenOverReverts();
    CheckNightRows();
    for (const bool sdr : {false, true}) CheckEveryRow(sdr);
    CheckResetAllOnEveryPage();
    CheckLightSourceFollows();
    CheckSdrScene();
    CheckTableNotes();
    CheckEverywhereNotes();
    CheckNotesDuringEdits();
    CheckPlaceUsesInterior();
    CheckSwitchCommands();
    CheckSwitchPlaceText();
    CheckSwitchCountText();
    CheckSwitchShownText();
    CheckSwitchLimits();
}

}  // namespace fo4hdr::tests
