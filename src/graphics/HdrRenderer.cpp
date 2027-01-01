// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Copyright (c) 2025 Carlos Lopez Jr.
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/shaders/draw.hlsl
//
// Fallout 4 shader identities and tone/LUT seams use the pinned RenoDX facts.
// The exact-backbuffer FP16 proxy and UI-relative transport adapt
// clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/
// src/games/fallout4/addon.cpp and src/mods/swapchain_v2.hpp.
// RenoDX material retains its MIT permission in THIRD_PARTY_NOTICES.md.
// Native hooks, generation ownership, settings, grading integration and direct
// display output are project implementations of the Fallout 4 and DXGI contracts.

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/hooks/HookOwnership.hpp"
#include "GraphicsDiagnostics.hpp"
#include "FrameTrace.hpp"
#include "LiveSettings.hpp"
#include "SceneState.hpp"
#include "HostedPresentation.hpp"
#include "hooks/DeviceHooks.hpp"
#include "passes/ArmorCompositionPass.hpp"
#include "passes/CharacterLightPass.hpp"
#include "passes/EyeAdaptationPass.hpp"
#include "passes/InPlaceGradePass.hpp"
#include "passes/PresentationPass.hpp"
#include "passes/ToneCurveHistogramPass.hpp"
#include "passes/UpscaledGrainPass.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include <FO4Isotope/output/ArmorUiComposition.hpp>
#include <new>
#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include "RendererLifetime.hpp"
#include "DisplayDiscovery.hpp"
#include "ShaderRegistry.hpp"
#include "resources/PresentationResources.hpp"
#include "resources/SceneResources.hpp"
#include "resources/FilmGrainResources.hpp"
#include "resources/ReplacementShaders.hpp"
#include "resources/DeveloperExposureResources.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/NeonLightResources.hpp"
#include "resources/NeonTubeResources.hpp"
#include "resources/SceneLightResources.hpp"
#include "resources/SoftGlowResources.hpp"
#include "resources/ArmorCompositionResources.hpp"
#include "LutProfileBindings.hpp"
#include "DrawObservation.hpp"
#include <FO4Isotope/output/NativeLutObservation.hpp>
#include "PresentFrame.hpp"
#include "SharedUiFrame.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include <FO4Isotope/tonemap/OperatorLut.hpp>
#include <FO4Isotope/output/PerHue.hpp>

namespace fo4hdr {
RendererDevice g_rendererDevice;
HWND g_outputWindow{};
PipelineHeartbeat g_heartbeat;
HdrRendererLifecycle g_lifecycle;
std::uint64_t g_frame{1};
std::atomic<bool> g_referenceHealthy{true};
std::atomic<bool> g_productionHealthy{true};
std::atomic<bool> g_gameplayReadyApplied{};
std::atomic<bool> g_rendererCreationClaimed{};
std::atomic<bool> g_sdrModeActive{};
[[nodiscard]] std::uint64_t PublishLifecycleGeneration() noexcept
{
    const auto generation = g_lifecycle.Snapshot().resourceGeneration;
    g_evidence.resourceGeneration.store(generation,
        std::memory_order_release);
    if (CurrentWideGamutReadiness().Complete())
    {
        g_presentation.colorDomainGeneration = generation;
        g_evidence.colorDomainGeneration.store(
            generation, std::memory_order_release);
    }
    return generation;
}


[[nodiscard]] WideGamutResourceReadiness CurrentWideGamutReadiness() noexcept
{
    return {
        .replacementShaderSet = ReplacementProgramsReady(),
        .presentationProxySet = PresentationProxyReady(),
        .compositionSet = PresentationCompositionReady(),
        .outputSet = PresentationOutputReady()
    };
}

void ResetSceneTracking() noexcept
{
    CloseArmorEncodedCompositionForLifecycle();
    ResetSharedUiContent();
    ResetNativeLutObservation();
    g_lutInspectorLuts = {};
    g_lutInspectorImageSpaces = {};
    g_lutInspectorImageSpaceSlots = 0;
    g_lutInspectorReferencingContexts = {};
    g_lutInspectorResolved = {};
    g_lutInspectorAutomaticSlots = 0;
    g_lutInspectorGradingBypassed = false;
    g_lutInspectorFallbackReasons = {};
    g_lutInspectorFrame = 0;
    g_lutInspectorValidatedSlots = 0;
    StopPipboyScreenObservation("Stopped: scene or resource retirement");
    // Loading/focus/resource retirement ends the session; retained TLS tokens
    // cannot be accepted after the request generation changes.
    ResetArmorUiScope();
    g_developerExposure.state.Reset();
    g_developerExposure.observedFrame = 0;
    RestartLocalToneMappingReach();
    RestartSceneLight();
    // The LUT pass can still follow, then with the game's shader.
    SettleSceneCopy(g_rendererDevice.activeContext);
    ResetSceneResources();
}
void UnbindPresentationProxy() noexcept
{
    if (ApplicationPresentationFacadeActive()) return;
    if (g_rendererDevice.activeContext == nullptr) return;
    if (!g_presentation.presentationProxyRtv) return;
    auto* record = FindDrawObservation(g_rendererDevice.activeContext);
    if (record == nullptr || OriginalRenderTargetSetter(g_rendererDevice.activeContext) == nullptr) return;
    const bool proxyBound =
        record->currentPrimaryRtv == g_presentation.presentationProxyRtv.Get() ||
        record->currentSecondaryRtv == g_presentation.presentationProxyRtv.Get();
    if (!proxyBound) return;
    InvokeCapturedNext(OriginalRenderTargetSetter(g_rendererDevice.activeContext),
        g_rendererDevice.activeContext, 0, nullptr, nullptr);
    record->currentPrimaryRtv = nullptr;
    record->currentSecondaryRtv = nullptr;
}


void ResetResources(bool retainColorControl, bool retainPresentationBuffer) noexcept
{
    RetireFrameTrace();
    if (!retainPresentationBuffer) SetSharedUiPauseResourcesReady(false);
    g_affineStatus = kAffineWaitingStatus;
    CloseArmorEncodedCompositionForLifecycle();
    UnbindPresentationProxy();
    ResetSceneTracking();
    ResetSharedUiResources(retainPresentationBuffer);
    ResetDeveloperExposureResources();
    ResetLocalToneMappingResources();
    ResetSceneLightResources();
    ResetSoftGlowResources();
    ResetNeonTubeResources();
    ResetNeonLightResources();
    ResetCharacterLightLevel();
    ResetEyeAdaptation();
    ResetToneCurveHistogram();
    ResetFilmGrainResources();
    ResetUpscaledGrain();
    g_presentation.presentationRedirectedThisFrame = false;
    ResetArmorCompositionResources();
    // Retire the real output view before the proxy.
    if (!retainPresentationBuffer) RetirePresentationOutput();
    ResetPresentationResources(retainColorControl, retainPresentationBuffer);
}

[[nodiscard]] bool EnsureResources(
    IDXGISwapChain* swapChain, ID3D11Device* device, ID3D11DeviceContext* context) noexcept
{
    if (PresentationResourcesReady()) {
        // Prepare the optional armor conversion outside the Draw path.
        EnsureArmorEncodedResources(device, context);
        return EnsureSharedUiResources(device);
    }
    const auto creation = CreatePresentationResources(swapChain, device, context);
    if (creation == PresentationResourceCreation::compositionFailed)
        ResetResources(false, ApplicationPresentationFacadeActive());
    if (creation != PresentationResourceCreation::ready) return false;
    EnsureArmorEncodedResources(device, context);
    if (CurrentWideGamutReadiness().Complete()) {
        g_presentation.colorDomainGeneration =
            g_evidence.resourceGeneration.load(std::memory_order_acquire);
        g_evidence.colorDomainGeneration.store(
            g_presentation.colorDomainGeneration, std::memory_order_release);
    }
    return EnsureSharedUiResources(device);
}

[[nodiscard]] bool EnsureWideGamutResources(
    IDXGISwapChain* swapChain,
    ID3D11Device* device,
    ID3D11DeviceContext* context) noexcept
{
    return CreatePresentationProxy(swapChain, device) &&
        EnsureResources(swapChain, device, context) &&
        CurrentWideGamutReadiness().Complete();
}

bool DisplayRebuildFailed(IDXGISwapChain* swapChain, int hdrState) noexcept
{
    return hdrState == 1 && HdrPathRequested() && g_rendererDevice.activeDevice != nullptr &&
        !EnsureWideGamutResources(swapChain, g_rendererDevice.activeDevice, g_rendererDevice.activeContext);
}

void RecordProductionResourceFailure(IDXGISwapChain* swapChain) noexcept
{
    g_productionHealthy = false;
    if (!EnsurePresentationOutputResources(swapChain, g_rendererDevice.activeDevice,
            g_rendererDevice.activeContext, true))
        g_referenceHealthy = false;
    RecordFailure(GraphicsObservationFailure::resourceCreationFailed);
}

void RebuildChangedDisplay(IDXGISwapChain* swapChain, int hdrState) noexcept
{
    if (!DisplayRebuildFailed(swapChain, hdrState)) return;
    RecordProductionResourceFailure(swapChain);
}

void BeginPublishedHeartbeatGeneration() noexcept
{
    const auto generation = PublishLifecycleGeneration();
    g_frame = 1;
    g_heartbeat.Reset(generation);
    g_heartbeat.BeginFrame(generation, g_frame);
}

struct DisplayGenerationObservation
{
    DXGI_SWAP_CHAIN_DESC description{};
    HMONITOR monitor{};
    int hdrState{};
    int previousHdrState{};

    void Read(IDXGISwapChain* swapChain) noexcept
    {
        const auto outputKnown = swapChain != nullptr &&
            SUCCEEDED(swapChain->GetDesc(&description)) &&
            RefreshDisplayCapabilities(description.OutputWindow);
        if (!outputKnown) InvalidateDisplayCapabilities();
        monitor = outputKnown ? CurrentDisplayCapabilities().description.Monitor : nullptr;
        hdrState = outputKnown && CurrentDisplayCapabilities().description.ColorSpace ==
            DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? 1 : 0;
        previousHdrState = ActiveDisplayHdrState();
    }

    bool FirstObservation() const noexcept
    {
        return ActiveDisplayMonitor() == nullptr && previousHdrState < 0;
    }

    bool Changed() const noexcept
    {
        return ActiveDisplayMonitor() != monitor || previousHdrState != hdrState;
    }

    void PublishMonitor() const noexcept
    {
        PublishActiveDisplay(monitor, hdrState);
    }

    void ApplyChange(IDXGISwapChain* swapChain, bool& sdrColorSpaceEstablished) const noexcept
    {
        if (g_presentation.swapChain3) sdrColorSpaceEstablished = SetColorSpace(false);
        PublishMonitor();
        g_lifecycle.OnDisplayChange();
        ResetResources(false, ApplicationPresentationFacadeActive());
        g_presentation.width = description.BufferDesc.Width;
        g_presentation.height = description.BufferDesc.Height;
        g_referenceHealthy = true;
        g_productionHealthy = true;
        RebuildChangedDisplay(swapChain, hdrState);
        BeginPublishedHeartbeatGeneration();
    }
};

[[nodiscard]] bool DisplayGenerationChanged(IDXGISwapChain* swapChain,
    bool& sdrColorSpaceEstablished) noexcept
{
    sdrColorSpaceEstablished = false;
    DisplayGenerationObservation observation;
    observation.Read(swapChain);
    if (observation.FirstObservation())
    {
        observation.PublishMonitor();
        return false;
    }
    if (!observation.Changed()) return false;
    observation.ApplyChange(swapChain, sdrColorSpaceEstablished);
    return true;
}
void RetireLostDeviceGeneration() noexcept
{
    ReportLostDevice(g_rendererDevice.activeDevice);
    ForgetHeldSceneCopy();
    ReleaseObservedShaders(g_rendererDevice.activeContext);
    g_presentation.applicationFacadeChain = nullptr;
    g_sdrModeActive.store(false, std::memory_order_release);
    g_hostedHdrActive.store(false, std::memory_order_release);
    g_evidence.rendererInstalled.store(false, std::memory_order_release);
    ResetResources();
    ResetReplacementShaders();
    ResetShaderRegistry();
    g_lifecycle.OnDeviceLost();
    (void)PublishLifecycleGeneration();
    g_rendererDevice.activeDevice = nullptr;
    g_rendererDevice.activeContext = nullptr;
    g_rendererDevice.activeContext1.Reset();
    g_outputWindow = nullptr;
    ResetDisplayDiscovery();
    // The claim is scoped to the retired device generation. A replacement
    // D3D creation may make one fresh bounded HDR attempt.
    g_rendererCreationClaimed.store(false, std::memory_order_release);
    g_referenceHealthy.store(true, std::memory_order_release);
    g_productionHealthy.store(true, std::memory_order_release);
}



PluginConfiguration g_configuration{};
HdrSettings g_activeSettings{};
std::array<HdrSettings, 2> g_outdoorSettings{};
bool g_activeDithering{true};
std::uint64_t g_settingsGeneration{1};
std::uint64_t g_desiredSettingsGeneration{1};
std::uint64_t g_lutRequestGeneration{};
std::uint64_t g_deviceGeneration{};
bool g_lutPending{};
OperatorLutBuildRequest g_pendingLutRequest{};
namespace {
bool g_lutSubmissionNeeded{};
unsigned g_lutSubmissionAttempts{};
std::array<std::unique_ptr<OperatorLutBuildResult>, 2> g_retainedCpuLuts;
}
bool g_liveSettingsError{};

std::unique_ptr<OperatorLutBuildResult>& RetainedCpuLut(OperatorLutTarget target) noexcept
{
    return g_retainedCpuLuts[target == OperatorLutTarget::sdr ? 1U : 0U];
}
std::atomic<DWORD> g_currentFrameQualifiedDrawThread{};
std::atomic<bool> g_currentFrameQualifiedDrawThreadConflict{};
std::atomic<DWORD> g_observedQualifiedDrawThread{};
std::atomic<DWORD> g_observedPresentThread{};
std::atomic<bool> g_liveSettingsThreadCompatible{true};

namespace {

[[nodiscard]] std::array<float, 4> OperatorColorVector(
    double x, double y, double z) noexcept
{
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), 0.0F};
}

// Each operator's production mode, mode 1 first; the Vanilla curve has none.
[[nodiscard]] bool SetProductionOperatorMode(
    ProductionToneMapperAlgorithm algorithm, OperatorConstants& settings) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::array modeOperators{
        aces2, agX, gt7, openDrt, spektrafilm, sigmoid, flim, kinematic, dynamic, cinematicDrt, dcf};
    const auto found = std::ranges::find(modeOperators, algorithm);
    if (found == modeOperators.end()) return false;
    settings.mode = static_cast<std::uint32_t>(found - modeOperators.begin()) + 1U;
    return true;
}

// The HDR operator's mode, the per-pixel operators' constants at the display peak, and Gamut
// Expansion, which stays off under hosted HDR, whose host may store the scene in a format that
// holds no color past BT.709.
[[nodiscard]] bool ApplyHdrOperatorMode(const HdrSettings& values, OperatorConstants& settings) noexcept
{
    if (!g_hostedHdrActive.load(std::memory_order_acquire))
        settings.gamutExpansion = static_cast<float>(values.colorProcessing.gamutExpansionPercent / 100.0);
    return SetProductionOperatorMode(values.productionAlgorithm, settings) &&
        ApplyOperatorLanes(values, false, settings);
}

// SDR tables bake at the operator's fixed white, so their shaper does too; the
// per-pixel operators take their SDR constants.
[[nodiscard]] bool ApplySdrOperatorMode(const HdrSettings& values, OperatorConstants& settings) noexcept
{
    const auto algorithm = values.productionAlgorithm;
    if (algorithm == ProductionToneMapperAlgorithm::native) return true;
    if (!SetProductionOperatorMode(algorithm, settings)) return false;
    const auto shaper = OperatorLutShaperParameters(algorithm, SdrOperatorWhiteNits(algorithm));
    settings.operatorShaperAngleGain = shaper[0];
    settings.operatorShaperBias = shaper[1];
    settings.operatorShaperParameters = {shaper[2], shaper[3]};
    return ApplyOperatorLanes(values, true, settings);
}

[[nodiscard]] std::array<float, 4> OperatorColorVector(const std::array<double, 3>& value) noexcept
{
    return OperatorColorVector(value[0], value[1], value[2]);
}

// The last image-control lanes, then one bit for each neutral control. The spare lanes carry
// Film Saturation, Neon Colors, Shadow Saturation, Preserve Color and Density's Preserve
// Luminance.
void SetColorLanes(const HdrSettingsMath& math, OperatorConstants& settings) noexcept
{
    settings.saturationMethod = static_cast<std::uint32_t>(math.saturationMethod);
    settings.colorBoost = static_cast<float>(math.colorBoost);
    settings.colorAdaptationRow0[3] = static_cast<float>(math.filmSaturation);
    settings.colorAdaptationRow1[3] = static_cast<float>(math.neonColors);
    settings.densityExponent = static_cast<float>(math.densityExponent);
    settings.densityRange = static_cast<float>(math.densityRange);
    settings.splitTonePivot = static_cast<float>(math.splitTonePivot);
    settings.splitToneShadowGain = OperatorColorVector(math.splitToneShadowGain);
    settings.splitToneHighlightGain = OperatorColorVector(math.splitToneHighlightGain);
    settings.splitToneHighlightGain[3] = math.splitTonePreserveLuminance ? 1.0F : 0.0F;
    settings.splitToneMidtoneGain = OperatorColorVector(math.splitToneMidtoneGain);
    settings.splitToneMidtoneGain[3] = math.splitToneColorize ? 1.0F : 0.0F;
    std::ranges::transform(math.splitToneFades, settings.splitToneFades.begin(),
        [](double fade) { return static_cast<float>(fade); });
    settings.splitToneBrightness = OperatorColorVector(math.splitToneBrightness);
    settings.colorBalanceSlope = OperatorColorVector(math.colorBalanceSlope);
    settings.colorBalanceSlope[3] = static_cast<float>(math.shadowSaturationScale - 1.0);
    settings.colorBalanceOffset = OperatorColorVector(math.colorBalanceOffset);
    settings.colorBalanceOffset[3] = math.contrastPerChannel ? 1.0F : 0.0F;
    settings.colorBalancePower = OperatorColorVector(math.colorBalancePower);
    settings.colorBalancePower[3] = math.densityPreserveLuminance ? 1.0F : 0.0F;
    settings.neutralImageControls = NeutralImageControls(settings);
}

// Per Hue's regions and Selection, and the Fallback Grade removals in its planes'
// spare lanes.
void SetPerHueLanes(const PerHuePrepared& perHue, const HdrSettingsMath& math,
    OperatorConstants& settings) noexcept
{
    for (std::size_t index = 0; index < kPerHueRegionCount; ++index)
        settings.perHueRegions[index] = OperatorColorVector(
            perHue.regions[index][0], perHue.regions[index][1], perHue.regions[index][2]);
    settings.perHuePlaneA[3] = static_cast<float>(math.fallbackGradeLuminanceRemoval);
    settings.perHuePlaneB[3] = static_cast<float>(math.fallbackGradeColorRemoval);
    settings.perHuePolarSmoothness = static_cast<float>(perHue.polarSmoothness);
    settings.perHueSaturationMask = static_cast<float>(perHue.saturationMask);
    settings.perHueValueMask = static_cast<float>(perHue.valueMask);
}

// The lanes of the distance blur, temporal AA, the Lighting page, Auto Exposure, the Tone Curve and the bloom, whose Soft
// Glow takes a spare one.
void SetSceneLanes(const HdrSettings& values, const HdrSettingsMath& math, OperatorConstants& settings) noexcept
{
    settings.distanceBlurChange = static_cast<float>(math.distanceBlurChange);
    settings.thinLineThreshold = static_cast<float>(TemporalThinLineThreshold(values.displayPeakNits));
    SetLightingLanes(values, settings);
    SetAutoExposureLanes(values, settings);
    SetToneCurveLanes(values, g_sdrModeActive.load(std::memory_order_acquire), settings);
    settings.colorAdaptationRow2[3] = static_cast<float>(values.softGlowPercent / 100.0);
    settings.bloomThresholdChange = static_cast<float>(values.bloomThresholdPercent / 100.0 - 1.0);
    settings.bloomSaturationChange = static_cast<float>(values.bloomSaturationPercent / 100.0 - 1.0);
}

} // namespace

[[nodiscard]] bool BuildOperatorSettings(
    const HdrSettings& values,
    OperatorConstants& settings) noexcept
{
    const auto math = DeriveHdrSettingsMath(values);
    PerHuePrepared perHue{};
    if (!PreparePerHue(values.perHue, perHue)) return false;
    const auto shaper = OperatorLutShaperParameters(
        values.productionAlgorithm, values.displayPeakNits);
    settings = {
        .mode = 0U,
        .displayPeakNits = static_cast<float>(values.displayPeakNits),
        .sceneReferenceWhiteNits =
            static_cast<float>(kSceneReferenceWhiteNits),
        .uiTransportWhiteNits =
            static_cast<float>(kSceneReferenceWhiteNits),
        .sceneExposureMultiplier = 1.0F,
        .videoWhiteNits = kVideoWhiteNits,
        .operatorShaperAngleGain = shaper[0],
        .operatorShaperBias = shaper[1],
        .bloomStrength = static_cast<float>(math.bloomMultiplier),
        .vanillaColorGradingStrength =
            static_cast<float>(math.vanillaColorGradingBlend),
        .contrastSlope = static_cast<float>(math.contrastSlope),
        .highlightsEv = static_cast<float>(math.highlightsEv),
        .shadowsEv = static_cast<float>(math.shadowsEv),
        .saturationScale = static_cast<float>(math.saturationScale),
        .liveSettingsReserved = 0U,
        .blacksStrength = static_cast<float>(math.blacksStrength),
        .colorAdaptationRow0 = OperatorColorVector(math.colorAdaptationBt709[0],
            math.colorAdaptationBt709[1], math.colorAdaptationBt709[2]),
        .colorAdaptationRow1 = OperatorColorVector(math.colorAdaptationBt709[3],
            math.colorAdaptationBt709[4], math.colorAdaptationBt709[5]),
        .colorAdaptationRow2 = OperatorColorVector(math.colorAdaptationBt709[6],
            math.colorAdaptationBt709[7], math.colorAdaptationBt709[8]),
        .perHueActive = perHue.effectiveActive ? 1U : 0U,
        .colorGradingCurve = static_cast<std::uint32_t>(values.colorGradingCurve),
        .operatorShaperParameters = {shaper[2], shaper[3]},
        .perHuePlaneA = OperatorColorVector(
            perHue.planeA[0], perHue.planeA[1], perHue.planeA[2]),
        .perHuePlaneB = OperatorColorVector(
            perHue.planeB[0], perHue.planeB[1], perHue.planeB[2]),
        .highlightSaturationScale = static_cast<float>(math.highlightSaturationScale),
        .gradeLuminanceRemoval = static_cast<float>(math.gradeLuminanceRemoval),
        .gradeColorRemoval = static_cast<float>(math.gradeColorRemoval),
        .contrastPivot = static_cast<float>(math.contrastPivot),
        .shadowContrastSlope = static_cast<float>(math.shadowContrastSlope),
        .highlightContrastSlope = static_cast<float>(math.highlightContrastSlope)
    };
    SetPerHueLanes(perHue, math, settings);
    SetColorLanes(math, settings);
    SetColorProcessingLanes(values.colorProcessing, settings);
    SetSceneLanes(values, math, settings);
    if (!ApplyHalationLanes(values, settings)) return false;
    // SDR replacements read the scene, grade and operator lanes; the native
    // curve keeps mode 0 and needs no operator LUT.
    if (g_sdrModeActive.load(std::memory_order_acquire))
    {
        settings.sceneExposureMultiplier =
            static_cast<float>(math.sceneExposureMultiplier);
        return ApplySdrOperatorMode(values, settings);
    }
    if (!HdrOperatorActive()) return true;

    if (!ApplyHdrOperatorMode(values, settings)) return false;
    settings.uiTransportWhiteNits = OperatorTransportWhiteNits(values.uiPaperWhiteNits);
    settings.sceneExposureMultiplier =
        static_cast<float>(math.sceneExposureMultiplier);
    settings.videoWhiteNits = static_cast<float>(values.videoWhiteNits);
    return true;
}

[[nodiscard]] bool BuildOperatorSettings(
    OperatorConstants& settings) noexcept
{
    return BuildOperatorSettings(g_activeSettings, settings);
}

// Modes 1, 2, 4 and 5 read their operator table; GT7, mode 3, and modes 6 and up run
// per pixel.
[[nodiscard]] bool RequiresOperatorLut(std::uint32_t mode) noexcept
{
    return mode >= 1U && mode <= 5U && mode != 3U;
}


void ObserveQualifiedSettingsDrawThread() noexcept
{
    const auto thread = GetCurrentThreadId();
    DWORD empty{};
    if (!g_currentFrameQualifiedDrawThread.compare_exchange_strong(
            empty, thread, std::memory_order_acq_rel) && empty != thread)
    {
        g_currentFrameQualifiedDrawThreadConflict.store(
            true, std::memory_order_release);
    }
    g_observedQualifiedDrawThread.store(thread, std::memory_order_release);
}

[[nodiscard]] bool HdrPathRequested() noexcept
{
    return g_configuration.enabled &&
        (g_configuration.productionRequested ||
         g_configuration.developerHdr10Reference);
}


namespace {
bool g_sdrProfileSelected{};
// The reported peak the last commit rendered Auto with.
std::optional<double> g_committedReportedPeakNits;
// The scene the last commit rendered.
ActiveScene g_activeScene;

void RememberOutdoorSettings() noexcept
{
    const auto& everyday = ReadSettingsDraft();
    const ActiveScene wholeNight{.night = 1.0};
    g_outdoorSettings = {everyday, SettingsInScene(everyday, ReadSceneSettings(), wholeNight, g_sdrProfileSelected)};
}

// Neither the Vanilla curve nor the operators that run per pixel has a table.
[[nodiscard]] bool NeedsOperatorLut(const HdrSettings& settings) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::array untabled{
        native, gt7, sigmoid, flim, kinematic, dynamic, cinematicDrt, dcf};
    return std::ranges::find(untabled, settings.productionAlgorithm) == untabled.end();
}
}

OperatorLutTarget ActiveOperatorLutTarget() noexcept
{
    return g_sdrProfileSelected ? OperatorLutTarget::sdr : OperatorLutTarget::hdr10;
}

void InitializeLiveSettings(const PluginConfiguration& configuration) noexcept
{
    g_activeSettings = static_cast<const HdrSettings&>(configuration);
    g_committedReportedPeakNits.reset();
    g_activeScene = {};
    g_sdrProfileSelected = false;
    g_activeDithering = configuration.interfaceSettings.dithering;
    ConnectSettingsMenuRenderer(PresentationSettingsMenuRenderer());
    InitializeSettingsMenu({g_activeSettings, configuration.sdrSettings, configuration.scenes},
        configuration.interfaceSettings, configuration.developerMode);
    // The menu's draft keeps the INI's white levels, which on Auto may pass the peak.
    g_activeSettings = RenderedSettings(g_activeSettings);
    RememberOutdoorSettings();
    g_settingsGeneration = 1;
    g_desiredSettingsGeneration = 1;
    // Request generations never restart: the process-lifetime worker skips one it already built.
    g_lutPending = false;
    g_pendingLutRequest = {};
    g_lutSubmissionNeeded = false;
    g_lutSubmissionAttempts = 0;
    g_liveSettingsError = false;
}

HdrSettings SettingsInActiveScene(const HdrSettings& everyday) noexcept
{
    return SettingsInScene(everyday, ReadSceneSettings(), g_activeScene, g_sdrProfileSelected);
}

HdrSettings RenderedSettings(HdrSettings draft) noexcept
{
    draft = SettingsInActiveScene(draft);
    draft.displayPeakNits = PeakNitsInUse(draft, UsableReportedPeakNits());
    LimitWhiteLevelsToPeak(draft, draft.displayPeakNits);
    return draft;
}

[[nodiscard]] bool SameOperatorKey(
    const HdrSettings& left,
    const HdrSettings& right) noexcept
{
    const auto target = ActiveOperatorLutTarget();
    return OperatorLutContentMatches(
        OperatorLutKeyFor(left, target), OperatorLutKeyFor(right, target));
}

void ApplyOperatorKey(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits,
    const ToneMapperParameters& parameters,
    HdrSettings& settings) noexcept
{
    settings.productionAlgorithm = algorithm;
    settings.displayPeakNits = displayPeakNits;
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::aces2:
        settings.toneMapperParameters.acesLookIntensity =
            parameters.acesLookIntensity;
        settings.toneMapperParameters.acesShadowLift =
            parameters.acesShadowLift;
        break;
    case ProductionToneMapperAlgorithm::gt7:
        settings.toneMapperParameters.gt7ToeStrength =
            parameters.gt7ToeStrength;
        settings.toneMapperParameters.gt7ShoulderStart =
            parameters.gt7ShoulderStart;
        settings.toneMapperParameters.gt7ColorBlend =
            parameters.gt7ColorBlend;
        settings.toneMapperParameters.gt7ShoulderHardness = parameters.gt7ShoulderHardness;
        settings.toneMapperParameters.gt7ToeEnd = parameters.gt7ToeEnd;
        settings.toneMapperParameters.gt7FadeStart = parameters.gt7FadeStart;
        settings.toneMapperParameters.gt7FadeEnd = parameters.gt7FadeEnd;
        break;
    case ProductionToneMapperAlgorithm::spektrafilm:
        settings.toneMapperParameters.spektrafilm = parameters.spektrafilm;
        break;
    default:
        // A tone mapper with looks keys only its selected look's settings; the profile
        // keeps the others.
        CopySelectedLookParameters(algorithm, parameters, settings.toneMapperParameters);
        CopyLibreDtLabParameters(algorithm, parameters, settings.toneMapperParameters);
        break;
    }
}

void ApplyOperatorKey(
    const HdrSettings& source,
    HdrSettings& destination) noexcept
{
    ApplyOperatorKey(source.productionAlgorithm, source.displayPeakNits,
        source.toneMapperParameters, destination);
}

void ApplyOperatorKey(
    const OperatorLutBuildRequest& source,
    HdrSettings& destination) noexcept
{
    // An SDR key's peak is its operator's white; the profile keeps its own.
    const auto peak = source.target == OperatorLutTarget::sdr ?
        destination.displayPeakNits : source.displayPeakNits;
    ApplyOperatorKey(source.algorithm, peak, source.toneMapperParameters, destination);
}

[[nodiscard]] OperatorLutBuildRequest DesiredOperatorLutBuild() noexcept
{
    auto request = OperatorLutKeyFor(RenderedSettings(ReadSettingsDraft()), ActiveOperatorLutTarget());
    request.deviceGeneration = g_deviceGeneration;
    request.settingsGeneration = g_desiredSettingsGeneration;
    request.requestGeneration = g_lutRequestGeneration;
    return request;
}

[[nodiscard]] OperatorLutBuildRequest PendingOperatorLutBuild() noexcept
{
    auto request = g_pendingLutRequest;
    request.deviceGeneration = g_deviceGeneration;
    request.settingsGeneration = g_desiredSettingsGeneration;
    return request;
}

[[nodiscard]] bool PendingOperatorKeyMatches(
    const HdrSettings& settings) noexcept
{
    return g_lutPending && OperatorLutContentMatches(g_pendingLutRequest,
        OperatorLutKeyFor(settings, ActiveOperatorLutTarget()));
}

void RetirePendingOperatorLutBuild() noexcept
{
    if (g_lutPending)
        CancelOperatorLutBuild(++g_lutRequestGeneration);
    g_lutPending = false;
    g_lutSubmissionNeeded = false;
    g_pendingLutRequest = {};
}

void SubmitPendingOperatorLutBuild() noexcept
{
    const auto status = RequestOperatorLutBuild(g_pendingLutRequest);
    g_lutSubmissionNeeded = RetryOperatorLutSubmission(
        status, g_lutSubmissionAttempts);
    if (status != OperatorLutRequestStatus::accepted && !g_lutSubmissionNeeded)
    {
        RetirePendingOperatorLutBuild();
        g_liveSettingsError = true;
    }
}

void QueueOperatorLutBuild(OperatorLutBuildRequest request) noexcept
{
    ++g_lutRequestGeneration;
    request.deviceGeneration = g_deviceGeneration;
    request.settingsGeneration = g_desiredSettingsGeneration;
    request.requestGeneration = g_lutRequestGeneration;
    request.toneMapperParameters = ActiveToneMapperParameters(
        request.algorithm, request.toneMapperParameters);
    g_lutPending = true;
    g_pendingLutRequest = request;
    g_lutSubmissionAttempts = 0;
    SubmitPendingOperatorLutBuild();
}

void QueueDesiredOperatorLutBuild() noexcept
{
    QueueOperatorLutBuild(DesiredOperatorLutBuild());
}

void PublishImmediateSettings(ID3D11DeviceContext* context,
    const HdrSettings& immediate) noexcept
{
    if (!PublishReplacementSettings(context, immediate, g_desiredSettingsGeneration))
    {
        g_liveSettingsError = true;
        return;
    }
    g_activeSettings = immediate;
    g_settingsGeneration = g_desiredSettingsGeneration;
}

void FailPendingOperatorLut() noexcept
{
    g_lutPending = false;
    g_pendingLutRequest = {};
    g_liveSettingsError = true;
}

void PublishCompletedOperatorLut(ID3D11Device* device,
    ID3D11DeviceContext* context,
    std::unique_ptr<OperatorLutBuildResult> result) noexcept
{
    auto completedSettings = g_activeSettings;
    // The operator that drew meanwhile kept its own settings, which a Revert may have
    // changed: take every tone mapper's from the draft, then the table's key restores its
    // own committed ones over any value still being dragged.
    completedSettings.toneMapperParameters = ReadSettingsDraft().toneMapperParameters;
    ApplyOperatorKey(result->request, completedSettings);
    if (!PublishReplacementLut(device, context, *result, completedSettings))
    {
        FailPendingOperatorLut();
        return;
    }
    const auto target = result->request.target;
    RetainedCpuLut(target) = std::move(result);
    g_activeSettings = completedSettings;
    g_lutPending = false;
    g_pendingLutRequest = {};
    g_liveSettingsError = g_settingsGeneration != g_desiredSettingsGeneration;
}

// The SDR native curve leaves the last operator table retained, so returning
// to that operator publishes it without a rebuild.
[[nodiscard]] bool PublishRetainedOperatorLut(ID3D11Device* device,
    ID3D11DeviceContext* context, const HdrSettings& desired) noexcept
{
    const auto target = ActiveOperatorLutTarget();
    const auto key = OperatorLutKeyFor(desired, target);
    auto& retained = RetainedCpuLut(target);
    if (!retained || !PreparedOperatorLutMatches(retained->data, key)) return false;
    RetirePendingOperatorLutBuild();
    PublishCompletedOperatorLut(device, context, std::move(retained));
    return true;
}

void UpdateDesiredOperator(ID3D11Device* device, ID3D11DeviceContext* context,
    bool operatorChanged, const HdrSettings& desired) noexcept
{
    if (!operatorChanged)
    {
        RetirePendingOperatorLutBuild();
        return;
    }
    if (!PublishRetainedOperatorLut(device, context, desired) &&
        !PendingOperatorKeyMatches(desired))
        QueueDesiredOperatorLutBuild();
}

void CommitUiDraft(ID3D11Device* device, ID3D11DeviceContext* context) noexcept
{
    (void)ConsumeSettingsCommitRequest();
    g_committedReportedPeakNits = UsableReportedPeakNits();
    g_activeScene = SceneToShow();
    // Dithering is global, so it applies even when the profile draft is invalid.
    g_activeDithering = ReadInterfaceSettingsDraft().dithering;
    g_liveSettingsError = false;
    if (ValidateProfileSettings(ReadSettingsDraft(), g_sdrProfileSelected) !=
        HdrSettingsValidationError::none)
    {
        g_liveSettingsError = true;
        return;
    }
    ++g_desiredSettingsGeneration;
    RememberOutdoorSettings();
    auto desired = RenderedSettings(ReadSettingsDraft());
    // An operator publishes with its table; the native curve needs none.
    const auto deferOperator =
        !SameOperatorKey(g_activeSettings, desired) && NeedsOperatorLut(desired);
    auto immediate = desired;
    if (deferOperator)
        ApplyOperatorKey(g_activeSettings, immediate);
    PublishImmediateSettings(context, immediate);
    UpdateDesiredOperator(device, context, deferOperator, desired);
    // Only the active table stays resident.
    if (!NeedsOperatorLut(g_activeSettings)) ReleaseReplacementLut();
}

void CommitCompletedOperatorLut(ID3D11Device* device,
    ID3D11DeviceContext* context) noexcept
{
    auto result = TakeCompletedOperatorLutBuild();
    const auto failedRequestGeneration = TakeFailedOperatorLutBuildGeneration();
    if (g_lutPending && failedRequestGeneration == g_lutRequestGeneration)
        FailPendingOperatorLut();
    const auto completionAction = result ?
        ClassifyOperatorLutCompletion(
            result->request, PendingOperatorLutBuild(), g_lutPending) :
        OperatorLutCompletionAction::retire;
    if (completionAction != OperatorLutCompletionAction::publish) return;
    if (!PreparedOperatorLutMatches(result->data, result->request))
    {
        FailPendingOperatorLut();
        return;
    }
    PublishCompletedOperatorLut(device, context, std::move(result));
}

void SetSdrModeActive(bool active) noexcept
{
    // Swap only on an actual profile change, so HDR sessions keep their live settings.
    if (active != g_sdrProfileSelected)
    {
        // A pending table belongs to the profile being left.
        RetirePendingOperatorLutBuild();
        g_liveSettingsError = false;
        SelectSettingsMenuProfile(active);
        g_sdrProfileSelected = active;
        g_activeSettings = RenderedSettings(ReadSettingsDraft());
        RememberOutdoorSettings();
    }
    g_sdrModeActive.store(active, std::memory_order_release);
}

namespace {

// Draws the native curve until the queued SDR table publishes at end Present.
void DeferSdrOperator() noexcept
{
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    if (!PendingOperatorKeyMatches(ReadSettingsDraft())) QueueDesiredOperatorLutBuild();
}

// A selected operator without a retained SDR table waits for its build.
void DeferUnpreparedSdrOperator() noexcept
{
    if (!NeedsOperatorLut(g_activeSettings)) return;
    const auto key = OperatorLutKeyFor(g_activeSettings, OperatorLutTarget::sdr);
    const auto& retained = RetainedCpuLut(OperatorLutTarget::sdr);
    if (retained && PreparedOperatorLutMatches(retained->data, key)) return;
    DeferSdrOperator();
}

}  // namespace

void DeferUnpreparedHdrOperator() noexcept
{
    if (!NeedsOperatorLut(g_activeSettings)) return;
    const auto& retained = RetainedCpuLut(OperatorLutTarget::hdr10);
    const auto key = OperatorLutKeyFor(g_activeSettings, OperatorLutTarget::hdr10);
    if (retained && PreparedOperatorLutMatches(retained->data, key)) return;
    if (retained) ApplyOperatorKey(retained->request, g_activeSettings);
    else g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::sigmoid;
    if (!PendingOperatorKeyMatches(RenderedSettings(ReadSettingsDraft()))) QueueDesiredOperatorLutBuild();
}

namespace {

// The native curve needs no table, so a retained table that fails to upload
// waits for a rebuild like a missing one instead of disabling SDR mode.
[[nodiscard]] bool BuildSdrReplacementsOrDeferOperator(ID3D11Device* device) noexcept
{
    if (BuildSdrReplacementShaders(device)) return true;
    if (!NeedsOperatorLut(g_activeSettings)) return false;
    DeferSdrOperator();
    return BuildSdrReplacementShaders(device);
}

}  // namespace

bool PrepareSdrMode(const SdrModeInputs& inputs, ID3D11Device* device) noexcept
{
    // The latch precedes the build so its constants omit the HDR operator mode.
    const auto reason = DecideSdrModeReason(inputs);
    g_evidence.sdrModeReason.store(static_cast<std::uint8_t>(reason), std::memory_order_release);
    g_evidence.enbDetected.store(inputs.enbDetected, std::memory_order_release);
    const auto admitted = reason != SdrModeReason::none;
    SetSdrModeActive(admitted);
    if (!admitted) return false;
    DeferUnpreparedSdrOperator();
    // A failed build keeps the mode for the settings menu; nothing substitutes.
    if (!BuildSdrReplacementsOrDeferOperator(device))
    {
        DisableSdrSubstitution();
        RecordFailure(GraphicsObservationFailure::shaderCreationFailed);
    }
    return true;
}

bool CanCommitLiveSettings(ID3D11Device* device,
    ID3D11DeviceContext* context) noexcept
{
    return (HdrOperatorActive() || g_sdrModeActive.load(std::memory_order_acquire)) &&
        device != nullptr && context != nullptr;
}

namespace {

// Another display, or the same one after a change in Windows, moves Auto's peak without an edit.
[[nodiscard]] bool ReportedPeakMoved() noexcept
{
    return ReadSettingsDraft().displayPeakAuto && UsableReportedPeakNits() != g_committedReportedPeakNits;
}

// What the settings come to can change without an edit: the display's peak, or the scene, as night falls or the
// player goes through a door.
[[nodiscard]] bool SurroundingsMoved() noexcept
{
    if (!ReplacementConstantBuffersReady()) return false;
    return ReportedPeakMoved() || SceneToShow() != g_activeScene;
}

}  // namespace

void CommitLiveSettingsAtEndPresent(ID3D11Device* device,
    ID3D11DeviceContext* context) noexcept
{
    if (!CanCommitLiveSettings(device, context)) return;
    if (!g_liveSettingsThreadCompatible.load(std::memory_order_acquire))
    {
        if (SettingsCommitRequested() || g_lutPending)
            g_liveSettingsError = true;
        return;
    }
    if (g_lutSubmissionNeeded) SubmitPendingOperatorLutBuild();
    if (SettingsCommitRequested() || SurroundingsMoved()) CommitUiDraft(device, context);
    CommitCompletedOperatorLut(device, context);
    RefreshWeatherGradeResponses();
}


namespace {

OneShotInitialization g_initialization;

[[nodiscard]] bool GraphicsDiagnosticsRequested(const PluginConfiguration& configuration) noexcept
{
    return configuration.developerMode &&
        (configuration.traceRenderPipeline || configuration.measurePerformance);
}

[[nodiscard]] bool GraphicsHdrRequested(const PluginConfiguration& configuration) noexcept
{
    return configuration.enabled &&
        (configuration.productionRequested ||
            (configuration.developerMode && configuration.developerHdr10Reference));
}

[[nodiscard]] bool GraphicsRequested(const PluginConfiguration& configuration) noexcept
{
    // SDR mode and hosted HDR need the renderer hooks without an HDR chain.
    return GraphicsHdrRequested(configuration) || configuration.sdrEnabled ||
        configuration.hostedHdrRequested || GraphicsDiagnosticsRequested(configuration);
}

void PublishGraphicsRequest(const PluginConfiguration& configuration, bool hdrRequested) noexcept
{
    g_evidence.performanceRequested.store(configuration.measurePerformance, std::memory_order_release);
    g_evidence.performanceActivePath.store(hdrRequested, std::memory_order_release);
    g_evidence.requested.store(true, std::memory_order_release);
}

void InitializeGraphicsSettings(const PluginConfiguration& configuration) noexcept
{
    g_configuration = configuration;
    SetArmorUiBoundaryCallback([](const ArmorUiScopeToken& scope, bool entering) noexcept {
        TraceNativeBoundary(scope, entering);
        if (entering) SharedUiBoundary(scope, true);
        ArmorEncodedBoundary(scope, entering);
        if (!entering) SharedUiBoundary(scope, false);
    });
    SetArmorUiCorrectionEnabled(configuration.enabled && configuration.productionRequested);
    SetArmorUiObservationEnabled(InitializeFrameTrace(
        configuration.developerMode && configuration.traceRenderPipeline));
    InitializeLiveSettings(configuration);
}

// A helper started under the loader lock cannot run until it is released, so
// joining one there never returns.
[[nodiscard]] std::uint32_t InitialBakeThreadCount(bool helperThreadsAllowed) noexcept
{
    return helperThreadsAllowed ? OperatorLutBakeThreadCount() : 1U;
}

// Prepare before intercepting device creation, which requires a complete
// operator. Retain these device-independent bytes for later recreation. Sigmoid
// and the other per-pixel operators have no table to bake.
[[nodiscard]] bool RetainInitialOperatorLut(bool helperThreadsAllowed) noexcept
{
    if (!NeedsOperatorLut(g_activeSettings)) return true;
    auto& retained = RetainedCpuLut(OperatorLutTarget::hdr10);
    retained.reset(new (std::nothrow) OperatorLutBuildResult{});
    if (retained) {
        retained->request = DesiredOperatorLutBuild();
        retained->data = BuildOperatorLut(
            g_activeSettings.productionAlgorithm, g_activeSettings.displayPeakNits,
            OperatorLutParameters(g_activeSettings),
            {.threads = InitialBakeThreadCount(helperThreadsAllowed)});
    }
    return retained && retained->data.IsValid();
}

[[nodiscard]] bool PrepareInitialOperatorLut(
    const PluginConfiguration& configuration, bool helperThreadsAllowed) noexcept
{
    const bool hdrOperator = configuration.hostedHdrRequested ||
        (configuration.enabled && configuration.productionRequested);
    if (!hdrOperator)
    {
        // SDR tables build on demand; without the worker SDR keeps the native curve.
        if (configuration.sdrEnabled) (void)InitializeOperatorLutWorker();
        return true;
    }
    return RetainInitialOperatorLut(helperThreadsAllowed) && InitializeOperatorLutWorker();
}

[[nodiscard]] bool FailGraphicsInitialization(GraphicsObservationFailure failure) noexcept
{
    RecordFailure(failure);
    g_initialization.Complete(false);
    return false;
}

// Hosted presentation installs the import above every Load-stage interposer.
std::atomic<bool> g_importDeferred{};

[[nodiscard]] bool InstallImportAndPublish() noexcept
{
    const auto failure = InstallGraphicsImport();
    RecordFailure(failure);
    if (failure != GraphicsObservationFailure::none) return false;
    g_evidence.initialized.store(true, std::memory_order_release);
    return true;
}

}  // namespace

bool InitializeGraphicsObservation(const PluginConfiguration& configuration,
    bool helperThreadsAllowed, const GraphicsDiagnosticSinks& sinks) noexcept
{
    const auto hdrRequested = GraphicsHdrRequested(configuration);
    if (!GraphicsRequested(configuration)) return false;
    // ENB's d3d11.dll proxy, a static game import, loads before any plugin and bends
    // D3D11 contracts, so no hook of ours touches its objects.
    if (FindLoadedModuleExport("ENBGetSDKVersion") != nullptr) {
        g_evidence.enbDetected.store(true, std::memory_order_release);
        ConnectSettingsMenuRenderer(PresentationSettingsMenuRenderer());
        return false;
    }
    switch (g_initialization.Begin()) {
    case OneShotInitializationAction::alreadyActive:
        return g_configuration == configuration;
    case OneShotInitializationAction::unavailable:
        return false;
    case OneShotInitializationAction::install:
        break;
    }
    SetGraphicsDiagnosticSinks(sinks);
    PublishGraphicsRequest(configuration, hdrRequested);
    InitializeGraphicsSettings(configuration);
    if (!PrepareInitialOperatorLut(configuration, helperThreadsAllowed)) {
        RetainedCpuLut(OperatorLutTarget::hdr10).reset();
        return FailGraphicsInitialization(GraphicsObservationFailure::resourceCreationFailed);
    }
    ResetPerformanceMeasurement();
    g_importDeferred.store(configuration.hostedPresentation, std::memory_order_release);
    const auto prepared = configuration.hostedPresentation || InstallImportAndPublish();
    g_initialization.Complete(prepared);
    return prepared;
}

bool InstallDeferredGraphicsImport() noexcept
{
    if (!g_importDeferred.exchange(false, std::memory_order_acq_rel))
        return g_evidence.initialized.load(std::memory_order_acquire);
    return InstallImportAndPublish();
}

} // namespace fo4hdr
