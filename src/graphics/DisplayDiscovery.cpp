// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "DisplayDiscovery.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"

#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <optional>
#include <span>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;
HMONITOR g_activeMonitor{};
std::atomic<int> g_activeDisplayHdrState{-1};
DisplayCapabilities g_displayCapabilities;
ComPtr<IDXGIFactory1> g_displayFactory;
HMONITOR g_displayDiscoveryMonitor{};
ULONGLONG g_displayRetryAfter{};
const DisplayCapabilities* g_displayOverride{};
std::optional<double> g_usableReportedPeakNits;

[[nodiscard]] constexpr std::uint64_t DisplayIntersectionArea(
    RECT window, RECT display) noexcept
{
    const auto width = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(std::min(window.right, display.right)) -
        std::max(window.left, display.left));
    const auto height = std::max<std::int64_t>(0,
        static_cast<std::int64_t>(std::min(window.bottom, display.bottom)) -
        std::max(window.top, display.top));
    return static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
}
static_assert(DisplayIntersectionArea({-1920, 0, 100, 1080},
    {-1920, 0, 0, 1080}) == 2073600);
static_assert(DisplayIntersectionArea({-1920, 0, 100, 1080},
    {0, 0, 1920, 1080}) == 108000);
static_assert(DisplayIntersectionArea({0, 0, 100, 100},
    {100, 0, 200, 100}) == 0);
static_assert(DisplayIntersectionArea({-200, -200, -100, -100},
    {0, 0, 100, 100}) == 0);

const DISPLAYCONFIG_PATH_INFO* FindDisplayPath(std::span<const DISPLAYCONFIG_PATH_INFO> paths,
    const DisplayCapabilities& capabilities) noexcept
{
    const DISPLAYCONFIG_PATH_INFO* selected{};
    for (const auto& path : paths)
    {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,
            sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS ||
            std::wcscmp(source.viewGdiDeviceName,
                capabilities.description.DeviceName) != 0)
            continue;
        if (selected != nullptr) return nullptr;
        selected = &path;
    }
    return selected;
}

void ReadDisplayTarget(const DISPLAYCONFIG_PATH_INFO& selected,
    DisplayCapabilities& capabilities) noexcept
{
    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
    target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,
        sizeof(target), selected.targetInfo.adapterId, selected.targetInfo.id};
    if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS)
    {
        std::copy_n(target.monitorDevicePath, capabilities.monitorDevicePath.size(),
            capabilities.monitorDevicePath.begin());
        std::copy_n(target.monitorFriendlyDeviceName, capabilities.friendlyName.size(),
            capabilities.friendlyName.begin());
        capabilities.monitorDevicePath.back() = L'\0';
        capabilities.friendlyName.back() = L'\0';
    }
}

void ReadDisplayWhite(const DISPLAYCONFIG_PATH_INFO& selected,
    DisplayCapabilities& capabilities) noexcept
{
    DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
    white.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL,
        sizeof(white), selected.targetInfo.adapterId, selected.targetInfo.id};
    if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS)
        capabilities.sdrWhiteNits = static_cast<float>(white.SDRWhiteLevel) * 0.08F;
}

void ReadDisplayConfiguration(DisplayCapabilities& capabilities) noexcept
{
    // Fixed storage bounds discovery work; ambiguous clone paths have no profile key.
    std::array<DISPLAYCONFIG_PATH_INFO, 64> paths{};
    std::array<DISPLAYCONFIG_MODE_INFO, 128> modes{};
    UINT32 pathCount = static_cast<UINT32>(paths.size());
    UINT32 modeCount = static_cast<UINT32>(modes.size());
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
            &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return;
    const auto* selected = FindDisplayPath(std::span{paths.data(), pathCount}, capabilities);
    if (selected == nullptr) return;
    ReadDisplayTarget(*selected, capabilities);
    ReadDisplayWhite(*selected, capabilities);
}

// Visits one adapter's outputs; false when enumeration or a visit failed.
template <class Visit>
[[nodiscard]] bool VisitAdapterOutputs(IDXGIAdapter1& adapter, Visit& visit) noexcept
{
    for (UINT outputIndex = 0; outputIndex < 64; ++outputIndex)
    {
        ComPtr<IDXGIOutput> output;
        const auto result = adapter.EnumOutputs(outputIndex, &output);
        if (result == DXGI_ERROR_NOT_FOUND) return true;
        if (FAILED(result) || !output) return false;
        if (!visit(output)) return false;
    }
    return false;
}

// The presenting device need not drive the window's monitor, so every adapter's
// outputs are visited.
template <class Visit>
[[nodiscard]] bool VisitOutputs(IDXGIFactory1& factory, Visit&& visit) noexcept
{
    for (UINT adapterIndex = 0; adapterIndex < 32; ++adapterIndex)
    {
        ComPtr<IDXGIAdapter1> adapter;
        const auto result = factory.EnumAdapters1(adapterIndex, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) return true;
        if (FAILED(result) || !adapter) return false;
        if (!VisitAdapterOutputs(*adapter.Get(), visit)) return false;
    }
    return false;
}

// Read before the game window exists, so every attached display counts.
struct WindowsHdrSearch
{
    bool attached{};
    bool hdr{};

    bool ConsiderOutput(const ComPtr<IDXGIOutput>& output) noexcept
    {
        ComPtr<IDXGIOutput6> output6;
        DXGI_OUTPUT_DESC1 description{};
        if (FAILED(output.As(&output6))) return false;
        if (FAILED(output6->GetDesc1(&description))) return false;
        if (!description.AttachedToDesktop) return true;
        attached = true;
        hdr = hdr || description.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        return true;
    }
};

struct DisplayOutputSearch
{
    RECT bounds{};
    DisplayCapabilities candidate{};
    std::uint64_t bestArea{};

    bool ConsiderOutput(const ComPtr<IDXGIOutput>& output) noexcept
    {
        DXGI_OUTPUT_DESC description{};
        if (FAILED(output->GetDesc(&description))) return false;
        if (!description.AttachedToDesktop) return true;
        const auto area = DisplayIntersectionArea(bounds, description.DesktopCoordinates);
        if (area <= bestArea) return true;
        bestArea = area;
        candidate = {};
        ComPtr<IDXGIOutput6> output6;
        candidate.known = SUCCEEDED(output.As(&output6)) && output6 &&
            SUCCEEDED(output6->GetDesc1(&candidate.description));
        return true;
    }

    bool Publish(HMONITOR monitor) noexcept
    {
        if (!candidate.known || !g_displayFactory->IsCurrent()) return false;
        ReadDisplayConfiguration(candidate);
        if (!g_displayFactory->IsCurrent()) return false;
        g_displayCapabilities = candidate;
        g_displayDiscoveryMonitor = monitor;
        g_displayRetryAfter = 0;
        return true;
    }
};

bool CachedDisplayMatches(HMONITOR monitor, bool factoryCurrent) noexcept
{
    // A pending retry means the capabilities predate the last read, which failed.
    return factoryCurrent && g_displayRetryAfter == 0 && monitor == g_displayDiscoveryMonitor &&
        g_displayCapabilities.known;
}

// Another monitor's capabilities never stand in for the window's, not even until a retry;
// a window on no monitor keeps them like any other failed read.
void DropOtherMonitorCapabilities(HMONITOR monitor) noexcept
{
    if (monitor != nullptr && monitor != g_displayDiscoveryMonitor) g_displayCapabilities = {};
}

bool RefreshDisplayFactory(bool factoryCurrent) noexcept
{
    if (factoryCurrent) return true;
    g_displayFactory.Reset();
    return SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&g_displayFactory)));
}

[[nodiscard]] bool ReadDisplayCapabilities(HWND window, HMONITOR monitor, bool factoryCurrent) noexcept
{
    if (!RefreshDisplayFactory(factoryCurrent)) return false;
    DisplayOutputSearch search;
    if (monitor == nullptr || !GetWindowRect(window, &search.bounds)) return false;
    const auto consider = [&search](const ComPtr<IDXGIOutput>& output) noexcept {
        return search.ConsiderOutput(output);
    };
    return VisitOutputs(*g_displayFactory.Get(), consider) && search.Publish(monitor);
}

// A failed read keeps the last capabilities until its retry a second later, so one
// transient failure does not take the display away and give it back; a second clears them.
[[nodiscard]] bool DiscoverDisplayCapabilities(HWND window) noexcept
{
    const auto monitor = window ? MonitorFromWindow(window, MONITOR_DEFAULTTONULL) : nullptr;
    const bool factoryCurrent = g_displayFactory && g_displayFactory->IsCurrent();
    if (CachedDisplayMatches(monitor, factoryCurrent)) return true;
    DropOtherMonitorCapabilities(monitor);
    const auto now = GetTickCount64();
    if (now < g_displayRetryAfter) return g_displayCapabilities.known;
    const bool retry = g_displayRetryAfter != 0;
    g_displayRetryAfter = now + 1000;
    if (ReadDisplayCapabilities(window, monitor, factoryCurrent)) return true;
    if (retry) g_displayCapabilities = {};
    return g_displayCapabilities.known;
}

}  // namespace

std::optional<bool> AnyDisplayReportsHdr10() noexcept
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return std::nullopt;
    WindowsHdrSearch search;
    const auto consider = [&search](const ComPtr<IDXGIOutput>& output) noexcept {
        return search.ConsiderOutput(output);
    };
    const auto complete = VisitOutputs(*factory.Get(), consider);
    if (search.hdr) return true;
    // A display left unread may be the one in HDR.
    if (!complete || !search.attached) return std::nullopt;
    return false;
}

[[nodiscard]] bool RefreshDisplayCapabilities(HWND window) noexcept
{
    return g_displayOverride != nullptr || DiscoverDisplayCapabilities(window);
}
[[nodiscard]] bool ReferenceDisplayStillEligible() noexcept
{
    const auto observed = g_activeDisplayHdrState.load(
        std::memory_order_acquire);
    if (observed >= 0) return observed == 1;
    const auto& capabilities = CurrentDisplayCapabilities();
    return capabilities.known &&
        capabilities.description.ColorSpace ==
            DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
}

const DisplayCapabilities& CurrentDisplayCapabilities() noexcept
{
    return g_displayOverride != nullptr ? *g_displayOverride : g_displayCapabilities;
}

std::optional<double> UsableReportedPeakNits() noexcept
{
    const auto& capabilities = CurrentDisplayCapabilities();
    const auto& description = capabilities.description;
    if (capabilities.known && description.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
        g_usableReportedPeakNits =
            UsableDisplayPeakNits(description.MaxLuminance, description.MaxFullFrameLuminance);
    return g_usableReportedPeakNits;
}

void InvalidateDisplayCapabilities() noexcept
{
    g_displayCapabilities = {};
}

void ResetDisplayDiscovery() noexcept
{
    g_activeMonitor = nullptr;
    g_displayFactory.Reset();
    g_displayCapabilities = {};
    g_displayDiscoveryMonitor = nullptr;
    g_displayRetryAfter = 0;
    g_usableReportedPeakNits.reset();
    g_activeDisplayHdrState.store(-1, std::memory_order_release);
}

HMONITOR ActiveDisplayMonitor() noexcept
{
    return g_activeMonitor;
}

int ActiveDisplayHdrState() noexcept
{
    return g_activeDisplayHdrState.load(std::memory_order_acquire);
}

void PublishActiveDisplay(HMONITOR monitor, int hdrState) noexcept
{
    g_activeMonitor = monitor;
    g_activeDisplayHdrState.store(hdrState, std::memory_order_release);
}

void OverrideDisplayCapabilities(const DisplayCapabilities* capabilities) noexcept
{
    // Kept apart from the discovery cache, so clearing it restores that cache untouched.
    g_displayOverride = capabilities;
}

}  // namespace fo4hdr