// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SceneSwitch.hpp"
#include "SettingsPages.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

constexpr std::array<std::pair<SceneLevel, const char*>, 3> kLevelNames{{{SceneLevel::everywhere, "Everywhere"},
    {SceneLevel::night, "Night"}, {SceneLevel::interior, "Interior"}}};
constexpr auto kRemove = "Remove";
constexpr auto kRemovePopup = "##remove-place";
constexpr auto kCheckbox = "Night & Interior";

[[nodiscard]] bool Selected(const SceneSettings& scenes, const SceneSelection& selection) noexcept
{
    return selection.level == SceneLevel::place && selection.place < scenes.places.size();
}

// A selected level's own values, or null for Everywhere, which has none.
[[nodiscard]] auto* OwnValues(auto& scenes, const SceneSelection& selection, bool sdr) noexcept
{
    if (selection.level == SceneLevel::night) return &scenes.night.Of(sdr);
    if (selection.level == SceneLevel::interior) return &scenes.interior.Of(sdr);
    return Selected(scenes, selection) ? &scenes.places[selection.place].values.Of(sdr) : nullptr;
}

[[nodiscard]] std::string PlaceName(std::string_view name)
{
    std::string text{name.empty() ? "Unnamed place" : name};
    // A line break would end the name's line in the INI.
    std::ranges::replace_if(text, [](unsigned char letter) { return letter < ' '; }, ' ');
    return text;
}

[[nodiscard]] std::string SettingsText(std::size_t count)
{
    return std::format("{} {}", count, count == 1 ? "setting" : "settings");
}

// "one, two and three".
[[nodiscard]] std::string ListText(const std::vector<std::string>& parts)
{
    std::string text;
    for (std::size_t index = 0; index < parts.size(); ++index)
    {
        if (index != 0) text += index + 1 == parts.size() ? " and " : ", ";
        text += parts[index];
    }
    return text;
}

// "2 settings here, 3 on Colors and 1 on Sky & Water", with this page the first of them; empty where none has any.
[[nodiscard]] std::string CountsText(std::span<const PageCount> pages)
{
    std::vector<std::string> parts;
    for (const auto& page : pages)
    {
        if (page.count == 0) continue;
        const auto where = &page == pages.data() ? std::string{"here"} : std::format("on {}", page.page);
        const auto count = parts.empty() ? SettingsText(page.count) : std::to_string(page.count);
        parts.push_back(std::format("{} {}", count, where));
    }
    return ListText(parts);
}

// With its place, as many rooms are only called Warehouse or Basement.
[[nodiscard]] std::string RoomName(const GameScene& game)
{
    const auto room = PlaceName(game.roomName);
    if (game.placeName.empty()) return room;
    const auto place = PlaceName(game.placeName);
    return room == place ? room + ", one room" : room + ", " + place;
}

[[nodiscard]] SceneSelection AddPlace(SceneSettings& scenes, ScenePlace place)
{
    if (const auto known = FindScenePlace(scenes, place.record)) return {SceneLevel::place, *known};
    scenes.places.push_back(std::move(place));
    return {SceneLevel::place, scenes.places.size() - 1};
}

// For a share between nothing and all, so that dusk does not begin with 0%.
[[nodiscard]] std::string PercentText(double share)
{
    return std::format("{:.0f}%", std::clamp(share * 100.0, 1.0, 99.0));
}

[[nodiscard]] std::string WhereText(const GameScene& game)
{
    if (game.room.Known())
        return game.placeName.empty() || game.placeName == game.roomName ?
            std::format("You are in {}.", PlaceName(game.roomName)) :
            std::format("You are in {}, {}.", PlaceName(game.roomName), game.placeName);
    if (game.interior) return "You are in an interior.";
    if (game.night <= 0.0) return "It is day.";
    return game.night >= 1.0 ? "It is night." : std::format("It is {} night.", PercentText(game.night));
}

[[nodiscard]] std::string EverywhereText(const SceneSwitchView& view, const std::string& changed)
{
    const auto where = WhereText(view.game);
    if (changed.empty()) return std::format("{} {} can have settings of their own.", where, kSceneNames);
    const auto here = SceneName(view.scenes, SelectionOf(FindActiveScene(view.scenes, view.game)));
    // Not its own values: a place also uses those of Interior and of the place it lies in.
    return std::format("{} {} uses other values for {}.", where, here, changed);
}

// How much of the chosen scene is in the picture, from 0 to 1. The hour comes from the game, since FindActiveScene
// leaves Night out until it holds a setting.
[[nodiscard]] double ShownShare(const SceneSwitchView& view, const ActiveScene& here)
{
    const auto& [level, place] = view.selection;
    if (view.idle) return 0.0;
    if (level == SceneLevel::night) return here.interior ? 0.0 : view.game.night;
    const bool shown = level == SceneLevel::interior ? here.interior : here.place == place || here.room == place;
    return shown ? 1.0 : 0.0;
}

// Whether a listed room or place other than the chosen one sets something itself, in this output.
[[nodiscard]] bool SetsOwn(const SceneSwitchView& view, std::optional<std::size_t> place)
{
    if (!place || SceneSelection{SceneLevel::place, *place} == view.selection) return false;
    return !view.scenes.places[*place].values.Of(view.sdr).empty();
}

// The room and the place around the player whose own settings win over the chosen scene's.
[[nodiscard]] std::string NearerText(const SceneSwitchView& view, const ActiveScene& here)
{
    // Not by its name, which many rooms share with their place.
    std::string names = SetsOwn(view, here.room) ? "this room" : "";
    if (view.selection.level == SceneLevel::interior && SetsOwn(view, here.place))
        names += (names.empty() ? "" : " or ") + PlaceName(view.scenes.places[*here.place].name);
    return names.empty() ? names : std::format(" Where {} has settings of its own, those come first.", names);
}

// Whether the picture shows the chosen scene. Otherwise a slider without effect would look like a fault.
[[nodiscard]] std::string ShownText(const SceneSwitchView& view, const ActiveScene& here, double share)
{
    if (share >= 1.0) return "and the picture shows it now";
    if (share > 0.0) return std::format("and the picture shows {} of it now", PercentText(share));
    const bool skyLit = view.game.room.Known() && !here.interior;
    return skyLit && view.selection.level == SceneLevel::interior ?
        "but the sky lights this interior, so it counts as outdoors" :
        "but it does not apply right now, so you will not see a change yet";
}

[[nodiscard]] std::string ChosenSceneText(const SceneSwitchView& view, const std::string& changed)
{
    const auto here = FindActiveScene(view.scenes, view.game);
    const double share = ShownShare(view, here);
    return std::format("You are changing {}, {}. {}{}{}", SceneName(view.scenes, view.selection),
        ShownText(view, here, share),
        changed.empty() ? "It has no settings of its own yet." : std::format("It differs in {}.", changed),
        view.holdsRows ? " Gray settings can only be changed on Everywhere." : "",
        share > 0.0 ? NearerText(view, here) : "");
}

// Every button of the host has the accent's color. Only the chosen scene keeps it, and the others are as gray as the
// list of places beside them.
[[nodiscard]] bool DrawChoice(const char* label, bool chosen)
{
    namespace ui = dmui::ui;
    using enum ui::Color;
    constexpr std::array<std::pair<ui::Color, ui::Color>, 3> grays{
        {{kButton, kFrameBg}, {kButtonHovered, kFrameBgHovered}, {kButtonActive, kFrameBgActive}}};
    if (!chosen)
        for (const auto& [part, gray] : grays) ui::PushStyleColor(part, ui::GetColorU32(gray));
    const bool pressed = ui::Button(label);
    if (!chosen) ui::PopStyleColor(static_cast<std::int32_t>(grays.size()));
    return pressed;
}

// What the button that removes a chosen place takes up beside the list.
[[nodiscard]] float RemovalWidth(dmui::Client& client)
{
    const auto style = client.GetStyleMetrics();
    const auto text = dmui::ui::CalcTextSize(kRemove).x;
    return style ? text + 2.0F * style->framePadding.x + style->itemSpacing.x : text;
}

struct PlaceChoice
{
    const std::string& label;
    const GameRecord& record;
    SceneAction action;
};

// Offers to add the room or place the player is in, unless it is there already or the list is full.
void DrawAddition(const SceneSwitchView& view, const PlaceChoice& choice, SceneCommand& command)
{
    namespace ui = dmui::ui;
    if (!choice.record.Known()) return;
    if (ui::Selectable(choice.label.c_str(), false,
            OffersPlace(view.scenes, choice.record) ? ui::SelectableFlags::kNone : ui::SelectableFlags::kDisabled))
        command.action = choice.action;
}

void DrawPlaceList(const SceneSwitchView& view, SceneCommand& command)
{
    namespace ui = dmui::ui;
    const auto here = SelectionOf(FindActiveScene(view.scenes, view.game));
    for (std::size_t index = 0; index < view.scenes.places.size(); ++index)
    {
        const SceneSelection place{SceneLevel::place, index};
        const auto label = SceneName(view.scenes, place) + (place == here ? " (you are here)" : "");
        ui::PushID(static_cast<std::int32_t>(index));
        if (ui::Selectable(label.c_str(), place == view.selection)) command = {SceneAction::select, place};
        ui::PopID();
    }
    if (!view.scenes.places.empty()) ui::Separator();
    const auto room = std::format("Add only {}", PlaceName(view.game.roomName));
    const auto place = std::format("Add all rooms of {}", PlaceName(view.game.placeName));
    DrawAddition(view, {room, view.game.room, SceneAction::addRoom}, command);
    DrawAddition(view, {place, view.game.place, SceneAction::addPlace}, command);
    if (!view.game.room.Known())
        (void)ui::Selectable("Go into an interior to add it.", false, ui::SelectableFlags::kDisabled);
}

void DrawPlaces(dmui::Client& client, const SceneSwitchView& view, SceneCommand& command)
{
    namespace ui = dmui::ui;
    const bool chosen = view.selection.level == SceneLevel::place;
    const auto shown = chosen ? SceneName(view.scenes, view.selection) : std::string{"Places"};
    if (chosen)
        for (const auto part : {ui::Color::kFrameBg, ui::Color::kFrameBgHovered})
            ui::PushStyleColor(part, ui::GetColorU32(&DMUI_ThemeColors::accentMuted, 1.0F));
    const auto space = ui::GetContentRegionAvail().x - (chosen ? RemovalWidth(client) : 0.0F);
    ui::SetNextItemWidth(std::clamp(space, ui::GetFontSize() * 4.0F, ui::GetFontSize() * 16.0F));
    const bool open = ui::BeginCombo("##places", shown.c_str());
    if (chosen) ui::PopStyleColor(2);
    if (!open) return;
    DrawPlaceList(view, command);
    ui::EndCombo();
}

// Removing a place loses its settings, so one that has any asks first.
void DrawRemoval(const SceneSwitchView& view, SceneCommand& command)
{
    namespace ui = dmui::ui;
    if (!Selected(view.scenes, view.selection)) return;
    const auto& values = view.scenes.places[view.selection.place].values;
    const auto count = values.hdr.size() + values.sdr.size();
    ui::SameLine();
    if (ui::Button(kRemove))
    {
        if (count == 0) command.action = SceneAction::remove;
        else ui::OpenPopup(kRemovePopup);
    }
    const ui::PopupScope popup{kRemovePopup};
    if (!popup) return;
    ui::TextUnformatted(std::format("Removes {} and the {} it changes in HDR and SDR.",
        SceneName(view.scenes, view.selection), SettingsText(count)).c_str());
    if (!ui::Button("Remove##confirmed")) return;
    command.action = SceneAction::remove;
    ui::CloseCurrentPopup();
}

[[nodiscard]] dmui::SettingDescriptor* FindRow(BuiltSettingsPage& built, std::string_view id)
{
    for (auto& group : built.page.groups)
    {
        const auto found = std::ranges::find(group.settings, id, &dmui::SettingDescriptor::id);
        if (found != group.settings.end()) return &*found;
    }
    return nullptr;
}

[[nodiscard]] bool Differs(const SceneRow& row)
{
    auto& compared = CurrentSettingsFrame().compared;
    return row.text(compared.other) != row.text(compared.page);
}

[[nodiscard]] std::optional<dmui::FieldFeedback> SceneNote(const SceneRow& row)
{
    if (!Differs(row)) return std::nullopt;
    auto& compared = CurrentSettingsFrame().compared;
    return dmui::FieldFeedback{
        dmui::FieldFeedbackSeverity::kInfo, std::format("{} {}.", compared.name, row.text(compared.other))};
}

// A row's own message comes before the note.
void AddRowNote(dmui::SettingDescriptor& setting, const SceneRow& row)
{
    setting.resolveFeedback = [own = std::move(setting.resolveFeedback), row] {
        auto feedback = own ? own() : std::nullopt;
        return feedback ? feedback : SceneNote(row);
    };
}

// A table's cells have no room for notes, so its group counts them.
[[nodiscard]] std::string TableNote(const std::vector<SceneRow>& cells)
{
    const auto count = std::ranges::count_if(cells, Differs);
    if (count == 0) return {};
    return std::format("{} {} in {}", count, count == 1 ? "value is different" : "values are different",
        CurrentSettingsFrame().compared.name);
}

void AddTableNotes(BuiltSettingsPage& built)
{
    for (const auto& table : built.tables)
    {
        const auto group = std::ranges::find(built.page.groups, table.group, &dmui::SettingGroup::id);
        if (group == built.page.groups.end()) continue;
        std::vector<SceneRow> cells;
        for (const auto& cell : std::span{group->settings}.first(table.cells))
            std::ranges::copy_if(built.sceneRows, std::back_inserter(cells),
                [&cell](const SceneRow& row) { return row.id == cell.id; });
        built.notices.push_back({table.group, [cells] { return TableNote(cells); }});
    }
}

}  // namespace

ScenePage OpenScenePage(const HdrSettingsProfiles& draft, const SceneSettings& session,
    const SceneSelection& selection, bool sdr)
{
    const auto& everyday = sdr ? draft.sdr : draft.hdr;
    const auto shown = [&](const SceneSettings& scenes, const ActiveScene& scene) {
        return SettingsInScene(everyday, scenes, scene, sdr);
    };
    // Places added or removed since then move the others in the list.
    auto earlier = selection;
    if (Selected(draft.scenes, selection))
        earlier.place = FindScenePlace(session, draft.scenes.places[selection.place].record)
                            .value_or(session.places.size());
    const auto* const own = OwnValues(session, earlier, sdr);
    auto reverted = draft.scenes;
    if (auto* const values = OwnValues(reverted, selection, sdr)) *values = own ? *own : SceneValueList{};
    const auto scene = SceneOf(draft.scenes, selection);
    return {.selection = selection, .sdr = sdr, .draft = shown(draft.scenes, scene), .session = shown(reverted, scene),
        .sessionValues = own ? *own : SceneValueList{},
        .above = shown(draft.scenes, SceneAbove(draft.scenes, selection))};
}

void KeepScenePage(SceneSettings& scenes, const ScenePage& opened, const HdrSettings& drawn)
{
    auto* const values = OwnValues(scenes, opened.selection, opened.sdr);
    if (values == nullptr || drawn == opened.draft) return;
    KeepSceneEdit(*values, {opened.draft, drawn, opened.above, opened.sessionValues});
}

OtherOutput OtherOutputOf(const HdrSettingsProfiles& profiles, const SceneSelection& selection, bool sdr)
{
    const char* const name = sdr ? "HDR" : "SDR";
    auto scenes = profiles.scenes;
    auto* const own = OwnValues(scenes, selection, sdr);
    if (own == nullptr)
        return {sdr ? profiles.hdr : profiles.sdr, sdr ? HdrSettings{} : DefaultSdrSettings(), name};
    *own = *OwnValues(profiles.scenes, selection, !sdr);
    const auto& everyday = sdr ? profiles.sdr : profiles.hdr;
    return {SettingsInScene(everyday, scenes, SceneOf(scenes, selection), sdr),
        SettingsInScene(everyday, scenes, SceneAbove(scenes, selection), sdr), name};
}

PageCopy CopyFromOtherOutput(const BuiltSettingsPage& built, const HdrSettings& draft, const OtherOutput& other)
{
    PageCopy copy{.settings = WithPageCopied(built, draft, other.settings)};
    const bool changedThere = WithPageCopied(built, other.unchanged, other.settings) != other.unchanged;
    const bool differs = copy.settings != draft;
    copy.offered = changedThere && differs;
    if (!changedThere) copy.text = std::format("{} has no changed settings on this page.", other.name);
    else if (differs)
        copy.text = std::format(
            "Copies this page's settings from {}. Revert restores the values from when the menu opened.", other.name);
    else copy.text = std::format("{} has nothing else for this page.", other.name);
    return copy;
}

SceneSelection SelectionAbove(const SceneSettings& scenes, const SceneSelection& selection) noexcept
{
    if (selection.level != SceneLevel::place) return {};
    const auto above = SceneAbove(scenes, selection);
    return above.place ? SceneSelection{SceneLevel::place, *above.place} : SceneSelection{SceneLevel::interior};
}

SceneSelection SelectionOf(const ActiveScene& scene) noexcept
{
    if (scene.room || scene.place) return {SceneLevel::place, scene.room ? *scene.room : *scene.place};
    if (scene.interior) return {SceneLevel::interior};
    return {scene.night > 0.0 ? SceneLevel::night : SceneLevel::everywhere};
}

std::string SceneName(const SceneSettings& scenes, const SceneSelection& selection)
{
    if (Selected(scenes, selection)) return PlaceName(scenes.places[selection.place].name);
    const auto found = std::ranges::find(kLevelNames, selection.level, &std::pair<SceneLevel, const char*>::first);
    return found == kLevelNames.end() ? std::string{} : found->second;
}

bool KeepsScene(const dmui::PageActivity& activity, std::span<const DMUI_PageHandle> colorPages) noexcept
{
    return activity.kind == dmui::PageActivityKind::kChanged && std::ranges::contains(colorPages, activity.activePage);
}

bool OffersPlace(const SceneSettings& scenes, const GameRecord& record) noexcept
{
    if (!record.Known() || scenes.places.size() >= kMaximumScenePlaces) return false;
    return !FindScenePlace(scenes, record);
}

SceneSelection RunSceneCommand(
    SceneSettings& scenes, const SceneSelection& current, const SceneCommand& command, const GameScene& game)
{
    switch (command.action)
    {
    case SceneAction::select: return command.selection;
    case SceneAction::addRoom:
        return AddPlace(scenes, {.record = game.room, .within = game.place, .name = RoomName(game)});
    case SceneAction::addPlace: return AddPlace(scenes, {.record = game.place, .name = PlaceName(game.placeName)});
    case SceneAction::remove:
        if (Selected(scenes, current))
            scenes.places.erase(scenes.places.begin() + static_cast<std::ptrdiff_t>(current.place));
        return {};
    default: return current;
    }
}

std::string SceneSwitchText(const SceneSwitchView& view)
{
    if (view.status.text != nullptr) return std::string{"Warning: "}.append(view.status.text);
    const auto changed = CountsText(view.changed);
    const bool everywhere = view.selection.level == SceneLevel::everywhere;
    return everywhere ? EverywhereText(view, changed) : ChosenSceneText(view, changed);
}

SceneCommand DrawSceneSwitch(dmui::Client& client, const SceneSwitchView& view)
{
    namespace ui = dmui::ui;
    SceneCommand command{};
    const ui::PanelScope panel{"scene-switch"};
    if (!panel) return command;
    for (const auto& [level, name] : kLevelNames)
    {
        if (DrawChoice(name, view.selection.level == level)) command = {SceneAction::select, {level}};
        ui::SameLine();
    }
    DrawPlaces(client, view, command);
    DrawRemoval(view, command);
    const auto calm = view.selection.level == SceneLevel::everywhere ? dmui::TextTone::kMuted : dmui::TextTone::kInfo;
    (void)dmui::DrawStyledText(client, SceneSwitchText(view).c_str(),
        {.tone = view.status.text != nullptr ? dmui::TextTone::kWarning : calm, .wrapped = true});
    return command;
}

float SceneCheckboxWidth(dmui::Client& client)
{
    const auto style = client.GetStyleMetrics();
    const auto box = dmui::ui::GetFrameHeight() + dmui::ui::CalcTextSize(kCheckbox).x;
    return style ? box + style->itemInnerSpacing.x + style->itemSpacing.x : box;
}

void DrawSceneCheckbox()
{
    namespace ui = dmui::ui;
    if (ui::Checkbox(kCheckbox, &CurrentSettingsFrame().interfaceDraft->nightAndInterior)) RequestSettingsCommit();
    if (ui::IsItemHovered(ui::HoveredFlags::kForTooltip))
        ui::SetTooltip("%s",
            "Lets Night, Interior and places you choose have settings of their own, on all color and world pages.\n"
            "When off, only the settings for Everywhere apply, and the others are kept.");
}

void CompareRows(ComparedScene compared)
{
    static ComparedScene held;
    if (!SliderHeld()) held = std::move(compared);
    CurrentSettingsFrame().compared = held;
}

void AddSceneNotes(BuiltSettingsPage& built)
{
    for (const auto& row : built.sceneRows)
        if (auto* const setting = FindRow(built, row.id)) AddRowNote(*setting, row);
    AddTableNotes(built);
}

bool HoldRowsAtNight(BuiltSettingsPage& built)
{
    bool holds = false;
    for (const auto& row : built.sceneRows)
    {
        auto* const setting = row.fades ? nullptr : FindRow(built, row.id);
        if (setting == nullptr) continue;
        setting->isEnabled = [] { return false; };
        holds = true;
    }
    return holds;
}

std::size_t ChangedSettingCount(const BuiltSettingsPage& built)
{
    return static_cast<std::size_t>(std::ranges::count_if(built.sceneRows, Differs));
}

}  // namespace fo4hdr
