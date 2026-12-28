// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonTubePass.hpp"

#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../ShaderRegistry.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11PixelBindings.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/NeonTubeResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// Where the depth program reads the mask, and the tube's program the depths and then what is nearest.
constexpr UINT kNeonShapeSlot{8};
constexpr UINT kNeonNearestSlot{9};
constexpr UINT kFrameConstantSlot{12};
// The images hold draws 1 to 255, and 0 is no tube.
constexpr std::uint32_t kLastDraw{255};
// In game units, where the game layer knows no width by name. The game's other tubes are 0.5 to 2 wide.
constexpr float kWidestTube{2.6F};
// The pixels up to which NeonTube.ps.hlsl leaves any tube flat.
constexpr float kFlatPixels{2.5F};

// For this thread's next draw alone.
thread_local EffectDraw t_effect{};

struct NeonTubeMesh
{
    // Which of the game's tube shaders draws it.
    std::size_t shader{};
    // The picture's width in game units at its distance, or 0.
    float viewWidth{};
    float widestTube{};
};

// A draw to round, the picture it is drawn to in pixels, whether it lights each pixel only once, and the game's depth.
struct NeonWork
{
    NeonTubeMesh mesh;
    std::array<float, 2> picture{};
    bool hidesOverlaps{};
    ComPtr<ID3D11DepthStencilView> depth;
};

// The size of a single-sample target's first mip, or nothing.
[[nodiscard]] ImageExtent TargetSize(ID3D11RenderTargetView* view) noexcept
{
    if (view == nullptr) return {};
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    view->GetDesc(&description);
    if (description.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || description.Texture2D.MipSlice != 0)
        return {};
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return {};
    D3D11_TEXTURE2D_DESC texels{};
    texture->GetDesc(&texels);
    return texels.SampleDesc.Count == 1 ? ImageExtent{texels.Width, texels.Height} : ImageExtent{};
}

// Which of the game's neon tube shaders is bound.
[[nodiscard]] std::optional<std::size_t> TubeShader(DrawObservation& record) noexcept
{
    if (record.expectedBoundShader == nullptr) return std::nullopt;
    if (record.neonShader != record.expectedBoundShader)
    {
        record.neonShader = record.expectedBoundShader;
        record.neonTube = FindNeonTubeShader(record.neonShader);
    }
    return record.neonTube;
}

// What to draw round, or nothing. Flames, lamp glow and screens have the textured shaders, too, so there only a name
// tells neon.
[[nodiscard]] std::optional<NeonTubeMesh> FindNeon(DrawObservation& record, const EffectDraw& effect) noexcept
{
    const auto shader = TubeShader(record);
    if (!shader) return std::nullopt;
    const bool named = effect.widestTube > 0.0F;
    if (*shader >= kTexturedNeonShader && !named) return std::nullopt;
    return NeonTubeMesh{*shader, effect.viewWidth, named ? effect.widestTube : kWidestTube};
}

// Whether a draw with that shader may be ours.
[[nodiscard]] bool MayRound(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    // Present's thread owns the resources, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    return bound.Get() == record.expectedBoundShader && OwnedWorkSafe(context, record);
}

// Whether the images have the target's size. Present makes them for the frame's largest target, so that a
// reflection with neon in it does not take the scene's away.
[[nodiscard]] bool ImagesFit(ImageExtent target) noexcept
{
    auto& requested = g_neonTubes.requested;
    if (Texels(target) > Texels(requested)) requested = target;
    return target != ImageExtent{} && target == g_neonTubes.size;
}

// The size of the drawn picture, or nothing below one pixel.
[[nodiscard]] std::optional<std::array<float, 2>> PictureSize(ID3D11DeviceContext* context) noexcept
{
    D3D11_VIEWPORT viewport{};
    UINT count = 1;
    context->RSGetViewports(&count, &viewport);
    if (!(std::min(viewport.Width, viewport.Height) >= 1.0F)) return std::nullopt;
    return std::array{viewport.TopLeftX + viewport.Width, viewport.TopLeftY + viewport.Height};
}

// Whether the effect is so far away that even its widest tube is too thin in the picture to be rounded.
[[nodiscard]] bool StaysFlat(const NeonTubeMesh& mesh, float pictureWidth) noexcept
{
    return mesh.viewWidth > 0.0F && mesh.widestTube * pictureWidth <= kFlatPixels * mesh.viewWidth;
}

// Whether a mesh with that shader may light each pixel only once. One with vertex colors keeps all its parts, because
// one that fades to black can lie before a bright one, as on the Sentry Bot. No sign has them but Fiddler's Green, whose
// parts do not overlap.
[[nodiscard]] bool HidesOverlaps(std::size_t shader) noexcept
{
    const bool vertexColors = shader % kTexturedNeonShader == 1U;
    return g_activeSettings.lighting.neonHidesOverlaps && !vertexColors;
}

// What to do with a draw, or nothing.
[[nodiscard]] std::optional<NeonWork> PlanWork(
    ID3D11DeviceContext* context, const DrawObservation& record, const NeonTubeMesh& mesh) noexcept
{
    if (!MayRound(context, record)) return std::nullopt;
    NeonWork work{.mesh = mesh};
    ComPtr<ID3D11RenderTargetView> target;
    // Another mod's view for unordered writes may hold the slot of a second target.
    ComPtr<ID3D11UnorderedAccessView> beside;
    context->OMGetRenderTargetsAndUnorderedAccessViews(1, &target, &work.depth, 1, 1, &beside);
    if (!ImagesFit(TargetSize(target.Get()))) return std::nullopt;
    const auto picture = PictureSize(context);
    if (!picture || StaysFlat(mesh, picture->front())) return std::nullopt;
    work.picture = *picture;
    work.hidesOverlaps = g_neonTubes.nearest.view && !beside && HidesOverlaps(mesh.shader);
    return work;
}

// Gives the draw its number in the images.
[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, const NeonWork& work) noexcept
{
    auto& tubes = g_neonTubes;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(tubes.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    tubes.draw = tubes.draw % kLastDraw + 1U;
    const auto& lighting = g_activeSettings.lighting;
    const NeonTubeConstants values{.draw = tubes.draw,
        .roundness = static_cast<float>(lighting.neonRoundnessPercent / 100.0),
        .picture = work.picture,
        .widestTube = work.mesh.widestTube,
        .hidesOverlaps = work.hidesOverlaps ? 1U : 0U,
        .smoothsBends = lighting.neonSmoothsBends ? 1U : 0U};
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(tubes.constants.Get(), 0);
    return true;
}

// The game's targets, blend and depth states, put back at the end. Views for unordered writes beside the
// targets stay bound throughout.
class ScopedOutputs
{
public:
    explicit ScopedOutputs(ID3D11DeviceContext* context) noexcept : context_(context)
    {
        context->OMGetRenderTargets(static_cast<UINT>(targets_.size()), targets_.data(), &depth_);
        context->OMGetBlendState(&blend_, blendFactor_.data(), &sampleMask_);
        context->OMGetDepthStencilState(&depthState_, &stencilReference_);
    }

    ~ScopedOutputs() noexcept
    {
        // Targets and unordered views share their slots, so an empty one must not take a view's.
        const auto last = std::ranges::find_if(targets_.rbegin(), targets_.rend(),
            [](const auto* target) { return target != nullptr; });
        Set({targets_.data(), static_cast<std::size_t>(targets_.rend() - last)}, depth_.Get());
        context_->OMSetBlendState(blend_.Get(), blendFactor_.data(), sampleMask_);
        context_->OMSetDepthStencilState(depthState_.Get(), stencilReference_);
        for (auto* target : targets_)
            if (target != nullptr) target->Release();
    }

    ScopedOutputs(const ScopedOutputs&) = delete;
    ScopedOutputs& operator=(const ScopedOutputs&) = delete;

    void Set(std::span<ID3D11RenderTargetView* const> targets, ID3D11DepthStencilView* depth) const noexcept
    {
        context_->OMSetRenderTargetsAndUnorderedAccessViews(static_cast<UINT>(targets.size()), targets.data(), depth,
            0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    }

private:
    ID3D11DeviceContext* context_;
    std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets_{};
    ComPtr<ID3D11DepthStencilView> depth_;
    ComPtr<ID3D11BlendState> blend_;
    std::array<FLOAT, 4> blendFactor_{};
    UINT sampleMask_{};
    ComPtr<ID3D11DepthStencilState> depthState_;
    UINT stencilReference_{};
};

// Repeats the draw twice into images of our own: its pixels, then how deep each lies in their shape.
void DrawShape(ID3D11DeviceContext* context, const NeonWork& work, const DrawInvocation& draw) noexcept
{
    const auto& tubes = g_neonTubes;
    const auto shader = work.mesh.shader;
    auto* const depth = work.depth.Get();
    const bool textured = shader >= kTexturedNeonShader;
    constexpr std::array<FLOAT, 4> kNoTube{};
    if (tubes.draw == 1U)
        for (const auto* image : {&tubes.mask, &tubes.depth, &tubes.nearest})
            if (image->target) context->ClearRenderTargetView(image->target.Get(), kNoTube.data());
    const ScopedOutputs outputs(context);
    context->OMSetBlendState(tubes.marking.Get(), nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->OMSetDepthStencilState(tubes.depthTest.Get(), 0);
    const std::array marks{tubes.mask.target.Get(), tubes.nearest.target.Get()};
    outputs.Set(std::span{marks}.first(work.hidesOverlaps ? 2U : 1U), depth);
    BindOriginalPixelShader(context, tubes.maskPrograms[textured].Get());
    draw();
    // The mask can be read once it is no target any more.
    outputs.Set({tubes.depth.target.GetAddressOf(), 1}, depth);
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->PSSetShaderResources(kNeonShapeSlot, 1, tubes.mask.view.GetAddressOf());
    BindOriginalPixelShader(context, tubes.depthPrograms[std::min(shader, kTexturedNeonShader)].Get());
    draw();
}

// Our program, the depths and the frame's constants take the game's place at the pixel stage for one draw.
class ScopedNeonTubeDraw
{
public:
    ScopedNeonTubeDraw(ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw,
        const NeonTubeMesh& mesh) noexcept
    {
        const auto work = PlanWork(context, record, mesh);
        if (!work) return;
        const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
        if (!presentation.Ready() || !Borrow(context, record, *work)) return;
        DrawShape(context, *work, draw);
        context->PSSetShaderResources(kNeonShapeSlot, 1, g_neonTubes.depth.view.GetAddressOf());
        context->PSSetShaderResources(kNeonNearestSlot, 1, g_neonTubes.nearest.view.GetAddressOf());
        BindOriginalPixelShader(context, g_neonTubes.programs[mesh.shader].Get());
    }

    ~ScopedNeonTubeDraw() noexcept
    {
        if (context_ == nullptr) return;
        BindOriginalPixelShader(context_, game_.Get());
        context_->PSSetShaderResources(kNeonNearestSlot, 1, gameView_.GetAddressOf());
        PixelFrameConstants().Set(frame_.GetAddressOf(), &firstConstant_, &constantCount_);
    }

    ScopedNeonTubeDraw(const ScopedNeonTubeDraw&) = delete;
    ScopedNeonTubeDraw& operator=(const ScopedNeonTubeDraw&) = delete;

private:
    [[nodiscard]] static ConstantBufferRangeSlot PixelFrameConstants() noexcept
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kFrameConstantSlot};
    }

    [[nodiscard]] bool Borrow(
        ID3D11DeviceContext* context, const DrawObservation& record, const NeonWork& work) noexcept
    {
        auto* const context1 = g_rendererDevice.activeContext1.Get();
        // The game binds the frame's constants for its vertex shader; its own pixel shader needs none.
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        const ConstantBufferRangeSlot vertex(context1, ConstantBufferStage::vertex, kFrameConstantSlot);
        vertex.Get(&frame, &first, &count);
        if (!frame || !PublishConstants(context, work)) return false;
        if (!bindings_.Bind(context, context1,
                {.constantBufferSlot = kProductionOperatorConstantSlot,
                .constantBuffer = g_neonTubes.constants.Get(),
                .extraShaderResourceSlot = kNeonShapeSlot, .extraShaderResource = g_neonTubes.depth.view.Get(),
                .rejectExtraShaderResourceCollision = false}))
            return false;
        PixelFrameConstants().Get(&frame_, &firstConstant_, &constantCount_);
        PixelFrameConstants().Set(frame.GetAddressOf(), &first, &count);
        context->PSGetShaderResources(kNeonNearestSlot, 1, &gameView_);
        game_ = record.expectedBoundShader;
        context_ = context;
        return true;
    }

    // Set while the game's shader and constants are away.
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11PixelShader> game_;
    ComPtr<ID3D11ShaderResourceView> gameView_;
    ComPtr<ID3D11Buffer> frame_;
    UINT firstConstant_{}, constantCount_{};
    ScopedD3D11PixelBindings bindings_;
};

} // namespace

void SetEffectDraw(const EffectDraw& effect) noexcept { t_effect = effect; }

void DrawNeonTube(ID3D11DeviceContext* context, DrawObservation& record, const DrawInvocation& draw) noexcept
{
    const auto neon = FindNeon(record, std::exchange(t_effect, {}));
    if (!neon) return draw();
    const ScopedNeonTubeDraw tube(context, record, draw, *neon);
    draw();
}

} // namespace fo4hdr
