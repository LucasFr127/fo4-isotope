// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SceneLightPass.hpp"

#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/SceneLightResources.hpp"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <tuple>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// Seconds over which the measured light follows the scene. Faster, and the contrast would pump
// with the view; slower, and a new room would keep the last one's for long. A change of color shows
// more, so it takes longer.
constexpr double kFollowSeconds = 1.0;
constexpr double kColorFollowSeconds = 3.0;

// The slots the game's composites read: the first the albedo, the second the depth. The game binds both for the first
// already, so the textures remembered are its own, even where an upscaler swaps copies in for the second.
constexpr UINT kAlbedoSlot = 0;
constexpr UINT kMaterialSlot = 3;
constexpr UINT kEmissiveSlot = 4;
constexpr UINT kDiffuseSlot = 5;
constexpr UINT kSpecularSlot = 6;
constexpr UINT kDepthSlot = 7;
constexpr UINT kTiledDiffuseSlot = 11;
constexpr UINT kTiledSpecularSlot = 12;

// The formats of the light buffers and the scene: the game's own, or FP16 where they are promoted.
constexpr std::array kLightFormats{DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
constexpr std::array kPaintFormats{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB};
constexpr std::array kMaterialFormats{DXGI_FORMAT_R8G8B8A8_UNORM};
// Emitted light: the game's own, or FP16 where Community Shaders' True PBR lets it exceed white.
constexpr std::array kEmissiveFormats{
    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_R16G16B16A16_FLOAT};
constexpr std::array kDepthFormats{
    DXGI_FORMAT_R24_UNORM_X8_TYPELESS, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, DXGI_FORMAT_R32_FLOAT};

struct Extent
{
    UINT width{};
    UINT height{};
    bool operator==(const Extent&) const = default;
};

// The size of the single-sample texture whose first mip a view shows, or none.
[[nodiscard]] Extent TextureSize(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return {};
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    return description.SampleDesc.Count == 1U ? Extent{description.Width, description.Height} : Extent{};
}

[[nodiscard]] Extent SurfaceSize(ID3D11ShaderResourceView* view, std::span<const DXGI_FORMAT> formats) noexcept
{
    if (view == nullptr) return {};
    D3D11_SHADER_RESOURCE_VIEW_DESC description{};
    view->GetDesc(&description);
    const std::array usable{description.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D,
        description.Texture2D.MostDetailedMip == 0U,
        std::ranges::find(formats, description.Format) != formats.end()};
    return std::ranges::find(usable, false) == usable.end() ? TextureSize(view) : Extent{};
}

// The composites write the scene, which tells them from other passes that still have their inputs bound.
[[nodiscard]] bool WritesScene(ID3D11DeviceContext* context, Extent size) noexcept
{
    ComPtr<ID3D11RenderTargetView> target;
    context->OMGetRenderTargets(1, &target, nullptr);
    if (!target) return false;
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    target->GetDesc(&description);
    return description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D &&
        std::ranges::find(kLightFormats, description.Format) != kLightFormats.end() &&
        TextureSize(target.Get()) == size;
}

// Whether a compute output is a texture in a format of the game's light buffers.
[[nodiscard]] bool HoldsLight(ID3D11UnorderedAccessView* output) noexcept
{
    if (output == nullptr) return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC description{};
    output->GetDesc(&description);
    return description.ViewDimension == D3D11_UAV_DIMENSION_TEXTURE2D &&
        std::ranges::find(kLightFormats, description.Format) != kLightFormats.end();
}

// Whether a draw mixes into the target by its own alpha, as the game's fog does.
[[nodiscard]] bool BlendsByAlpha(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11BlendState> state;
    context->OMGetBlendState(&state, nullptr, nullptr);
    if (!state) return false;
    D3D11_BLEND_DESC description{};
    state->GetDesc(&description);
    const auto& target = description.RenderTarget[0];
    return target.BlendEnable && target.SrcBlend == D3D11_BLEND_SRC_ALPHA &&
        target.DestBlend == D3D11_BLEND_INV_SRC_ALPHA;
}

// The first viewport's size, when it starts in the target's corner.
[[nodiscard]] std::array<float, 2> ViewportSize(ID3D11DeviceContext* context) noexcept
{
    D3D11_VIEWPORT viewport{};
    UINT count = 1;
    context->RSGetViewports(&count, &viewport);
    const bool anchored = count >= 1U && viewport.TopLeftX == 0.0F && viewport.TopLeftY == 0.0F;
    return anchored ? std::array{viewport.Width, viewport.Height} : std::array<float, 2>{};
}

using BoundViews = std::array<ComPtr<ID3D11ShaderResourceView>, kTiledSpecularSlot + 1>;

[[nodiscard]] BoundViews PixelViews(ID3D11DeviceContext* context) noexcept
{
    std::array<ID3D11ShaderResourceView*, std::tuple_size_v<BoundViews>> bound{};
    context->PSGetShaderResources(0, static_cast<UINT>(bound.size()), bound.data());
    BoundViews views;
    for (std::size_t slot = 0; slot < views.size(); ++slot) views[slot].Attach(bound[slot]);
    return views;
}

// One of the game's composites: its textures' size and the area it draws.
struct Composite
{
    Extent size{};
    std::array<float, 2> region{};
};

[[nodiscard]] std::optional<Composite> ReadComposite(ID3D11DeviceContext* context, const BoundViews& views) noexcept
{
    const Composite composite{SurfaceSize(views[kDiffuseSlot].Get(), kLightFormats), ViewportSize(context)};
    const std::array matches{composite.size != Extent{}, composite.region[0] >= 1.0F, composite.region[1] >= 1.0F,
        SurfaceSize(views[kSpecularSlot].Get(), kLightFormats) == composite.size,
        SurfaceSize(views[kEmissiveSlot].Get(), kEmissiveFormats) == composite.size};
    if (std::ranges::find(matches, false) != matches.end() || !WritesScene(context, composite.size))
        return std::nullopt;
    return composite;
}

void Remember(SceneSurface surface, const ComPtr<ID3D11ShaderResourceView>& view) noexcept
{
    g_sceneLight.surfaces.views[static_cast<std::size_t>(surface)] = view;
}

[[nodiscard]] bool Shows(ID3D11ShaderResourceView* view, const ID3D11Resource* texture) noexcept
{
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    return resource.Get() == texture;
}

void RememberTiledLight(const Composite& composite, const BoundViews& views) noexcept
{
    const auto& diffuse = views[kTiledDiffuseSlot];
    const auto& specular = views[kTiledSpecularSlot];
    if (SurfaceSize(diffuse.Get(), kLightFormats) != composite.size ||
        SurfaceSize(specular.Get(), kLightFormats) != composite.size)
        return;
    const auto shown = [&](const auto& pair) {
        return Shows(diffuse.Get(), pair[0]) && Shows(specular.Get(), pair[1]);
    };
    if (std::ranges::none_of(g_sceneLight.surfaces.WrittenPairs(), shown)) return;
    Remember(SceneSurface::tiledDiffuse, diffuse);
    Remember(SceneSurface::tiledSpecular, specular);
}

void RememberComposite(const Composite& composite, const BoundViews& views) noexcept
{
    RememberTiledLight(composite, views);
    g_sceneLight.surfaces.region = composite.region;
    Remember(SceneSurface::diffuse, views[kDiffuseSlot]);
    Remember(SceneSurface::specular, views[kSpecularSlot]);
    Remember(SceneSurface::emissive, views[kEmissiveSlot]);
    if (SurfaceSize(views[kMaterialSlot].Get(), kMaterialFormats) == composite.size)
        Remember(SceneSurface::material, views[kMaterialSlot]);
    // The second composite may leave another texture of this format in the first one's slot.
    if (g_sceneLight.surfaces.View(SceneSurface::albedo) == nullptr &&
        SurfaceSize(views[kAlbedoSlot].Get(), kPaintFormats) == composite.size)
        Remember(SceneSurface::albedo, views[kAlbedoSlot]);
    if (SurfaceSize(views[kDepthSlot].Get(), kDepthFormats) == composite.size)
        Remember(SceneSurface::depth, views[kDepthSlot]);
}

[[nodiscard]] std::uint64_t Generation() noexcept
{
    return g_evidence.resourceGeneration.load(std::memory_order_acquire);
}

[[nodiscard]] std::int64_t Counter() noexcept
{
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return counter.QuadPart;
}

// How far this frame moves a measurement that follows over some seconds: all the way after a restart,
// otherwise by the time since the last one, whatever the frame rate.
[[nodiscard]] float Blend(std::int64_t now, double followSeconds) noexcept
{
    if (!g_sceneLight.follows) return 1.0F;
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto elapsed = static_cast<double>(now - g_sceneLight.measuredCounter);
    return static_cast<float>(1.0 - std::exp(-std::max(elapsed, 0.0) /
        (static_cast<double>(frequency.QuadPart) * followSeconds)));
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, const SceneLightConstants& values) noexcept
{
    auto* buffer = g_sceneLight.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

// Whether a setting needs this frame's surfaces.
[[nodiscard]] bool SurfacesWanted() noexcept
{
    // Present's thread owns the settings and what follows from them.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    if (g_sceneLight.measure == nullptr || SurfaceControls(g_activeSettings) == 0U) return false;
    auto& surfaces = g_sceneLight.surfaces;
    const auto generation = Generation();
    if (surfaces.frame != g_frame || surfaces.generation != generation)
        surfaces = {.views = {}, .region = {}, .fogApart = false, .fogLimited = false, .writtenPairs = {},
            .writtenPairCount = 0, .frame = g_frame, .generation = generation};
    return true;
}

// Every surface of this frame is known, and no tone map has measured them yet.
[[nodiscard]] bool SurfacesWaiting() noexcept
{
    const auto& light = g_sceneLight;
    const auto generation = Generation();
    const std::array waiting{light.measure != nullptr, light.surfaces.Complete(), light.surfaces.frame == g_frame,
        light.surfaces.generation == generation, light.ranFrame != g_frame || light.ranGeneration != generation};
    return std::ranges::find(waiting, false) == waiting.end();
}

} // namespace

void ObserveSceneSurfaces(ID3D11DeviceContext* context, bool indexedTriangle) noexcept
{
    if (!indexedTriangle || !SurfacesWanted()) return;
    auto& surfaces = g_sceneLight.surfaces;
    const bool blended = BlendsByAlpha(context);
    // With the surfaces known, only the game's own draw of the fog is left to see.
    if (surfaces.Complete() && !blended) return;
    const auto views = PixelViews(context);
    const auto composite = ReadComposite(context, views);
    if (!composite) return;
    surfaces.fogApart = surfaces.fogApart || blended;
    if (!surfaces.Complete()) RememberComposite(*composite, views);
}

void ObserveLimitedFog() noexcept
{
    if (SurfacesWanted()) g_sceneLight.surfaces.fogLimited = true;
}

void ObserveTiledLight(ID3D11DeviceContext* context) noexcept
{
    if (!SurfacesWanted()) return;
    auto& surfaces = g_sceneLight.surfaces;
    if (surfaces.writtenPairCount == surfaces.writtenPairs.size()) return;
    std::array<ComPtr<ID3D11UnorderedAccessView>, 2> outputs;
    std::array<ID3D11UnorderedAccessView*, 2> bound{};
    context->CSGetUnorderedAccessViews(0, static_cast<UINT>(bound.size()), bound.data());
    for (std::size_t slot = 0; slot < bound.size(); ++slot) outputs[slot].Attach(bound[slot]);
    if (!std::ranges::all_of(outputs, [](const auto& output) { return HoldsLight(output.Get()); })) return;
    std::array<const ID3D11Resource*, 2> pair{};
    std::ranges::transform(outputs, pair.begin(), [](const auto& output) {
        ComPtr<ID3D11Resource> resource;
        output->GetResource(&resource);
        return resource.Get();
    });
    const auto written = surfaces.WrittenPairs();
    if (std::ranges::find(written, pair) == written.end()) surfaces.writtenPairs[surfaces.writtenPairCount++] = pair;
}

bool FillsPicture(SceneSurface surface, const std::array<std::uint32_t, 2>& region) noexcept
{
    auto* const view = g_sceneLight.surfaces.View(surface);
    const auto size = view != nullptr ? TextureSize(view) : Extent{};
    return size.width >= region[0] && size.height >= region[1];
}

bool MeasureSceneLight(ID3D11DeviceContext* context, const std::array<std::uint32_t, 2>& region) noexcept
{
    if (!SurfacesWaiting()) return false;
    auto& light = g_sceneLight;
    // In whole pixels, as the tone map's region and what upscalers read are.
    const std::array drawn{std::floor(light.surfaces.region[0]), std::floor(light.surfaces.region[1])};
    const std::array scale{drawn[0] / static_cast<float>(region[0]), drawn[1] / static_cast<float>(region[1])};
    // Owned calls bypass observation, and the context stays owned until the borrowed state is back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready()) return false;
    const BorrowedComputeState borrowed(context, g_rendererDevice.activeContext1.Get());
    const auto now = Counter();
    const SceneLightConstants values{
        .region = {static_cast<std::uint32_t>(drawn[0]), static_cast<std::uint32_t>(drawn[1])},
        .scale = scale,
        .blend = Blend(now, kFollowSeconds),
        .colorBlend = Blend(now, kColorFollowSeconds),
        .whiteBalance = static_cast<float>(g_activeSettings.autoWhiteBalancePercent / 100.0),
        .fog = light.surfaces.Fog(),
        .depthScale = FillsPicture(SceneSurface::depth, region) ? std::array{1.0F, 1.0F} : scale,
        .lampPass = light.surfaces.View(SceneSurface::tiledDiffuse) ? 1.0F : 0.0F,
        .tagsFill = FillsPicture(SceneSurface::material, region) ? 1.0F : 0.0F};
    if (!PublishConstants(context, values)) return false;
    // After a load a view too dark to measure would otherwise keep the light of the place before.
    constexpr std::array<UINT, 4> zero{};
    if (!light.follows) context->ClearUnorderedAccessViewUint(light.uav.Get(), zero.data());
    context->CSSetConstantBuffers(0, 1, light.constants.GetAddressOf());
    context->CSSetUnorderedAccessViews(0, 1, light.uav.GetAddressOf(), nullptr);
    const std::array inputs{
        light.surfaces.View(SceneSurface::diffuse), light.surfaces.View(SceneSurface::tiledDiffuse),
        light.surfaces.View(SceneSurface::albedo), light.surfaces.View(SceneSurface::material)};
    context->CSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
    context->CSSetShader(light.measure.Get(), nullptr, 0);
    context->Dispatch(1, 1, 1);
    light.follows = true;
    light.measuredCounter = now;
    light.ranFrame = g_frame;
    light.ranGeneration = Generation();
    return true;
}

} // namespace fo4hdr
