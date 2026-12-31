// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include "PageSearch.hpp"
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
    // The panel with the slider that is held.
    std::string heldPanel;
    // What the header's search box and Modified only ask for, on every page alike until the menu closes.
    dmui::SettingFilter filter;
    // What the host's status line and Health page last received.
    SettingsMenuHealth health{};
    SettingsAutosave autosave;
};

SettingsMenuState g_state;
SettingsMenuRenderer g_renderer{};
std::optional<DMUI_PageHandle> g_exposureOverlay;

// One of the menu's pages. It is built for the profile the renderer draws and, with the switch over it, for a scene,
// whose Resets return to what that scene follows.
struct MenuPage
{
    dmui::PageDescriptor descriptor;
    void (*build)(SettingsPageBuilder&);
    // The page has scenes: their checkbox in the header and, while it is on, the switch between them.
    bool scenes{};
    // It has settings, and with them the header and its search.
    bool searched{true};
    DMUI_PageHandle handle{DMUI_INVALID_PAGE_HANDLE};
    BuiltSettingsPage built{};
    std::optional<std::pair<bool, std::uint32_t>> builtFor{};
    // Night greys some of its rows.
    bool holdsRows{};
};

// Five sidebar categories, and Diagnostics in developer mode; within each, pages sort by key.
const std::array kCategories{
    dmui::CategoryDescriptor{"display", "Display", 0, "monitor"},
    dmui::CategoryDescriptor{"tone-mapping", "Tone Mapping", 50, "vector-two"},
    dmui::CategoryDescriptor{"color-management", "Color Management", 100, "palette"},
    dmui::CategoryDescriptor{"world", "World", 150, "globe-hemisphere-west"},
    dmui::CategoryDescriptor{"game-grading", "Game Grading", 200, "frame-corners"}};
std::array g_pages{
    MenuPage{{.id = "output", .displayName = "Output", .categoryId = "display",
                  .summary = "HDR output, peak brightness, and the brightness of menus, the HUD, videos and the "
                             "Pip-Boy.",
                  .sortKey = 0, .iconName = "sun"},
        &BuildOutputPage},
    MenuPage{{.id = "precision", .displayName = "Precision", .categoryId = "display",
                  .summary = "Bit depth of the image and dithering to hide its steps.",
                  .sortKey = 50, .iconName = "gauge"},
        &BuildPrecisionPage},
    MenuPage{{.id = "compatibility", .displayName = "Compatibility", .categoryId = "display",
                  .summary = "Upscaling and Frame Generation from Community Shaders beside Isotope.", .sortKey = 100,
                  .iconName = "plugs-connected"},
        &BuildCompatibilityPage},
    MenuPage{{.id = "global-tone-mapping", .displayName = "Global Tone Mapping",
                  .categoryId = "tone-mapping", .summary = "Tone mapper and its settings.",
                  .sortKey = 0, .iconName = "chart-line"},
        &BuildGlobalToneMappingPage},
    MenuPage{{.id = "color-processing", .displayName = "Color Processing",
                  .categoryId = "tone-mapping", .summary = "Color handling around the tone mapper.",
                  .sortKey = 50, .iconName = "drop-half"},
        &BuildColorProcessingPage},
    MenuPage{{.id = "local-tone-mapping", .displayName = "Local Tone Mapping",
                  .categoryId = "tone-mapping",
                  .summary = "Dynamic range compression per area of the scene.", .sortKey = 100,
                  .iconName = "circle-half-tilt"},
        &BuildLocalToneMappingPage},
    MenuPage{{.id = "luminance", .displayName = "Luminance", .categoryId = "color-management",
                  .summary = "Brightness (Exposure), contrast, highlights, shadows and blacks.",
                  .sortKey = 100,
                  .iconName = "circle-half"},
        &BuildLuminancePage, true},
    MenuPage{{.id = "colors", .displayName = "Colors", .categoryId = "color-management",
                  .summary = "White balance (warmer or cooler), saturation, split tone, density and color balance.",
                  .sortKey = 200,
                  .iconName = "palette"},
        &BuildColorsPage, true},
    MenuPage{{.id = "per-hue", .displayName = "Per Hue", .categoryId = "color-management",
                  .summary = "Hue, saturation and brightness per color.", .sortKey = 300,
                  .iconName = "swatches"},
        &BuildPerHuePage, true},
    MenuPage{{.id = "effects", .displayName = "Effects", .categoryId = "color-management",
                  .summary = "Auto exposure, bloom, soft glow, distance blur, film grain and halation.", .sortKey = 400,
                  .iconName = "sparkle"},
        &BuildEffectsPage, true},
    MenuPage{{.id = "lighting", .displayName = "Lighting", .categoryId = "world",
                  .summary = "Lamps, neon, light contrast, highlights, rim light and fill light.",
                  .sortKey = 0, .iconName = "lamp"},
        &BuildLightingPage, true},
    MenuPage{{.id = "fog", .displayName = "Fog", .categoryId = "world",
                  .summary = "Amount and color of the fog, ground fog, mist and god rays.", .sortKey = 50,
                  .iconName = "cloud-fog"},
        &BuildFogPage, true},
    MenuPage{{.id = "sky", .displayName = "Sky & Water", .categoryId = "world",
                  .summary = "Brightness and color of the sky and the water.", .sortKey = 100, .iconName = "cloud"},
        &BuildSkyPage, true},
    MenuPage{{.id = "grade", .displayName = "Grade", .categoryId = "game-grading",
                  .summary = "Strength of the game's color grading (LUTs), the Fallback Grade and HDR conversion.",
                  .sortKey = 0, .iconName = "film-reel"},
        &BuildGradePage},
    MenuPage{{.id = "weather-response", .displayName = "Weather Response",
                  .categoryId = "game-grading", .summary = "Color grading response per weather.",
                  .sortKey = 100, .iconName = "cloud-sun"},
        &BuildWeatherResponsePage}};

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

void EndDrag() noexcept
{
    DropSlider(ShownProfile(g_state.draft), g_state.commitRequested);
    EndBasecurveCurveDrag();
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
    if (const auto* framework = MenuFrameworkRendererOffText(view))
        return {framework, StatusSeverity::error};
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
    if (const auto* table = ShownTable(built, group)) table->draw();
    const auto rows = HostRows(built, group);
    return rows.empty() || DrawGroupTable(client, group.id, rows);
}

struct GroupHeading
{
    bool drawn{};
    bool open{};
};

// A heading that folds its group, which stays open while the header's filter is in use.
[[nodiscard]] GroupHeading DrawGroupHeading(
    const BuiltSettingsPage& built, dmui::SettingGroup& group, std::size_t count)
{
    const bool filtering = Filtering(built);
    bool held = true;
    const bool drawn = DrawCategoryHeading(
        {group.id.c_str(), group.label.c_str(), group.glyph}, filtering ? held : group.expanded, count);
    return {drawn, filtering || group.expanded};
}

// The Reset of these groups on a line of its own; none while the filter is in use, as it would take along the rows
// that are not shown.
void DrawGroupReset(const BuiltSettingsPage& built, std::span<const dmui::SettingGroup> groups)
{
    if (Filtering(built) || !HasCategoryReset(groups)) return;
    const auto& id = groups.front().id;
    if (DrawCategoryReset(id.c_str(), CategoryModified(groups), GroupNoticeText(built, id))) ResetCategory(groups);
}

// A subsection after a section gap, with its own heading, Reset and rows; nothing while it
// shows no row.
[[nodiscard]] bool DrawSubsection(dmui::Client& client, const BuiltSettingsPage& built, dmui::SettingGroup& group)
{
    const auto count = HeadingCount(built, group);
    if (count == 0) return true;
    if (!declarative::SectionSpacing(client)) return false;
    const auto heading = DrawGroupHeading(built, group, count);
    if (!heading.drawn) return false;
    if (!heading.open) return true;
    DrawGroupReset(built, std::span{&group, 1});
    return DrawGroupLines(client, built, group);
}

// A panel's heading and, while it is open, its Reset, over every group on the panel, the first group's own
// table and rows, then the subsections.
[[nodiscard]] bool DrawPanelContent(dmui::Client& client, const BuiltSettingsPage& built,
    std::span<dmui::SettingGroup> groups, std::size_t count)
{
    const auto heading = DrawGroupHeading(built, groups.front(), count);
    if (!heading.drawn) return false;
    if (!heading.open) return true;
    DrawGroupReset(built, groups);
    if (!DrawGroupLines(client, built, groups.front())) return false;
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
    for (const auto& group : groups) count += HeadingCount(built, group);
    if (count == 0) return true;
    const auto& id = groups.front().id;
    const dmui::ui::PanelScope panel{id.c_str()};
    if (!panel)
    {
        // Scrolled out of view, and with it a slider in hand, which ImGui then lets go of.
        if (id == g_state.heldPanel) EndDrag();
        return true;
    }
    const bool held = SliderHeld();
    const bool drawn = DrawPanelContent(client, built, groups, count);
    if (!held && SliderHeld()) g_state.heldPanel = id;
    return drawn;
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
[[nodiscard]] PageAction CopyAction(BuiltSettingsPage& built, const OtherOutput& other)
{
    static const auto glyph = Client().ResolveIconGlyph("Copy", "copy").value_or(0);
    const auto copy = CopyFromOtherOutput(built, *CurrentSettingsFrame().draft, other);
    return {.id = "##isotope.settings.copy", .label = "Copy", .tooltip = copy.text, .enabled = copy.offered,
        .run = [settings = copy.settings, &built] {
            *CurrentSettingsFrame().draft = settings;
            OpenChangedGroups(built);
            RequestSettingsCommit();
        }, .glyph = glyph};
}

// The buttons the header shows: on a color page the copy from the other output; Reset all, enabled while
// it would change something; and Revert, enabled while the page differs from when the menu opened.
[[nodiscard]] std::vector<PageAction> PageActions(BuiltSettingsPage& built)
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

void RunPressed(std::vector<PageAction>& actions)
{
    const auto pressed = std::ranges::find(actions, true, &PageAction::pressed);
    if (pressed != actions.end()) pressed->run();
}

// The header's search and, on a page with scenes, their checkbox after it, or below it in a window too narrow for both.
// line is the header's own line, and width what its buttons leave of it.
[[nodiscard]] bool DrawHeaderFields(dmui::Client& client, const MenuPage& page, dmui::ui::Vec2 line, float width)
{
    namespace ui = dmui::ui;
    // In font sizes, for Modified only and a search box of 10, the least that the host's own header gives it.
    constexpr float kSearchWidth{16.0F};
    const auto start = ui::GetCursorScreenPos();
    const auto rest = width - (page.scenes ? SceneCheckboxWidth(client) : 0.0F);
    const bool beside = rest >= kSearchWidth * ui::GetFontSize();
    if (!DrawSearch(client, g_state.filter, beside ? rest : width)) return false;
    if (page.scenes && beside)
    {
        ui::SameLine();
        DrawSceneCheckbox();
    }
    ui::SetCursorScreenPos(start);
    ui::Dummy(line);
    if (page.scenes && !beside) DrawSceneCheckbox();
    return true;
}

// The host's page header, at its size and place, with the host's buttons. The
// host's own header always enables Reset all and searches only its page. shortcut:
// repeats the API's header draw without Apply, which these pages leave out; drop it
// once the API lets a page grey out Reset all and add a button and a checkbox.
[[nodiscard]] bool DrawPageHeader(dmui::Client& client, MenuPage& page)
{
    namespace ui = dmui::ui;
    namespace layout = DearModdingUI;
    auto actions = PageActions(page.built);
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
    if (!DrawHeaderFields(client, page, {available, rowHeight}, row.actionsMinX - start.x)) return false;
    if (!declarative::SectionSpacing(client)) return false;
    RunPressed(actions);
    return true;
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

[[nodiscard]] bool EditsScene(const MenuPage& page) noexcept
{
    return page.scenes && g_state.scene.level != SceneLevel::everywhere;
}

// What the page's Resets return to.
[[nodiscard]] HdrSettings ResetValues(const MenuPage& page)
{
    if (!EditsScene(page)) return ProfileDefaults();
    const auto& scenes = g_state.draft.scenes;
    return SettingsInScene(
        ShownProfile(g_state.draft), scenes, SceneAbove(scenes, g_state.scene), g_state.sdrProfile);
}

void PrepareForScenes(MenuPage& page)
{
    AddSceneNotes(page.built);
    page.holdsRows = g_state.scene.level == SceneLevel::night && HoldRowsAtNight(page.built);
    if (const auto& compared = CurrentSettingsFrame().compared; compared.followed)
        page.built.page.actionTooltips.reset = "Restores everything on this page to what " + compared.name + " uses.";
}

void BuildPage(MenuPage& page)
{
    const std::pair key{g_state.sdrProfile, page.scenes ? g_state.sceneTurn : 0U};
    if (page.builtFor == key) return;
    const auto above = ResetValues(page);
    const auto earlier = std::exchange(page.built, {});
    SettingsPageBuilder builder{page.built, above, g_state.sdrProfile};
    page.build(builder);
    if (page.scenes) PrepareForScenes(page);
    // Turning to another scene folds nothing, and unfolds only what that scene changes.
    for (auto& group : page.built.page.groups)
    {
        const auto was = std::ranges::find(earlier.page.groups, group.id, &dmui::SettingGroup::id);
        if (was != earlier.page.groups.end()) group.expanded = was->expanded;
    }
    OpenChangedGroups(page.built);
    page.builtFor = key;
}

// The page as it stands for the draft, with what the header's filter leaves of it.
void PreparePage(MenuPage& page)
{
    BuildPage(page);
    auto& view = page.built.page;
    if (view.prepare) view.prepare();
    if (view.prepareView) view.prepareView(view);
    if (!page.searched) return;
    ApplyFilter(page.built,
        {page.descriptor.displayName, page.descriptor.summary, page.scenes ? kSceneNames : ""}, g_state.filter);
}

// Whether the header's filter can find something on another page. What a scene has changed is only on pages that have
// scenes.
[[nodiscard]] bool SearchedFrom(const MenuPage& current, const MenuPage& page) noexcept
{
    const bool onlyScenes = g_state.filter.modifiedOnly && EditsScene(current);
    return &page != &current && (page.scenes || !onlyScenes);
}

[[nodiscard]] std::vector<PageCount> FoundElsewhere(const MenuPage& current)
{
    std::vector<PageCount> found;
    for (auto& page : g_pages)
    {
        if (!SearchedFrom(current, page)) continue;
        PreparePage(page);
        const auto count = FoundCount(page.built);
        if (count != 0) found.push_back({page.descriptor.displayName, count, page.handle});
    }
    return found;
}

// Buttons to the other pages on which the header's filter finds something, while it is in use.
void DrawFoundElsewhere(const MenuPage& current)
{
    if (!current.searched || !Filtering(g_state.filter)) return;
    const auto found = FoundElsewhere(current);
    const auto text = FoundPagesText({FoundCount(current.built) != 0, !found.empty(), !g_state.filter.search.empty(),
        EditsScene(current) ? SceneName(g_state.draft.scenes, g_state.scene) : std::string{}});
    if (text.empty()) return;
    auto& client = Client();
    if (const auto pressed = DrawFoundPages(client, text, found)) (void)client.SelectPage(found[*pressed].handle);
}

// dmui::SettingsPage::Draw with each group framed, subsections on their panel's, and anything
// the page draws under its header.
void DrawFramedPage(MenuPage& menuPage, const std::function<void()>& underHeader = {})
{
    auto& client = Client();
    PreparePage(menuPage);
    auto& built = menuPage.built;
    if (!DrawPageHeader(client, menuPage)) return;
    if (underHeader) underHeader();
    DrawFoundElsewhere(menuPage);
    if (!declarative::DrawPageNotes(client, built.page)) return;
    const std::span groups{built.page.groups};
    for (std::size_t first = 0; first < groups.size();)
    {
        const auto count = PanelGroupCount(built, first);
        if (!DrawFramedGroups(client, built, groups.subspan(first, count))) return;
        first += count;
    }
}

// How many settings the scene changes on each color page, the current one first.
[[nodiscard]] std::vector<PageCount> ChangedSettingCounts(const MenuPage& current)
{
    std::vector<PageCount> counts{{current.descriptor.displayName, ChangedSettingCount(current.built)}};
    for (auto& page : g_pages)
    {
        if (!page.scenes || &page == &current) continue;
        BuildPage(page);
        counts.push_back({page.descriptor.displayName, ChangedSettingCount(page.built)});
    }
    return counts;
}

[[nodiscard]] SceneCommand DrawPageSwitch(const MenuPage& page, const GameScene& game)
{
    const auto changed = ChangedSettingCounts(page);
    const auto& view = *CurrentSettingsFrame().view;
    return DrawSceneSwitch(Client(), {.scenes = g_state.draft.scenes, .selection = g_state.scene, .game = game,
        .status = view.gameSceneStatus, .changed = changed, .holdsRows = page.holdsRows, .sdr = g_state.sdrProfile,
        .idle = view.settingsIdle});
}

// Draws the page and returns what the switch over it asks for, to be done once no row is in use.
[[nodiscard]] SceneCommand DrawSwitchedPage(MenuPage& page, const GameScene& game)
{
    SceneCommand command{};
    // The header's checkbox can change this before the switch is drawn, while the rows still go by the old state.
    const bool scenesOn = g_state.interfaceDraft.nightAndInterior;
    DrawFramedPage(page, [&] { if (scenesOn) command = DrawPageSwitch(page, game); });
    return command;
}

// Everywhere edits the everyday settings. Its rows say where the scene the player is in uses others.
[[nodiscard]] SceneCommand DrawEverywhere(MenuPage& page, const SettingsMenuView& view, const GameScene& game)
{
    auto& everyday = ShownProfile(g_state.draft);
    const auto& scenes = ReadSceneSettings();
    const auto here = SelectionOf(FindActiveScene(scenes, game));
    const auto other = OtherOutputOf(g_state.draft, g_state.scene, g_state.sdrProfile);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, everyday, ShownProfile(g_state.session));
    frame.other = &other;
    CompareRows({everyday, SettingsInScene(everyday, scenes, SceneOf(scenes, here), g_state.sdrProfile),
        SceneName(scenes, here)});
    const auto command = DrawSwitchedPage(page, game);
    frame = {};
    return command;
}

[[nodiscard]] SceneCommand DrawScene(MenuPage& page, const SettingsMenuView& view, const GameScene& game)
{
    auto& scenes = g_state.draft.scenes;
    auto opened = OpenScenePage(g_state.draft, g_state.session.scenes, g_state.scene, g_state.sdrProfile);
    auto drawn = opened.draft;
    const auto other = OtherOutputOf(g_state.draft, g_state.scene, g_state.sdrProfile);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, drawn, opened.session);
    frame.other = &other;
    CompareRows({opened.draft, opened.above, SceneName(scenes, SelectionAbove(scenes, g_state.scene)), true});
    const auto command = DrawSwitchedPage(page, game);
    frame = {};
    KeepScenePage(scenes, opened, drawn);
    return command;
}

void DrawColorPage(MenuPage& page, const SettingsMenuView& view)
{
    const GameScene unknown{};
    const auto& game = view.gameScene ? *view.gameScene : unknown;
    const auto command = EditsScene(page) ? DrawScene(page, view, game) : DrawEverywhere(page, view, game);
    if (!g_state.interfaceDraft.nightAndInterior) EditScene({});
    if (command.action == SceneAction::none) return;
    EditScene(RunSceneCommand(g_state.draft.scenes, g_state.scene, command, game));
    // A place taken out moves those after it, which the picture may be showing.
    g_state.commitRequested = true;
}

void DrawPage(MenuPage& page)
{
    SettingsMenuView view;
    if (!PrepareView(view)) return EndDrag();
    if (page.scenes) return DrawColorPage(page, view);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, ShownProfile(g_state.draft), ShownProfile(g_state.session));
    DrawFramedPage(page);
    frame = {};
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
    if (!g_state.menuActive) g_state.filter = {};
    // No slider drag outlasts its page.
    EndDrag();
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

[[nodiscard]] bool RegisterPages() noexcept
{
    auto& client = Client();
    const auto addCategory = [&client](const auto& category) {
        return client.AddCategory(category);
    };
    const auto addPage = [&client](MenuPage& page) {
        const auto handle = client.AddPage(page.descriptor, [&page] { DrawPage(page); });
        if (!handle) return false;
        page.handle = *handle;
        if (page.scenes) g_state.colorPages.push_back(*handle);
        return true;
    };
    return std::ranges::all_of(kCategories, addCategory) && std::ranges::all_of(g_pages, addPage);
}

// Developer pages: renderer status, temporary diagnostics and the exposure overlay.
[[nodiscard]] bool RegisterDeveloperPages() noexcept
{
    auto& client = Client();
    if (!client.AddCategory({"diagnostics", "Diagnostics", 900, "pulse"})) return false;
    if (!client.AddPage({"renderer", "Renderer", "diagnostics",
            "Renderer state and temporary developer tools.", 0, DMUI_PAGE_KIND_SETTINGS, "cpu"},
            [] {
                static MenuPage page{.descriptor = {}, .build = &BuildRendererPage, .searched = false};
                DrawPage(page);
            })) return false;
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
    EndDrag();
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
const SceneSettings& ReadSceneSettings() noexcept
{
    static const SceneSettings none;
    return g_state.interfaceDraft.nightAndInterior ? g_state.draft.scenes : none;
}
const HdrInterfaceSettings& ReadInterfaceSettingsDraft() noexcept { return g_state.interfaceDraft; }
bool SettingsCommitRequested() noexcept { return g_state.commitRequested; }
bool ConsumeSettingsCommitRequest() noexcept { return std::exchange(g_state.commitRequested, false); }

}  // namespace fo4hdr
