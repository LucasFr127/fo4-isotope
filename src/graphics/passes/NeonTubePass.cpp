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

// Where the depth program reads the mask, and the tube's program the depths.
constexpr UINT kNeonShapeSlot{8};
constexpr UINT kFrameConstantSlot{12};
// The images hold draws 1 to 255, and 0 is no tube.
constexpr std::uint32_t kLastDraw{255};
// The widest tube in game units, as in NeonTubeConstants.hlsli, and the pixels up to which NeonTube.ps.hlsl leaves
// any tube flat.
constexpr float kWidestTube{2.6F};
constexpr float kFlatPixels{2.5F};

// For this thread's next draw alone, or 0 where the game layer did not tell.
thread_local float t_effectViewWidth{};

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

// Whether the effect is so far away that even the widest tube is too thin in the picture to be rounded.
[[nodiscard]] bool StaysFlat(float viewWidth, float pictureWidth) noexcept
{
    return viewWidth > 0.0F && kWidestTube * pictureWidth <= kFlatPixels * viewWidth;
}

// Gives the draw its number in the images.
[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, const std::array<float, 2>& picture) noexcept
{
    auto& tubes = g_neonTubes;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(tubes.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    tubes.draw = tubes.draw % kLastDraw + 1U;
    const NeonTubeConstants values{.draw = tubes.draw,
        .roundness = static_cast<float>(g_activeSettings.lighting.neonRoundnessPercent / 100.0),
        .picture = picture};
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
void DrawShape(ID3D11DeviceContext* context, ID3D11DepthStencilView* depth, std::size_t index,
    const DrawInvocation& draw) noexcept
{
    const auto& tubes = g_neonTubes;
    constexpr std::array<FLOAT, 4> kNoTube{};
    if (tubes.draw == 1U)
        for (const auto* image : {&tubes.mask, &tubes.depth})
            context->ClearRenderTargetView(image->target.Get(), kNoTube.data());
    const ScopedOutputs outputs(context);
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->OMSetDepthStencilState(tubes.depthTest.Get(), 0);
    outputs.Set({tubes.mask.target.GetAddressOf(), 1}, depth);
    BindOriginalPixelShader(context, tubes.maskProgram.Get());
    draw();
    // The mask can be read once it is no target any more.
    outputs.Set({tubes.depth.target.GetAddressOf(), 1}, depth);
    context->PSSetShaderResources(kNeonShapeSlot, 1, tubes.mask.view.GetAddressOf());
    BindOriginalPixelShader(context, tubes.depthPrograms[index].Get());
    draw();
}

struct NeonTubeMesh
{
    // Which of the game's tube shaders draws it.
    std::size_t shader{};
    // The picture's width in game units at its distance, or 0.
    float viewWidth{};
};

// Our program, the depths and the frame's constants take the game's place at the pixel stage for one draw.
class ScopedNeonTubeDraw
{
public:
    ScopedNeonTubeDraw(ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw,
        const NeonTubeMesh& mesh) noexcept
    {
        if (!MayRound(context, record)) return;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11DepthStencilView> depth;
        context->OMGetRenderTargets(1, &target, &depth);
        if (!ImagesFit(TargetSize(target.Get()))) return;
        const auto picture = PictureSize(context);
        if (!picture || StaysFlat(mesh.viewWidth, picture->front())) return;
        const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
        if (!presentation.Ready() || !Borrow(context, record, *picture)) return;
        DrawShape(context, depth.Get(), mesh.shader, draw);
        context->PSSetShaderResources(kNeonShapeSlot, 1, g_neonTubes.depth.view.GetAddressOf());
        BindOriginalPixelShader(context, g_neonTubes.programs[mesh.shader].Get());
    }

    ~ScopedNeonTubeDraw() noexcept
    {
        if (context_ == nullptr) return;
        BindOriginalPixelShader(context_, game_.Get());
        PixelFrameConstants().Set(frame_.GetAddressOf(), &firstConstant_, &constantCount_);
    }

    ScopedNeonTubeDraw(const ScopedNeonTubeDraw&) = delete;
    ScopedNeonTubeDraw& operator=(const ScopedNeonTubeDraw&) = delete;

private:
    [[nodiscard]] static ConstantBufferRangeSlot PixelFrameConstants() noexcept
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kFrameConstantSlot};
    }

    [[nodiscard]] bool Borrow(ID3D11DeviceContext* context, const DrawObservation& record,
        const std::array<float, 2>& picture) noexcept
    {
        auto* const context1 = g_rendererDevice.activeContext1.Get();
        // The game binds the frame's constants for its vertex shader; its own pixel shader needs none.
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        const ConstantBufferRangeSlot vertex(context1, ConstantBufferStage::vertex, kFrameConstantSlot);
        vertex.Get(&frame, &first, &count);
        if (!frame || !PublishConstants(context, picture)) return false;
        if (!bindings_.Bind(context, context1,
                {.constantBufferSlot = kProductionOperatorConstantSlot,
                .constantBuffer = g_neonTubes.constants.Get(),
                .extraShaderResourceSlot = kNeonShapeSlot, .extraShaderResource = g_neonTubes.depth.view.Get(),
                .rejectExtraShaderResourceCollision = false}))
            return false;
        PixelFrameConstants().Get(&frame_, &firstConstant_, &constantCount_);
        PixelFrameConstants().Set(frame.GetAddressOf(), &first, &count);
        game_ = record.expectedBoundShader;
        context_ = context;
        return true;
    }

    // Set while the game's shader and constants are away.
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11PixelShader> game_;
    ComPtr<ID3D11Buffer> frame_;
    UINT firstConstant_{}, constantCount_{};
    ScopedD3D11PixelBindings bindings_;
};

} // namespace

void SetEffectViewWidth(float units) noexcept { t_effectViewWidth = units; }

void DrawNeonTube(ID3D11DeviceContext* context, DrawObservation& record, const DrawInvocation& draw) noexcept
{
    const float viewWidth = std::exchange(t_effectViewWidth, 0.0F);
    const auto index = TubeShader(record);
    if (!index) return draw();
    const ScopedNeonTubeDraw tube(context, record, draw, {*index, viewWidth});
    draw();
}

} // namespace fo4hdr
