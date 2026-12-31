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
        (void)swapChain->GetFullscreenState(&record->renewal.sized, nullptr);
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

// The size stays the same, so the game keeps the texture it draws on.
static bool RenewNativeBuffers(const SwapChainRecord& record, IDXGISwapChain* swapChain)
{
    DXGI_SWAP_CHAIN_DESC native{};
    if (!g_presentation.presentationProxy || FAILED(swapChain->GetDesc(&native))) return false;
    ReleasePresentationTarget();
    // Direct3D can defer destroying the released view, which would still hold its buffer.
    g_rendererDevice.activeContext->Flush();
    const auto resized = GuardOwnedWork(E_FAIL, [&]() {
        return InvokeCapturedNext(record.nextResizeBuffers, swapChain, native.BufferCount,
            native.BufferDesc.Width, native.BufferDesc.Height, native.BufferDesc.Format, native.Flags);
    });
    g_evidence.lastRenewalResult.store(resized, std::memory_order_relaxed);
    // After a failed resize this takes whatever buffer the chain still has.
    if (RestorePresentationTarget(swapChain, g_rendererDevice.activeDevice) && SUCCEEDED(resized))
        g_evidence.bufferRenewalCount.fetch_add(1, std::memory_order_relaxed);
    return SUCCEEDED(resized);
}

// After a switch into or out of fullscreen, Windows refuses every frame of a flip chain until its
// buffers are resized or a second switch undoes the first, and in exclusive fullscreen the game
// never asks for that resize. The state decides as well as the refusal, because a layer below can
// report a refused frame as presented, as NVIDIA's Streamline does.
static void RenewBuffersWhenNeeded(SwapChainRecord& record, IDXGISwapChain* swapChain)
{
    auto& renewal = record.renewal;
    auto fullscreen = renewal.sized;
    (void)swapChain->GetFullscreenState(&fullscreen, nullptr);
    g_evidence.fullscreen.store(fullscreen != FALSE, std::memory_order_relaxed);
    // Without the facade the game itself holds the chain's buffers.
    if (swapChain != g_presentation.applicationFacadeChain) return;
    const bool switched = fullscreen != renewal.sized;
    if (!switched && !renewal.refused) return;
    // A refusal can have another cause, and what blocks a resize can go, so the same attempt is
    // made again once a second.
    const auto now = GetTickCount64();
    if (fullscreen == renewal.tried && now - renewal.triedAt < 1000) return;
    renewal.tried = fullscreen;
    renewal.triedAt = now;
    if (!RenewNativeBuffers(record, swapChain)) return;
    renewal.sized = fullscreen;
    // Right after a switch a resize may come too early, so a refusal now is answered at once.
    if (switched) renewal.triedAt = 0;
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
    record.renewal.refused = result == DXGI_ERROR_INVALID_CALL;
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
        (void)GuardOwnedWork(false, [&]() {
            RenewBuffersWhenNeeded(*record, swapChain);
            return true;
        });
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
