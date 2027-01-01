// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonLightPass.hpp"
#include "SceneLightPass.hpp"

#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedFullscreenState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/NeonLightResources.hpp"
#include "../resources/NeonTubeResources.hpp"
#include "../resources/SceneLightResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"

#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr UINT kFrameConstantSlot{12};

[[nodiscard]] ComPtr<ID3D11Texture2D> TextureOf(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    if (view != nullptr) view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (resource) (void)resource.As(&texture);
    return texture;
}

[[nodiscard]] bool AllOf(const auto& conditions) noexcept
{
    return std::ranges::find(conditions, false) == std::end(conditions);
}

[[nodiscard]] std::uint64_t Generation() noexcept
{
    return g_evidence.resourceGeneration.load(std::memory_order_acquire);
}

// This frame's neon and surfaces are there and have not been used yet.
[[nodiscard]] bool Waiting() noexcept
{
    const auto& light = g_neonLight;
    const auto& surfaces = g_sceneLight.surfaces;
    return AllOf(std::array{light.mixed.srv != nullptr, g_neonTubes.LitNow(), g_neonTubes.spans.view != nullptr,
        light.ranFrame != g_frame || light.ranGeneration != Generation(), surfaces.Complete(),
        surfaces.frame == g_frame, surfaces.generation == Generation()});
}

// The scene to read and as a target. The game's scene is one of its own targets; another mod's that is none gets no
// light.
[[nodiscard]] bool ViewScene(ID3D11Texture2D* scene) noexcept
{
    auto& light = g_neonLight;
    if (TextureOf(light.target.Get()).Get() == scene) return true;
    D3D11_TEXTURE2D_DESC description{};
    scene->GetDesc(&description);
    constexpr UINT kBoth = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if ((description.BindFlags & kBoth) != kBoth) return false;
    return SUCCEEDED(light.device->CreateShaderResourceView(scene, nullptr, light.scene.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(light.device->CreateRenderTargetView(scene, nullptr, light.target.ReleaseAndGetAddressOf()));
}

// From one cell up to another, not included.
struct Cells
{
    ImageExtent first{}, end{};

    [[nodiscard]] ImageExtent Size() const noexcept { return {end[0] - first[0], end[1] - first[1]}; }
    [[nodiscard]] bool Any() const noexcept { return end[0] > first[0] && end[1] > first[1]; }
};

// Where this frame's tubes are, and where their light can be seen.
struct LitCells
{
    Cells tubes, reached;
};

// The cells around this frame's tubes, and so many more on each side.
[[nodiscard]] Cells CellsAround(std::uint32_t more) noexcept
{
    const auto& tubes = g_neonTubes;
    Cells cells{};
    for (std::size_t axis = 0; axis < cells.first.size(); ++axis)
    {
        const float scale = tubes.picture[axis] / static_cast<float>(kNeonLightCell);
        const auto last = g_neonLight.size[axis];
        // Temporal anti-aliasing moves the picture by up to a pixel.
        const float from = std::floor(tubes.area[axis] * scale - 0.125F) - static_cast<float>(more);
        const float to = std::ceil(tubes.area[axis + 2] * scale + 0.125F) + static_cast<float>(more);
        cells.first[axis] = std::min(static_cast<std::uint32_t>(std::max(from, 0.0F)), last);
        cells.end[axis] = std::min(static_cast<std::uint32_t>(std::max(to, 0.0F)), last);
    }
    return cells;
}

[[nodiscard]] bool PublishConstants(
    ID3D11DeviceContext* context, const std::array<float, 2>& region, const LitCells& cells) noexcept
{
    const auto& tubes = g_neonTubes;
    const auto& drawn = g_sceneLight.surfaces.region;
    const bool depthFills = FillsPicture(
        SceneSurface::depth, {static_cast<std::uint32_t>(region[0]), static_cast<std::uint32_t>(region[1])});
    NeonLightConstants values{.picture = tubes.picture,
        .strength = static_cast<float>(g_activeSettings.lighting.neonSurfaceLightPercent / 100.0),
        .tubes = cells.tubes.first,
        .first = cells.reached.first,
        .shares = tubes.shares};
    for (std::size_t axis = 0; axis < region.size(); ++axis)
    {
        const float pixels = region[axis];
        values.scenePerPixel[axis] = pixels / tubes.picture[axis];
        // In whole pixels: an upscaler can have the surfaces drawn into a copy without the fraction.
        values.surfaceScale[axis] = std::floor(drawn[axis]) / std::floor(pixels);
        values.depthScale[axis] = depthFills ? 1.0F : values.surfaceScale[axis];
        values.place[axis] = tubes.picture[axis] /
            (pixels * static_cast<float>(g_neonLight.size[axis] * kNeonLightCell));
    }
    auto* const buffer = g_neonLight.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

struct Pass
{
    ID3D11ComputeShader* shader;
    std::array<ID3D11ShaderResourceView*, 3> inputs;
    std::array<ID3D11UnorderedAccessView*, 2> outputs;
    ImageExtent size;
};

// The outputs first, so that no input is still bound for writing.
void Run(ID3D11DeviceContext* context, const Pass& pass) noexcept
{
    constexpr UINT kGroup = 8;
    context->CSSetUnorderedAccessViews(0, static_cast<UINT>(pass.outputs.size()), pass.outputs.data(), nullptr);
    context->CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
    context->CSSetShader(pass.shader, nullptr, 0);
    context->Dispatch((pass.size[0] + kGroup - 1U) / kGroup, (pass.size[1] + kGroup - 1U) / kGroup, 1);
}

// The tubes' light at an eighth of their picture's size, in ever smaller copies, mixed for the surfaces it reaches.
void MakeLight(ID3D11DeviceContext* context, const LitCells& cells) noexcept
{
    const auto& light = g_neonLight;
    // The levels blend what lies around the tubes, too.
    constexpr std::array<FLOAT, 4> kDark{};
    for (const auto* chain : {&light.cast, &light.ahead})
        context->ClearUnorderedAccessViewFloat(chain->outputs[0].Get(), kDark.data());
    context->CSSetConstantBuffers(0, 1, light.constants.GetAddressOf());
    Run(context, {light.gather.Get(),
        {g_neonTubes.spans.view.Get(), light.scene.Get(), g_sceneLight.surfaces.View(SceneSurface::depth)},
        {light.cast.outputs[0].Get(), light.ahead.outputs[0].Get()}, cells.tubes.Size()});
    auto size = light.size;
    for (std::uint32_t level = 1; level < kNeonLightLevels; ++level)
    {
        size = {std::max(size[0] / 2U, 1U), std::max(size[1] / 2U, 1U)};
        Run(context, {light.halve.Get(), {light.cast.levels[level - 1].Get(), light.ahead.levels[level - 1].Get()},
            {light.cast.outputs[level].Get(), light.ahead.outputs[level].Get()}, size});
    }
    Run(context, {light.mix.Get(), {light.cast.all.Get(), light.ahead.all.Get()}, {light.mixed.uav.Get()},
        cells.reached.Size()});
    // The draw reads what the last pass wrote.
    constexpr std::array<ID3D11UnorderedAccessView*, 2> kNone{};
    context->CSSetUnorderedAccessViews(0, static_cast<UINT>(kNone.size()), kNone.data(), nullptr);
}

// The scene's pixels that the light reaches. The outermost cells have no neighbor to blend with and are left out where
// the picture goes on.
[[nodiscard]] D3D11_VIEWPORT LitPixels(const std::array<float, 2>& region, const Cells& reached) noexcept
{
    std::array<float, 2> from{}, to{};
    for (std::size_t axis = 0; axis < region.size(); ++axis)
    {
        const float pixels = region[axis];
        const float cell = kNeonLightCell * pixels / g_neonTubes.picture[axis];
        const bool starts = reached.first[axis] == 0U, ends = reached.end[axis] == g_neonLight.size[axis];
        from[axis] = starts ? 0.0F : std::ceil(cell * static_cast<float>(reached.first[axis] + 1U));
        to[axis] = ends ? pixels : std::floor(cell * static_cast<float>(reached.end[axis] - 1U));
    }
    return {from[0], from[1], std::max(to[0] - from[0], 0.0F), std::max(to[1] - from[1], 0.0F), 0.0F, 1.0F};
}

void DrawLight(ID3D11DeviceContext* context, const D3D11_VIEWPORT& viewport) noexcept
{
    const auto& light = g_neonLight;
    const auto& surfaces = g_sceneLight.surfaces;
    const std::array inputs{light.mixed.srv.Get(), surfaces.View(SceneSurface::depth),
        surfaces.View(SceneSurface::albedo), surfaces.View(SceneSurface::diffuse),
        surfaces.View(SceneSurface::material), surfaces.View(SceneSurface::tiledDiffuse)};
    context->OMSetRenderTargets(1, light.target.GetAddressOf(), nullptr);
    context->OMSetBlendState(light.additive.Get(), nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->OMSetDepthStencilState(nullptr, 0);
    context->RSSetState(nullptr);
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(light.vertex.Get(), nullptr, 0);
    // The guard has taken the geometry shader away.
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(light.program.Get(), nullptr, 0);
    context->PSSetConstantBuffers(0, 1, light.constants.GetAddressOf());
    context->PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
    context->Draw(3, 0);
}

// The game's sampler at the first slot of both stages, put back at the end.
class ScopedSamplers
{
public:
    ScopedSamplers(ID3D11DeviceContext* context, ID3D11SamplerState* own) noexcept : context_(context)
    {
        context->CSGetSamplers(0, 1, &compute_);
        context->PSGetSamplers(0, 1, &pixel_);
        context->CSSetSamplers(0, 1, &own);
        context->PSSetSamplers(0, 1, &own);
    }
    ~ScopedSamplers() noexcept
    {
        context_->CSSetSamplers(0, 1, compute_.GetAddressOf());
        context_->PSSetSamplers(0, 1, pixel_.GetAddressOf());
    }
    ScopedSamplers(const ScopedSamplers&) = delete;
    ScopedSamplers& operator=(const ScopedSamplers&) = delete;

private:
    ID3D11DeviceContext* context_;
    ComPtr<ID3D11SamplerState> compute_, pixel_;
};

// Whether the world just drawn has neon that is to light something. Neon asks for images of its target's size before it
// can be marked in them.
[[nodiscard]] bool WantsLight() noexcept
{
    const auto& tubes = g_neonTubes;
    const bool unmarked = tubes.requested != ImageExtent{} && tubes.requested != tubes.size;
    return tubes.LitNow() || unmarked;
}

// Lights the world just drawn, in the target that its neon was drawn to.
[[nodiscard]] bool LightWorld() noexcept
{
    auto* const context = g_rendererDevice.activeContext;
    const auto* const record = FindDrawObservation(context);
    const bool safe = record != nullptr && OwnedWorkSafe(context, *record);
    return safe && AddNeonLight(context, {g_neonTubes.scene.Get(), g_neonTubes.picture});
}

} // namespace

bool AddNeonLight(ID3D11DeviceContext* context, const NeonLightInput& input) noexcept
{
    const auto scene = TextureOf(Waiting() ? input.scene : nullptr);
    if (!scene || !ViewScene(scene.Get())) return false;
    auto* const context1 = g_rendererDevice.activeContext1.Get();
    // The game leaves the frame's constants bound after its composites.
    ComPtr<ID3D11Buffer> frame;
    UINT first{}, count{};
    ConstantBufferRangeSlot(context1, ConstantBufferStage::pixel, kFrameConstantSlot).Get(&frame, &first, &count);
    // Owned calls bypass observation, and the context stays owned until the borrowed state is back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    const LitCells cells{.tubes = CellsAround(0), .reached = CellsAround(kNeonLightReach)};
    const std::array ready{frame != nullptr, presentation.Ready(), cells.tubes.Any()};
    if (!AllOf(ready) || !PublishConstants(context, input.region, cells)) return false;
    g_neonLight.ranFrame = g_frame;
    g_neonLight.ranGeneration = Generation();
    // The general guard restores b0 only.
    ScopedD3D11ComputeConstantBuffer frameConstants;
    frameConstants.Capture(context, context1, kFrameConstantSlot);
    const BorrowedFullscreenState borrowed(context, context1, scene.Get());
    if (!borrowed.Ready()) return false;
    const ScopedSamplers samplers(context, g_neonLight.sampler.Get());
    ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, kFrameConstantSlot)
        .Set(frame.GetAddressOf(), &first, &count);
    MakeLight(context, cells);
    DrawLight(context, LitPixels(input.region, cells.reached));
    return true;
}

void LightNeonSurfaces() noexcept
{
    // Present's thread owns the neon, so nothing is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    // Without a look at the draws nothing tells whether any was neon.
    const bool right = g_neonTubesActive.load(std::memory_order_acquire) && (!WantsLight() || LightWorld());
    g_keptNeonLightPercent = right ? g_activeSettings.lighting.neonSurfaceLightPercent : 0.0;
}

} // namespace fo4hdr
