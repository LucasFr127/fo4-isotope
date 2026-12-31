// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include "passes/PresentationPass.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace fo4hdr::tests::gpu {
namespace {

constexpr std::string_view kScenes =
    "[Night]\nExposureEV=-2\n[Interior]\nExposureEV=-1\n[SdrNight]\nExposureEV=0.5\n[SdrInterior]\nExposureEV=1\n"
    "[Place1]\nRecord=Fallout4.esm|21A0F5\nShadows=50\n";

// A production HDR session with settings for night, interiors and a place.
struct SceneFixture : SharedPresentationContextFixture
{
    explicit SceneFixture(Device& source, const PluginConfiguration& start = ParsePluginConfiguration(kScenes).value) :
        SharedPresentationContextFixture(source)
    {
        InitializeLiveSettings(start);
        FO4HDR_WARP_CHECK(BuildReplacementShaders(device.device.Get()));
    }
    ~SceneFixture()
    {
        PublishGameScene({});
        InitializeLiveSettings(PluginConfiguration{});
    }

    void EndPresent() { CommitLiveSettingsAtEndPresent(device.device.Get(), device.context.Get()); }

    // Whether one Present takes the scene's settings into the constants and the next one none, while the menu
    // keeps the everyday ones, as saving waits for.
    [[nodiscard]] bool Settles(double exposureEv)
    {
        EndPresent();
        const auto generation = g_settingsGeneration;
        EndPresent();
        const auto& constants = g_replacements.configurationKey;
        const auto& draft = ReadSettingsDraft();
        const std::array holds{g_settingsGeneration == generation, !g_liveSettingsError,
            g_activeSettings.exposureEv == exposureEv,
            constants.sceneExposureMultiplier == static_cast<float>(std::exp2(exposureEv)),
            draft.exposureEv == 0.0, PresentationSettingsMenuRenderer().draftApplied(draft)};
        return !std::ranges::contains(holds, false);
    }
};

// The settings of a whole night, which decide by day too what is kept ready for it, are there from the start and
// follow each commit and the switch between HDR and SDR.
void VerifyNightRemembered(Device& device)
{
    SceneFixture fixture(device);
    const auto remembers = [](double exposureEv) { return g_outdoorSettings[1].exposureEv == exposureEv; };
    FO4HDR_WARP_CHECK(remembers(-2.0));
    g_outdoorSettings = {};
    PublishGameScene({.night = 0.5});
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(remembers(-2.0));
    SetSdrModeActive(true);
    FO4HDR_WARP_CHECK(remembers(0.5));
    SetSdrModeActive(false);
    FO4HDR_WARP_CHECK(remembers(-2.0));
}

// A game started with scenes off shows the everyday settings in HDR and SDR, at night and in a place, and keeps nothing
// ready for the night. With the menu's switch on, each scene shows, and with it off again none.
void VerifyScenesTurnedOff(Device& device)
{
    auto configuration = ParsePluginConfiguration(std::string(kScenes).append("[General]\nNightAndInterior=0\n")).value;
    SceneFixture fixture(device, configuration);
    const GameScene night{.night = 1.0}, institute{.interior = true, .place = {"Fallout4.esm", 0x21A0F5}};
    // The picture's exposure and shadows there.
    const auto shows = [&](const GameScene& game, double exposureEv, double shadows) {
        PublishGameScene(game);
        return fixture.Settles(exposureEv) && g_activeSettings.shadows == shadows;
    };
    const auto turn = [&](bool on) {
        configuration.interfaceSettings.nightAndInterior = on;
        InitializeSettingsMenu({configuration, configuration.sdrSettings, configuration.scenes},
            configuration.interfaceSettings, false);
        CommitUiDraft(device.device.Get(), device.context.Get());
    };
    FO4HDR_WARP_CHECK(shows(night, 0.0, 0.0) && g_outdoorSettings[1].exposureEv == 0.0);
    FO4HDR_WARP_CHECK(shows(institute, 0.0, 0.0));
    SetSdrModeActive(true);
    FO4HDR_WARP_CHECK(g_activeSettings.exposureEv == 0.0 && g_outdoorSettings[1].exposureEv == 0.0);
    SetSdrModeActive(false);
    turn(true);
    FO4HDR_WARP_CHECK(shows(institute, -1.0, 50.0) && shows(night, -2.0, 0.0));
    turn(false);
    FO4HDR_WARP_CHECK(shows(night, 0.0, 0.0) && g_outdoorSettings[1].exposureEv == 0.0);
}

}  // namespace

// The game's hour and place reach the constants, and SDR takes its own values at the switch.
void VerifySceneCommits(Device& device)
{
    VerifyNightRemembered(device);
    VerifyScenesTurnedOff(device);
    const GameRecord institute{"Fallout4.esm", 0x21A0F5};
    SceneFixture fixture(device);
    FO4HDR_WARP_CHECK(fixture.Settles(0.0));
    PublishGameScene({.night = 0.5});
    FO4HDR_WARP_CHECK(fixture.Settles(-1.0));
    PublishGameScene({.night = 1.0});
    FO4HDR_WARP_CHECK(fixture.Settles(-2.0));
    PublishGameScene({.interior = true});
    FO4HDR_WARP_CHECK(fixture.Settles(-1.0) && g_activeSettings.shadows == 0.0);
    PublishGameScene({.place = institute});
    FO4HDR_WARP_CHECK(fixture.Settles(-1.0) && g_activeSettings.shadows == 50.0);
    PublishGameScene({.interior = true, .place = institute});
    FO4HDR_WARP_CHECK(fixture.Settles(-1.0) && g_activeSettings.shadows == 50.0);
    // The menu warns while the game layer cannot tell.
    SettingsMenuView view;
    const auto warns = [&view](bool known) {
        SetGameSceneKnown(known);
        PresentationSettingsMenuRenderer().refreshView(view);
        return view.gameSceneStatus.text != nullptr;
    };
    FO4HDR_WARP_CHECK(!warns(true) && view.gameScene->interior && warns(false));
    // It also hears when no setting changes the picture: before play, and with Windows HDR turned off during it.
    const auto acts = [&view] {
        PresentationSettingsMenuRenderer().refreshView(view);
        return !view.settingsIdle;
    };
    fixture.PrepareScene();
    FO4HDR_WARP_CHECK(acts());
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(!acts());
    g_gameplayReadyApplied = true;
    fixture.display.capabilities.description.ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    FO4HDR_WARP_CHECK(!acts());
    fixture.display.capabilities.description.ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    FO4HDR_WARP_CHECK(acts());
    SetSdrModeActive(true);
    FO4HDR_WARP_CHECK(g_activeSettings.exposureEv == 1.0);
    SetSdrModeActive(false);
    FO4HDR_WARP_CHECK(g_activeSettings.exposureEv == -1.0);
}

}  // namespace fo4hdr::tests::gpu
