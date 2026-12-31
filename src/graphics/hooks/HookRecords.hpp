// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "../ShaderRegistry.hpp"
#include "FO4Isotope/hooks/HookOwnership.hpp"

#include <d3d11_1.h>
#include <dxgi.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fo4hdr {

inline constexpr std::size_t kMaximumVtableSlots = 512;
// Compilers read RTTI just before the table (MSVC at [-1]; Itanium/DXVK also the
// offset-to-top at [-2]), so a wrapper's dynamic_cast or typeid on a shadowed
// object must find the original values there.
inline constexpr std::size_t kShadowHeaderSlots = 2;

struct ShadowVtable
{
    std::array<void*, kShadowHeaderSlots> header{};
    std::array<void*, kMaximumVtableSlots> table{};

    [[nodiscard]] void** data() noexcept { return table.data(); }
    [[nodiscard]] void* const* data() const noexcept { return table.data(); }
    [[nodiscard]] void*& operator[](std::size_t index) noexcept { return table[index]; }
    [[nodiscard]] void* operator[](std::size_t index) const noexcept { return table[index]; }
    [[nodiscard]] auto begin() noexcept { return table.begin(); }
};

static_assert(std::is_standard_layout_v<ShadowVtable>);
static_assert(offsetof(ShadowVtable, table) == sizeof(ShadowVtable::header));

inline constexpr std::size_t kDeviceCreateTexture2D = 5;
inline constexpr std::size_t kRelease = 2;
inline constexpr std::size_t kDeviceCreateSrv = 7;
inline constexpr std::size_t kDeviceCreateUav = 8;
inline constexpr std::size_t kDeviceCreateRtv = 9;
inline constexpr std::size_t kDeviceCreatePixelShader = 15;
inline constexpr std::size_t kDeviceBaseSlots = 43;

inline constexpr std::size_t kContextPsSetShader = 9;
inline constexpr std::size_t kContextDrawIndexed = 12;
inline constexpr std::size_t kContextDraw = 13;
inline constexpr std::size_t kContextDrawIndexedInstanced = 20;
inline constexpr std::size_t kContextDrawInstanced = 21;
// SDK 10.0.26100.0 ID3D11DeviceContext vtable, including IUnknown/DeviceChild.
inline constexpr std::size_t kContextBegin = 27;
inline constexpr std::size_t kContextEnd = 28;
inline constexpr std::size_t kContextOmSetRenderTargets = 33;
inline constexpr std::size_t kContextOmSetRenderTargetsAndUavs = 34;
inline constexpr std::size_t kContextDispatch = 41;
inline constexpr std::size_t kContextDispatchIndirect = 42;
inline constexpr std::size_t kContextCopySubresourceRegion = 46;
inline constexpr std::size_t kContextCopyResource = 47;
inline constexpr std::size_t kContextClearRenderTargetView = 50;
inline constexpr std::size_t kContextClearUnorderedAccessViewUint = 51;
inline constexpr std::size_t kContextClearUnorderedAccessViewFloat = 52;
inline constexpr std::size_t kContextExecuteCommandList = 58;
inline constexpr std::size_t kContextIaGetPrimitiveTopology = 83;
inline constexpr std::size_t kContextBaseSlots = 115;
// ID3D11DeviceContext1's.
inline constexpr std::size_t kContextSwapDeviceContextState = 131;

inline constexpr std::size_t kSwapChainPresent = 8;
inline constexpr std::size_t kSwapChainResizeBuffers = 13;
inline constexpr std::size_t kSwapChainBaseSlots = 18;

using CreateTexture2D = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, const D3D11_TEXTURE2D_DESC*,
    const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
using CreateShaderResourceView = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, ID3D11Resource*,
    const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**);
using CreateUnorderedAccessView = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, ID3D11Resource*,
    const D3D11_UNORDERED_ACCESS_VIEW_DESC*, ID3D11UnorderedAccessView**);
using CreateRenderTargetView = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, ID3D11Resource*,
    const D3D11_RENDER_TARGET_VIEW_DESC*, ID3D11RenderTargetView**);
using CreatePixelShader = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*,
    ID3D11PixelShader**);
using PsSetShader = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11PixelShader*, ID3D11ClassInstance* const*,
    UINT);
using DrawIndexed = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, UINT, INT);
using Draw = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIndexedInstanced = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
using DrawInstanced = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using BeginQuery = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Asynchronous*);
using EndQuery = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Asynchronous*);
using ExecuteCommandList = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, ID3D11CommandList*, BOOL);
using CopySubresourceRegion = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*,
    ID3D11Resource*, UINT, UINT, UINT, UINT, ID3D11Resource*, UINT, const D3D11_BOX*);
using CopyResource = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, ID3D11Resource*);
using ClearRenderTargetView = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11RenderTargetView*, const FLOAT*);
using Dispatch = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT);
using DispatchIndirect = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Buffer*, UINT);
using ClearUnorderedAccessViewUint = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11UnorderedAccessView*, const UINT*);
using ClearUnorderedAccessViewFloat = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11UnorderedAccessView*, const FLOAT*);
using OmSetRenderTargets = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*,
    ID3D11DepthStencilView*);
using OmSetRenderTargetsAndUavs = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*,
    ID3D11DepthStencilView*, UINT, UINT,
    ID3D11UnorderedAccessView* const*, const UINT*);
using SwapDeviceContextState = void(STDMETHODCALLTYPE*)(
    ID3D11DeviceContext1*, ID3DDeviceContextState*, ID3DDeviceContextState**);
using ResizeBuffers = HRESULT(STDMETHODCALLTYPE*)(
    IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using DeviceRelease = ULONG(STDMETHODCALLTYPE*)(ID3D11Device*);
using ContextRelease = ULONG(STDMETHODCALLTYPE*)(ID3D11DeviceContext*);
using SwapChainRelease = ULONG(STDMETHODCALLTYPE*)(IDXGISwapChain*);
using Present = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);

struct DeviceRecord
{
    ObjectGenerationIdentity identity{};
    void** originalVtable{};
    DeviceRelease nextRelease{};
    CreateTexture2D nextCreateTexture2D{};
    CreateShaderResourceView nextCreateSrv{};
    CreateUnorderedAccessView nextCreateUav{};
    CreateRenderTargetView nextCreateRtv{};
    CreatePixelShader nextCreatePixelShader{};
    ShadowVtable shadow{};
};

// A shader of ours with the one it took the place of and what that was known as.
struct ReplacedShader
{
    Microsoft::WRL::ComPtr<ID3D11PixelShader> replacement;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> original;
    BoundShaderIdentity identity;
};

struct ContextRecord : DrawObservation
{
    // The last one bound, held so that no other shader can get its address.
    ReplacedShader lastReplaced;
    // The game's state and what was known of it, while another mod works in one of its own.
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> gameState;
    DrawObservation gameObservation;
    ObjectGenerationIdentity identity{};
    void** originalVtable{};
    ContextRelease nextRelease{};
    PsSetShader nextPsSetShader{};
    DrawIndexed nextDrawIndexed{};
    Draw nextDraw{};
    DrawIndexedInstanced nextDrawIndexedInstanced{};
    DrawInstanced nextDrawInstanced{};
    BeginQuery nextBegin{};
    EndQuery nextEnd{};
    ExecuteCommandList nextExecuteCommandList{};
    CopySubresourceRegion nextCopySubresourceRegion{};
    CopyResource nextCopyResource{};
    ClearRenderTargetView nextClearRenderTargetView{};
    Dispatch nextDispatch{};
    DispatchIndirect nextDispatchIndirect{};
    ClearUnorderedAccessViewUint nextClearUnorderedAccessViewUint{};
    ClearUnorderedAccessViewFloat nextClearUnorderedAccessViewFloat{};
    OmSetRenderTargets nextOmSetRenderTargets{};
    OmSetRenderTargetsAndUavs nextOmSetRenderTargetsAndUavs{};
    SwapDeviceContextState nextSwapDeviceContextState{};
    ShadowVtable shadow{};
};

// Whether the private chain's buffers need a resize that the game does not ask for.
struct BufferRenewal
{
    // The fullscreen state in which the buffers were last sized, and that of the last attempt.
    BOOL sized{};
    BOOL tried{};
    std::uint64_t triedAt{};
    // The last frame was refused.
    bool refused{};
};

struct SwapChainRecord
{
    Present nextPresent{};
    bool developerHdrDescriptor{};
    bool applicationFp16Facade{};
    bool ownsRendererClaim{};
    BufferRenewal renewal{};
    ObjectGenerationIdentity identity{};
    void** originalVtable{};
    SwapChainRelease nextRelease{};
    ResizeBuffers nextResizeBuffers{};
    ShadowVtable shadow{};
};

inline constexpr std::size_t kMaximumHookObjects = 4;
inline constexpr std::size_t kHookRegistryAttempts = 64;
extern std::array<DeviceRecord, kMaximumHookObjects> g_devices;
extern std::array<ContextRecord, kMaximumHookObjects> g_contexts;
extern std::array<SwapChainRecord, kMaximumHookObjects> g_swapChains;
extern std::atomic_flag g_installLock;
extern std::atomic<std::uint64_t> g_objectGeneration;

DeviceRecord* FindDevice(ID3D11Device*) noexcept;
ContextRecord* FindContext(ID3D11DeviceContext*) noexcept;
SwapChainRecord* FindSwapChain(IDXGISwapChain*) noexcept;

// A hook can run without a live record during retirement or rollback races.
// Resolve the predecessor from the object's current shadow or table instead of
// failing the call; null only when no distinct executable predecessor exists.
// The patch names the vtable slot and this project's hook installed there.
[[nodiscard]] void* ResolveUnrecordedNext(void* object, VtablePatch hook) noexcept;

template <class Hook>
[[nodiscard]] VtablePatch HookAt(std::size_t slot, Hook hook) noexcept
{
    return {slot, reinterpret_cast<void*>(hook)};
}

template <class Next, class Result, class Object, class... Arguments>
Result ForwardUnrecorded(Result failure, VtablePatch hook, Object* object, Arguments... arguments)
{
    const auto next = reinterpret_cast<Next>(ResolveUnrecordedNext(object, hook));
    return next ? InvokeCapturedNext(next, object, arguments...) : failure;
}

template <class Next, class Object, class... Arguments>
void ForwardUnrecordedCall(VtablePatch hook, Object* object, Arguments... arguments)
{
    if (const auto next = reinterpret_cast<Next>(ResolveUnrecordedNext(object, hook)))
        InvokeCapturedNext(next, object, arguments...);
}

} // namespace fo4hdr
