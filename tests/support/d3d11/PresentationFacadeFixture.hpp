// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "d3d11/PresentationSwapChain.hpp"
#include "hooks/HookRecords.hpp"
#include <wrl/client.h>

namespace fo4hdr::tests::gpu {

HRESULT AcquireFacadeBuffer(IDXGISwapChain* nativeChain, ID3D11Texture2D** buffer) noexcept;
Microsoft::WRL::ComPtr<ID3D11Texture2D> FacadeBuffer(IDXGISwapChain& chain);
Microsoft::WRL::ComPtr<IDXGISwapChain> CreateFacade(IDXGISwapChain& nativeChain);

// Stands in for Windows below the hooks of one chain: a switch into or out of fullscreen makes the
// chain refuse each Present until a second switch, or until a resize of the real chain succeeds,
// which it cannot while a reference to a buffer is left.
class FullscreenSwitch
{
public:
    explicit FullscreenSwitch(SwapChainRecord& record);
    ~FullscreenSwitch();
    FullscreenSwitch(const FullscreenSwitch&) = delete;
    FullscreenSwitch& operator=(const FullscreenSwitch&) = delete;

    void Switch() noexcept
    {
        fullscreen = !fullscreen;
        refused = !refused;
    }

    HRESULT refusal{DXGI_ERROR_INVALID_CALL};
    HRESULT resizeFailure{S_OK};
    UINT resizes{};
    // The frames begun when the last resize came.
    std::uint64_t framesAtResize{};
    BOOL fullscreen{};
    bool refused{};
    // Refuses frames as well, and no switch or resize ends it.
    bool otherCause{};
    // Switches once more while the next frame is being presented.
    bool switchInPresent{};

private:
    static HRESULT STDMETHODCALLTYPE PresentFrame(IDXGISwapChain*, UINT, UINT);
    static HRESULT STDMETHODCALLTYPE ReadState(IDXGISwapChain*, BOOL*, IDXGIOutput**);
    template <class... Arguments>
    static HRESULT STDMETHODCALLTYPE Resize(IDXGISwapChain* chain, Arguments... arguments);

    SwapChainRecord& record_;
    Present present_;
    ResizeBuffers resize_;
    void* readState_;
};

} // namespace fo4hdr::tests::gpu
