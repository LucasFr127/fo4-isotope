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

#include "SceneResources.hpp"
#include "../HostedPresentation.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "PresentationResources.hpp"
#include "HdrResourcePolicy.hpp"
#include "ScenePromotionPolicy.hpp"
#include "../DrawObservation.hpp"
#include "../ShaderRegistry.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../RendererLifetime.hpp"
#include "../LiveSettings.hpp"
#include "../FrameTrace.hpp"
#include <algorithm>

namespace fo4hdr {
using Microsoft::WRL::ComPtr;

SceneResources g_scene;
namespace {
thread_local std::uint32_t g_sceneCompositePassDepth{};
}

void EnterNativeSceneCompositePass() noexcept { ++g_sceneCompositePassDepth; }

void ExitNativeSceneCompositePass() noexcept
{
    if (g_sceneCompositePassDepth != 0) --g_sceneCompositePassDepth;
}

bool DrawnAndRead(const D3D11_TEXTURE2D_DESC& description) noexcept
{
    return description.Width != 0 && description.Height != 0 &&
        description.ArraySize == 1 && description.SampleDesc.Count == 1 &&
        (description.BindFlags & D3D11_BIND_RENDER_TARGET) != 0 &&
        (description.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0;
}
bool SceneTextureLayoutMatches(const D3D11_TEXTURE2D_DESC& description) noexcept
{
    return IsSceneTargetFormat(description.Format) && DrawnAndRead(description);
}
bool QualifiedSceneDescription(const D3D11_TEXTURE2D_DESC& description) noexcept
{
    if (!SceneTextureLayoutMatches(description)) return false;
    return ShouldPromoteSceneResourceToFp16(
        {
            .format = SceneResourceFormat::r11g11b10Float,
            .width = description.Width,
            .height = description.Height
        },
        g_presentation.width,
        g_presentation.height);
}

bool SceneTargetAvailable(ID3D11RenderTargetView* rtv) noexcept
{
    return rtv != nullptr && g_presentation.width != 0 && g_presentation.height != 0;
}

[[nodiscard]] bool IsQualifiedSceneTarget(
    ID3D11RenderTargetView* rtv) noexcept
{
    if (!SceneTargetAvailable(rtv))
        return false;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    rtv->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    return QualifiedSceneDescription(description);
}

HostedTarget HostedTargetOf(ID3D11RenderTargetView* rtv) noexcept
{
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    if (rtv != nullptr) rtv->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture))) return HostedTarget::other;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) return HostedTarget::rgba16Float;
    return description.Format == DXGI_FORMAT_R11G11B10_FLOAT ?
        HostedTarget::workingR11g11b10 : HostedTarget::other;
}

std::uintptr_t CanonicalResourceIdentity(ID3D11Resource* resource) noexcept
{
    Microsoft::WRL::ComPtr<IUnknown> identity;
    if (!resource || FAILED(resource->QueryInterface(IID_PPV_ARGS(&identity)))) return 0;
    return reinterpret_cast<std::uintptr_t>(identity.Get());
}

bool SameResourceObjects(ID3D11Resource* left, ID3D11Resource* right) noexcept
{
    if (!left || !right) return false;
    ComPtr<IUnknown> leftIdentity;
    ComPtr<IUnknown> rightIdentity;
    return SUCCEEDED(left->QueryInterface(IID_PPV_ARGS(&leftIdentity))) &&
        SUCCEEDED(right->QueryInterface(IID_PPV_ARGS(&rightIdentity))) &&
        leftIdentity.Get() == rightIdentity.Get();
}
[[nodiscard]] bool SameResourceIdentity(
    ID3D11ShaderResourceView* left,
    ID3D11ShaderResourceView* right) noexcept
{
    if (left == nullptr || right == nullptr) return false;
    ComPtr<ID3D11Resource> leftResource;
    ComPtr<ID3D11Resource> rightResource;
    left->GetResource(&leftResource);
    right->GetResource(&rightResource);
    if (!leftResource || !rightResource) return false;
    return SameResourceObjects(leftResource.Get(), rightResource.Get());
}

[[nodiscard]] bool RenderTargetMatchesResource(
    ID3D11RenderTargetView* view,
    ID3D11Resource* expected) noexcept
{
    if (view == nullptr || expected == nullptr) return false;
    ComPtr<ID3D11Resource> actual;
    view->GetResource(&actual);
    if (!actual) return false;
    return SameResourceObjects(actual.Get(), expected);
}

// The format of a view on mip zero of a 2D target; unknown for any other view.
DXGI_FORMAT FirstMipTargetFormat(ID3D11RenderTargetView* view) noexcept
{
    if (view == nullptr) return DXGI_FORMAT_UNKNOWN;
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    view->GetDesc(&description);
    const bool firstMip = description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D &&
        description.Texture2D.MipSlice == 0;
    return firstMip ? description.Format : DXGI_FORMAT_UNKNOWN;
}

bool IsFirstFp16RenderTarget(ID3D11RenderTargetView* view) noexcept
{
    return FirstMipTargetFormat(view) == DXGI_FORMAT_R16G16B16A16_FLOAT;
}

bool IsFirstSceneRenderTarget(ID3D11RenderTargetView* view) noexcept
{
    return IsSceneTargetFormat(FirstMipTargetFormat(view));
}

[[nodiscard]] bool IsPresentationProxyTarget(ID3D11RenderTargetView* view) noexcept
{
    return IsFirstFp16RenderTarget(view) &&
        RenderTargetMatchesResource(view, g_presentation.presentationProxy.Get());
}

[[nodiscard]] bool IsPresentationBackBufferTarget(ID3D11RenderTargetView* view) noexcept
{
    if (view == nullptr) return false;
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    view->GetDesc(&description);
    return description.Format == DXGI_FORMAT_R10G10B10A2_UNORM &&
        RenderTargetMatchesResource(view, g_presentation.presentationBackBuffer.Get());
}

[[nodiscard]] bool CurrentPassConsumesSelectedScene(
    ID3D11DeviceContext* context,
    const DrawObservation& record) noexcept
{
    if (context == nullptr || g_scene.currentScene == nullptr)
        return false;
    const auto* descriptor = FindShaderDescriptor(record.currentPass);
    if (descriptor == nullptr) return false;
    ComPtr<ID3D11ShaderResourceView> input;
    context->PSGetShaderResources(descriptor->sceneInputSlot, 1, &input);
    return SameResourceIdentity(input.Get(), g_scene.currentScene.Get());
}

bool DrawRegion(ID3D11DeviceContext* context, const DrawObservation& record,
    std::array<std::uint32_t, 2>& region) noexcept
{
    if (record.currentPrimaryRtv == nullptr) return false;
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    record.currentPrimaryRtv->GetDesc(&view);
    if (view.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice != 0) return false;
    ComPtr<ID3D11Resource> resource;
    record.currentPrimaryRtv->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> viewports{};
    auto count = static_cast<UINT>(viewports.size());
    context->RSGetViewports(&count, viewports.data());
    const auto& viewport = viewports[0];
    const std::array covers{description.SampleDesc.Count == 1U, description.Width == g_presentation.width,
        description.Height == g_presentation.height, count >= 1U, viewport.TopLeftX == 0.0F,
        viewport.TopLeftY == 0.0F, viewport.Width >= 1.0F, viewport.Height >= 1.0F,
        viewport.Width <= static_cast<float>(description.Width),
        viewport.Height <= static_cast<float>(description.Height)};
    if (std::ranges::find(covers, false) != covers.end()) return false;
    // A viewport that ends within a pixel leaves that one undrawn on WARP, and no upscaler reads it.
    region = {static_cast<std::uint32_t>(viewport.Width), static_cast<std::uint32_t>(viewport.Height)};
    return true;
}

SceneView* FindCachedSceneView(IUnknown* identity) noexcept
{
    for (auto& entry : g_scene.sceneViews)
    {
        if (entry.resourceIdentity.Get() == identity)
            return &entry;
    }
    return nullptr;
}

ID3D11ShaderResourceView* StoreSceneView(ComPtr<IUnknown>& resourceIdentity,
    ComPtr<ID3D11ShaderResourceView>& srv) noexcept
{
    for (auto& entry : g_scene.sceneViews)
    {
        if (entry.resourceIdentity == nullptr)
        {
            entry = {resourceIdentity, std::move(srv)};
            return entry.srv.Get();
        }
    }
    // The active scene retains its own SRV, so bounded round-robin cache
    // replacement is safe across long resource-churn sessions and raw pointer
    // reuse cannot alias a stale entry.
    auto& replacement = g_scene.sceneViews[
        g_scene.sceneViewCursor++ % g_scene.sceneViews.size()];
    replacement = {std::move(resourceIdentity), std::move(srv)};
    return replacement.srv.Get();
}

bool ResolveSceneResource(const ComPtr<ID3D11Resource>& resource, ComPtr<IUnknown>& identity,
    ComPtr<ID3D11Texture2D>& texture) noexcept
{
    return resource && SUCCEEDED(resource.As(&identity)) && SUCCEEDED(resource.As(&texture));
}

bool CreateSceneView(ID3D11Texture2D* texture, ComPtr<ID3D11Device>& device,
    ComPtr<ID3D11ShaderResourceView>& srv) noexcept
{
    texture->GetDevice(&device);
    return device && SUCCEEDED(device->CreateShaderResourceView(texture, nullptr, &srv));
}

[[nodiscard]] ID3D11ShaderResourceView* AcquireSceneView(
    ID3D11RenderTargetView* rtv) noexcept
{
    if (rtv == nullptr) return nullptr;
    if (RenderTargetMatchesResource(rtv, g_presentation.presentationProxy.Get()))
        return IsFirstFp16RenderTarget(rtv) ? g_presentation.presentationProxySrv.Get() : nullptr;

    ComPtr<ID3D11Resource> resource;
    rtv->GetResource(&resource);
    ComPtr<IUnknown> resourceIdentity;
    ComPtr<ID3D11Texture2D> texture;
    if (!ResolveSceneResource(resource, resourceIdentity, texture))
        return nullptr;
    if (const auto* cached = FindCachedSceneView(resourceIdentity.Get())) return cached->srv.Get();
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (!QualifiedSceneDescription(description)) return nullptr;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ShaderResourceView> srv;
    if (!CreateSceneView(texture.Get(), device, srv))
        return nullptr;
    return StoreSceneView(resourceIdentity, srv);
}

ID3D11UnorderedAccessView* AcquireSceneStore(ID3D11RenderTargetView* rtv) noexcept
{
    if (AcquireSceneView(rtv) == nullptr) return nullptr;
    ComPtr<ID3D11Resource> resource;
    rtv->GetResource(&resource);
    ComPtr<IUnknown> identity;
    ComPtr<ID3D11Texture2D> texture;
    if (!ResolveSceneResource(resource, identity, texture)) return nullptr;
    auto* const entry = FindCachedSceneView(identity.Get());
    if (entry == nullptr) return nullptr;
    ComPtr<ID3D11Device> device;
    texture->GetDevice(&device);
    if (!entry->uav) (void)device->CreateUnorderedAccessView(texture.Get(), nullptr, &entry->uav);
    return entry->uav.Get();
}

bool NativeSceneDrawStateMatches(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11Predicate> predicate;
    BOOL predicateValue{};
    context->GetPredication(&predicate, &predicateValue);
    if (predicate) return false;
    ComPtr<ID3D11BlendState> blend;
    FLOAT factors[4]{};
    UINT sampleMask{};
    context->OMGetBlendState(&blend, factors, &sampleMask);
    if ((sampleMask & 1U) == 0) return false;
    if (blend)
    {
        D3D11_BLEND_DESC description{};
        blend->GetDesc(&description);
        constexpr UINT rgb = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
            D3D11_COLOR_WRITE_ENABLE_BLUE;
        const std::array rejected{description.AlphaToCoverageEnable != FALSE,
            description.RenderTarget[0].BlendEnable != FALSE,
            (description.RenderTarget[0].RenderTargetWriteMask & rgb) != rgb};
        if (std::ranges::any_of(rejected, [](bool value) { return value; }))
            return false;
    }
    ComPtr<ID3D11DepthStencilState> depth;
    UINT stencilReference{};
    context->OMGetDepthStencilState(&depth, &stencilReference);
    if (!depth) return false;
    D3D11_DEPTH_STENCIL_DESC description{};
    depth->GetDesc(&description);
    const std::array matches{description.DepthEnable != FALSE,
        description.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ZERO,
        description.DepthFunc == D3D11_COMPARISON_GREATER, description.StencilEnable == FALSE};
    return std::ranges::all_of(matches, [](bool value) { return value; });
}

// Engine dynamic resolution renders the scene into a top-left region of the full-size target.
bool AnchoredSceneViewport(const D3D11_VIEWPORT& viewport) noexcept
{
    const std::array matches{viewport.TopLeftX == 0, viewport.TopLeftY == 0,
        viewport.Width > 0, viewport.Width <= static_cast<float>(g_presentation.width),
        viewport.Height > 0, viewport.Height <= static_cast<float>(g_presentation.height),
        viewport.MinDepth >= 0, viewport.MinDepth < 1, viewport.MaxDepth == 1};
    return std::ranges::all_of(matches, [](bool value) { return value; });
}

bool AnchoredSceneScissor(const D3D11_RECT& scissor) noexcept
{
    const std::array matches{scissor.left == 0, scissor.top == 0,
        scissor.right > 0, scissor.right <= static_cast<LONG>(g_presentation.width),
        scissor.bottom > 0, scissor.bottom <= static_cast<LONG>(g_presentation.height)};
    return std::ranges::all_of(matches, [](bool value) { return value; });
}

bool NativeSceneViewportMatches(ID3D11DeviceContext* context) noexcept
{
    UINT count = 1;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    context->IAGetPrimitiveTopology(&topology);
    if (topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return false;
    D3D11_VIEWPORT viewport{};
    context->RSGetViewports(&count, &viewport);
    if (count != 1 || !AnchoredSceneViewport(viewport)) return false;
    ComPtr<ID3D11RasterizerState> rasterizer;
    context->RSGetState(&rasterizer);
    if (!rasterizer) return true;
    D3D11_RASTERIZER_DESC description{};
    rasterizer->GetDesc(&description);
    const std::array coverage{description.FillMode == D3D11_FILL_SOLID,
        description.DepthBias == 0, description.SlopeScaledDepthBias == 0};
    if (!std::ranges::all_of(coverage, [](bool value) { return value; })) return false;
    if (!description.ScissorEnable) return true;
    D3D11_RECT scissor{};
    context->RSGetScissorRects(&count, &scissor);
    return count == 1 && AnchoredSceneScissor(scissor);
}

// A hosted scene stays in the game's own format.
bool HoldsNativeScene(DXGI_FORMAT format) noexcept
{
    return IsSceneTargetFormat(format) || (format == DXGI_FORMAT_R11G11B10_FLOAT &&
        g_hostedHdrActive.load(std::memory_order_acquire));
}

// F4R Upscaling on OG, and Community Shaders, doodlum's Upscaling and Upscaling Custom, draw the composite into
// reduced-size proxy targets of their own.
bool NativeSceneTargetLayout(const D3D11_TEXTURE2D_DESC& description) noexcept
{
    const std::array matches{HoldsNativeScene(description.Format), DrawnAndRead(description),
        description.MipLevels == 1, description.Width <= g_presentation.width,
        description.Height <= g_presentation.height};
    return std::ranges::all_of(matches, [](bool value) { return value; });
}

ComPtr<ID3D11RenderTargetView> NativeSceneTarget(ID3D11DeviceContext* context) noexcept
{
    std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> views{};
    ComPtr<ID3D11DepthStencilView> depth;
    context->OMGetRenderTargets(static_cast<UINT>(views.size()), views.data(), &depth);
    ComPtr<ID3D11RenderTargetView> target;
    target.Attach(views[0]);
    bool otherTarget{};
    for (std::size_t index = 1; index < views.size(); ++index)
    {
        otherTarget |= views[index] != nullptr;
        if (views[index]) views[index]->Release();
    }
    const std::array rejected{!depth, otherTarget, !HoldsNativeScene(FirstMipTargetFormat(target.Get())),
        IsPresentationProxyTarget(target.Get()),
        RenderTargetMatchesResource(target.Get(), g_presentation.presentationBackBuffer.Get())};
    if (std::ranges::any_of(rejected, [](bool value) { return value; }))
        return nullptr;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    target->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture))) return nullptr;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (!NativeSceneTargetLayout(description)) return nullptr;
    return target;
}

void ResetSceneTargetInitialization() noexcept
{
    for (auto& target : g_scene.initializedTargets) target.Reset();
    g_scene.initializationFrame = 0;
    g_scene.initializationGeneration = 0;
}

bool NativeSceneContextReady(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const std::array ready{context != nullptr, record.immediate,
        context == g_rendererDevice.activeContext,
        FindDrawObservation(context) == &record,
        GetCurrentThreadId() == g_observedPresentThread.load(std::memory_order_acquire),
        record.computeQueries.CanDispatch(), record.expectedBoundShader != nullptr};
    return std::ranges::all_of(ready, [](bool value) { return value; });
}

ComPtr<ID3D11RenderTargetView> QualifiedNativeSceneTarget(
    ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!NativeSceneContextReady(context, record)) return nullptr;
    ComPtr<ID3D11PixelShader> actual;
    context->PSGetShader(&actual, nullptr, nullptr);
    const bool composite =
        g_sceneCompositePassDepth != 0 || IsNativeSceneCompositeShader(actual.Get());
    if (actual.Get() != record.expectedBoundShader || !composite) return nullptr;
    const std::array ready{
        NativeSceneDrawStateMatches(context), NativeSceneViewportMatches(context)};
    if (!std::ranges::all_of(ready, [](bool value) { return value; })) return nullptr;
    return NativeSceneTarget(context);
}

void InitializeNativeSceneTarget(
    ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const auto target = QualifiedNativeSceneTarget(context, record);
    if (!target) return;
    ComPtr<ID3D11Resource> resource;
    ComPtr<IUnknown> identity;
    target->GetResource(&resource);
    if (!resource || FAILED(resource.As(&identity))) return;
    const auto generation = g_evidence.resourceGeneration.load(std::memory_order_acquire);
    if (g_scene.initializationFrame != g_frame || g_scene.initializationGeneration != generation)
        ResetSceneTargetInitialization();
    g_scene.initializationFrame = g_frame;
    g_scene.initializationGeneration = generation;
    auto& targets = g_scene.initializedTargets;
    if (std::ranges::any_of(targets,
            [&](const auto& entry) { return entry.Get() == identity.Get(); }))
        return;
    const auto empty = std::ranges::find_if(targets, [](const auto& entry) { return !entry; });
    if (empty == targets.end()) return;
    // Depth-rejected pixels retain old contents that bloom spreads into a bright square.
    constexpr FLOAT black[4]{0, 0, 0, 1};
    const ScopedFrameTraceOwnedCall ownedClear;
    context->ClearRenderTargetView(target.Get(), black);
    *empty = std::move(identity);
}

void ResetSceneResources() noexcept
{
    ResetSceneTargetInitialization();
    g_scene.currentScene.Reset();
    g_scene.currentSceneDomain = LinearColorDomain::unknown;
    g_presentation.presentationProxyDomain = LinearColorDomain::unknown;
    g_evidence.colorDomain.store(
        static_cast<std::uint32_t>(LinearColorDomain::unknown),
        std::memory_order_release);
    g_scene.temporalPassObserved = false;
    g_scene.temporalSceneReady = false;
    g_scene.videoSceneReady = false;
    g_scene.productionOperatorApplied = false;
    g_scene.sceneViews = {};
    g_scene.sceneViewCursor = 0;
}

} // namespace fo4hdr
