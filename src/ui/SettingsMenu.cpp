// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include "DeclaredSettings.hpp"
#include "PageDrawing.hpp"
#include "SceneSwitch.hpp"
#include "SettingsList.hpp"
#include "SettingsPages.hpp"
#include "SettingsStatus.hpp"
#include "FO4Isotope/config/SettingsPersistence.hpp"

#include <DearModdingUI/Client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

struct MenuPage;

// The renderer reads and commits the draft on the thread that presents; DMUI
// draws pages and runs frame observers on that thread too.
struct SettingsMenuState
{
    // Both profiles as edited; the menu shows the one the renderer draws.
    HdrSettingsProfiles draft{};
    bool sdrProfile{};
    HdrInterfaceSettings interfaceDraft{};
    // Each page's Revert restores the values from when the visit began.
    HdrSettingsProfiles session{};
    HdrInterfaceSettings sessionInterfaceSettings{};
    // The scene the color pages edit. A page built for another one is built again.
    SceneSelection scene{};
    std::uint32_t sceneTurn{};
    bool commitRequested{};
    bool developerMode{};
    // The menu shows one of these pages.
    bool menuActive{};
    // From opening the menu on one of them, or the window over the game, until neither is open. A look at another mod's
    // page does not end it, nor does going from one to the other. Revert's values and the scene last as long.
    bool visiting{};
    const char* opened{"the menu"};
    MenuPage* lastPage{};
    bool overlayDemanded{};
    // The settings that the menu knows, and whether their help is declared for the window over the game.
    SettingsList declared;
    bool declaredForWindow{};
    // They were read since the profile changed, so the menu's search is right before it opens.
    bool listed{};
    // What the host's status line and Health page last received.
    SettingsMenuHealth health{};
    SettingsAutosave autosave;
};

SettingsMenuState g_state;
SettingsMenuRenderer g_renderer{};
dmui::Page g_exposureOverlay;
// The host says it once on its own thread, and the game's thread asks for it.
std::atomic<DMUI_UnavailableReason> g_unavailable{DMUI_UNAVAILABLE_NONE};

// One of the menu's pages. It is built for the profile the renderer draws and, with the bar over it, for a scene,
// whose Resets return to what that scene follows.
struct MenuPage
{
    dmui::PageInfo info;
    void (*build)(SettingsPageBuilder&);
    // The page has scenes: their checkbox in the header and, while it is on, the bar with them.
    bool scenes{};
    dmui::Page handle{};
    SettingsPage built{};
    std::optional<std::pair<bool, std::uint32_t>> builtFor{};
    // PageView's two.
    std::uint32_t builds{};
    std::uint32_t turn{};
    // Night greys some of its rows.
    bool holdsRows{};
};

// Five sidebar categories, and Diagnostics in developer mode; within each, pages sort by key.
const std::array kCategories{
    dmui::CategoryInfo{"display", "Display", "monitor", 0},
    dmui::CategoryInfo{"tone-mapping", "Tone Mapping", "vector-two", 50},
    dmui::CategoryInfo{"color-management", "Color Management", "palette", 100},
    dmui::CategoryInfo{"world", "World", "globe-hemisphere-west", 150},
    dmui::CategoryInfo{"game-grading", "Game Grading", "frame-corners", 200}};
std::array g_pages{
    MenuPage{{.id = "output", .name = "Output", .category = "display",
                  .summary = "HDR output, peak brightness, and the brightness of menus, the HUD, videos and the "
                             "Pip-Boy.",
                  .icon = "sun", .sortKey = 0},
        &BuildOutputPage},
    MenuPage{{.id = "precision", .name = "Precision", .category = "display",
                  .summary = "Bit depth of the image and dithering to hide its steps.",
                  .icon = "gauge", .sortKey = 50},
        &BuildPrecisionPage},
    MenuPage{{.id = "compatibility", .name = "Compatibility", .category = "display",
                  .summary = "Upscaling and Frame Generation from Community Shaders beside Isotope.",
                  .icon = "plugs-connected", .sortKey = 100},
        &BuildCompatibilityPage},
    MenuPage{{.id = "global-tone-mapping", .name = "Global Tone Mapping",
                  .category = "tone-mapping", .summary = "Tone mapper and its settings.",
                  .icon = "chart-line", .sortKey = 0},
        &BuildGlobalToneMappingPage},
    MenuPage{{.id = "color-processing", .name = "Color Processing",
                  .category = "tone-mapping", .summary = "Color handling around the tone mapper.",
                  .icon = "drop-half", .sortKey = 50},
        &BuildColorProcessingPage},
    MenuPage{{.id = "local-tone-mapping", .name = "Local Tone Mapping",
                  .category = "tone-mapping",
                  .summary = "Dynamic range compression per area of the scene.",
                  .icon = "circle-half-tilt", .sortKey = 100},
        &BuildLocalToneMappingPage},
    MenuPage{{.id = "luminance", .name = "Luminance", .category = "color-management",
                  .summary = "Brightness (Exposure), contrast, highlights, shadows and blacks.",
                  .icon = "circle-half", .sortKey = 100},
        &BuildLuminancePage, true},
    MenuPage{{.id = "tone-curve", .name = "Tone Curve", .category = "color-management",
                  .summary = "One curve for the brightness of every tone, and curves for red, green and blue.",
                  .icon = "chart-line-up", .sortKey = 150},
        &BuildToneCurvePage, true},
    MenuPage{{.id = "colors", .name = "Colors", .category = "color-management",
                  .summary = "White balance (warmer or cooler), saturation, density and color balance.",
                  .icon = "palette", .sortKey = 200},
        &BuildColorsPage, true},
    MenuPage{{.id = "per-hue", .name = "Per Hue", .category = "color-management",
                  .summary = "Hue, saturation and brightness per color.",
                  .icon = "swatches", .sortKey = 300},
        &BuildPerHuePage, true},
    MenuPage{{.id = "split-tone", .name = "Split Tone", .category = "color-management",
                  .summary = "Tints and brightness of the shadows, midtones and highlights.",
                  .icon = "circle-half-tilt", .sortKey = 350},
        &BuildSplitTonePage, true},
    MenuPage{{.id = "effects", .name = "Effects", .category = "color-management",
                  .summary = "Auto exposure, bloom, soft glow, distance blur, film grain and halation.",
                  .icon = "sparkle", .sortKey = 400},
        &BuildEffectsPage, true},
    MenuPage{{.id = "lighting", .name = "Lighting", .category = "world",
                  .summary = "Lamps, neon, light contrast, highlights, rim light and fill light.",
                  .icon = "lamp", .sortKey = 0},
        &BuildLightingPage, true},
    MenuPage{{.id = "fog", .name = "Fog", .category = "world",
                  .summary = "Amount and color of the fog, ground fog, mist and god rays.",
                  .icon = "cloud-fog", .sortKey = 50},
        &BuildFogPage, true},
    MenuPage{{.id = "sky", .name = "Sky & Water", .category = "world",
                  .summary = "Brightness and color of the sky and the water.",
                  .icon = "cloud", .sortKey = 100},
        &BuildSkyPage, true},
    MenuPage{{.id = "grade", .name = "Grade", .category = "game-grading",
                  .summary = "Strength of the game's color grading (LUTs) and the Fallback Grade.",
                  .icon = "film-reel", .sortKey = 0},
        &BuildGradePage},
    MenuPage{{.id = "weather-response", .name = "Weather Response",
                  .category = "game-grading", .summary = "Color grading response per weather.",
                  .icon = "cloud-sun", .sortKey = 100},
        &BuildWeatherResponsePage}};
MenuPage g_rendererPage{{.id = "renderer", .name = "Renderer", .category = "diagnostics",
                            .summary = "Renderer state and temporary developer tools.", .icon = "cpu"},
    &BuildRendererPage};

[[nodiscard]] MenuPage& PageNamed(std::string_view id) noexcept
{
    const auto found = std::ranges::find(g_pages, id, [](const MenuPage& page) { return std::string_view{page.info.id.c_str()}; });
    return found == g_pages.end() ? g_pages.front() : *found;
}

// A small window in which a page stays open while the game goes on, since version 0.3.1 of the menu.
struct GameWindow
{
    dmui::Page overlay;
    dmui::Action action;
    MenuPage* page{};
    bool open{};
    // The menu is opening on its page.
    bool returning{};
    bool offered{true};
};
GameWindow g_window;

// Callbacks cannot be unregistered, so the client lives for the process.
dmui::Client& Client() noexcept
{
    static dmui::Client client{{.id = "fo4isotope", .name = "Isotope", .version = {1, 5}, .icon = "atom",
        .onUnavailable = [](DMUI_UnavailableReason reason) { g_unavailable = reason; }}};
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
    EndWheelDrag();
    EndToneCurveDrag();
}

void EditScene(const SceneSelection& scene) noexcept
{
    if (scene == g_state.scene) return;
    g_state.scene = scene;
    ++g_state.sceneTurn;
}

void BeginVisit(const char* opened)
{
    if (std::exchange(g_state.visiting, true)) return;
    g_state.opened = opened;
    g_state.session = g_state.draft;
    g_state.sessionInterfaceSettings = g_state.interfaceDraft;
}

// The menu draws its page once more after it is closed, and until then the page is active.
[[nodiscard]] bool MenuShown() noexcept { return g_state.menuActive || Client().State().menuVisible != 0U; }

void EndVisitOnceClosed()
{
    if (g_window.open || MenuShown()) return;
    g_state.visiting = false;
    EditScene({});
}

void EnterPage(MenuPage& page)
{
    ++page.turn;
    if (!page.scenes) EditScene({});
    if (&page != &g_rendererPage) g_state.lastPage = &page;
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

[[nodiscard]] SettingsMenuView ReadView()
{
    SettingsMenuView view;
    if (g_renderer.refreshView != nullptr) g_renderer.refreshView(view);
    ApplyHdrRequest(view, g_state.interfaceDraft.hdrEnabled);
    return view;
}

[[nodiscard]] SettingsFrame FrameFor(const SettingsMenuView& view, HdrSettings& draft, HdrSettings& session)
{
    return {.draft = &draft, .session = &session, .opened = g_state.opened, .interfaceDraft = &g_state.interfaceDraft,
        .sessionInterface = g_state.sessionInterfaceSettings, .view = &view, .renderer = &g_renderer,
        .commitRequested = &g_state.commitRequested, .problems = PageProblems(view),
        .copyText = [](const char* text) { ui::SetClipboardText(text); }};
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

void BuildPage(MenuPage& page)
{
    const std::pair key{g_state.sdrProfile, page.scenes ? g_state.sceneTurn : 0U};
    if (page.builtFor == key) return;
    const auto above = ResetValues(page);
    page.built = {};
    SettingsPageBuilder builder{page.built, above, g_state.sdrProfile};
    page.build(builder);
    if (page.scenes)
    {
        AddSceneNotes(page.built);
        page.holdsRows = g_state.scene.level == SceneLevel::night && HoldRowsAtNight(page.built);
    }
    page.builtFor = key;
    ++page.builds;
    ++page.turn;
}

void PreparePage(MenuPage& page)
{
    BuildPage(page);
    if (page.built.prepare) page.built.prepare(page.built);
}

void RevealSetting(const SettingLink& link)
{
    (void)Client().RevealField(PageNamed(link.page).handle, ListedId(link.page, link.row));
}

struct PageAction
{
    std::string label;
    const char* icon;
    std::string tooltip;
    bool enabled;
    std::function<void()> run;
};

// Takes a color page's settings over from the other output.
[[nodiscard]] PageAction CopyAction(MenuPage& page, const OtherOutput& other)
{
    const auto copy = CopyFromOtherOutput(page.built, *CurrentSettingsFrame().draft, other);
    return {std::string{"Copy from "} + other.name, "copy", copy.text, copy.offered, [settings = copy.settings, &page] {
        *CurrentSettingsFrame().draft = settings;
        ++page.builds;
        ++page.turn;
        RequestSettingsCommit();
    }};
}

[[nodiscard]] PageAction RevertAction(const MenuPage& page)
{
    const auto* const opened = CurrentSettingsFrame().opened;
    const bool enabled = RevertEnabled(page.built);
    return {"Revert", "arrow-u-up-left",
        enabled ? std::format("Restores this page's values from when {} opened.", opened) :
                  std::format("Nothing on this page has changed since {} opened.", opened),
        enabled, [&page] { Revert(page.built); }};
}

[[nodiscard]] bool DrawPageAction(const PageAction& action)
{
    return ui::Button({.label = action.label, .icon = action.icon, .tooltip = WithLineBreaks(action.tooltip),
        .enabled = action.enabled});
}

// What acts on the whole page, from left to right. Each stays in its place and is greyed while it would change nothing.
[[nodiscard]] std::vector<PageAction> PageActions(MenuPage& page)
{
    std::vector<PageAction> actions;
    if (const auto* const other = CurrentSettingsFrame().other) actions.push_back(CopyAction(page, *other));
    actions.push_back({"Reset all", "arrow-counter-clockwise", ResetAllTooltip(page.built), ResetAllEnabled(page.built),
        [&page] { ResetAll(page.built); }});
    actions.push_back(RevertAction(page));
    return actions;
}

// Under the menu's own search: the checkbox for scenes, and at the right the actions.
void DrawPageHeader(MenuPage& page)
{
    const auto actions = PageActions(page);
    std::vector<DMUI_LayoutCell> cells(actions.size() + 1U, ui::Fit());
    cells.front() = ui::Fill();
    const PageAction* pressed = nullptr;
    if (ui::Layout line{"page-actions", cells})
    {
        line.Next();
        if (page.scenes) DrawSceneCheckbox();
        line.Next();
        if (page.scenes) DrawSceneCheckboxHelp();
        for (const auto& action : actions)
        {
            if (DrawPageAction(action)) pressed = &action;
            if (&action != &actions.back()) line.Next();
        }
    }
    if (pressed != nullptr) pressed->run();
}

void DrawWindowPages()
{
    std::vector<ui::ChoiceOption<MenuPage*>> pages;
    for (auto& page : g_pages) pages.push_back({.value = &page, .label = page.info.name});
    auto* chosen = g_window.page;
    if (!ui::Choice("page", chosen, pages)) return;
    EndDrag();
    g_window.page = chosen;
    EnterPage(*chosen);
}

void DrawWindowHeader(const MenuPage& page)
{
    const auto revert = RevertAction(page);
    bool reverts = false;
    if (ui::Layout line{"window-actions", {ui::Fill(), ui::Fit(), ui::Fit()}})
    {
        line.Next();
        DrawWindowPages();
        line.Next();
        reverts = DrawPageAction(revert);
        line.Next();
        // The menu opens in the next frame and takes the window's place.
        if (ui::Button({.label = "Back to the menu", .icon = "arrow-left"})) (void)Client().SelectPage(page.handle);
    }
    if (reverts) revert.run();
    ui::Text("Escape closes this window. The game goes on, but you cannot move.", {.tone = ui::Tone::kMuted, .wrap = true});
}

void DrawContent(const MenuPage& page, bool window)
{
    const PageView view{.id = page.info.id.c_str(), .declared = g_state.declared,
        .scene = EditsScene(page) ? SceneName(g_state.draft.scenes, g_state.scene) : std::string{}, .build = page.builds,
        .turn = page.turn, .window = window, .reveal = &RevealSetting};
    DrawPageMessages(page.built, view);
    DrawPageSections(page.built, view);
}

using DrawBar = std::function<void()>;

// The page, and between its header and its sections the bar with the scenes, if it has one now.
void DrawInMenu(MenuPage& page, const DrawBar& bar)
{
    PreparePage(page);
    if (page.built.hasActions) DrawPageHeader(page);
    if (bar) bar();
    DrawContent(page, false);
}

// How far the window reaches below the screen, in lines of text: with a large UI scale it is the taller of the two.
[[nodiscard]] float LinesBelowScreen()
{
    const auto window = Client().OverlayInfo(g_window.overlay);
    const float screen = ui::Pointer().viewport.y;
    return screen > 0.0F ? std::max(window.position.y + window.size.y - screen, 0.0F) / ui::Metrics().unit : 0.0F;
}

// The same in the window, where the settings scroll under a header that stays, down to the edge of the screen. Each page
// has a panel of its own, which keeps its place and its folds.
void DrawInWindow(MenuPage& page, const DrawBar& bar)
{
    PreparePage(page);
    std::vector cells{ui::Fit(), ui::Fill()};
    if (const float below = LinesBelowScreen(); below > 0.0F) cells.push_back(ui::Units(below));
    ui::Layout parts{"parts", ui::Direction::kVertical, cells};
    if (!parts) return;
    parts.Next();
    DrawWindowHeader(page);
    if (bar) bar();
    parts.Next();
    if (const ui::Panel content{page.info.id, {.noBackground = true, .scrollable = true}}) DrawContent(page, true);
}

void DrawFramed(MenuPage& page, bool window, const DrawBar& bar = {})
{
    if (window) DrawInWindow(page, bar);
    else DrawInMenu(page, bar);
}

// How many settings the scene changes on each color page, the current one first.
[[nodiscard]] std::vector<PageCount> ChangedSettingCounts(const MenuPage& current)
{
    std::vector<PageCount> counts{{current.info.name.c_str(), ChangedSettingCount(current.built)}};
    for (auto& page : g_pages)
    {
        if (!page.scenes || &page == &current) continue;
        BuildPage(page);
        counts.push_back({page.info.name.c_str(), ChangedSettingCount(page.built)});
    }
    return counts;
}

[[nodiscard]] SceneCommand DrawSceneBar(const MenuPage& page, const GameScene& game)
{
    const auto changed = ChangedSettingCounts(page);
    const auto& view = *CurrentSettingsFrame().view;
    return DrawSceneSwitch({.scenes = g_state.draft.scenes, .selection = g_state.scene, .game = game,
        .status = view.gameSceneStatus, .changed = changed, .holdsRows = page.holdsRows, .sdr = g_state.sdrProfile,
        .idle = view.settingsIdle});
}

// Draws the page and returns what the bar over it asks for, to be done once no row is in use.
[[nodiscard]] SceneCommand DrawWithScenes(MenuPage& page, bool window, const GameScene& game)
{
    SceneCommand command{};
    // The header's checkbox can change this before the bar is drawn, while the rows still go by the old state.
    const bool scenesOn = g_state.interfaceDraft.nightAndInterior;
    DrawFramed(page, window, scenesOn ? DrawBar{[&] { command = DrawSceneBar(page, game); }} : DrawBar{});
    return command;
}

// Everywhere edits the everyday settings. Its rows say where the scene the player is in uses others.
[[nodiscard]] SceneCommand DrawEverywhere(MenuPage& page, bool window, const SettingsMenuView& view, const GameScene& game)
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
    const auto command = DrawWithScenes(page, window, game);
    frame = {};
    return command;
}

[[nodiscard]] SceneCommand DrawScene(MenuPage& page, bool window, const SettingsMenuView& view, const GameScene& game)
{
    auto& scenes = g_state.draft.scenes;
    auto opened = OpenScenePage(g_state.draft, g_state.session.scenes, g_state.scene, g_state.sdrProfile);
    auto drawn = opened.draft;
    const auto other = OtherOutputOf(g_state.draft, g_state.scene, g_state.sdrProfile);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, drawn, opened.session);
    frame.other = &other;
    CompareRows({opened.draft, opened.above, SceneName(scenes, SelectionAbove(scenes, g_state.scene)), true});
    const auto command = DrawWithScenes(page, window, game);
    frame = {};
    KeepScenePage(scenes, opened, drawn);
    return command;
}

void DrawColorPage(MenuPage& page, bool window, const SettingsMenuView& view)
{
    const GameScene unknown{};
    const auto& game = view.gameScene ? *view.gameScene : unknown;
    const auto command =
        EditsScene(page) ? DrawScene(page, window, view, game) : DrawEverywhere(page, window, view, game);
    if (!g_state.interfaceDraft.nightAndInterior) EditScene({});
    if (command.action == SceneAction::none) return;
    EditScene(RunSceneCommand(g_state.draft.scenes, g_state.scene, command, game));
    // A place taken out moves those after it, which the picture may be showing.
    g_state.commitRequested = true;
}

void DrawPage(MenuPage& page, bool window = false)
{
    const auto view = ReadView();
    if (const auto unavailable = UnavailableMessage(view); unavailable.text != nullptr)
    {
        EndDrag();
        return DrawUnavailable(unavailable);
    }
    if (page.scenes) return DrawColorPage(page, window, view);
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, ShownProfile(g_state.draft), ShownProfile(g_state.session));
    DrawFramed(page, window);
    frame = {};
}

void ObservePageActivity(const dmui::PageActivity& activity)
{
    // No slider drag outlasts its page.
    EndDrag();
    if (activity.kind == dmui::PageActivityKind::kActivated) BeginVisit("the menu");
    g_state.menuActive = activity.kind != dmui::PageActivityKind::kDeactivated;
    if (activity.active == g_rendererPage.handle && activity.active) EnterPage(g_rendererPage);
    const auto page = std::ranges::find(g_pages, activity.active, &MenuPage::handle);
    if (page != g_pages.end()) EnterPage(*page);
}

void CloseWindow()
{
    EndDrag();
    (void)Client().SetFrameDemand(g_window.overlay, false);
    g_window.open = g_window.returning = false;
}

// Opens the window on the page that the menu shows, or showed last.
void OpenWindow()
{
    auto& client = Client();
    EndDrag();
    auto& page = g_state.lastPage != nullptr ? *g_state.lastPage : PageNamed("luminance");
    // Before the menu closes, so that the visit goes on.
    g_window.open = true;
    g_window.page = &page;
    if (!client.CloseMenu())
    {
        // It shows a page of another mod.
        CloseWindow();
        (void)client.SelectPage(page.handle);
        return;
    }
    BeginVisit("the small window");
    EnterPage(page);
    if (!client.SetFrameDemand(g_window.overlay, true) || !client.SetOverlayFocus(g_window.overlay, true)) CloseWindow();
}

void ToggleWindow(const dmui::ActionEvent& event)
{
    if (!event.pressed) return;
    if (g_window.open) (void)Client().SetOverlayFocus(g_window.overlay, false);
    else OpenWindow();
}

// The window ends with its focus, which Escape, its key or a loaded save takes away. It is not drawn while it is folded,
// so this looks in every frame. When the menu opened instead, it goes on with the window's page.
void WatchWindow()
{
    if (!g_window.open) return;
    auto& client = Client();
    const auto info = client.OverlayInfo(g_window.overlay);
    if (info.focused != 0U) return;
    if (info.focusEndReason != DMUI_OVERLAY_FOCUS_END_SHELL_OPENED) return CloseWindow();
    if (!std::exchange(g_window.returning, true))
    {
        EndDrag();
        (void)client.SetFrameDemand(g_window.overlay, false);
        (void)client.SelectPage(g_window.page->handle);
        return;
    }
    // Until the menu shows the page, the window keeps the visit.
    if (g_state.menuActive || client.State().menuVisible == 0U) CloseWindow();
}

void DrawWindow()
{
    if (g_window.open && !g_window.returning) DrawPage(*g_window.page, true);
}

// Keeps the developer overlay on screen only while the exposure lock is held.
void UpdateExposureOverlay(const SettingsMenuView& view)
{
    const auto wanted = view.exposureRequested || view.exposureActive;
    if (!g_exposureOverlay || wanted == g_state.overlayDemanded) return;
    if (Client().SetFrameDemand(g_exposureOverlay, wanted)) g_state.overlayDemanded = wanted;
}

[[nodiscard]] dmui::Severity HostSeverity(HealthSeverity severity) noexcept
{
    constexpr std::array severities{dmui::Severity::kInfo, dmui::Severity::kSuccess, dmui::Severity::kWarning,
        dmui::Severity::kError};
    return severities[std::min<std::size_t>(static_cast<std::size_t>(severity), severities.size() - 1U)];
}

// The host's status line and Health page hear about each change once.
void UpdateHostStatus(const SettingsMenuView& view)
{
    // A loading screen draws on another thread, whose first frame knows nothing about the picture yet.
    if (view.presenting && !view.drawOnPresentThread) return;
    const auto health = DescribeSettingsMenuHealth(view, SaveProblemText());
    if (health == g_state.health) return;
    auto& client = Client();
    const auto severity = HostSeverity(health.severity);
    (void)client.SetStatus(severity, health.status);
    if (health.summary != nullptr)
        (void)client.ReportDiagnostic({.summary = health.summary, .detail = health.detail, .severity = severity});
    g_state.health = health;
}

// Reads the page's settings as it shows them, on a color page those of the chosen scene.
[[nodiscard]] bool ReadPage(MenuPage& page, const SettingsMenuView& view, std::optional<ScenePage>& scene)
{
    auto& frame = CurrentSettingsFrame();
    frame = FrameFor(view, ShownProfile(g_state.draft), ShownProfile(g_state.session));
    if (EditsScene(page))
    {
        if (!scene) scene = OpenScenePage(g_state.draft, g_state.session.scenes, g_state.scene, g_state.sdrProfile);
        frame.draft = &scene->draft;
        frame.session = &scene->session;
    }
    PreparePage(page);
    const bool changed = g_state.declared.Read({page.info.id.c_str(), &page.built, page.builds});
    frame = {};
    return changed;
}

[[nodiscard]] bool ReadPages(const SettingsMenuView& view)
{
    std::optional<ScenePage> scene;
    bool changed = false;
    for (auto& page : g_pages) changed = ReadPage(page, view, scene) || changed;
    if (g_state.developerMode) changed = ReadPage(g_rendererPage, view, scene) || changed;
    return changed;
}

// Tells the menu which settings there are now, as the output and most choices change them. Its search then finds each of
// them, also on a page that was never opened. While Isotope cannot run there are none: a search would otherwise hide the
// reason, which is all that the pages show.
void DeclarePages(const SettingsMenuView& view)
{
    // No row may come or go under a slider in use.
    if (SliderHeld()) return;
    const bool available = UnavailableMessage(view).text == nullptr;
    const bool changed = available ? ReadPages(view) : g_state.declared.Clear();
    g_state.listed = available;
    if (std::exchange(g_window.offered, available) != available)
        (void)Client().SetActionEnabled(g_window.action, available);
    if (!changed && g_state.declaredForWindow == g_window.open) return;
    g_state.declaredForWindow = g_window.open;
    if (!DeclareSettings(g_state.declared, g_window.open)) (void)g_state.declared.Clear();
}

// Runs before the host draws: saves once the renderer applied the draft, at once
// after the menu closes and 500 ms after the last edit while it is open.
void ObserveFrame()
{
    const auto view = ReadView();
    WatchWindow();
    EndVisitOnceClosed();
    const auto applied =
        g_renderer.draftApplied == nullptr || g_renderer.draftApplied(ShownProfile(g_state.draft));
    g_state.autosave.Update(g_state.draft, g_state.interfaceDraft, {GetTickCount64(), applied, g_state.visiting});
    UpdateHostStatus(view);
    const bool shown = g_window.open || Client().State().menuVisible != 0U;
    if (shown || !g_state.listed) DeclarePages(view);
    if (g_state.developerMode) UpdateExposureOverlay(view);
}

[[nodiscard]] bool RegisterPages()
{
    auto& client = Client();
    const auto addCategory = [&client](const auto& category) { return static_cast<bool>(client.AddCategory(category)); };
    const auto addPage = [&client](MenuPage& page) {
        page.handle = client.AddPage(page.info, [&page] { DrawPage(page); });
        return static_cast<bool>(page.handle);
    };
    return std::ranges::all_of(kCategories, addCategory) && std::ranges::all_of(g_pages, addPage);
}

// The window over the game, with a button in the menu's title bar that a player can give a key. The button shows its
// name, because no icon of the menu is called "none" or fits one of its words.
[[nodiscard]] bool RegisterWindow()
{
    auto& client = Client();
    if (client.AbiMinor() < 1U) return true;
    g_window.overlay = client.AddOverlay({.id = "adjust-while-playing", .name = "Isotope", .icon = "atom"}, DrawWindow,
        {.anchor = dmui::Anchor::kTopRight, .offset = {1.5F, 1.5F}, .size = {33.0F, 32.0F}, .minimumSize = {22.0F, 12.0F},
            .allowArrangement = true, .keepGameRunning = true});
    g_window.action = client.AddAction({.id = "fo4isotope.adjust_while_playing", .name = "Adjust while playing",
        .icon = "none",
        .tooltip = "Keeps this page open in a small window over the running game. Needs mouse and keyboard.",
        .titleBar = true, .chord = dmui::kUnbound}, ToggleWindow);
    return g_window.overlay && g_window.action;
}

// Leads a search for "night" or "interior" to the pages that have scenes.
[[nodiscard]] bool RegisterSceneAction()
{
    return static_cast<bool>(Client().AddAction({.id = "fo4isotope.night_and_interior", .name = "Night & Interior",
        .icon = "moon", .tooltip = "Opens Luminance, where Night, Interior and places can have settings of their own."},
        [](const dmui::ActionEvent& event) {
            if (event.pressed) (void)Client().SelectPage(PageNamed("luminance").handle);
        }));
}

// Developer pages: renderer status, temporary diagnostics and the exposure overlay.
[[nodiscard]] bool RegisterDeveloperPages()
{
    auto& client = Client();
    if (!client.AddCategory({"diagnostics", "Diagnostics", "pulse", 900})) return false;
    g_rendererPage.handle = client.AddPage(g_rendererPage.info, [] { DrawPage(g_rendererPage); });
    g_exposureOverlay = client.AddOverlay({.id = "exposure-overlay", .name = "Exposure Lock", .icon = "lock"},
        [] { ui::Text(ExposureOverlayText(ReadView())); },
        {.offset = {0.6F, 0.6F}, .opacity = 0.85F, .allowArrangement = true});
    return g_rendererPage.handle && g_exposureOverlay;
}

[[nodiscard]] bool RegisterEverything()
{
    auto& client = Client();
    return RegisterPages() && RegisterWindow() && RegisterSceneAction() &&
        (!g_state.developerMode || RegisterDeveloperPages()) && client.AddPageActivityObserver(ObservePageActivity) &&
        client.AddFrameObserver(ObserveFrame);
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
    g_state.listed = false;
}

void ConnectSettingsMenuRenderer(const SettingsMenuRenderer& renderer) noexcept
{
    g_renderer = renderer;
}

SettingsMenuRegistration RegisterSettingsMenu() noexcept
{
    const auto result = ConnectMenu(Client());
    if (result == DMUI_RESULT_HOST_NOT_INITIALIZED) return SettingsMenuRegistration::hostAbsent;
    if (result == DMUI_RESULT_UNSUPPORTED_ABI) return SettingsMenuRegistration::hostRejected;
    return result && RegisterEverything() ? SettingsMenuRegistration::registered :
                                            SettingsMenuRegistration::registrationFailed;
}

const char* SettingsMenuHostUnavailableReason() noexcept
{
    switch (g_unavailable.load())
    {
    case DMUI_UNAVAILABLE_HOST_DISABLED: return "host-disabled";
    case DMUI_UNAVAILABLE_BACKEND_FAILED: return "backend-failed";
    default: return nullptr;
    }
}

dmui::Client& MenuClient() noexcept { return Client(); }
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
