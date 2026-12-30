// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "GraphicsDiagnostics.hpp"
#include "FrameTrace.hpp"
#include "LutProfileBindings.hpp"
#include "SharedUiFrame.hpp"
#include "ShaderRegistry.hpp"
#include "hooks/DeviceHooks.hpp"
#include "FO4Isotope/hooks/PeIat.hpp"
#include <algorithm>
#include <utility>
#include "RendererLifetime.hpp"
#include "HostedPresentation.hpp"
#include "LiveSettings.hpp"
#include <array>
#include <format>
#include <string>
#include <string_view>

namespace fo4hdr {
AtomicEvidence g_evidence;

namespace {
// Indexed by NativeImageSpacePass.
constexpr std::array<std::string_view, 10> kScopeNames{"none", "tonemap-cinematic", "tonemap-cinematic-fade", "lut",
    "temporal-aa", "temporal-aa-pipboy", "temporal-aa-power-armor-pipboy", "bokeh-dof-blend", "distant-blur", "fxaa"};
static_assert(kScopeNames.size() == static_cast<std::size_t>(NativeImageSpacePass::fxaa) + 1);
// The stock pass bound first inside each engine pass scope, as pass + 1, or 0 before any.
std::array<std::atomic<std::uint8_t>, kScopeNames.size()> g_scopeStockPasses{};
} // namespace

void RecordScopeStockPass(NativeImageSpacePass scope, RenoDxShaderPass pass) noexcept
{
    const auto index = static_cast<std::size_t>(scope);
    if (index == 0 || index >= g_scopeStockPasses.size()) return;
    g_scopeStockPasses[index].store(static_cast<std::uint8_t>(static_cast<std::uint8_t>(pass) + 1),
        std::memory_order_relaxed);
}

std::optional<RenoDxShaderPass> ScopeStockPass(NativeImageSpacePass scope) noexcept
{
    const auto index = static_cast<std::size_t>(scope);
    const auto stored = index < g_scopeStockPasses.size() ?
        g_scopeStockPasses[index].load(std::memory_order_relaxed) : std::uint8_t{};
    if (stored == 0) return std::nullopt;
    return static_cast<RenoDxShaderPass>(stored - 1);
}

void RecordFailure(GraphicsObservationFailure value) noexcept
{
    g_evidence.failure.store(
        static_cast<std::uint32_t>(value), std::memory_order_release);
}

void RecordForeignPass(RenoDxShaderPass pass) noexcept
{
    g_evidence.foreignShaderMask.fetch_or(RenoDxShaderBit(pass), std::memory_order_relaxed);
}

void RecordForeignScopeRejection(NativeImageSpacePass scope, std::uint32_t registeredPasses) noexcept
{
    g_evidence.foreignScopeRegisteredMask.store(registeredPasses, std::memory_order_relaxed);
    g_evidence.foreignScopeRejectMask.fetch_or(
        std::uint32_t{1} << static_cast<std::uint8_t>(scope), std::memory_order_relaxed);
}

void RecordRejectedPromotion(const void* caller) noexcept
{
    g_evidence.rejectedPromotionCount.fetch_add(1, std::memory_order_relaxed);
    std::uintptr_t none{};
    (void)g_evidence.rejectedPromotionCaller.compare_exchange_strong(
        none, reinterpret_cast<std::uintptr_t>(caller), std::memory_order_relaxed);
}

void RecordAbiException() noexcept
{
    g_evidence.abiExceptionCount.fetch_add(1, std::memory_order_relaxed);
    RecordFailure(GraphicsObservationFailure::abiException);
}

void RecordHdrCandidateDecision(HdrCandidateDecision decision,
    const DXGI_SWAP_CHAIN_DESC& description) noexcept
{
    g_evidence.candidateWindowed.store(description.Windowed != FALSE, std::memory_order_relaxed);
    g_evidence.candidateSwapEffect.store(description.SwapEffect, std::memory_order_relaxed);
    g_evidence.candidateSwapChainFlags.store(description.Flags, std::memory_order_relaxed);
    g_evidence.hdrCandidateDecision.store(static_cast<std::uint8_t>(decision),
        std::memory_order_release);
}

void RecordHdrCandidateRejection(HdrCandidateRejection rejection, HRESULT result,
    IDXGISwapChain* swapChain) noexcept
{
    DXGI_SWAP_CHAIN_DESC created{};
    if (swapChain != nullptr) (void)swapChain->GetDesc(&created);
    g_evidence.candidateCreateResult.store(result, std::memory_order_relaxed);
    g_evidence.candidateCreatedFormat.store(created.BufferDesc.Format, std::memory_order_relaxed);
    g_evidence.hdrCandidateRejection.store(static_cast<std::uint8_t>(rejection),
        std::memory_order_release);
}


namespace
{
void ReadActivationSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.compiledIn = true;
    snapshot.requested = g_evidence.requested.load();
    snapshot.initialized = g_evidence.initialized.load();
    snapshot.developerReferenceRequested = g_evidence.referenceRequested.load();
    snapshot.productionRequested = g_evidence.productionRequested.load();
    snapshot.productionActive = g_evidence.productionActive.load();
    snapshot.hdrChainActive = g_evidence.hdrChainActive.load();
    snapshot.hdrColorSpaceActive = g_evidence.hdrColorSpaceActive.load();
    snapshot.heartbeatReady = g_evidence.heartbeatReady.load();
    snapshot.gameplayReady = g_evidence.gameplayReady.load();
    snapshot.gameResetEpoch = g_evidence.gameResetEpoch.load();
    snapshot.presentationPaused = g_evidence.presentationPaused.load();
    snapshot.performanceRequested = g_evidence.performanceRequested.load();
    snapshot.performanceActivePath = g_evidence.performanceActivePath.load();
    snapshot.performanceCpuComplete = g_evidence.performanceCpuComplete.load();
    snapshot.performanceGpuComplete = g_evidence.performanceGpuComplete.load();
    snapshot.performanceCpuBudgetPassed = g_evidence.performanceCpuBudgetPassed.load();
    snapshot.performanceGpuBudgetPassed = g_evidence.performanceGpuBudgetPassed.load();
}

void ReadOwnershipSnapshot(GraphicsObservationSnapshot& snapshot, HookOwnershipState health) noexcept
{
    snapshot.d3dIatOwned = health == HookOwnershipState::owned;
    snapshot.d3dIatDisplaced = health == HookOwnershipState::ownershipLost;
    snapshot.hdrCandidateDecision =
        static_cast<HdrCandidateDecision>(g_evidence.hdrCandidateDecision.load());
    snapshot.candidateWindowed = g_evidence.candidateWindowed.load();
    snapshot.candidateSwapEffect = g_evidence.candidateSwapEffect.load();
    snapshot.candidateSwapChainFlags = g_evidence.candidateSwapChainFlags.load();
    snapshot.hdrCandidateRejection =
        static_cast<HdrCandidateRejection>(g_evidence.hdrCandidateRejection.load());
    snapshot.candidateCreateResult = g_evidence.candidateCreateResult.load();
    snapshot.candidateCreatedFormat = g_evidence.candidateCreatedFormat.load();
    snapshot.sdrModeReason = ReportedSdrModeReason();
    snapshot.hostedHdrActive = g_hostedHdrActive.load(std::memory_order_acquire);
    snapshot.hostedHdrAvailable = g_hostedState.available.load(std::memory_order_acquire);
    snapshot.rendererInstalled = g_evidence.rendererInstalled.load();
    snapshot.enbDetected = g_evidence.enbDetected.load();
    snapshot.presentHookConflict = g_evidence.presentHookConflict.load();
    snapshot.liveSettingsThreadCompatible = g_liveSettingsThreadCompatible.load();
    snapshot.qualifiedDrawThreadId = g_observedQualifiedDrawThread.load();
    snapshot.presentThreadId = g_observedPresentThread.load();
    snapshot.failure = static_cast<GraphicsObservationFailure>( g_evidence.failure.load());
}

void ReadDeviceCountersSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.deviceCreateCount = g_evidence.deviceCreateCount.load();
    snapshot.deviceNextCallCount = g_evidence.deviceNextCallCount.load();
    snapshot.successfulDeviceCreateCount = g_evidence.successfulDeviceCreateCount.load();
    snapshot.deviceShadowCount = g_evidence.deviceShadowCount.load();
    snapshot.deviceShadowRetireCount = g_evidence.deviceShadowRetireCount.load();
    snapshot.deviceShadowInstallFailureCount = g_evidence.deviceShadowInstallFailureCount.load();
    snapshot.pixelShaderCreateCount = g_evidence.pixelShaderCreateCount.load();
    snapshot.knownPixelShaderCreateCount = g_evidence.knownPixelShaderCreateCount.load();
    snapshot.unknownPixelShaderCreateCount = g_evidence.unknownPixelShaderCreateCount.load();
    snapshot.protectionRestoreFailureCount = g_evidence.protectionRestoreFailureCount.load();
    snapshot.abiExceptionCount = g_evidence.abiExceptionCount.load();
    snapshot.hdrCreationAttemptCount = g_evidence.hdrCreationAttemptCount.load();
    snapshot.hdrCreationFallbackCount = g_evidence.hdrCreationFallbackCount.load();
    snapshot.hdrCreationFallbackSuccessCount = g_evidence.hdrCreationFallbackSuccessCount.load();
}

void ReadPresentationCountersSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.promotedResourceCount = g_evidence.promotedResourceCount.load();
    snapshot.presentationProxyCreateCount = g_evidence.presentationProxyCreateCount.load();
    snapshot.presentationRedirectCount = g_evidence.presentationRedirectCount.load();
    snapshot.presentCount = g_evidence.presentCount.load();
    snapshot.failedPresentCount = g_evidence.failedPresentCount.load();
    snapshot.bufferRenewalCount = g_evidence.bufferRenewalCount.load();
    snapshot.resizeCount = g_evidence.resizeCount.load();
    snapshot.hdrFrameCount = g_evidence.hdrFrameCount.load();
    snapshot.sdrFallbackFrameCount = g_evidence.sdrFallbackFrameCount.load();
    snapshot.heartbeatReadyFrameCount = g_evidence.heartbeatReadyFrameCount.load();
    snapshot.heartbeatIncompleteFrameCount = g_evidence.heartbeatIncompleteFrameCount.load();
    snapshot.unpairedSceneProducerCount = g_evidence.unpairedSceneProducerCount.load();
    snapshot.heartbeatInvalidFrameCount = g_evidence.heartbeatInvalidFrameCount.load();
    snapshot.qualifiedSceneFrameCount = g_evidence.qualifiedSceneFrameCount.load();
}

void ReadSceneCountersSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.temporalAaDrawCount = g_evidence.temporalAaDrawCount.load();
    snapshot.temporalUnqualifiedDrawCount = g_evidence.temporalUnqualifiedDrawCount.load();
    snapshot.temporalProxyDrawCount = g_evidence.temporalProxyDrawCount.load();
    snapshot.temporalMissingProxyDrawCount = g_evidence.temporalMissingProxyDrawCount.load();
    snapshot.temporalAaFrameCount = g_evidence.temporalAaFrameCount.load();
    snapshot.temporalAaBypassFrameCount = g_evidence.temporalAaBypassFrameCount.load();
    snapshot.temporalOutputRejectedCount = g_evidence.temporalOutputRejectedCount.load();
    snapshot.referenceRenderFailureCount = g_evidence.referenceRenderFailureCount.load();
    snapshot.productionOperatorDrawCount = g_evidence.productionOperatorDrawCount.load();
    snapshot.productionFrameCount = g_evidence.productionFrameCount.load();
}

void ReadPerformanceCountersSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.performanceCpuMeasuredSamples = g_evidence.performanceCpuMeasuredSamples.load();
    snapshot.performanceGpuMeasuredSamples = g_evidence.performanceGpuMeasuredSamples.load();
    snapshot.performanceCpuP95Nanoseconds = g_evidence.performanceCpuP95Nanoseconds.load();
    snapshot.performanceCpuP99Nanoseconds = g_evidence.performanceCpuP99Nanoseconds.load();
    snapshot.performanceGpuP95Nanoseconds = g_evidence.performanceGpuP95Nanoseconds.load();
    snapshot.performanceGpuP99Nanoseconds = g_evidence.performanceGpuP99Nanoseconds.load();
}

void ReadResourceStateSnapshot(GraphicsObservationSnapshot& snapshot) noexcept
{
    snapshot.resourceGeneration = g_evidence.resourceGeneration.load();
    snapshot.colorDomainGeneration = g_evidence.colorDomainGeneration.load();
    snapshot.colorDomainMismatchCount = g_evidence.colorDomainMismatchCount.load();
    snapshot.colorDomain = static_cast<LinearColorDomain>( g_evidence.colorDomain.load());
    snapshot.knownShaderMask = g_evidence.knownShaderMask.load();
    snapshot.foreignShaderMask = g_evidence.foreignShaderMask.load();
    snapshot.foreignScopeRejectMask = g_evidence.foreignScopeRejectMask.load();
    snapshot.foreignScopeRegisteredMask = g_evidence.foreignScopeRegisteredMask.load();
    snapshot.lastKnownShaderCrc32 = g_evidence.lastKnownShaderCrc32.load();
    snapshot.lastDeviceResult = g_evidence.lastDeviceResult.load();
    snapshot.lastPixelShaderResult = g_evidence.lastPixelShaderResult.load();
    snapshot.lastPresentFailure = g_evidence.lastPresentFailure.load();
    snapshot.lastRenewalResult = g_evidence.lastRenewalResult.load();
}

}  // namespace

GraphicsObservationSnapshot ReadGraphicsObservation() noexcept
{
    const auto health = GraphicsImportHealth();
    GraphicsObservationSnapshot snapshot{};
    ReadActivationSnapshot(snapshot);
    ReadOwnershipSnapshot(snapshot, health);
    ReadDeviceCountersSnapshot(snapshot);
    ReadPresentationCountersSnapshot(snapshot);
    ReadSceneCountersSnapshot(snapshot);
    ReadPerformanceCountersSnapshot(snapshot);
    ReadResourceStateSnapshot(snapshot);
    return snapshot;
}

bool SkippedByMenuFramework() noexcept
{
    // The framework keeps the function its hook calls next. Finding d3d11.dll's own export there
    // tells a build that drops the hooks below it from one that calls them.
    static const bool skipped = GraphicsImportHealth() == HookOwnershipState::ownershipLost &&
        ImageHoldsPointer(LoadedPe32PlusImage(GetModuleHandleW(L"F4SEMenuFramework.dll")),
            reinterpret_cast<const void*>(GetProcAddress(
                GetModuleHandleW(L"d3d11.dll"), "D3D11CreateDeviceAndSwapChain")));
    return skipped;
}

const char* GraphicsObservationFailureName(GraphicsObservationFailure value) noexcept
{
    constexpr std::array names{
        std::pair{GraphicsObservationFailure::none, "none"},
        std::pair{GraphicsObservationFailure::imageUnavailable, "image-unavailable"},
        std::pair{GraphicsObservationFailure::importUnavailable, "import-unavailable"},
        std::pair{GraphicsObservationFailure::uncallableTarget, "uncallable-target"},
        std::pair{GraphicsObservationFailure::iatInstallFailed, "iat-install-failed"},
        std::pair{GraphicsObservationFailure::selfReferentialNext, "self-referential-next"},
        std::pair{GraphicsObservationFailure::registryBusy, "registry-busy"},
        std::pair{GraphicsObservationFailure::registryExhausted, "registry-exhausted"},
        std::pair{GraphicsObservationFailure::protectionRestoreFailed, "protection-restore-failed"},
        std::pair{GraphicsObservationFailure::deviceShadowFailed, "device-shadow-failed"},
        std::pair{GraphicsObservationFailure::distinctInterfaceIdentity, "distinct-interface-identity"},
        std::pair{GraphicsObservationFailure::abiException, "abi-exception"},
        std::pair{GraphicsObservationFailure::descriptorUnavailable, "descriptor-unavailable"},
        std::pair{GraphicsObservationFailure::hdrAttemptFailed, "hdr-attempt-failed"},
        std::pair{GraphicsObservationFailure::swapChainShadowFailed, "swap-chain-shadow-failed"},
        std::pair{GraphicsObservationFailure::contextShadowFailed, "context-shadow-failed"},
        std::pair{GraphicsObservationFailure::shaderCreationFailed, "shader-creation-failed"},
        std::pair{GraphicsObservationFailure::resourceCreationFailed, "resource-creation-failed"},
        std::pair{GraphicsObservationFailure::colorSpaceUnsupported, "color-space-unsupported"},
        std::pair{GraphicsObservationFailure::colorSpaceRejected, "color-space-rejected"},
        std::pair{GraphicsObservationFailure::requiredHeartbeatMissing, "required-heartbeat-missing"},
        std::pair{GraphicsObservationFailure::temporalOutputUnavailable, "temporal-output-unavailable"},
        std::pair{GraphicsObservationFailure::referenceRenderFailed, "reference-render-failed"},
        std::pair{GraphicsObservationFailure::colorDomainMismatch, "color-domain-mismatch"},
        std::pair{GraphicsObservationFailure::deviceLost, "device-lost"},
        std::pair{GraphicsObservationFailure::sdrBindingFailed, "sdr-binding-failed"}
    };
    const auto found = std::ranges::find(names, value, &decltype(names)::value_type::first);
    return found == names.end() ? "unknown" : found->second;
}

const char* HdrCandidateRejectionName(HdrCandidateRejection rejection) noexcept
{
    constexpr std::array names{
        std::pair{HdrCandidateRejection::none, "none"},
        std::pair{HdrCandidateRejection::creationFailed, "creation"},
        std::pair{HdrCandidateRejection::descriptorChanged, "descriptor"},
        std::pair{HdrCandidateRejection::outputUnavailable, "output"},
        std::pair{HdrCandidateRejection::colorSpaceRejected, "color-space"},
        std::pair{HdrCandidateRejection::shadersUnavailable, "shaders"}
    };
    const auto found = std::ranges::find(names, rejection, &decltype(names)::value_type::first);
    return found == names.end() ? "unknown" : found->second;
}

using Microsoft::WRL::ComPtr;

PipboyScreenResources g_pipboyScreen;
std::atomic<std::uint64_t> g_pipboyRetiredContext{};
std::atomic<std::uint64_t> g_pipboyWatchedContext{};
void StopPipboyScreenObservation(const char* reason) noexcept
{
    g_pipboyWatchedContext.store(0, std::memory_order_release);
    g_pipboyScreen.state.Stop();
    g_pipboyScreen.producerIdentity.Reset();
    g_pipboyScreen.status = reason;
}

bool PipboyTextureMatches(const D3D11_TEXTURE2D_DESC& d) noexcept
{
    const std::array layout{d.Width, d.Height, d.MipLevels, d.ArraySize,
        d.SampleDesc.Count, d.SampleDesc.Quality};
    constexpr std::array expectedLayout{876U, 700U, 1U, 1U, 1U, 0U};
    return layout == expectedLayout && d.Format == DXGI_FORMAT_R8G8B8A8_UNORM;
}

bool ReadPipboyScreenResource(ID3D11Resource* resource,
    PipboyScreenViewObservation& observed, ComPtr<IUnknown>& identity) noexcept
{
    ComPtr<ID3D11Texture2D> texture;
    if (!resource) return false;
    if (FAILED(resource->QueryInterface(IID_PPV_ARGS(&texture))) ||
        FAILED(resource->QueryInterface(IID_PPV_ARGS(&identity)))) return false;
    texture->GetDesc(&observed.texture);
    return PipboyTextureMatches(observed.texture);
}

struct PipboyDrawObservation
{
    ID3D11DeviceContext* context;
    PipboyScreenResources& p;
    bool producer;
    PipboyScreenViewObservation& input;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11Resource> resource;
    ComPtr<IUnknown> inputIdentity;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<IUnknown> outputIdentity;
    ComPtr<ID3D11Predicate> predicate;

    void Reject(std::size_t index, const char* reason) noexcept
    {
        ++p.state.rejectedDraws;
        ++p.rejections[index];
        p.status = reason;
        if (producer) p.producerIdentity.Reset();
    }

    bool InputDescriptorMatches() const noexcept
    {
        return input.format == DXGI_FORMAT_R8G8B8A8_UNORM &&
            input.dimension == D3D11_SRV_DIMENSION_TEXTURE2D && input.mip == 0 &&
            (input.mipCount == 1 || input.mipCount == UINT(-1));
    }

    bool OutputDescriptorMatches() const noexcept
    {
        const auto& output = p.producerOutput;
        return output.format == DXGI_FORMAT_R8G8B8A8_UNORM &&
            output.dimension == D3D11_RTV_DIMENSION_TEXTURE2D && output.mip == 0;
    }

    void ReadInputDescriptor() noexcept
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        srv->GetDesc(&sd);
        input.format = sd.Format;
        input.dimension = sd.ViewDimension;
        if (sd.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D)
        {
            input.mip = sd.Texture2D.MostDetailedMip;
            input.mipCount = sd.Texture2D.MipLevels;
        }
    }

    void ReadOutputDescriptor() noexcept
    {
        D3D11_RENDER_TARGET_VIEW_DESC rd{};
        rtv->GetDesc(&rd);
        auto& output = p.producerOutput;
        output.frame = g_frame;
        output.format = rd.Format;
        output.dimension = rd.ViewDimension;
        if (rd.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D) output.mip = rd.Texture2D.MipSlice;
    }

    bool ReadInput() noexcept
    {

        context->PSGetShaderResources(producer ? 0 : 4, 1, &srv);
        if (!srv) { Reject(0, "Rejected: missing SRV"); return false; }
        ReadInputDescriptor();
        srv->GetResource(&resource);
        const bool inputResource = ReadPipboyScreenResource(resource.Get(), input, inputIdentity);
        if (!inputResource || !InputDescriptorMatches())
        { Reject(1, "Rejected: SRV descriptor/resource"); return false; }
        return true;
    }

    void ObserveConsumer() noexcept
    {
        const bool matched = p.producerIdentity && p.producerIdentity.Get() == inputIdentity.Get();
        p.state.Consumer(g_frame, matched, p.producerIdentity != nullptr);
        p.status = matched ? "Observed: consumer uses latest producer resource" :
            (p.producerIdentity ? "Observed: consumer resource differs from latest producer" :
                "Pending: consumer precedes an observed producer");
    }

    bool ReadOutput() noexcept
    {

        context->OMGetRenderTargets(1, &rtv, nullptr);
        if (!rtv) { Reject(2, "Rejected: missing RTV0"); return false; }
        ReadOutputDescriptor();
        auto& output = p.producerOutput;
        resource.Reset();

        rtv->GetResource(&resource);
        const bool outputResource = ReadPipboyScreenResource(resource.Get(), output, outputIdentity);
        if (!outputResource || !OutputDescriptorMatches())
        { Reject(3, "Rejected: RTV descriptor/resource"); return false; }
        if (outputIdentity.Get() == inputIdentity.Get())
        { Reject(4, "Rejected: producer input aliases output"); return false; }
        return true;
    }

    void CompleteProducer() noexcept
    {

        BOOL predicateValue{};
        context->GetPredication(&predicate, &predicateValue);
        if (predicate) { Reject(5, "Rejected: predicated producer"); return; }
        PublishProducer();
    }

    void PublishProducer() noexcept
    {
        // Native Draw calls leave bindings unchanged. Observe after forwarding so
        // a consumer earlier next frame can refer to the completed producer draw.
        // This retains object lineage only: other writes and complete draw coverage
        // are not tracked, so the match never authorizes a color transformation.
        if (p.producerIdentity && p.producerIdentity.Get() != outputIdentity.Get())
            ++p.producerResourceChanges;
        p.producerIdentity = std::move(outputIdentity);
        p.state.Producer(g_frame);
        p.status = "Observed: completed producer submission";
    }

    void Observe() noexcept
    {
        input = {};
        input.frame = g_frame;
        if (producer) p.producerOutput = {};
        if (!ReadInput()) return;
        if (!producer)
        {
            ObserveConsumer();
            return;
        }
        if (!ReadOutput()) return;
        CompleteProducer();
    }
};
bool PipboyRendererReady() noexcept
{
    return g_configuration.developerMode && g_referenceHealthy &&
        g_gameplayReadyApplied.load(std::memory_order_acquire) &&
        g_evidence.hdrColorSpaceActive.load(std::memory_order_acquire);
}

bool PipboySessionRetired(const DrawObservation& record, const PipboyScreenResources& p) noexcept
{
    return !PipboyRendererReady() ||
        g_pipboyRetiredContext.load(std::memory_order_acquire) == p.state.contextGeneration ||
        !p.state.Matches(g_evidence.resourceGeneration.load(std::memory_order_acquire),
            record.generation);
}

bool ReadPipboyShaderRole(ID3D11PixelShader* shader, PipboyScreenShader& role) noexcept
{
    UINT size = sizeof(role);
    if (!shader) return false;
    if (FAILED(shader->GetPrivateData(kPipboyScreenShaderRole, &size, &role))) return false;
    return size == sizeof(role) &&
        (role == PipboyScreenShader::producer || role == PipboyScreenShader::consumer);
}
bool ValidatePipboySession(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    auto& p = g_pipboyScreen;
    if (!p.state.requested) return false;
    if (context != g_rendererDevice.activeContext || !record.immediate) return false;
    if (PipboySessionRetired(record, p))
    {
        StopPipboyScreenObservation("Stopped: lifecycle or generation changed");
        return false;
    }
    return true;
}

void ObservePipboyShaderRole(ID3D11DeviceContext* context, PipboyScreenResources& p,
    PipboyScreenShader role) noexcept
{
    const bool producer = role == PipboyScreenShader::producer;
    auto& input = producer ? p.producerInput : p.consumerInput;
    PipboyDrawObservation observation{context, p, producer, input};
    observation.Observe();
}

void ObservePipboyScreenDraw(ID3D11DeviceContext* context,
    const DrawObservation& record) noexcept
{
    if (g_pipboyWatchedContext.load(std::memory_order_acquire) == 0) return;
    // The UI and retained identity belong to the presenting thread. Foreign
    // callbacks must not even read their non-atomic session state.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    if (!ValidatePipboySession(context, record)) return;
    auto& p = g_pipboyScreen;
    ComPtr<ID3D11PixelShader> shader;
    context->PSGetShader(&shader, nullptr, nullptr);
    PipboyScreenShader role{};
    if (!ReadPipboyShaderRole(shader.Get(), role)) return;

    ObservePipboyShaderRole(context, p, role);
}

namespace {

[[nodiscard]] std::array<std::uint64_t, 32> LifecycleCounters(
    const fo4hdr::GraphicsObservationSnapshot& graphics) noexcept
{
    return {
        graphics.deviceCreateCount,
        graphics.deviceShadowCount,
        graphics.pixelShaderCreateCount,
        graphics.knownPixelShaderCreateCount,
        graphics.unknownPixelShaderCreateCount,
        graphics.abiExceptionCount,
        graphics.presentationProxyCreateCount,
        graphics.presentationRedirectCount,
        graphics.presentCount,
        graphics.hdrFrameCount,
        graphics.sdrFallbackFrameCount,
        graphics.heartbeatReadyFrameCount,
        graphics.heartbeatIncompleteFrameCount,
        graphics.heartbeatInvalidFrameCount,
        graphics.temporalAaDrawCount,
        graphics.temporalUnqualifiedDrawCount,
        graphics.temporalProxyDrawCount,
        graphics.temporalMissingProxyDrawCount,
        graphics.temporalAaFrameCount,
        graphics.temporalAaBypassFrameCount,
        graphics.temporalOutputRejectedCount,
        graphics.referenceRenderFailureCount,
        graphics.resourceGeneration,
        graphics.colorDomainGeneration,
        graphics.colorDomainMismatchCount,
        static_cast<std::uint64_t>(graphics.colorDomain),
        graphics.gameResetEpoch,
        graphics.performanceCpuMeasuredSamples,
        graphics.performanceGpuMeasuredSamples,
        graphics.qualifiedDrawThreadId,
        graphics.presentThreadId,
        (static_cast<std::uint64_t>(graphics.gameplayReady) << 3) |
            (static_cast<std::uint64_t>(graphics.hdrChainActive) << 2) |
            (static_cast<std::uint64_t>(graphics.hdrColorSpaceActive) << 1) |
            static_cast<std::uint64_t>(graphics.presentationPaused)
    };
}

[[nodiscard]] bool ShouldReportLifecycle(const fo4hdr::GraphicsObservationSnapshot& graphics) noexcept
{
    static std::array<std::atomic<std::uint64_t>, 32> lastCounters{};
    static std::atomic<bool> reported{};
    const auto currentCounters = LifecycleCounters(graphics);
    bool changed{};
    for (std::size_t index = 0; index < lastCounters.size(); ++index)
        changed |= lastCounters[index].exchange(currentCounters[index],
            std::memory_order_acq_rel) != currentCounters[index];
    return !reported.exchange(true) || changed;
}
[[nodiscard]] std::string FormatRendererDeviceStatus(
    const fo4hdr::GraphicsObservationSnapshot& graphics)
{
    return std::format(
        "renderer compiled_in={} requested={} reference_requested={} initialized={} gameplay_ready={} "
        "hdr_active={} hdr_color_space={} heartbeat={} paused={} failure={} d3d_iat_owned={} d3d_iat_displaced={} "
        "device_calls={} device_next_calls={} device_successes={} device_shadows={} device_retires={} "
        "shadow_failures={} pixel_shader_calls={} known={} unknown={} known_mask={:#x} last_known_crc32={:#010x} "
        "device_hr={:#x} shader_hr={:#x} protection_restore_failures={} abi_exceptions={}",
        graphics.compiledIn,
        graphics.requested,
        graphics.developerReferenceRequested,
        graphics.initialized,
        graphics.gameplayReady,
        graphics.hdrChainActive,
        graphics.hdrColorSpaceActive,
        graphics.heartbeatReady,
        graphics.presentationPaused,
        fo4hdr::GraphicsObservationFailureName(graphics.failure),
        graphics.d3dIatOwned,
        graphics.d3dIatDisplaced,
        graphics.deviceCreateCount,
        graphics.deviceNextCallCount,
        graphics.successfulDeviceCreateCount,
        graphics.deviceShadowCount,
        graphics.deviceShadowRetireCount,
        graphics.deviceShadowInstallFailureCount,
        graphics.pixelShaderCreateCount,
        graphics.knownPixelShaderCreateCount,
        graphics.unknownPixelShaderCreateCount,
        graphics.knownShaderMask,
        graphics.lastKnownShaderCrc32,
        static_cast<std::uint32_t>(graphics.lastDeviceResult),
        static_cast<std::uint32_t>(graphics.lastPixelShaderResult),
        graphics.protectionRestoreFailureCount,
        graphics.abiExceptionCount);
}

[[nodiscard]] std::string FormatRendererFrameStatus(
    const fo4hdr::GraphicsObservationSnapshot& graphics)
{
    return std::format(
        " hdr_attempts={} fallbacks={} fallback_successes={} high_precision={} promoted={} "
        "backbuffer_proxies={} backbuffer_redirects={} presents={} failed_presents={} present_hr={:#x} "
        "buffer_renewals={} renewal_hr={:#x} resizes={} hdr_frames={} sdr_frames={} generation={} "
        "color_domain_generation={} color_domain_mismatches={} color_domain={} game_reset_epoch={} "
        "heartbeat_ready_frames={} heartbeat_incomplete_frames={} heartbeat_invalid_frames={} "
        "unpaired_scene_producers={} "
        "qualified_scene_frames={} taa_draws={} taa_unqualified_draws={} taa_proxy_draws={} "
        "taa_missing_proxy_draws={} taa_frames={} taa_bypass_frames={} taa_output_rejections={} "
        "reference_render_failures={} production_mode={}",
        graphics.hdrCreationAttemptCount,
        graphics.hdrCreationFallbackCount,
        graphics.hdrCreationFallbackSuccessCount,
        g_configuration.highPrecision,
        graphics.promotedResourceCount,
        graphics.presentationProxyCreateCount,
        graphics.presentationRedirectCount,
        graphics.presentCount,
        graphics.failedPresentCount,
        static_cast<std::uint32_t>(graphics.lastPresentFailure),
        graphics.bufferRenewalCount,
        static_cast<std::uint32_t>(graphics.lastRenewalResult),
        graphics.resizeCount,
        graphics.hdrFrameCount,
        graphics.sdrFallbackFrameCount,
        graphics.resourceGeneration,
        graphics.colorDomainGeneration,
        graphics.colorDomainMismatchCount,
        static_cast<std::uint32_t>(graphics.colorDomain),
        graphics.gameResetEpoch,
        graphics.heartbeatReadyFrameCount,
        graphics.heartbeatIncompleteFrameCount,
        graphics.heartbeatInvalidFrameCount,
        graphics.unpairedSceneProducerCount,
        graphics.qualifiedSceneFrameCount,
        graphics.temporalAaDrawCount,
        graphics.temporalUnqualifiedDrawCount,
        graphics.temporalProxyDrawCount,
        graphics.temporalMissingProxyDrawCount,
        graphics.temporalAaFrameCount,
        graphics.temporalAaBypassFrameCount,
        graphics.temporalOutputRejectedCount,
        graphics.referenceRenderFailureCount,
        graphics.productionActive);
}

[[nodiscard]] std::string FormatRendererPerformanceStatus(
    const fo4hdr::GraphicsObservationSnapshot& graphics)
{
    return std::format(
        " production_requested={} production_operator_draws={} production_frames={} performance_requested={} "
        "performance_path={} performance_cpu_samples={} performance_gpu_samples={} performance_cpu_complete={} "
        "performance_gpu_complete={} performance_cpu_budget={} performance_gpu_budget={} performance_cpu_p95_ns={} "
        "performance_cpu_p99_ns={} performance_gpu_p95_ns={} performance_gpu_p99_ns={}",
        graphics.productionRequested,
        graphics.productionOperatorDrawCount,
        graphics.productionFrameCount,
        graphics.performanceRequested,
        graphics.performanceActivePath ? "active" : "disabled-boundary",
        graphics.performanceCpuMeasuredSamples,
        graphics.performanceGpuMeasuredSamples,
        graphics.performanceCpuComplete,
        graphics.performanceGpuComplete,
        graphics.performanceCpuBudgetPassed,
        graphics.performanceGpuBudgetPassed,
        graphics.performanceCpuP95Nanoseconds,
        graphics.performanceCpuP99Nanoseconds,
        graphics.performanceGpuP95Nanoseconds,
        graphics.performanceGpuP99Nanoseconds);
}

void ReportRendererStatus(const fo4hdr::GraphicsObservationSnapshot& graphics, GraphicsDiagnosticSink sink)
{
    sink(std::format("{}{}{}", FormatRendererDeviceStatus(graphics),
        FormatRendererFrameStatus(graphics), FormatRendererPerformanceStatus(graphics)));
    sink(std::format(
        "live_settings thread_compatible={} "
        "qualified_draw_thread={} present_thread={}",
        graphics.liveSettingsThreadCompatible,
        graphics.qualifiedDrawThreadId,
        graphics.presentThreadId));

}

template <class Report>
void ReportNewPasses(std::uint32_t mask, std::atomic<std::uint32_t>& reported, Report report)
{
    const auto newlyObserved = mask & ~reported.exchange(mask, std::memory_order_acq_rel);
    const auto reportFrom = [&](const auto& descriptors) {
        for (const auto& descriptor : descriptors)
            if ((newlyObserved & fo4hdr::RenoDxShaderBit(descriptor.pass)) != 0) report(descriptor);
    };
    reportFrom(fo4hdr::kRenoDxFallout4Shaders);
    reportFrom(fo4hdr::kManifestShaders);
}

void ReportNewShaders(const fo4hdr::GraphicsObservationSnapshot& graphics, GraphicsDiagnosticSink sink)
{
    static std::atomic<std::uint32_t> reportedShaderMask{}, reportedForeignMask{};
    ReportNewPasses(graphics.knownShaderMask, reportedShaderMask, [sink](const auto& descriptor) {
        sink(std::format(
            "known_shader pass={} crc32={:#010x} "
            "scene_input_slot={} domain={}",
            descriptor.name,
            descriptor.crc32,
            descriptor.sceneInputSlot,
            descriptor.crc32 != 0 ? "renodx-raw-dxbc-crc32" : "runtime-manifest-dxbc-hash"));
    });
    ReportNewPasses(graphics.foreignShaderMask, reportedForeignMask, [sink](const auto& descriptor) {
        sink(std::format("foreign_pass pass={} source=engine-image-space-scope", descriptor.name));
    });
}

void ReportForeignScopeRejections(const fo4hdr::GraphicsObservationSnapshot& graphics, GraphicsDiagnosticSink sink)
{
    constexpr auto firstEffectScope = static_cast<std::size_t>(NativeImageSpacePass::temporalAa);
    static std::atomic<std::uint32_t> reportedScopes{};
    const auto rejected = graphics.foreignScopeRejectMask;
    const auto newlyRejected = rejected & ~reportedScopes.exchange(rejected, std::memory_order_acq_rel);
    for (std::size_t scope = 1; scope < kScopeNames.size(); ++scope)
        if ((newlyRejected & (std::uint32_t{1} << scope)) != 0)
            sink(std::format("foreign_pass_rejected scope={} registered_passes={:#x} reason={}", kScopeNames[scope],
                graphics.foreignScopeRegisteredMask,
                scope < firstEffectScope ? "incomplete-or-ambiguous-stock-set" : "stock-pass-not-registered"));
}

std::string_view PassName(std::optional<RenoDxShaderPass> pass) noexcept
{
    const auto* descriptor = pass ? FindShaderDescriptor(*pass) : nullptr;
    return descriptor ? descriptor->name : std::string_view{"none"};
}

// A stock shader bound inside a scope confirms or contradicts the pass that scope gives a foreign one.
void ReportScopeStockPasses(const fo4hdr::GraphicsObservationSnapshot& graphics, GraphicsDiagnosticSink sink)
{
    static std::array<std::atomic<bool>, kScopeNames.size()> reported{};
    for (std::size_t index = 1; index < kScopeNames.size(); ++index)
    {
        const auto scope = static_cast<NativeImageSpacePass>(index);
        const auto bound = ScopeStockPass(scope);
        if (!bound || reported[index].exchange(true)) continue;
        const auto expected = ResolveNativeImageSpacePass(scope, graphics.knownShaderMask);
        sink(std::format("engine_pass_stock scope={} bound={} expected={} match={}", kScopeNames[index],
            PassName(bound), PassName(expected), expected == bound));
    }
}

// Other modules' own scene-sized targets are rejected in healthy sessions too, so
// only a session that promoted nothing names its first rejected caller: the module
// the game's calls passed through.
void ReportRejectedPromotion(const fo4hdr::GraphicsObservationSnapshot& graphics, GraphicsDiagnosticSink sink)
{
    static std::atomic<bool> reported{};
    const auto caller = g_evidence.rejectedPromotionCaller.load(std::memory_order_relaxed);
    if (caller == 0 || graphics.promotedResourceCount != 0) return;
    if (reported.exchange(true)) return;
    sink(std::format("scene_promotion_rejected caller={} textures={}",
        ModuleOffsetName(reinterpret_cast<const void*>(caller)),
        g_evidence.rejectedPromotionCount.load(std::memory_order_relaxed)));
}

} // namespace

void ReportGraphicsLifecycle(GraphicsDiagnosticSink sink) noexcept
{
    if (sink == nullptr) return;
    try
    {
        ReportFrameTrace(sink);
        const auto graphics = fo4hdr::ReadGraphicsObservation();
        if (!ShouldReportLifecycle(graphics)) return;
        ReportRendererStatus(graphics, sink);
        ReportSharedUi(sink);
        ReportWeatherResponseDrops(sink);
        ReportNewShaders(graphics, sink);
        ReportForeignScopeRejections(graphics, sink);
        ReportScopeStockPasses(graphics, sink);
        ReportRejectedPromotion(graphics, sink);
    }
    catch (...)
    {
        ::OutputDebugStringA("FO4Isotope: lifecycle diagnostics failed.\n");
    }
}

} // namespace fo4hdr
