// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "PipboyScreenObservation.hpp"
#include "DrawObservation.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <Windows.h>

namespace fo4hdr {

struct AtomicEvidence
{
    std::atomic<bool> requested{};
    std::atomic<bool> productionActive{};
    std::atomic<bool> initialized{};
    std::atomic<bool> hdrChainActive{};
    std::atomic<bool> hdrColorSpaceActive{};
    std::atomic<bool> heartbeatReady{};
    std::atomic<bool> gameplayReady{};
    std::atomic<bool> presentationPaused{};
    std::atomic<bool> performanceRequested{};
    std::atomic<bool> performanceActivePath{};
    std::atomic<bool> performanceCpuComplete{};
    std::atomic<bool> performanceGpuComplete{};
    std::atomic<bool> performanceCpuBudgetPassed{};
    std::atomic<bool> performanceGpuBudgetPassed{};
    std::atomic<bool> fullscreen{};
    std::atomic<bool> candidateWindowed{};
    std::atomic<std::uint8_t> hdrCandidateDecision{};
    std::atomic<std::uint32_t> candidateSwapEffect{};
    std::atomic<std::uint32_t> candidateSwapChainFlags{};
    std::atomic<bool> presentHookConflict{};
    std::atomic<std::uint8_t> hdrCandidateRejection{};
    std::atomic<std::int32_t> candidateCreateResult{};
    std::atomic<std::uint32_t> candidateCreatedFormat{};
    // ENB was loaded: at startup it keeps every hook out; at device creation SDR mode
    // substitutes no shader.
    std::atomic<bool> enbDetected{};
    // Renderer availability facts, logged once from lifecycle callbacks.
    std::atomic<std::uint8_t> sdrModeReason{};
    std::atomic<bool> rendererInstalled{};
    std::atomic<std::uint32_t> failure{};
    std::atomic<std::uint64_t> deviceCreateCount{};
    std::atomic<std::uint64_t> deviceNextCallCount{};
    std::atomic<std::uint64_t> successfulDeviceCreateCount{};
    std::atomic<std::uint64_t> deviceShadowCount{};
    std::atomic<std::uint64_t> deviceShadowRetireCount{};
    std::atomic<std::uint64_t> deviceShadowInstallFailureCount{};
    std::atomic<std::uint64_t> pixelShaderCreateCount{};
    std::atomic<std::uint64_t> knownPixelShaderCreateCount{};
    std::atomic<std::uint64_t> unknownPixelShaderCreateCount{};
    std::atomic<std::uint64_t> protectionRestoreFailureCount{};
    std::atomic<std::uint64_t> abiExceptionCount{};
    std::atomic<std::uint64_t> hdrCreationAttemptCount{};
    std::atomic<std::uint64_t> hdrCreationFallbackCount{};
    std::atomic<std::uint64_t> hdrCreationFallbackSuccessCount{};
    std::atomic<std::uint64_t> promotedResourceCount{};
    std::atomic<std::uint64_t> rejectedPromotionCount{};
    std::atomic<std::uintptr_t> rejectedPromotionCaller{};
    std::atomic<std::uint64_t> presentationProxyCreateCount{};
    std::atomic<std::uint64_t> presentationRedirectCount{};
    std::atomic<std::uint64_t> presentCount{};
    std::atomic<std::uint64_t> failedPresentCount{};
    std::atomic<std::uint64_t> bufferRenewalCount{};
    std::atomic<std::uint64_t> resizeCount{};
    std::atomic<std::uint64_t> hdrFrameCount{};
    std::atomic<std::uint64_t> sdrFallbackFrameCount{};
    std::atomic<std::uint64_t> heartbeatIncompleteFrameCount{};
    std::atomic<std::uint64_t> unpairedSceneProducerCount{};
    std::atomic<std::uint64_t> heartbeatInvalidFrameCount{};
    std::atomic<std::uint64_t> qualifiedSceneFrameCount{};
    std::atomic<std::uint64_t> temporalAaDrawCount{};
    std::atomic<std::uint64_t> temporalUnqualifiedDrawCount{};
    std::atomic<std::uint64_t> temporalProxyDrawCount{};
    std::atomic<std::uint64_t> temporalMissingProxyDrawCount{};
    std::atomic<std::uint64_t> temporalAaFrameCount{};
    std::atomic<std::uint64_t> temporalAaBypassFrameCount{};
    std::atomic<std::uint64_t> temporalOutputRejectedCount{};
    std::atomic<std::uint64_t> referenceRenderFailureCount{};
    std::atomic<std::uint64_t> productionOperatorDrawCount{};
    std::atomic<std::uint64_t> productionFrameCount{};
    std::atomic<std::uint64_t> performanceCpuMeasuredSamples{};
    std::atomic<std::uint64_t> performanceGpuMeasuredSamples{};
    std::atomic<std::uint64_t> performanceCpuP95Nanoseconds{};
    std::atomic<std::uint64_t> performanceCpuP99Nanoseconds{};
    std::atomic<std::uint64_t> performanceGpuP95Nanoseconds{};
    std::atomic<std::uint64_t> performanceGpuP99Nanoseconds{};
    std::atomic<std::uint64_t> gameResetEpoch{};
    std::atomic<std::uint64_t> resourceGeneration{};
    std::atomic<std::uint64_t> colorDomainGeneration{};
    std::atomic<std::uint64_t> colorDomainMismatchCount{};
    std::atomic<std::uint32_t> colorDomain{};
    std::atomic<std::uint32_t> knownShaderMask{};
    std::atomic<std::uint32_t> foreignShaderMask{};
    std::atomic<std::uint32_t> foreignScopeRejectMask{};
    std::atomic<std::uint32_t> foreignScopeRegisteredMask{};
    std::atomic<std::int32_t> lastPresentFailure{S_OK};
    std::atomic<std::int32_t> lastRenewalResult{S_OK};
};

extern AtomicEvidence g_evidence;
// Set before any hook that reports.
void SetGraphicsDiagnosticSinks(const GraphicsDiagnosticSinks& sinks) noexcept;
// These two write at once: a game that crashes while it starts, or after its graphics card was
// reset, never reaches the next lifecycle report. nativeChain is the one that presents.
void ReportCreatedOutput(HRESULT result, ID3D11Device* device, IDXGISwapChain* nativeChain) noexcept;
void ReportLostDevice(ID3D11Device* device) noexcept;
void RecordFailure(GraphicsObservationFailure value) noexcept;
// A foreign pixel shader took this pass through an engine pass scope.
void RecordForeignPass(RenoDxShaderPass pass) noexcept;
// An unknown shader bound inside an engine pass scope found no whole stock set to join.
void RecordForeignScopeRejection(NativeImageSpacePass scope, std::uint32_t registeredPasses) noexcept;
// A scene-target candidate whose creating call did not return into the game image; the first caller is kept.
void RecordRejectedPromotion(const void* caller) noexcept;
// A stock shader bound inside an engine pass scope is evidence for the pass that scope maps to.
void RecordScopeStockPass(NativeImageSpacePass scope, RenoDxShaderPass pass) noexcept;
[[nodiscard]] std::optional<RenoDxShaderPass> ScopeStockPass(NativeImageSpacePass scope) noexcept;
void RecordAbiException() noexcept;
// Whether this loaded module took over CreateSwapChain of the adapter's factory.
[[nodiscard]] bool ModuleCreatesSwapChains(const wchar_t* module, IDXGIAdapter* adapter) noexcept;
// The caller's descriptor fields let a skipped-candidate warning name its blocker.
void RecordHdrCandidateDecision(HdrCandidateDecision decision,
    const DXGI_SWAP_CHAIN_DESC& description) noexcept;
// The created format names a lower layer that replaced the requested R10 chain.
void RecordHdrCandidateRejection(HdrCandidateRejection rejection, HRESULT result,
    IDXGISwapChain* swapChain) noexcept;

struct PipboyScreenViewObservation
{
    std::uint64_t frame{};
    D3D11_TEXTURE2D_DESC texture{};
    DXGI_FORMAT format{};
    UINT dimension{}, mip{}, mipCount{};
};
struct PipboyScreenResources
{
    PipboyScreenObservation state;
    Microsoft::WRL::ComPtr<IUnknown> producerIdentity;
    PipboyScreenViewObservation producerInput, producerOutput, consumerInput;
    std::array<std::uint64_t, 6> rejections{};
    std::uint64_t producerResourceChanges{};
    const char* status{"Off"};
};
extern PipboyScreenResources g_pipboyScreen;
extern std::atomic<std::uint64_t> g_pipboyRetiredContext;
extern std::atomic<std::uint64_t> g_pipboyWatchedContext;


void StopPipboyScreenObservation(const char*) noexcept;
void ObservePipboyScreenDraw(ID3D11DeviceContext*, const DrawObservation&) noexcept;

} // namespace fo4hdr
