// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include "SceneSwitch.hpp"
#include "SettingsPages.hpp"
#include "SettingsStatus.hpp"
#include "FO4Isotope/config/SettingsPersistence.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

// The renderer reads and commits the draft on the thread that presents; DMUI
// draws pages and runs frame observers on that thread too.
struct SettingsMenuState
{
    // Both profiles as edited; the menu shows the one the renderer draws.
    HdrSettingsProfiles draft{};
    bool sdrProfile{};
    HdrInterfaceSettings interfaceDraft{};
    // Each page's Revert restores the values from when the menu opened.
    HdrSettingsProfiles session{};
    HdrInterfaceSettings sessionInterfaceSettings{};
    // The scene the color pages edit. A page built for another one is built again.
    SceneSelection scene{};
    std::uint32_t sceneTurn{};
    std::vector<DMUI_PageHandle> colorPages;
    bool commitRequested{};
    bool developerMode{};
    bool menuActive{};
    bool overlayDemanded{};
    // What the host's status line and Health page last received.
    SettingsMenuHealth health{};
    SettingsAutosave autosave;
};

SettingsMenuState g_state;
SettingsMenuRenderer g_renderer{};
std::optional<DMUI_PageHandle> g_exposureOverlay;

// Callbacks cannot be unregistered, so the client lives for the process.
dmui::Client& Client() noexcept
{
    static dmui::Client client{"fo4isotope", "Isotope", {1, 5}, "atom"};
    return client;
}

[[nodiscard]] HdrSettings& ShownProfile(HdrSettingsProfiles& profiles) noexcept
{
    return g_state.sdrProfile ? profiles.sdr : profiles.hdr;
}

void EditScene(const SceneSelection& scene) noexcept
{
    if (scene == g_state.scene) return;
    g_state.scene = scene;
    ++g_state.sceneTurn;
}

[[nodiscard]] const char* SaveProblemText() noexcept
{
    const auto state = ReadSettingsPersistenceSnapshot().state;
    if (state == SettingsPersistenceState::unavailable)
        return "Saving is unavailable, so changes last until the game closes.";
    if (state == SettingsPersistenceState::failed || g_state.autosave.RequestFailed())
        return "Saving failed. Retrying; the current settings stay active.";
    return nullptr;
}

// Problems that affect every page, after each page's own info and warnings. A rejected
// change keeps the previous settings, so it warns; failed saving loses changes.
[[nodiscard]] std::array<StatusMessage, 2> PageProblems(const SettingsMenuView& view) noexcept
{
    return {StatusMessage{LiveSettingsErrorText(view), StatusSeverity::warning},
        StatusMessage{SaveProblemText(), StatusSeverity::error}};
}

// Pages edit only when this callback runs on the thread FO4Isotope presents on.
// ENB warns, as it does everywhere else; the other reasons are faults.
[[nodiscard]] StatusMessage UnavailableMessage(const SettingsMenuView& view) noexcept
{
    if (const auto* enb = EnbRendererOffText(view)) return {enb, StatusSeverity::warning};
    if (g_renderer.refreshView == nullptr || !view.presenting)
        return {"The Isotope renderer is not running this session. See FO4Isotope.log.",
            StatusSeverity::error};
    if (!view.drawOnPresentThread)
        return {"These settings are unavailable because this menu draws on a different thread "
            "than the game presents.", StatusSeverity::error};
    return {};
}

namespace declarative = dmui::setting_detail;

// A setting or action row; the builder adds no divider rows.
[[nodiscard]] bool DrawGroupRow(dmui::Client& client, const declarative::EvaluatedRow& row)
{
    if (const auto* setting = std::get_if<declarative::EvaluatedSetting>(&row))
    {
        if (const auto drawn = DrawOwnSettingRow(client, *setting)) return *drawn;
        return declarative::DrawSettingRow(client, *setting);
    }
    if (const auto* action = std::get_if<declarative::EvaluatedAction>(&row))
        return declarative::DrawActionRow(client, *action);
    return true;
}

[[nodiscard]] bool DrawGroupTable(dmui::Client& client, const std::string& id,
    const std::vector<declarative::EvaluatedRow>& rows)
{
    const auto tableId = "##dmui.settings.table." + id;
    dmui::SettingsTableScope table{client, tableId.c_str()};
    if (table.Result() != DMUI_RESULT_OK) return false;
    if (!table.Visible()) return true;
    for (const auto& row : rows)
        if (!DrawGroupRow(client, row)) return false;
    return table.End();
}

// A group's table, then the rows the host draws. The table sits on the panel itself: a host row
// across the panel ends short of the Reset column, where the table's own Resets go.
[[nodiscard]] bool DrawGroupLines(dmui::Client& client, const BuiltSettingsPage& built,
    const dmui::SettingGroup& group)
{
    if (const auto* table = FindGroupTable(built, group.id)) table->draw();
    const auto rows = HostRows(built, group);
    return rows.empty() || DrawGroupTable(client, group.id, rows);
}

// A subsection after a section gap, with its own heading, Reset and rows; nothing while it
// shows no row.
[[nodiscard]] bool DrawSubsection(dmui::Client& client, const BuiltSettingsPage& built, dmui::SettingGroup& group)
{
    const auto count = ShownLineCount(built, group);
    if (count == 0) return true;
    if (!declarative::SectionSpacing(client)) return false;
    if (!DrawCategoryHeading({group.id.c_str(), group.label.c_str(), group.glyph}, group.expanded, count))
        return false;
    if (!group.expanded) return true;
    const auto notice = GroupNoticeText(built, group.id);
    if (HasCategoryReset(group) &&
        DrawCategoryReset(group.id.c_str(), CategoryModified(group), notice))
        ResetCategory(group);
    return DrawGroupLines(client, built, group);
}

// Under a panel's heading: its Reset, over every group on the panel, the first group's own
// table and rows, then the subsections.
[[nodiscard]] bool DrawPanelBody(dmui::Client& client, const BuiltSettingsPage& built,
    std::span<dmui::SettingGroup> groups)
{
    auto& first = groups.front();
    const auto notice = GroupNoticeText(built, first.id);
    if (HasCategoryReset(groups) &&
        DrawCategoryReset(first.id.c_str(), CategoryModified(groups), notice))
        ResetCategory(groups);
    if (!DrawGroupLines(client, built, first)) return false;
    for (auto& group : groups.subspan(1))
        if (!DrawSubsection(client, built, group)) return false;
    return true;
}

// Groups on one host panel, the surface DMUI pages frame their sections with: the first
// group's heading, with its icon, names the panel and folds, counts and resets every group
// on it, and the others follow as subsections; nothing while no group shows a row. The host
// spaces stacked panels, so unlike its own group draw this ends without a section gap.
// shortcut: repeats the API's declarative group draw around a panel; drop it once
// declarative groups can be framed.
[[nodiscard]] bool DrawFramedGroups(dmui::Client& client, const BuiltSettingsPage& built,
    std::span<dmui::SettingGroup> groups)
{
    std::size_t count = 0;
    for (const auto& group : groups) count += ShownLineCount(built, group);
    if (count == 0) return true;
    auto& first = groups.front();
    const dmui::ui::PanelScope panel{first.id.c_str()};
    if (!panel) return true;
    if (!DrawCategoryHeading({first.id.c_str(), first.label.c_str(), first.glyph}, first.expanded, count))
        return false;
    return !first.expanded || DrawPanelBody(client, built, groups);
}

struct PageAction
{
    const char* id;
    const char* label;
    std::string tooltip;
    bool enabled;
    std::function<void()> run;
    // One of the host's own, or none for a button with this icon.
    std::optional<DMUI_SettingsAction> kind;
    char32_t glyph{};
    float width{};
    bool pressed{};
};

// Takes a color page's settings over from the other output.
[[nodiscard]] PageAction CopyAction(const BuiltSettingsPage& built, const OtherOutput& other)
{
    static const auto glyph = Client().ResolveIconGlyph("Copy", "copy").value_or(0);
    const auto copy = CopyFromOtherOutput(built, *CurrentSettingsFrame().draft, other);
    return {.id = "##isotope.settings.copy", .label = "Copy", .tooltip = copy.text, .enabled = copy.offered,
        .run = [settings = copy.settings] {
            *CurrentSettingsFrame().draft = settings;
            RequestSettingsCommit();
        }, .glyph = glyph};
}

// The buttons the header shows: on a color page the copy from the other output; Reset all, enabled while
// it would change something; and Revert, enabled while the page differs from when the menu opened.
[[nodiscard]] std::vector<PageAction> PageActions(const BuiltSettingsPage& built)
{
    const auto& page = built.page;
    std::vector<PageAction> actions;
    if (const auto* const other = CurrentSettingsFrame().other) actions.push_back(CopyAction(built, *other));
    if (page.actions.showReset || page.actions.reset)
        actions.push_back({"##dmui.settings.reset", "Reset all", page.actionTooltips.reset, ResetAllEnabled(built),
            [&page] {
                if (page.actions.reset) page.actions.reset();
                else page.ResetToDefaults();
            }, DMUI_SETTINGS_ACTION_RESET});
    if (page.actions.revert)
        actions.push_back({"##dmui.settings.revert", "Revert", page.actionTooltips.revert, page.IsDirty(),
            page.actions.revert, DMUI_SETTINGS_ACTION_REVERT});
    return actions;
}

// Each button's width at the host's extent, and their sum; nullopt when the host
// refused one.
[[nodiscard]] std::optional<float> MeasurePageActions(dmui::Client& client,
    std::vector<PageAction>& actions, float extent)
{
    auto sum = 0.0F;
    for (auto& action : actions)
    {
        const auto width = action.kind ? client.SettingsActionButtonWidth(*action.kind, action.label, extent) : extent;
        if (!width) return std::nullopt;
        action.width = *width;
        sum += std::max(*width, 0.0F);
    }
    return sum;
}

// Where the header's buttons go: the first one's corner, their height and the gap
// between them.
struct PageActionRow
{
    dmui::ui::Vec2 origin;
    float extent;
    float spacing;
};

// The buttons left to right; false when the host refused one.
[[nodiscard]] bool DrawPageActionButtons(dmui::Client& client, std::vector<PageAction>& actions,
    PageActionRow row)
{
    for (auto& action : actions)
    {
        const dmui::ui::Vec2 size{action.width, row.extent};
        const auto* const tooltip = action.tooltip.c_str();
        const auto selected = action.kind ?
            client.DrawSettingsActionButton(
                action.id, row.origin, size, *action.kind, action.label, tooltip, action.enabled) :
            DrawIconButton({action.id, action.glyph, tooltip, action.enabled}, row.origin, size);
        if (!selected) return false;
        action.pressed = *selected;
        row.origin.x += action.width + row.spacing;
    }
    return true;
}

// The host's page header, at its size and place, with the host's buttons. The
// host's own header always enables Reset all. shortcut: repeats the API's header
// draw without the search, Modified only and Apply these pages leave out; drop it
// once the API lets a page grey out Reset all.
[[nodiscard]] bool DrawPageActions(dmui::Client& client, const BuiltSettingsPage& built)
{
    namespace ui = dmui::ui;
    namespace layout = DearModdingUI;
    auto actions = PageActions(built);
    if (actions.empty()) return true;
    const auto extent = client.SettingsActionButtonExtent();
    const auto style = client.GetStyleMetrics();
    if (!extent || !style) return false;
    const auto widthSum = MeasurePageActions(client, actions, *extent);
    if (!widthSum) return false;
    const auto start = ui::GetCursorScreenPos();
    const auto available = std::max(ui::GetContentRegionAvail().x, 0.0F);
    const auto spacing = style->itemSpacing.x;
    const auto row = layout::ResolvePageActionRowLayout(
        start.x, start.x + available, *widthSum, actions.size(), spacing);
    const auto rowHeight = std::max(ui::GetFrameHeight(), *extent);
    const auto top = start.y +
        layout::RowContentOffsetY(rowHeight, {*extent}, layout::RowContentMetric::kBox);
    if (!DrawPageActionButtons(client, actions, {{row.actionsMinX, top}, *extent, spacing}))
        return false;
    ui::SetCursorScreenPos(start);
    ui::Dummy({available, rowHeight});
    if (!declarative::SectionSpacing(client)) return false;
    const auto pressed = std::ranges::find(actions, true, &PageAction::pressed);
    if (pressed != actions.end()) pressed->run();
    return true;
}

// dmui::SettingsPage::Draw with each group framed, subsections on their panel's, and anything
// the page draws under its header.
void DrawFramedPage(
    dmui::Client& client, BuiltSettingsPage& built, const std::function<void()>& underHeader = {})
{
    auto& page = built.page;
    if (page.prepare) page.prepare();
    if (page.prepareView) page.prepareView(page);
    if (!DrawPageActions(client, built)) return;
    if (underHeader) underHeader();
    if (!declarative::DrawPageNotes(client, page)) return;
    const std::span groups{page.groups};
    for (std::size_t first = 0; first < groups.size();)
    {
        const auto count = PanelGroupCount(built, first);
        if (!DrawFramedGroups(client, built, groups.subspan(first, count))) return;
        first += count;
    }
}

// Refreshes the view; false after drawing why no page can edit.
[[nodiscard]] bool PrepareView(SettingsMenuView& view)
{
    if (g_renderer.refreshView != nullptr) g_renderer.refreshView(view);
    ApplyHdrRequest(view, g_state.interfaceDraft.hdrEnabled);
    const auto unavailable = UnavailableMessage(view);
    if (unavailable.text == nullptr) return true;
    const bool warning = unavailable.severity == StatusSeverity::warning;
    std::array<char, 256> text{};
    std::snprintf(text.data(), text.size(), "%s%s", warning ? "Warning: " : "Error: ",
        unavailable.text);
    (void)dmui::DrawStyledText(Client(), text.data(),
        {.tone = warning ? dmui::TextTone::kWarning : dmui::TextTone::kError, .wrapped = true});
    return false;
}

[[nodiscard]] SettingsFrame FrameFor(const SettingsMenuView& view, HdrSettings& draft, HdrSettings& session)
{
    return {.client = &Client(), .draft = &draft, .session = &session, .interfaceDraft = &g_state.interfaceDraft,
        .sessionInterface = g_state.sessionInterfaceSettings, .view = &view, .renderer = &g_renderer,
        .commitRequested = &g_state.commitRequested, .problems = PageProblems(view)};
}

[[nodiscard]] HdrSettings ProfileDefaults()
{
    return g_state.sdrProfile ? DefaultSdrSettings() : HdrSettings{};
}

// A page is built for the profile the renderer draws and rebuilt when that changes.
struct ProfilePage
{
    BuiltSettingsPage built;
    std::optional<bool> sdr;
};

template <void (*Build)(SettingsPageBuilder&)>
void DrawPage()
{
    static ProfilePage profilePage;
    auto& built = profilePage.built;
    SettingsMenuView view;
    if (!PrepareView(view)) return;
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, ShownProfile(g_state.draft), ShownProfile(g_state.session));
    if (profilePage.sdr != g_state.sdrProfile)
    {
        built = {};
        SettingsPageBuilder builder{built, ProfileDefaults(), g_state.sdrProfile};
        Build(builder);
        OpenChangedGroups(built);
        profilePage.sdr = g_state.sdrProfile;
    }
    DrawFramedPage(Client(), built);
    frame.view = nullptr;
}

// A color page is built for a scene too, whose Resets return to what that scene follows.
struct ColorPage
{
    void (*build)(SettingsPageBuilder&);
    BuiltSettingsPage built;
    // Night greys some of its rows.
    bool holdsRows{};
    std::optional<std::pair<bool, std::uint32_t>> key;
};

void BuildColorPage(ColorPage& page, const HdrSettings& above)
{
    const std::pair key{g_state.sdrProfile, g_state.sceneTurn};
    if (page.key == key) return;
    const auto earlier = std::exchange(page.built, {});
    SettingsPageBuilder builder{page.built, above, g_state.sdrProfile};
    page.build(builder);
    AddSceneNotes(page.built, above);
    page.holdsRows = g_state.scene.level == SceneLevel::night && HoldRowsAtNight(page.built);
    if (const auto& followed = CurrentSettingsFrame().followed; !followed.empty())
        page.built.page.actionTooltips.reset = "Sets everything on this page back to what " + followed + " uses.";
    // Turning to another scene folds nothing, and unfolds only what that scene changes.
    for (auto& group : page.built.page.groups)
    {
        const auto was = std::ranges::find(earlier.page.groups, group.id, &dmui::SettingGroup::id);
        if (was != earlier.page.groups.end()) group.expanded = was->expanded;
    }
    OpenChangedGroups(page.built);
    page.key = key;
}

[[nodiscard]] SceneCommand DrawPageSwitch(const ColorPage& page, const GameScene& game)
{
    const auto& scenes = g_state.draft.scenes;
    const auto& scene = g_state.scene;
    return DrawSceneSwitch(Client(), {scenes, scene, game, CurrentSettingsFrame().view->gameSceneStatus,
        ChangedSettingCount(page.built), ChangedValueCount(g_state.draft, scene, g_state.sdrProfile),
        page.holdsRows});
}

// Draws the page and returns what the switch over it asks for, to be done once no row is in use.
[[nodiscard]] SceneCommand DrawSwitchedPage(ColorPage& page, const HdrSettings& above, const GameScene& game)
{
    BuildColorPage(page, above);
    SceneCommand command{};
    DrawFramedPage(Client(), page.built, [&] { command = DrawPageSwitch(page, game); });
    CurrentSettingsFrame().view = nullptr;
    return command;
}

// Everywhere edits the everyday settings. Its rows say where the scene the player is in uses others.
[[nodiscard]] SceneCommand DrawEverywhere(ColorPage& page, const SettingsMenuView& view, const GameScene& game)
{
    auto& everyday = ShownProfile(g_state.draft);
    const auto& scenes = g_state.draft.scenes;
    const auto here = SelectionOf(FindActiveScene(scenes, game));
    auto shown = SettingsInScene(everyday, scenes, SceneOf(scenes, here), g_state.sdrProfile);
    const auto other = OtherOutputOf(g_state.draft, g_state.scene, g_state.sdrProfile);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, everyday, ShownProfile(g_state.session));
    frame.other = &other;
    if (here.level != SceneLevel::everywhere)
    {
        frame.shown = &shown;
        frame.shownName = SceneName(scenes, here);
    }
    const auto command = DrawSwitchedPage(page, ProfileDefaults(), game);
    frame.shown = nullptr;
    frame.other = nullptr;
    return command;
}

[[nodiscard]] SceneCommand DrawScene(ColorPage& page, const SettingsMenuView& view, const GameScene& game)
{
    auto& scenes = g_state.draft.scenes;
    auto opened = OpenScenePage(g_state.draft, g_state.session.scenes, g_state.scene, g_state.sdrProfile);
    auto drawn = opened.draft;
    const auto other = OtherOutputOf(g_state.draft, g_state.scene, g_state.sdrProfile);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, drawn, opened.session);
    frame.other = &other;
    frame.followed = SceneName(scenes, SelectionAbove(scenes, g_state.scene));
    const auto command = DrawSwitchedPage(page, opened.above, game);
    frame.other = nullptr;
    KeepScenePage(scenes, opened, drawn);
    return command;
}

template <void (*Build)(SettingsPageBuilder&)>
void DrawColorPage()
{
    static ColorPage page{.build = Build};
    SettingsMenuView view;
    if (!PrepareView(view)) return;
    const GameScene unknown{};
    const auto& game = view.gameScene ? *view.gameScene : unknown;
    const auto command = g_state.scene.level == SceneLevel::everywhere ? DrawEverywhere(page, view, game) :
                                                                         DrawScene(page, view, game);
    if (command.action == SceneAction::none) return;
    EditScene(RunSceneCommand(g_state.draft.scenes, g_state.scene, command, game));
    // A place taken out moves those after it, which the picture may be showing.
    g_state.commitRequested = true;
}

void ObservePageActivity(const dmui::PageActivity& activity) noexcept
{
    const auto opening = activity.kind == dmui::PageActivityKind::kActivated;
    if (opening)
    {
        g_state.session = g_state.draft;
        g_state.sessionInterfaceSettings = g_state.interfaceDraft;
    }
    if (!KeepsScene(activity, g_state.colorPages)) EditScene({});
    g_state.menuActive = activity.kind != dmui::PageActivityKind::kDeactivated;
    // No slider drag outlasts its page.
    EndBasecurveCurveDrag();
}

// Keeps the developer overlay on screen only while the exposure lock is held.
void UpdateExposureOverlay(const SettingsMenuView& view) noexcept
{
    if (!g_exposureOverlay) return;
    const auto wanted = view.exposureRequested || view.exposureActive;
    if (wanted == g_state.overlayDemanded) return;
    auto& client = Client();
    if (wanted ? client.RequestFrame(*g_exposureOverlay) : client.ReleaseFrame(*g_exposureOverlay))
        g_state.overlayDemanded = wanted;
}

[[nodiscard]] DMUI_StatusSeverity HostSeverity(HealthSeverity severity) noexcept
{
    constexpr std::array<DMUI_StatusSeverity, 4> severities{DMUI_STATUS_SEVERITY_INFO,
        DMUI_STATUS_SEVERITY_SUCCESS, DMUI_STATUS_SEVERITY_WARNING, DMUI_STATUS_SEVERITY_ERROR};
    return severities[std::min<std::size_t>(static_cast<std::size_t>(severity), 3U)];
}

// The host's status line and Health page hear about each change once.
void UpdateHostStatus(const SettingsMenuView& view) noexcept
{
    const auto health = DescribeSettingsMenuHealth(view, SaveProblemText());
    if (health == g_state.health) return;
    auto& client = Client();
    const auto severity = HostSeverity(health.severity);
    (void)client.SetStatus(severity, health.status);
    if (health.summary != nullptr)
        (void)client.ReportDiagnostic({severity, nullptr, health.summary, health.detail});
    g_state.health = health;
}

// Runs after every Present: saves once the renderer applied the draft, at once
// after the menu closes and 500 ms after the last edit while it is open.
void ObserveFrame() noexcept
{
    SettingsMenuView view;
    if (g_renderer.refreshView != nullptr) g_renderer.refreshView(view);
    ApplyHdrRequest(view, g_state.interfaceDraft.hdrEnabled);
    const auto applied =
        g_renderer.draftApplied == nullptr || g_renderer.draftApplied(ShownProfile(g_state.draft));
    g_state.autosave.Update(g_state.draft, g_state.interfaceDraft,
        {GetTickCount64(), applied, g_state.menuActive});
    UpdateHostStatus(view);
    if (g_state.developerMode) UpdateExposureOverlay(view);
}

struct PageEntry
{
    dmui::PageDescriptor descriptor;
    void (*draw)();
    // The page has the switch between scenes.
    bool scenes{};
};

// Four sidebar categories, and Diagnostics in developer mode; within each, pages sort by key.
const std::array kCategories{
    dmui::CategoryDescriptor{"display", "Display", 0, "monitor"},
    dmui::CategoryDescriptor{"tone-mapping", "Tone Mapping", 50, "vector-two"},
    dmui::CategoryDescriptor{"color-management", "Color Management", 100, "palette"},
    dmui::CategoryDescriptor{"game-grading", "Game Grading", 200, "frame-corners"}};
const std::array kPages{
    PageEntry{{.id = "output", .displayName = "Output", .categoryId = "display",
                  .summary = "HDR output, peak brightness, and the brightness of menus, the HUD and videos.",
                  .sortKey = 0, .iconName = "sun"},
        &DrawPage<BuildOutputPage>},
    PageEntry{{.id = "precision", .displayName = "Precision", .categoryId = "display",
                  .summary = "Bit depth of the image and dithering to hide its steps.",
                  .sortKey = 50, .iconName = "gauge"},
        &DrawPage<BuildPrecisionPage>},
    PageEntry{{.id = "compatibility", .displayName = "Compatibility", .categoryId = "display",
                  .summary = "Upscaling and Frame Generation from Community Shaders beside Isotope.", .sortKey = 100,
                  .iconName = "plugs-connected"},
        &DrawPage<BuildCompatibilityPage>},
    PageEntry{{.id = "global-tone-mapping", .displayName = "Global Tone Mapping",
                  .categoryId = "tone-mapping", .summary = "Tone mapper and its settings.",
                  .sortKey = 0, .iconName = "chart-line"},
        &DrawPage<BuildGlobalToneMappingPage>},
    PageEntry{{.id = "color-processing", .displayName = "Color Processing",
                  .categoryId = "tone-mapping", .summary = "Color handling around the tone mapper.",
                  .sortKey = 50, .iconName = "drop-half"},
        &DrawPage<BuildColorProcessingPage>},
    PageEntry{{.id = "local-tone-mapping", .displayName = "Local Tone Mapping",
                  .categoryId = "tone-mapping",
                  .summary = "Dynamic range compression per area of the scene.", .sortKey = 100,
                  .iconName = "circle-half-tilt"},
        &DrawPage<BuildLocalToneMappingPage>},
    PageEntry{{.id = "luminance", .displayName = "Luminance", .categoryId = "color-management",
                  .summary = "Brightness (Exposure), contrast, highlights, shadows and blacks.", .sortKey = 100,
                  .iconName = "circle-half"},
        &DrawColorPage<BuildLuminancePage>, true},
    PageEntry{{.id = "colors", .displayName = "Colors", .categoryId = "color-management",
                  .summary = "White balance (warmer or cooler), saturation, density, split tone and color balance.",
                  .sortKey = 200,
                  .iconName = "palette"},
        &DrawColorPage<BuildColorsPage>, true},
    PageEntry{{.id = "per-hue", .displayName = "Per Hue", .categoryId = "color-management",
                  .summary = "Hue, saturation and brightness per color.", .sortKey = 300,
                  .iconName = "swatches"},
        &DrawColorPage<BuildPerHuePage>, true},
    PageEntry{{.id = "lighting", .displayName = "Lighting", .categoryId = "color-management",
                  .summary = "Lamps, neon, light contrast, highlights, rim light, fill light and the Pip-Boy's "
                             "screen.",
                  .sortKey = 350, .iconName = "lamp"},
        &DrawColorPage<BuildLightingPage>, true},
    PageEntry{{.id = "sky", .displayName = "Sky & Water", .categoryId = "color-management",
                  .summary = "The sky's color, fog and water.", .sortKey = 375, .iconName = "cloud"},
        &DrawColorPage<BuildSkyPage>, true},
    PageEntry{{.id = "effects", .displayName = "Effects", .categoryId = "color-management",
                  .summary = "Bloom, soft glow, distance blur, halation and film grain.", .sortKey = 400,
                  .iconName = "sparkle"},
        &DrawColorPage<BuildEffectsPage>, true},
    PageEntry{{.id = "grade", .displayName = "Grade", .categoryId = "game-grading",
                  .summary = "How the game's color grading applies.", .sortKey = 0,
                  .iconName = "film-reel"},
        &DrawPage<BuildGradePage>},
    PageEntry{{.id = "weather-response", .displayName = "Weather Response",
                  .categoryId = "game-grading", .summary = "Color grading response per weather.",
                  .sortKey = 100, .iconName = "cloud-sun"},
        &DrawPage<BuildWeatherResponsePage>}};

[[nodiscard]] bool RegisterPages() noexcept
{
    auto& client = Client();
    const auto addCategory = [&client](const auto& category) {
        return client.AddCategory(category);
    };
    const auto addPage = [&client](const PageEntry& page) {
        const auto handle = client.AddPage(page.descriptor, page.draw);
        if (handle && page.scenes) g_state.colorPages.push_back(*handle);
        return handle.has_value();
    };
    return std::ranges::all_of(kCategories, addCategory) && std::ranges::all_of(kPages, addPage);
}

// Developer pages: renderer status, temporary diagnostics and the exposure overlay.
[[nodiscard]] bool RegisterDeveloperPages() noexcept
{
    auto& client = Client();
    if (!client.AddCategory({"diagnostics", "Diagnostics", 900, "pulse"})) return false;
    if (!client.AddPage({"renderer", "Renderer", "diagnostics",
            "Renderer state and temporary developer tools.", 0, DMUI_PAGE_KIND_SETTINGS, "cpu"},
            &DrawPage<BuildRendererPage>)) return false;
    g_exposureOverlay = client.AddPage({"exposure-overlay", "Exposure Lock", nullptr, nullptr, 0,
        DMUI_PAGE_KIND_OVERLAY, "lock"}, [] {
            SettingsMenuView view;
            if (g_renderer.refreshView != nullptr) g_renderer.refreshView(view);
            DrawExposureOverlay(view);
        });
    if (!g_exposureOverlay) return false;
    DMUI_ManagedOverlayOptions options{};
    options.anchor = DMUI_OVERLAY_ANCHOR_TOP_LEFT;
    options.offset = {12.0F, 12.0F};
    options.opacity = 0.85F;
    options.contentScale = 1.0F;
    options.backgroundVisible = 1U;
    options.allowArrangement = 1U;
    return client.ConfigureOverlay(*g_exposureOverlay, options);
}

}  // namespace

const char* SettingsMenuRegistrationName(SettingsMenuRegistration result) noexcept
{
    constexpr std::array<const char*, 4> names{
        "host-absent", "host-rejected", "registration-failed", "registered"};
    const auto index = static_cast<std::size_t>(result);
    return index < names.size() ? names[index] : "unknown";
}

void InitializeSettingsMenu(const HdrSettingsProfiles& settings,
    const HdrInterfaceSettings& interfaceSettings, bool developerMode) noexcept
{
    g_state.draft = g_state.session = settings;
    g_state.sdrProfile = false;
    EditScene({});
    g_state.interfaceDraft = g_state.sessionInterfaceSettings = interfaceSettings;
    g_state.developerMode = developerMode;
    g_state.autosave.Initialize(settings, interfaceSettings);
}

void SelectSettingsMenuProfile(bool sdr) noexcept
{
    if (sdr == g_state.sdrProfile) return;
    g_state.session = g_state.draft;
    g_state.sdrProfile = sdr;
}

void ConnectSettingsMenuRenderer(const SettingsMenuRenderer& renderer) noexcept
{
    g_renderer = renderer;
}

SettingsMenuRegistration RegisterSettingsMenu() noexcept
{
    auto& client = Client();
    if (!client.Connect())
        return client.HostPresent() ? SettingsMenuRegistration::hostRejected :
            SettingsMenuRegistration::hostAbsent;
    constexpr auto failed = SettingsMenuRegistration::registrationFailed;
    if (!RegisterPages()) return failed;
    if (g_state.developerMode && !RegisterDeveloperPages()) return failed;
    if (!client.AddPageActivityObserver(&ObservePageActivity)) return failed;
    if (!client.AddFrameObserver(&ObserveFrame)) return failed;
    return SettingsMenuRegistration::registered;
}

const char* SettingsMenuHostUnavailableReason() noexcept
{
    switch (Client().UnavailableReason())
    {
    case DMUI_UNAVAILABLE_HOST_DISABLED: return "host-disabled";
    case DMUI_UNAVAILABLE_BACKEND_FAILED: return "backend-failed";
    default: return nullptr;
    }
}

const HdrSettings& ReadSettingsDraft() noexcept { return ShownProfile(g_state.draft); }
const SceneSettings& ReadSceneSettings() noexcept { return g_state.draft.scenes; }
SceneSelection EditedScene() noexcept { return g_state.scene; }
const HdrInterfaceSettings& ReadInterfaceSettingsDraft() noexcept { return g_state.interfaceDraft; }
bool SettingsCommitRequested() noexcept { return g_state.commitRequested; }
bool ConsumeSettingsCommitRequest() noexcept { return std::exchange(g_state.commitRequested, false); }

}  // namespace fo4hdr
