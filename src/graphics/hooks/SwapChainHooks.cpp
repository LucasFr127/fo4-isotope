// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SwapChainHooks.hpp"

#include "ContextHooks.hpp"
#include "HookRecords.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../FrameTrace.hpp"
#include "../LiveSettings.hpp"
#include "../PresentFrame.hpp"
#include "../RendererLifetime.hpp"
#include "../passes/UpscaledGrainPass.hpp"
#include "../resources/PresentationResources.hpp"

#include <wrl/client.h>
#include <algorithm>
#include <bit>
#include <utility>

namespace fo4hdr {

using Microsoft::WRL::ComPtr;

static void RetireSwapChainGeneration(SwapChainRecord& owner) noexcept
{
    owner.ownsRendererClaim = false;
    RetireLostDeviceGeneration();
}

// Owned work around a forwarded call: a throw is recorded and yields the fallback, so
// the forwarded call and the bookkeeping after it still run.
template <class Result, class Work>
static Result GuardOwnedWork(Result fallback, Work&& work) noexcept
{
    return InvokeNoexceptBoundary<Result>(fallback, std::forward<Work>(work),
        []() noexcept { RecordAbiException(); });
}

ULONG STDMETHODCALLTYPE HookSwapChainRelease(IDXGISwapChain* swapChain) noexcept
{
    return InvokeNoexceptBoundary<ULONG>(1, [=]() {
        auto* record = FindSwapChain(swapChain);
        if (record == nullptr || record->nextRelease == nullptr)
            return ForwardUnrecorded<SwapChainRelease>(1UL, HookAt(kRelease, &HookSwapChainRelease),
                swapChain);
        const auto generation = record->identity.Generation();
        const auto remaining = InvokeCapturedNext(record->nextRelease,
            swapChain);
        if (remaining == 0)
        {
            if (g_presentation.applicationFacadeChain == swapChain)
                g_presentation.applicationFacadeChain = nullptr;
            record->applicationFp16Facade = false;
            if (record->ownsRendererClaim) RetireFrameTrace();
            (void)record->identity.Retire(swapChain, generation);
        }
        return remaining;
    }, []() noexcept { RecordAbiException(); });
}

struct SwapChainResize
{
    IDXGISwapChain* swapChain;
    UINT bufferCount;
    UINT width;
    UINT height;
    DXGI_FORMAT format;
    UINT flags;
    SwapChainRecord* record{};

    HRESULT ForwardOriginal() const
    {
        return InvokeCapturedNext(record->nextResizeBuffers, swapChain,
            bufferCount, width, height, format, flags);
    }

    void BeginOwnedResize() const
    {
        g_evidence.resizeCount.fetch_add(1, std::memory_order_relaxed);
        (void)g_lifecycle.BeginResize();
        if (g_presentation.swapChain3) (void)SetColorSpace(false);
        ResetResources(true);
        g_referenceHealthy = true;
        g_productionHealthy = true;
    }

    bool HdrResizeRequested() const
    {
        return record->applicationFp16Facade ||
            (HdrPathRequested() && record->developerHdrDescriptor);
    }

    bool ResourceRebuildFailed() const
    {
        return record->developerHdrDescriptor && g_referenceHealthy &&
            !EnsureWideGamutResources(swapChain, g_rendererDevice.activeDevice, g_rendererDevice.activeContext);
    }

    // BeginOwnedResize cleared the presentation size; it follows the new buffers on success.
    void ReadResizedDimensions() const
    {
        DXGI_SWAP_CHAIN_DESC actual{};
        if (SUCCEEDED(swapChain->GetDesc(&actual)))
        {
            g_presentation.width = actual.BufferDesc.Width;
            g_presentation.height = actual.BufferDesc.Height;
        }
    }

    void RebuildHdrResources() const
    {
        ReadResizedDimensions();
        if (ResourceRebuildFailed())
            RecordProductionResourceFailure(swapChain);
    }

    // SDR and hosted chains keep the game's format, but the stages that check their draws
    // against the presentation size still need the new one.
    HRESULT ResizeGameFormat() const
    {
        const auto result = ForwardOriginal();
        if (SUCCEEDED(result)) ReadResizedDimensions();
        return result;
    }

    HRESULT ResizeHdr() const
    {
        const auto hdrCount = bufferCount == 0 ? 0 : std::max<UINT>(2, bufferCount);
        const auto result = InvokeCapturedNext(record->nextResizeBuffers, swapChain,
            hdrCount, width, height, DXGI_FORMAT_R10G10B10A2_UNORM, flags);
        if (FAILED(result)) g_referenceHealthy = false;
        if (SUCCEEDED(result)) RebuildHdrResources();
        return result;
    }

    static bool DeviceLost(HRESULT result)
    {
        return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET;
    }

    void RecordResizeFailure(HRESULT result) const
    {
        if (DeviceLost(result) && record->ownsRendererClaim)
        {
            RecordFailure(GraphicsObservationFailure::deviceLost);
            RetireSwapChainGeneration(*record);
        }
        else
        {
            g_referenceHealthy = false;
            RecordFailure(GraphicsObservationFailure::referenceRenderFailed);
        }
    }

    HRESULT Complete(HRESULT result) const
    {
        (void)g_lifecycle.CompleteResize(SUCCEEDED(result), false);
        if (FAILED(result))
        {
            RecordResizeFailure(result);
            return result;
        }
        BeginPublishedHeartbeatGeneration();
        return result;
    }

    HRESULT Run()
    {
        record = FindSwapChain(swapChain);
        if (record == nullptr || record->nextResizeBuffers == nullptr)
            return ForwardUnrecorded<ResizeBuffers>(E_FAIL,
                HookAt(kSwapChainResizeBuffers, &HookResizeBuffers),
                swapChain, bufferCount, width, height, format, flags);
        if (!record->ownsRendererClaim) return ForwardOriginal();
        BeginOwnedResize();
        // A throw from the next ResizeBuffers still completes the owned resize, as a failure.
        return Complete(GuardOwnedWork(E_FAIL, [this]() {
            return HdrResizeRequested() ? ResizeHdr() : ResizeGameFormat();
        }));
    }
};


HRESULT STDMETHODCALLTYPE HookResizeBuffers(
    IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height,
    DXGI_FORMAT format, UINT flags) noexcept
{
    return InvokeNoexceptBoundary<HRESULT>(E_FAIL, [=]() {
        return SwapChainResize{swapChain, bufferCount, width, height, format, flags}.Run();
    }, []() noexcept { RecordAbiException(); });
}

bool ForeignPresentHookAbove(const SwapChainRecord& record, IDXGISwapChain* swapChain) noexcept
{
    const auto* table = record.shadow.data();
    return AtomicPointerLoad(reinterpret_cast<void* const*>(swapChain)) != static_cast<const void*>(table) ||
        AtomicPointerLoad(table + kSwapChainPresent) != reinterpret_cast<void*>(&HookPresent);
}

// Two pointer loads per owned HDR Present; the latch keeps the store one-time.
static void NotePresentHookConflict(const SwapChainRecord& record, IDXGISwapChain* swapChain) noexcept
{
    if (!g_evidence.presentHookConflict.load(std::memory_order_relaxed) &&
        ForeignPresentHookAbove(record, swapChain))
        g_evidence.presentHookConflict.store(true, std::memory_order_relaxed);
}

bool PrepareOwnedPresent(const SwapChainRecord& record, UINT flags) noexcept
{
    return record.ownsRendererClaim && (flags & DXGI_PRESENT_TEST) == 0;
}

// After a switch into or out of fullscreen, Windows refuses every frame of a flip chain until its
// buffers are resized, which the game never asks for in exclusive fullscreen. The size stays the
// same here, so the game keeps the texture it draws on.
static void RenewNativeBuffers(const SwapChainRecord& record, IDXGISwapChain* swapChain)
{
    DXGI_SWAP_CHAIN_DESC native{};
    if (!g_presentation.presentationProxy || FAILED(swapChain->GetDesc(&native))) return;
    ReleasePresentationTarget();
    // A released view keeps its buffer until the context is flushed.
    g_rendererDevice.activeContext->Flush();
    const auto resized = GuardOwnedWork(E_FAIL, [&]() {
        return InvokeCapturedNext(record.nextResizeBuffers, swapChain, native.BufferCount,
            native.BufferDesc.Width, native.BufferDesc.Height, native.BufferDesc.Format, native.Flags);
    });
    // A failed resize leaves the old buffers in the chain.
    if (RestorePresentationTarget(swapChain, g_rendererDevice.activeDevice) && SUCCEEDED(resized))
        g_evidence.bufferRenewalCount.fetch_add(1, std::memory_order_relaxed);
}

static void RenewRefusedChain(SwapChainRecord& record, IDXGISwapChain* swapChain, HRESULT result)
{
    if (SUCCEEDED(result)) record.refusedPresents = 0;
    // Without the facade the game itself holds the chain's buffers.
    if (result != DXGI_ERROR_INVALID_CALL || swapChain != g_presentation.applicationFacadeChain) return;
    // Only a resize can end these refusals, so the attempts get rarer but never stop.
    if (std::has_single_bit(++record.refusedPresents)) RenewNativeBuffers(record, swapChain);
}

static void RecordFailedPresent(HRESULT result) noexcept
{
    // A Present that may not wait is repeated by its caller.
    if (SUCCEEDED(result) || result == DXGI_ERROR_WAS_STILL_DRAWING) return;
    g_evidence.failedPresentCount.fetch_add(1, std::memory_order_relaxed);
    g_evidence.lastPresentFailure.store(result, std::memory_order_relaxed);
}

static void CompleteOwnedPresent(SwapChainRecord& record, IDXGISwapChain* swapChain,
    bool rendered, HRESULT result)
{
    const bool deviceLost = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET;
    RecordFailedPresent(result);
    // Unknown query state is per frame; open scopes last until their End, or age out.
    if (auto* context = FindContext(g_rendererDevice.activeContext))
        context->computeQueries.RetireFrame();
    if (deviceLost)
    {
        RecordFailure(GraphicsObservationFailure::deviceLost);
        if (record.ownsRendererClaim) RetireSwapChainGeneration(record);
    }
    const bool presenting = !deviceLost && record.ownsRendererClaim;
    CompletePresentFrame(rendered, presenting);
    if (!presenting) return;
    RenewRefusedChain(record, swapChain, result);
    EndUpscaledGrainFrame(swapChain);
    PollFrameTraceHotkey(swapChain);
}

static HRESULT InvokeLowerPresent(const SwapChainRecord& record, IDXGISwapChain* swapChain,
    UINT syncInterval, UINT flags)
{
    const ScopedLowerPresent lower;
    return InvokeCapturedNext(record.nextPresent, swapChain, syncInterval, flags);
}

HRESULT STDMETHODCALLTYPE HookPresent(
    IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) noexcept
{
    return InvokeNoexceptBoundary<HRESULT>(E_FAIL, [=]() {
        auto* record = FindSwapChain(swapChain);
        if (record == nullptr || record->nextPresent == nullptr)
            return ForwardUnrecorded<Present>(E_FAIL, HookAt(kSwapChainPresent, &HookPresent),
                swapChain, syncInterval, flags);
        if (record->ownsRendererClaim && record->developerHdrDescriptor)
            NotePresentHookConflict(*record, swapChain);
        if (record->ownsRendererClaim)
            TraceFramePresent(swapChain, FrameTraceKind::nativePresent, {syncInterval, flags});
        if (!PrepareOwnedPresent(*record, flags))
        {
            const auto result = InvokeLowerPresent(*record, swapChain, syncInterval, flags);
            if (record->ownsRendererClaim)
                TraceFramePresent(swapChain, FrameTraceKind::presentResult, {syncInterval, flags, result});
            return result;
        }
        // The frame's own work never decides the Present or its result.
        const bool rendered = GuardOwnedWork(false, [&]() {
            return PreparePresentFrame(swapChain, record->developerHdrDescriptor);
        });
        TraceFramePresent(swapChain, FrameTraceKind::nextPresent, {syncInterval, flags});
        const auto result = GuardOwnedWork(E_FAIL, [&]() {
            return InvokeLowerPresent(*record, swapChain, syncInterval, flags);
        });
        TraceFramePresent(swapChain, FrameTraceKind::presentResult, {syncInterval, flags, result});
        (void)GuardOwnedWork(false, [&]() {
            CompleteOwnedPresent(*record, swapChain, rendered, result);
            return true;
        });
        return result;
    }, []() noexcept { RecordAbiException(); });
}

} // namespace fo4hdr
