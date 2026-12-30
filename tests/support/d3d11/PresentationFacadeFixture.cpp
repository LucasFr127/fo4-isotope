// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "PresentationFacadeFixture.hpp"
#include "GpuHarness.hpp"
#include "GraphicsDiagnostics.hpp"

#include <stdexcept>
#include <utility>

namespace fo4hdr::tests::gpu {

HRESULT AcquireFacadeBuffer(IDXGISwapChain* nativeChain, ID3D11Texture2D** buffer) noexcept
{
    if (buffer == nullptr) return E_POINTER;
    *buffer = nullptr;
    if (nativeChain == nullptr) return E_POINTER;
    DXGI_SWAP_CHAIN_DESC description{};
    ComPtr<ID3D11Texture2D> nativeBuffer;
    ComPtr<ID3D11Device> device;
    auto result = nativeChain->GetDesc(&description);
    if (FAILED(result)) return result;
    // The buffer must share the back buffer's device; a chain wrapper can report another.
    result = nativeChain->GetBuffer(0, IID_PPV_ARGS(&nativeBuffer));
    if (FAILED(result)) return result;
    nativeBuffer->GetDevice(&device);
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = description.BufferDesc.Width;
    texture.Height = description.BufferDesc.Height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return device->CreateTexture2D(&texture, nullptr, buffer);
}

ComPtr<ID3D11Texture2D> FacadeBuffer(IDXGISwapChain& chain)
{
    ComPtr<ID3D11Texture2D> buffer;
    CheckHresult(chain.GetBuffer(0, IID_PPV_ARGS(&buffer)), "Acquire facade FP16 buffer");
    return buffer;
}

ComPtr<IDXGISwapChain> CreateFacade(IDXGISwapChain& nativeChain)
{
    DXGI_SWAP_CHAIN_DESC application{};
    CheckHresult(nativeChain.GetDesc(&application), "Read native descriptor for facade");
    application.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    application.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    application.BufferCount = 1;
    ComPtr<ID3D11Texture2D> buffer;
    CheckHresult(AcquireFacadeBuffer(&nativeChain, &buffer), "Create genuine facade texture");
    ComPtr<IDXGISwapChain> facade;
    CheckHresult(CreatePresentationSwapChain(
        {&nativeChain, buffer.Get(), application, AcquireFacadeBuffer}, &facade),
        "Create FP16 swapchain facade");
    return facade;
}

namespace {

constexpr std::size_t kGetFullscreenState = 11;
FullscreenSwitch* g_fullscreenSwitch{};

} // namespace

template <class... Arguments>
HRESULT STDMETHODCALLTYPE FullscreenSwitch::Resize(IDXGISwapChain* chain, Arguments... arguments)
{
    auto& state = *g_fullscreenSwitch;
    ++state.resizes;
    state.framesAtResize = g_evidence.presentCount.load();
    if (state.resizeFailure == E_UNEXPECTED) throw std::runtime_error("foreign resize hook");
    if (FAILED(state.resizeFailure)) return state.resizeFailure;
    const auto result = state.resize_(chain, arguments...);
    if (SUCCEEDED(result)) state.refused = false;
    return result;
}

FullscreenSwitch::FullscreenSwitch(SwapChainRecord& record)
    : record_(record), present_(record.nextPresent), resize_(record.nextResizeBuffers),
      readState_(record.shadow.data()[kGetFullscreenState])
{
    g_fullscreenSwitch = this;
    record.nextPresent = &PresentFrame;
    record.nextResizeBuffers = &Resize;
    record.shadow.data()[kGetFullscreenState] = reinterpret_cast<void*>(&ReadState);
}

FullscreenSwitch::~FullscreenSwitch()
{
    record_.nextPresent = present_;
    record_.nextResizeBuffers = resize_;
    record_.shadow.data()[kGetFullscreenState] = readState_;
    g_fullscreenSwitch = nullptr;
}

HRESULT STDMETHODCALLTYPE FullscreenSwitch::PresentFrame(IDXGISwapChain*, UINT, UINT)
{
    auto& state = *g_fullscreenSwitch;
    if (std::exchange(state.switchInPresent, false)) state.Switch();
    return state.refused || state.otherCause ? state.refusal : S_OK;
}

HRESULT STDMETHODCALLTYPE FullscreenSwitch::ReadState(IDXGISwapChain*, BOOL* fullscreen, IDXGIOutput**)
{
    *fullscreen = g_fullscreenSwitch->fullscreen;
    return S_OK;
}

} // namespace fo4hdr::tests::gpu
