// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "GraphicsDiagnostics.hpp"
#include "DisplayDiscovery.hpp"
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
#include <functional>
#include <iterator>
#include <span>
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
GraphicsDiagnosticSinks g_sinks;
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
    // An earlier creation's rejection says nothing about this one.
    g_evidence.hdrCandidateRejection.store(
        static_cast<std::uint8_t>(HdrCandidateRejection::none), std::memory_order_relaxed);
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
    snapshot.requested = g_evidence.requested.load();
    snapshot.initialized = g_evidence.initialized.load();
    snapshot.productionActive = g_evidence.productionActive.load();
    snapshot.hdrChainActive = g_evidence.hdrChainActive.load();
    snapshot.hdrColorSpaceActive = g_evidence.hdrColorSpaceActive.load();
    snapshot.fullscreen = g_evidence.fullscreen.load();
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
    snapshot.replacementDrawn = g_observedQualifiedDrawThread.load() != 0;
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

bool ModuleCreatesSwapChains(const wchar_t* module, IDXGIAdapter* adapter) noexcept
{
    Microsoft::WRL::ComPtr<IDXGIFactory> factory;
    if (adapter == nullptr || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;
    constexpr std::size_t kCreateSwapChain{10};
    const auto creator = (*reinterpret_cast<const std::uintptr_t* const*>(factory.Get()))[kCreateSwapChain];
    const auto image = LoadedPe32PlusImage(GetModuleHandleW(module));
    return creator - reinterpret_cast<std::uintptr_t>(image.data()) < image.size();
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

struct StatusCounter
{
    std::string_view name;
    std::uint64_t value{};
};

// One that the line does not name is zero.
void AppendCounters(std::string& line, std::span<const StatusCounter> counters)
{
    for (const auto& [name, value] : counters)
        if (value != 0) std::format_to(std::back_inserter(line), " {}={}", name, value);
}

[[nodiscard]] std::string Utf8(const wchar_t* text)
{
    std::array<char, 512> utf8{};
    (void)WideCharToMultiByte(
        CP_UTF8, 0, text, -1, utf8.data(), static_cast<int>(utf8.size()) - 1, nullptr, nullptr);
    return utf8.data();
}

// Each fallback gave one attempt up.
[[nodiscard]] bool Hdr10ChainInUse(const GraphicsObservationSnapshot& graphics) noexcept
{
    return graphics.hdrCreationAttemptCount > graphics.hdrCreationFallbackCount;
}

[[nodiscard]] std::string OutputName(const GraphicsObservationSnapshot& graphics)
{
    if (graphics.hostedHdrActive) return "hosted-hdr";
    if (graphics.sdrModeReason != SdrModeReason::none)
        return std::format("sdr reason={}", SdrModeReasonName(graphics.sdrModeReason));
    return Hdr10ChainInUse(graphics) ? "hdr10" : "unchanged";
}

[[nodiscard]] std::string FormatDevice(ID3D11Device* device)
{
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    LARGE_INTEGER driver{};
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)))
    {
        (void)adapter->GetDesc(&description);
        (void)adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver);
    }
    const auto level = static_cast<std::uint32_t>(device->GetFeatureLevel());
    return std::format("graphics adapter=\"{}\" driver={}.{}.{}.{} feature_level={}.{}", Utf8(description.Description),
        HIWORD(driver.HighPart), LOWORD(driver.HighPart), HIWORD(driver.LowPart), LOWORD(driver.LowPart),
        level >> 12, (level >> 8) & 0xF);
}

// Present reads the display through the same cache, so this moves that work ahead and adds none. A
// window on no monitor is left to it, because a failed read holds the next one back for a second.
[[nodiscard]] bool ReadDisplay(HWND window) noexcept
{
    if (CurrentDisplayCapabilities().known) return true;
    return MonitorFromWindow(window, MONITOR_DEFAULTTONULL) != nullptr && RefreshDisplayCapabilities(window);
}

void AppendDisplay(std::string& line, HWND window)
{
    if (!ReadDisplay(window))
    {
        line += " display=unknown";
        return;
    }
    const auto& capabilities = CurrentDisplayCapabilities();
    const auto& display = capabilities.description;
    std::format_to(std::back_inserter(line),
        " display=\"{}\" display_hdr={} display_peak_nits={:.0f} display_full_frame_nits={:.0f}",
        Utf8(capabilities.friendlyName.data()), display.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
        display.MaxLuminance, display.MaxFullFrameLuminance);
}

[[nodiscard]] std::string FormatOutput(const GraphicsObservationSnapshot& graphics, IDXGISwapChain* nativeChain)
{
    DXGI_SWAP_CHAIN_DESC chain{};
    if (nativeChain != nullptr) (void)nativeChain->GetDesc(&chain);
    auto line = std::format("graphics output={} failure={} size={}x{} windowed={} swap_effect={} buffers={} flags={:#x}",
        OutputName(graphics), GraphicsObservationFailureName(graphics.failure), chain.BufferDesc.Width,
        chain.BufferDesc.Height, chain.Windowed != FALSE, static_cast<std::uint32_t>(chain.SwapEffect),
        chain.BufferCount, chain.Flags);
    AppendDisplay(line, chain.OutputWindow);
    // Its effects get the finished HDR10 image and distort it.
    if (FindLoadedModuleExport("ReShadeVersion") != nullptr) line += " reshade=true";
    return line;
}

// All of the status line but its frame counts, so that a change in it is news.
[[nodiscard]] std::string FormatRendererState(const GraphicsObservationSnapshot& graphics)
{
    auto line = std::format("renderer output={} failure={}", OutputName(graphics),
        GraphicsObservationFailureName(graphics.failure));
    const std::array states{
        // The chain stays HDR10 when Windows HDR is turned off during the game, and shows SDR.
        std::pair{" hdr_color_space=false", Hdr10ChainInUse(graphics) && !graphics.hdrColorSpaceActive},
        // The game creates its chain in a window and switches afterwards.
        std::pair{" fullscreen=true", graphics.fullscreen},
        std::pair{" live_settings_thread_compatible=false", !graphics.liveSettingsThreadCompatible}};
    for (const auto& [text, applies] : states)
        if (applies) line += text;
    if (graphics.d3dIatDisplaced) line += std::format(" d3d_iat_displaced={}", ModuleOffsetName(GraphicsImportTarget()));
    if (g_configuration.highPrecision)
        line += std::format(" high_precision=true promoted={}", graphics.promotedResourceCount);
    // A healthy session leaves these at zero.
    const std::array exceptions{
        StatusCounter{"fallbacks", graphics.hdrCreationFallbackCount},
        StatusCounter{"shadow_failures", graphics.deviceShadowInstallFailureCount},
        StatusCounter{"protection_restore_failures", graphics.protectionRestoreFailureCount},
        StatusCounter{"abi_exceptions", graphics.abiExceptionCount},
        StatusCounter{"resizes", graphics.resizeCount},
        StatusCounter{"buffer_renewals", graphics.bufferRenewalCount},
        StatusCounter{"failed_presents", graphics.failedPresentCount},
        StatusCounter{"heartbeat_invalid_frames", graphics.heartbeatInvalidFrameCount},
        StatusCounter{"unpaired_scene_producers", graphics.unpairedSceneProducerCount},
        StatusCounter{"color_domain_mismatches", graphics.colorDomainMismatchCount},
        StatusCounter{"taa_missing_proxy_draws", graphics.temporalMissingProxyDrawCount},
        StatusCounter{"taa_output_rejections", graphics.temporalOutputRejectedCount},
        StatusCounter{"reference_render_failures", graphics.referenceRenderFailureCount}};
    AppendCounters(line, exceptions);
    if (graphics.failedPresentCount != 0)
        line += std::format(" present_hr={:#x}", static_cast<std::uint32_t>(graphics.lastPresentFailure));
    if (FAILED(graphics.lastRenewalResult))
        line += std::format(" renewal_hr={:#x}", static_cast<std::uint32_t>(graphics.lastRenewalResult));
    return line;
}

[[nodiscard]] std::string FormatFrameCounts(const GraphicsObservationSnapshot& graphics)
{
    auto line = std::format(" presents={} replacement_drawn={} pixel_shader_calls={}", graphics.presentCount,
        graphics.replacementDrawn, graphics.pixelShaderCreateCount);
    // Only its own HDR10 output knows how a frame went out. A host may show in HDR what counts as SDR here.
    if (Hdr10ChainInUse(graphics))
        line += std::format(" hdr_frames={} sdr_frames={} qualified_scene_frames={} taa_frames={}",
            graphics.hdrFrameCount, graphics.sdrFallbackFrameCount, graphics.qualifiedSceneFrameCount,
            graphics.temporalAaFrameCount);
    return line;
}

void AppendDeveloperCounters(std::string& line, const GraphicsObservationSnapshot& graphics)
{
    AppendCounters(line, std::array{
        StatusCounter{"gameplay_ready", graphics.gameplayReady},
        StatusCounter{"hdr_active", graphics.hdrChainActive},
        StatusCounter{"heartbeat", graphics.heartbeatReady},
        StatusCounter{"paused", graphics.presentationPaused},
        StatusCounter{"production_mode", graphics.productionActive},
        StatusCounter{"device_calls", graphics.deviceCreateCount},
        StatusCounter{"device_next_calls", graphics.deviceNextCallCount},
        StatusCounter{"device_successes", graphics.successfulDeviceCreateCount},
        StatusCounter{"device_shadows", graphics.deviceShadowCount},
        StatusCounter{"device_retires", graphics.deviceShadowRetireCount},
        StatusCounter{"known", graphics.knownPixelShaderCreateCount},
        StatusCounter{"unknown", graphics.unknownPixelShaderCreateCount},
        StatusCounter{"hdr_attempts", graphics.hdrCreationAttemptCount},
        StatusCounter{"fallback_successes", graphics.hdrCreationFallbackSuccessCount},
        StatusCounter{"backbuffer_proxies", graphics.presentationProxyCreateCount},
        StatusCounter{"backbuffer_redirects", graphics.presentationRedirectCount},
        StatusCounter{"generation", graphics.resourceGeneration},
        StatusCounter{"color_domain_generation", graphics.colorDomainGeneration},
        StatusCounter{"color_domain", static_cast<std::uint64_t>(graphics.colorDomain)},
        StatusCounter{"game_reset_epoch", graphics.gameResetEpoch},
        StatusCounter{"heartbeat_incomplete_frames", graphics.heartbeatIncompleteFrameCount},
        StatusCounter{"taa_draws", graphics.temporalAaDrawCount},
        StatusCounter{"taa_unqualified_draws", graphics.temporalUnqualifiedDrawCount},
        StatusCounter{"taa_proxy_draws", graphics.temporalProxyDrawCount},
        StatusCounter{"taa_bypass_frames", graphics.temporalAaBypassFrameCount},
        StatusCounter{"production_operator_draws", graphics.productionOperatorDrawCount},
        StatusCounter{"production_frames", graphics.productionFrameCount},
        StatusCounter{"performance_active_path", graphics.performanceRequested && graphics.performanceActivePath},
        StatusCounter{"performance_cpu_samples", graphics.performanceCpuMeasuredSamples},
        StatusCounter{"performance_gpu_samples", graphics.performanceGpuMeasuredSamples},
        StatusCounter{"performance_cpu_complete", graphics.performanceCpuComplete},
        StatusCounter{"performance_gpu_complete", graphics.performanceGpuComplete},
        StatusCounter{"performance_cpu_budget", graphics.performanceCpuBudgetPassed},
        StatusCounter{"performance_gpu_budget", graphics.performanceGpuBudgetPassed},
        StatusCounter{"performance_cpu_p95_ns", graphics.performanceCpuP95Nanoseconds},
        StatusCounter{"performance_cpu_p99_ns", graphics.performanceCpuP99Nanoseconds},
        StatusCounter{"performance_gpu_p95_ns", graphics.performanceGpuP95Nanoseconds},
        StatusCounter{"performance_gpu_p99_ns", graphics.performanceGpuP99Nanoseconds}});
}

void ReportRendererStatus(const GraphicsObservationSnapshot& graphics, bool checkpoint)
{
    // ReportCreatedOutput has already told what is known before the first frame.
    if (!checkpoint && graphics.presentCount == 0) return;
    static std::atomic<std::size_t> reported{};
    static std::atomic<GraphicsObservationFailure> warned{GraphicsObservationFailure::none};
    auto line = FormatRendererState(graphics);
    const auto state = std::hash<std::string>{}(line);
    const bool news = reported.exchange(state, std::memory_order_acq_rel) != state;
    if (!news && !checkpoint) return;
    line += FormatFrameCounts(graphics);
    if (g_configuration.developerMode) AppendDeveloperCounters(line, graphics);
    // The failure stays in every line, and is a warning only in the first.
    const bool failed = graphics.failure != GraphicsObservationFailure::none &&
        warned.exchange(graphics.failure, std::memory_order_acq_rel) != graphics.failure;
    (failed ? g_sinks.warning : g_sinks.info)(line);
}

// The passes that joined the mask since the last report.
[[nodiscard]] std::string NewPassNames(std::uint32_t mask, std::atomic<std::uint32_t>& reported)
{
    const auto newlyObserved = mask & ~reported.exchange(mask, std::memory_order_acq_rel);
    std::string names;
    const auto append = [&](const auto& descriptors) {
        for (const auto& descriptor : descriptors)
            if ((newlyObserved & RenoDxShaderBit(descriptor.pass)) != 0)
                names.append(names.empty() ? "" : ",").append(descriptor.name);
    };
    append(kRenoDxFallout4Shaders);
    append(kManifestShaders);
    return names;
}

void ReportNewShaders(const GraphicsObservationSnapshot& graphics)
{
    static std::atomic<std::uint32_t> reportedShaderMask{}, reportedForeignMask{};
    const auto known = NewPassNames(graphics.knownShaderMask, reportedShaderMask);
    const auto foreign = NewPassNames(graphics.foreignShaderMask, reportedForeignMask);
    if (!known.empty()) g_sinks.info(std::format("known_shader pass={}", known));
    if (!foreign.empty()) g_sinks.info(std::format("foreign_pass pass={}", foreign));
}

void ReportForeignScopeRejections(const GraphicsObservationSnapshot& graphics)
{
    constexpr auto firstEffectScope = static_cast<std::size_t>(NativeImageSpacePass::temporalAa);
    static std::atomic<std::uint32_t> reportedScopes{};
    const auto rejected = graphics.foreignScopeRejectMask;
    const auto newlyRejected = rejected & ~reportedScopes.exchange(rejected, std::memory_order_acq_rel);
    for (std::size_t scope = 1; scope < kScopeNames.size(); ++scope)
        if ((newlyRejected & (std::uint32_t{1} << scope)) != 0)
            g_sinks.warning(std::format("foreign_pass_rejected scope={} registered_passes={:#x} reason={}",
                kScopeNames[scope], graphics.foreignScopeRegisteredMask,
                scope < firstEffectScope ? "incomplete-or-ambiguous-stock-set" : "stock-pass-not-registered"));
}

std::string_view PassName(std::optional<RenoDxShaderPass> pass) noexcept
{
    const auto* descriptor = pass ? FindShaderDescriptor(*pass) : nullptr;
    return descriptor ? descriptor->name : std::string_view{"none"};
}

// A stock shader bound inside a scope confirms or contradicts the pass that scope gives a foreign one.
void ReportScopeStockPasses(const GraphicsObservationSnapshot& graphics)
{
    static std::array<std::atomic<bool>, kScopeNames.size()> reported{};
    for (std::size_t index = 1; index < kScopeNames.size(); ++index)
    {
        const auto scope = static_cast<NativeImageSpacePass>(index);
        const auto bound = ScopeStockPass(scope);
        if (!bound || reported[index].exchange(true)) continue;
        const auto expected = ResolveNativeImageSpacePass(scope, graphics.knownShaderMask);
        if (expected == bound && !g_configuration.developerMode) continue;
        g_sinks.info(std::format("engine_pass_stock scope={} bound={} expected={} match={}", kScopeNames[index],
            PassName(bound), PassName(expected), expected == bound));
    }
}

// Other modules' own scene-sized targets are rejected in healthy sessions too, so
// only a session that promoted nothing names its first rejected caller: the module
// the game's calls passed through.
void ReportRejectedPromotion(const GraphicsObservationSnapshot& graphics)
{
    static std::atomic<bool> reported{};
    const auto caller = g_evidence.rejectedPromotionCaller.load(std::memory_order_relaxed);
    if (caller == 0 || graphics.promotedResourceCount != 0) return;
    if (reported.exchange(true)) return;
    g_sinks.warning(std::format("scene_promotion_rejected caller={} textures={}",
        ModuleOffsetName(reinterpret_cast<const void*>(caller)),
        g_evidence.rejectedPromotionCount.load(std::memory_order_relaxed)));
}

// A created format other than R10 names a lower layer that replaced the chain.
void ReportRejectedHdr(const GraphicsObservationSnapshot& graphics)
{
    if (graphics.hdrCandidateRejection == HdrCandidateRejection::none) return;
    g_sinks.warning(std::format("renderer hdr_active=false reason=hdr-candidate-rejected stage={} "
                                "result={:#x} created_format={} "
                                "hint=turn-off-other-hdr-mods-or-update-the-graphics-driver",
        HdrCandidateRejectionName(graphics.hdrCandidateRejection),
        static_cast<std::uint32_t>(graphics.candidateCreateResult), graphics.candidateCreatedFormat));
}

// A log that cannot be written never changes what the renderer does.
template <class Report>
void GuardReport(Report report) noexcept
{
    if (g_sinks.info == nullptr || g_sinks.warning == nullptr) return;
    try { report(); }
    catch (...) { ::OutputDebugStringA("FO4Isotope: renderer reporting failed.\n"); }
}

} // namespace

void SetGraphicsDiagnosticSinks(const GraphicsDiagnosticSinks& sinks) noexcept
{
    g_sinks = sinks;
    SetFrameTraceAutoReportSink(sinks.info);
}

void ReportCreatedOutput(HRESULT result, ID3D11Device* device, IDXGISwapChain* nativeChain) noexcept
{
    GuardReport([&] {
        const auto graphics = ReadGraphicsObservation();
        ReportRejectedHdr(graphics);
        if (FAILED(result) || device == nullptr)
            return g_sinks.warning(std::format(
                "graphics device_created=false result={:#x}", static_cast<std::uint32_t>(result)));
        g_sinks.info(FormatDevice(device));
        g_sinks.info(FormatOutput(graphics, nativeChain));
    });
}

void ReportLostDevice(ID3D11Device* device) noexcept
{
    if (device == nullptr) return;
    GuardReport([device] {
        g_sinks.warning(std::format("graphics device_lost=true reason={:#x}",
            static_cast<std::uint32_t>(device->GetDeviceRemovedReason())));
    });
}

void ReportGraphicsLifecycle(bool checkpoint) noexcept
{
    GuardReport([checkpoint] {
        ReportFrameTrace(g_sinks.info);
        const auto graphics = ReadGraphicsObservation();
        // A warning has already told why there is no renderer.
        if (!graphics.initialized) return;
        ReportNewShaders(graphics);
        ReportForeignScopeRejections(graphics);
        ReportScopeStockPasses(graphics);
        ReportRejectedPromotion(graphics);
        ReportRendererStatus(graphics, checkpoint);
        if (!checkpoint) return;
        ReportSharedUi(g_sinks.info);
        ReportWeatherResponseDrops(g_sinks.info);
    });
}

} // namespace fo4hdr
