// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonTubePass.hpp"

#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../ShaderRegistry.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11PixelBindings.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/NeonTubeResources.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr UINT kNeonMaskSlot{8};
constexpr UINT kFrameConstantSlot{12};
// The mask's texels hold 1 to 255, and 0 is no tube.
constexpr std::uint32_t kLastDraw{255};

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

// Which of the game's neon tube shaders is bound, if the draw may be ours.
[[nodiscard]] std::optional<std::size_t> BoundTube(
    ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const auto index = FindNeonTubeShader(record.expectedBoundShader);
    // Present's thread owns the resources, so nothing else is read before this check.
    if (!index || GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire))
        return std::nullopt;
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    const bool ours = bound.Get() == record.expectedBoundShader && OwnedWorkSafe(context, record);
    return ours ? index : std::nullopt;
}

[[nodiscard]] constexpr std::uint64_t Texels(ImageExtent size) noexcept
{
    return std::uint64_t{size[0]} * size[1];
}

// Whether the mask has the target's size. Present makes one for the frame's largest target, so that a
// reflection with neon in it does not take the scene's away.
[[nodiscard]] bool MaskFits(ImageExtent target) noexcept
{
    auto& requested = g_neonTubes.requested;
    if (Texels(target) > Texels(requested)) requested = target;
    return target != ImageExtent{} && target == g_neonTubes.size;
}

// Gives the draw its number in the mask.
[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context) noexcept
{
    D3D11_VIEWPORT viewport{};
    UINT count = 1;
    context->RSGetViewports(&count, &viewport);
    if (!(std::min(viewport.Width, viewport.Height) >= 1.0F)) return false;
    auto& tubes = g_neonTubes;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(tubes.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    tubes.draw = tubes.draw % kLastDraw + 1U;
    const NeonTubeConstants values{.draw = tubes.draw,
        .roundness = static_cast<float>(g_activeSettings.lighting.neonRoundnessPercent / 100.0),
        .picture = {viewport.TopLeftX + viewport.Width, viewport.TopLeftY + viewport.Height}};
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(tubes.constants.Get(), 0);
    return true;
}

void DrawMask(ID3D11DeviceContext* context, ID3D11DepthStencilView* depth, const DrawInvocation& draw) noexcept
{
    const auto& tubes = g_neonTubes;
    const BorrowedComputeState outputs(context, g_rendererDevice.activeContext1.Get());
    ComPtr<ID3D11BlendState> blend;
    std::array<FLOAT, 4> blendFactor{};
    UINT sampleMask{};
    context->OMGetBlendState(&blend, blendFactor.data(), &sampleMask);
    ComPtr<ID3D11DepthStencilState> depthState;
    UINT stencilReference{};
    context->OMGetDepthStencilState(&depthState, &stencilReference);

    constexpr std::array<FLOAT, 4> kNoTube{};
    if (tubes.draw == 1U) context->ClearRenderTargetView(tubes.maskTarget.Get(), kNoTube.data());
    context->OMSetRenderTargets(1, tubes.maskTarget.GetAddressOf(), depth);
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->OMSetDepthStencilState(tubes.depthTest.Get(), 0);
    BindOriginalPixelShader(context, tubes.maskProgram.Get());
    draw();

    context->OMSetBlendState(blend.Get(), blendFactor.data(), sampleMask);
    context->OMSetDepthStencilState(depthState.Get(), stencilReference);
}

// Our program, the mask and the frame's constants take the game's place at the pixel stage for one draw.
class ScopedNeonTubeDraw
{
public:
    ScopedNeonTubeDraw(
        ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw) noexcept
    {
        const auto index = BoundTube(context, record);
        if (!index) return;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11DepthStencilView> depth;
        context->OMGetRenderTargets(1, &target, &depth);
        if (!MaskFits(TargetSize(target.Get()))) return;
        const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
        if (presentation.Ready() && PublishConstants(context))
            Draw(context, record, {g_neonTubes.programs[*index].Get(), depth.Get(), draw});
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
    struct Tube
    {
        ID3D11PixelShader* program;
        ID3D11DepthStencilView* depth;
        const DrawInvocation& draw;
    };

    [[nodiscard]] static ConstantBufferRangeSlot PixelFrameConstants() noexcept
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kFrameConstantSlot};
    }

    void Draw(ID3D11DeviceContext* context, const DrawObservation& record, const Tube& tube) noexcept
    {
        auto* const constants = g_neonTubes.constants.Get();
        auto* const context1 = g_rendererDevice.activeContext1.Get();
        // The game binds the frame's constants for its vertex shader; its own pixel shader needs none.
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        const ConstantBufferRangeSlot vertex(context1, ConstantBufferStage::vertex, kFrameConstantSlot);
        vertex.Get(&frame, &first, &count);
        if (!frame) return;
        {
            ScopedD3D11PixelBindings mask;
            if (!mask.Bind(context, context1,
                    {.constantBufferSlot = kProductionOperatorConstantSlot, .constantBuffer = constants}))
                return;
            game_ = record.expectedBoundShader;
            DrawMask(context, tube.depth, tube.draw);
            BindOriginalPixelShader(context, game_.Get());
        }
        if (!bindings_.Bind(context, context1,
                {.constantBufferSlot = kProductionOperatorConstantSlot, .constantBuffer = constants,
                .extraShaderResourceSlot = kNeonMaskSlot, .extraShaderResource = g_neonTubes.mask.Get(),
                .rejectExtraShaderResourceCollision = false}))
            return;
        PixelFrameConstants().Get(&frame_, &firstConstant_, &constantCount_);
        PixelFrameConstants().Set(frame.GetAddressOf(), &first, &count);
        BindOriginalPixelShader(context, tube.program);
        context_ = context;
    }

    // Set while the game's shader and constants are away.
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11PixelShader> game_;
    ComPtr<ID3D11Buffer> frame_;
    UINT firstConstant_{}, constantCount_{};
    ScopedD3D11PixelBindings bindings_;
};

} // namespace

void DrawNeonTube(ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw) noexcept
{
    const ScopedNeonTubeDraw tube(context, record, draw);
    draw();
}

} // namespace fo4hdr
