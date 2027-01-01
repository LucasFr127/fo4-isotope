// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/HdrActivationPolicy.hpp"
#include "FO4Isotope/output/NativeLutObservation.hpp"
#include "FO4Isotope/output/WeatherGradeResponse.hpp"
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <Windows.h>
#include <d3d11.h>
#include <array>
#include <cstdint>
#include <optional>

namespace fo4hdr {

enum class StatusSeverity : std::uint8_t
{
    info,
    warning,
    error
};

// A renderer status line; the menu shows it as Info, Warning or Error feedback.
struct StatusMessage
{
    const char* text{};
    StatusSeverity severity{};
};

struct WeatherLutResponseView
{
    std::array<LutSnapshot, 4> currentLuts{};
    std::uint32_t validatedSlots{};
    StatusMessage status{};
    std::array<ImageSpaceIdentity, 4> currentImageSpaces{};
    std::uint32_t imageSpaceValidSlots{};
    StatusMessage imageSpaceStatus{};
    std::array<std::uint32_t, 4> referencingContexts{};
    std::array<ResolvedLutGrade, 4> resolved{};
    std::uint32_t automaticSlots{};
    std::array<const char*, 4> fallbackReasons{};
    bool gradingBypassed{};
    // The draw used the response held from the last verified draw.
    bool held{};
};

struct SettingsDisplayView
{
    bool known{};
    std::array<wchar_t, 128> monitorDevicePath{};
    std::array<wchar_t, 64> friendlyName{};
    std::array<wchar_t, 32> deviceName{};
    float peakNits{}, fullFrameNits{}, sdrWhiteNits{};
    // What Auto Peak Brightness renders with, none while the display reports no usable peak.
    std::optional<double> usablePeakNits{};
};

struct SettingsPipboyObservation
{
    bool requested{};
    std::uint64_t generation{}, contextGeneration{};
    std::uint64_t producerDraws{}, consumerDraws{}, pendingConsumers{};
    std::uint64_t matchedConsumers{}, unmatchedConsumers{}, rejectedDraws{};
    std::uint64_t lastProducerFrame{}, lastConsumerFrame{}, lastMatchedFrame{}, lastProducerAge{};
};

struct SettingsPipboyViewObservation
{
    std::uint64_t frame{};
    D3D11_TEXTURE2D_DESC texture{};
    DXGI_FORMAT format{};
    UINT dimension{}, mip{}, mipCount{};
};

struct SettingsPipboyView
{
    SettingsPipboyObservation state;
    SettingsPipboyViewObservation producerInput, producerOutput, consumerInput;
    std::array<std::uint64_t, 6> rejections{};
    std::uint64_t producerResourceChanges{};
    const char* status{"Off"};
};

// Borrowed strings and snapshots remain valid for the synchronous draw call.
struct SettingsMenuView
{
    HdrSettings activeSettings;
    bool lutPending{}, liveSettingsError{}, developerMode{}, hdrActive{}, sdrMode{};
    // [General] HdrEnabled and HostedPresentation as this game session started.
    bool hdrEnabledAtStart{};
    bool hostedPresentationAtStart{};
    // HostedPresentation=1 found no plugin that can host, so this session runs without it.
    bool hostedPresentationIgnored{};
    // [Precision] HighPrecision as this game session started.
    bool highPrecisionAtStart{};
    // Hosted HDR is active: the host presents HDR10 from FO4Isotope's HDR scene.
    bool hostedHdr{};
    // Hosted HDR still follows the host's HDR setting this session, without a restart.
    bool hostedHdrAvailable{};
    // The host stopped showing HDR and the session could not follow, so its own
    // shaders draw.
    bool hostStateMismatch{};
    float hostPaperWhiteNits{};
    SdrModeReason sdrModeReason{};
    // SDR mode kept the menu after its replacement shaders failed to build.
    bool sdrControlsUnavailable{};
    // ENB is loaded, so SDR mode substitutes no shader and the controls have no effect.
    bool enbDetected{};
    // No setting changes the picture right now, as while the host's own tone mapping shows or once Windows HDR is
    // turned off during play.
    bool settingsIdle{};
    // F4SE Menu Framework keeps the game's device from reaching the renderer, so nothing presents.
    bool skippedByMenuFramework{};
    bool exposureRequested{}, exposureActive{}, exposureFailed{}, threadCompatible{};
    // FO4Isotope presents, and the menu callback runs on that thread, so its
    // edits reach the end-of-Present commit without crossing threads. Without
    // both, only these two fields, developerMode, enbDetected and
    // skippedByMenuFramework are filled.
    bool presenting{}, drawOnPresentThread{};
    ProductionToneMapperAlgorithm pendingAlgorithm{};
    AgxLook pendingAgxLook{};
    OpenDrtLook pendingOpenDrtLook{};
    double pendingPeakNits{};
    StatusMessage affineStatus{};
    // Local Tone Mapping: waiting, active, or why the frame's scene went without it.
    StatusMessage localToneMappingStatus{};
    // Why the settings that read the game's light do nothing; no text while they work or are off.
    StatusMessage sceneLightStatus{};
    // Why Steady Exposure has no effect although it is on; no text while it has one.
    StatusMessage steadyExposureStatus{};
    // Why Light Effects Brightness and Neon Brightness do nothing; no text while they work or are at their defaults.
    StatusMessage lightEffectsStatus{};
    // The same for Character Light.
    StatusMessage characterLightStatus{};
    // And for the Sky & Water page.
    StatusMessage skyStatus{};
    // The same for the Fog page's parts: the fog, the sun's glow in it, mist and god rays.
    std::array<StatusMessage, 4> fogStatus{};
    // Where the player is, on Present's thread, and why Isotope cannot tell; no text while it can.
    const GameScene* gameScene{};
    StatusMessage gameSceneStatus{};
    const char* armorEncodedStatus{"Off"};
    const char* rendererFailure{"none"};
    std::uint64_t resourceGeneration{}, frame{}, settingsGeneration{}, desiredSettingsGeneration{}, lutRequestGeneration{};
    SettingsDisplayView display;
    WeatherLutResponseView weatherLutResponse;
    SettingsPipboyView pipboy;
    // Behind the Tone Curve's graph; null until a frame that shows it has been measured.
    ID3D11ShaderResourceView* toneCurveHistogram{};
};

// Renderer entry points the menu calls on the render thread.
struct SettingsMenuRenderer
{
    void (*refreshView)(SettingsMenuView&) noexcept;
    // True once the renderer applied this draft, or when it commits nothing.
    bool (*draftApplied)(const HdrSettings&) noexcept;
    void (*requestExposure)(bool) noexcept;
    void (*requestPipboyObservation)(bool) noexcept;
    // In each frame that shows the Tone Curve's graph, for the curve on it.
    void (*requestToneCurveHistogram)(std::uint32_t curve) noexcept;
};

enum class SettingsMenuRegistration : std::uint8_t
{
    hostAbsent,
    // The installed DearModdingUI is older than 0.3.0.
    hostRejected,
    registrationFailed,
    registered
};

[[nodiscard]] const char* SettingsMenuRegistrationName(SettingsMenuRegistration result) noexcept;

void InitializeSettingsMenu(const HdrSettingsProfiles& settings,
    const HdrInterfaceSettings& interfaceSettings, bool developerMode) noexcept;
// The renderer selects the profile its device generation renders;
// the draft then edits that profile and Read/Commit act on it.
void SelectSettingsMenuProfile(bool sdr) noexcept;
// Graphics publishes its entry points once, before the host can draw.
void ConnectSettingsMenuRenderer(const SettingsMenuRenderer& renderer) noexcept;
// Registers the DearModdingUI client on the F4SE main thread at kPostPostLoad.
// Without the host the plugin runs headless from the INI.
[[nodiscard]] SettingsMenuRegistration RegisterSettingsMenu() noexcept;
// Why the host gave up after accepting the client, or null while it has not.
// Safe from any thread.
[[nodiscard]] const char* SettingsMenuHostUnavailableReason() noexcept;
// What the player reads in the game about a menu that does not open, or null. Some leave DearModdingUI out on purpose, so
// only the first start, which writes the settings file, says that it is missing.
[[nodiscard]] const char* MissingMenuText(
    SettingsMenuRegistration result, bool hostUnavailable, bool firstStart) noexcept;
[[nodiscard]] const HdrSettings& ReadSettingsDraft() noexcept;
// What scenes change in both profiles: nothing while NightAndInterior is off.
[[nodiscard]] const SceneSettings& ReadSceneSettings() noexcept;
// The menu's HdrEnabled, HostedPresentation, HighPrecision, Dithering and NightAndInterior;
// only the last two apply before the next start.
[[nodiscard]] const HdrInterfaceSettings& ReadInterfaceSettingsDraft() noexcept;
[[nodiscard]] bool SettingsCommitRequested() noexcept;
[[nodiscard]] bool ConsumeSettingsCommitRequest() noexcept;

} // namespace fo4hdr
