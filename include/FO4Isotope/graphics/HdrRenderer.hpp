// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"
#include "FO4Isotope/config/SkySettings.hpp"
#include "FO4Isotope/output/HdrActivationPolicy.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace fo4hdr {

enum class GraphicsObservationFailure : std::uint32_t
{
    none,
    imageUnavailable,
    importUnavailable,
    uncallableTarget,
    iatInstallFailed,
    selfReferentialNext,
    registryBusy,
    registryExhausted,
    protectionRestoreFailed,
    deviceShadowFailed,
    distinctInterfaceIdentity,
    abiException,
    descriptorUnavailable,
    hdrAttemptFailed,
    swapChainShadowFailed,
    contextShadowFailed,
    shaderCreationFailed,
    resourceCreationFailed,
    colorSpaceUnsupported,
    colorSpaceRejected,
    requiredHeartbeatMissing,
    temporalOutputUnavailable,
    referenceRenderFailed,
    colorDomainMismatch,
    deviceLost,
    sdrBindingFailed
};

// The first post-creation check that released an HDR candidate before the
// original-descriptor retry.
enum class HdrCandidateRejection : std::uint8_t
{
    none,
    creationFailed,
    descriptorChanged,
    outputUnavailable,
    colorSpaceRejected,
    shadersUnavailable
};

struct GraphicsObservationSnapshot
{
    bool requested{};
    bool initialized{};
    bool productionActive{};
    bool hdrChainActive{};
    bool hdrColorSpaceActive{};
    // The last frame went out in exclusive fullscreen.
    bool fullscreen{};
    bool heartbeatReady{};
    bool gameplayReady{};
    std::uint64_t gameResetEpoch{};
    bool presentationPaused{};
    bool performanceRequested{};
    bool performanceActivePath{};
    bool performanceCpuComplete{};
    bool performanceGpuComplete{};
    bool performanceCpuBudgetPassed{};
    bool performanceGpuBudgetPassed{};
    bool d3dIatDisplaced{};
    // The owner creation's skipped-candidate reason and its descriptor fields.
    HdrCandidateDecision hdrCandidateDecision{HdrCandidateDecision::attempt};
    bool candidateWindowed{};
    std::uint32_t candidateSwapEffect{};
    std::uint32_t candidateSwapChainFlags{};
    // A created candidate's rejection, its creation result and created format.
    HdrCandidateRejection hdrCandidateRejection{HdrCandidateRejection::none};
    std::int32_t candidateCreateResult{};
    std::uint32_t candidateCreatedFormat{};
    // Why SDR mode runs, and whether the renderer installed.
    SdrModeReason sdrModeReason{SdrModeReason::none};
    // Hosted HDR is active: the host presents FO4Isotope's HDR scene.
    bool hostedHdrActive{};
    // Hosted HDR follows the host's HDR setting this device generation.
    bool hostedHdrAvailable{};
    bool rendererInstalled{};
    // ENB's SDK export was found; at startup it keeps every hook out.
    bool enbDetected{};
    // A foreign Present hook runs before final HDR composition overwrites it.
    bool presentHookConflict{};
    bool liveSettingsThreadCompatible{};
    // A replacement of FO4Isotope's has drawn in this device generation.
    bool replacementDrawn{};
    GraphicsObservationFailure failure{GraphicsObservationFailure::none};
    std::uint64_t deviceCreateCount{};
    std::uint64_t deviceNextCallCount{};
    std::uint64_t successfulDeviceCreateCount{};
    std::uint64_t deviceShadowCount{};
    std::uint64_t deviceShadowRetireCount{};
    std::uint64_t deviceShadowInstallFailureCount{};
    std::uint64_t pixelShaderCreateCount{};
    std::uint64_t knownPixelShaderCreateCount{};
    std::uint64_t unknownPixelShaderCreateCount{};
    std::uint64_t protectionRestoreFailureCount{};
    std::uint64_t abiExceptionCount{};
    std::uint64_t hdrCreationAttemptCount{};
    std::uint64_t hdrCreationFallbackCount{};
    std::uint64_t hdrCreationFallbackSuccessCount{};
    std::uint64_t promotedResourceCount{};
    std::uint64_t presentationProxyCreateCount{};
    std::uint64_t presentationRedirectCount{};
    std::uint64_t presentCount{};
    std::uint64_t failedPresentCount{};
    std::uint64_t bufferRenewalCount{};
    std::uint64_t resizeCount{};
    std::uint64_t hdrFrameCount{};
    std::uint64_t sdrFallbackFrameCount{};
    std::uint64_t heartbeatIncompleteFrameCount{};
    std::uint64_t unpairedSceneProducerCount{};
    std::uint64_t heartbeatInvalidFrameCount{};
    std::uint64_t qualifiedSceneFrameCount{};
    std::uint64_t temporalAaDrawCount{};
    std::uint64_t temporalUnqualifiedDrawCount{};
    std::uint64_t temporalProxyDrawCount{};
    std::uint64_t temporalMissingProxyDrawCount{};
    std::uint64_t temporalAaFrameCount{};
    std::uint64_t temporalAaBypassFrameCount{};
    std::uint64_t temporalOutputRejectedCount{};
    std::uint64_t referenceRenderFailureCount{};
    std::uint64_t productionOperatorDrawCount{};
    std::uint64_t productionFrameCount{};
    std::uint64_t performanceCpuMeasuredSamples{};
    std::uint64_t performanceGpuMeasuredSamples{};
    std::uint64_t performanceCpuP95Nanoseconds{};
    std::uint64_t performanceCpuP99Nanoseconds{};
    std::uint64_t performanceGpuP95Nanoseconds{};
    std::uint64_t performanceGpuP99Nanoseconds{};
    std::uint64_t resourceGeneration{};
    std::uint64_t colorDomainGeneration{};
    std::uint64_t colorDomainMismatchCount{};
    LinearColorDomain colorDomain{LinearColorDomain::unknown};
    std::uint32_t knownShaderMask{};
    std::uint32_t foreignShaderMask{};
    std::uint32_t foreignScopeRejectMask{};
    std::uint32_t foreignScopeRegisteredMask{};
    std::int32_t lastPresentFailure{};
    std::int32_t lastRenewalResult{};
};

// Called from lifecycle callbacks, at device creation and loss, and from a worker for developer
// traces, never per frame. The sink consumes each message synchronously; no view is retained.
using GraphicsDiagnosticSink = void (*)(std::string_view message);
// What a session is and does, and what is wrong in it. Both live as long as the hooks.
struct GraphicsDiagnosticSinks
{
    GraphicsDiagnosticSink info{};
    GraphicsDiagnosticSink warning{};
};

// Production output may be enabled without DeveloperMode; tracing and
// reference diagnostics still require it. Without helperThreadsAllowed, as under
// the loader lock, the initial operator LUT bakes on the calling thread alone.
[[nodiscard]] bool InitializeGraphicsObservation(const PluginConfiguration& configuration,
    bool helperThreadsAllowed, const GraphicsDiagnosticSinks& sinks) noexcept;
// Hosted presentation prepares the renderer without the D3D11 import, which
// this installs once every plugin has loaded. Returns whether it is installed.
bool InstallDeferredGraphicsImport() noexcept;
void SetSharedUiPauseResourcesReady(bool ready) noexcept;
void DisableSharedUiPauseResources() noexcept;
// The game observer brackets the native deferred scene composite pass on its
// calling thread. Scene-target initialization inside it accepts any bound pixel
// shader, such as a Community Shaders replacement, under its other checks.
void EnterNativeSceneCompositePass() noexcept;
void ExitNativeSceneCompositePass() noexcept;
// Brackets one engine composite if it draws the scene. With screen-space reflections or
// subsurface scattering the game draws two, and the first fills an intermediate target. With
// neither, the first draws the scene itself. The composite that draws the scene always has
// the environment-map technique bit; the other never does.
class NativeSceneCompositeScope
{
public:
    explicit NativeSceneCompositeScope(std::uint32_t technique) noexcept :
        drawsScene_((technique & 0x20U) != 0)
    { if (drawsScene_) EnterNativeSceneCompositePass(); }
    ~NativeSceneCompositeScope() { if (drawsScene_) ExitNativeSceneCompositePass(); }
    NativeSceneCompositeScope(const NativeSceneCompositeScope&) = delete;
    NativeSceneCompositeScope& operator=(const NativeSceneCompositeScope&) = delete;

private:
    bool drawsScene_;
};
// The game observer scopes the native tone-map, LUT, TAA, depth-of-field and FXAA
// effect Render calls on their calling thread. The first pixel-shader bind inside
// one, if no stock identity matches, takes that pass. Exit restores the previous pass.
[[nodiscard]] NativeImageSpacePass EnterNativeImageSpacePass(NativeImageSpacePass pass) noexcept;
void ExitNativeImageSpacePass(NativeImageSpacePass previous) noexcept;
// How the game is to draw its own light, mist and light shafts; as it does by itself while FO4Isotope draws nothing.
struct GameLightGains
{
    // How many times brighter the effects that give light are, and the character light's rim.
    float effects{1.0F};
    float rim{1.0F};
    // The character light from the front, as a share of the game's own number for the rim.
    float fill{};
    // Times the opacity of mist, and the strength of the light shafts.
    float mist{1.0F};
    float godRays{1.0F};
    // Whether the game has to draw the scene behind every menu, for the settings that read its surfaces.
    bool behindMenus{};
    // Whether the renderer changes neon tubes or has them light surfaces, for which it asks about each effect, and
    // whether it needs to know where in the picture that lies.
    bool neonTubes{};
    bool neonPlaces{};
};
// Published at the end of Present; any thread may read it.
[[nodiscard]] GameLightGains ReadGameLightGains() noexcept;
// What the game layer knows of the effect that this thread draws next.
struct EffectDraw
{
    // How many game units the view spans at the effect's nearest point, or 0 where that is unknown.
    float viewWidth{};
    // For neon that is known by name, how wide its tubes may be in game units.
    float widestTube{};
    // The part of the picture it lies in, as shares: the left and the upper edge, then the right and the lower one.
    std::array<float, 4> area{0.0F, 0.0F, 1.0F, 1.0F};
    // Which of RuntimeProfile::neonTubeShaderHashes the game draws it with, whoever made the shader that is bound.
    std::optional<std::size_t> neonShader;
};
// For that draw alone.
void SetEffectDraw(const EffectDraw& effect) noexcept;
// Lights the surfaces behind this frame's neon. The game layer calls it on the thread that draws, once the
// world is drawn and before an effect or an upscaler has read the picture. Otherwise the light comes at the tone map.
void LightNeonSurfaces() noexcept;
// Whether the gains of effects and mist have their hook, for the menu, and the light shafts theirs.
void SetLightEffectsHooked(bool hooked) noexcept;
void SetGodRaysHooked(bool hooked) noexcept;
// Whether the game layer reaches the character light, and whether the game draws it, which the console's
// `cl off` stops.
enum class CharacterLightState : std::uint8_t
{
    missing,
    switchedOff,
    drawn
};
// For the menu.
void SetCharacterLightState(CharacterLightState state) noexcept;
// The strengths of the character light's rim and fill, as multiples of the game's own for the rim, that the game has
// just taken over for a light. The console and other mods change them too, besides the gains above.
void SetCharacterLightStrengths(const std::array<float, 2>& strengths) noexcept;
// The game's full-screen effects that would not change the picture, for the game to leave out.
struct IdleGamePasses
{
    // The distance blur at a strength of 0%.
    bool distanceBlur{};
    // The motion blur of 1.10.163, whose shader blurs nothing.
    bool motionBlur{};
};
// Published at the end of Present; any thread may read it.
[[nodiscard]] IdleGamePasses ReadIdleGamePasses() noexcept;
// What the game's sky, fog and water get. Published at the end of Present; any thread may read it.
[[nodiscard]] SkyChanges ReadSkyChanges() noexcept;
// Whether the game layer reaches the sky, for the menu, and the setting that narrows the sun's glow in the fog.
void SetSkyHooked(bool hooked) noexcept;
void SetSunGlowFound(bool found) noexcept;
// Where the player is, for the settings that scenes change, from one thread at a time.
void PublishGameScene(GameScene scene) noexcept;
// Whether the game layer can tell, for the menu.
void SetGameSceneKnown(bool known) noexcept;
[[nodiscard]] GraphicsObservationSnapshot ReadGraphicsObservation() noexcept;
// Whether F4SE Menu Framework took the D3D11 import and calls d3d11.dll past it, so that
// no device reaches this renderer. The first answer lasts, so ask after every plugin's Load.
[[nodiscard]] bool SkippedByMenuFramework() noexcept;
// Whether Windows reports HDR on any attached display, or null when one could not be
// read. Startup asks before the game window exists, so no monitor is known yet.
[[nodiscard]] std::optional<bool> AnyDisplayReportsHdr10() noexcept;
// Writes news at every lifecycle event, and the frame counts at a checkpoint, where a stretch of
// play ends.
void ReportGraphicsLifecycle(bool checkpoint) noexcept;
[[nodiscard]] const char* GraphicsObservationFailureName(
    GraphicsObservationFailure failure) noexcept;
[[nodiscard]] const char* HdrCandidateRejectionName(
    HdrCandidateRejection rejection) noexcept;

}  // namespace fo4hdr
