// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SoftGlowPass.hpp"

#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"

#include <wrl/client.h>

#include <array>
#include <cstring>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

struct Pass
{
    ID3D11ComputeShader* shader;
    ID3D11Buffer* constants;
    std::array<ID3D11ShaderResourceView*, 2> inputs;
    ID3D11UnorderedAccessView* output;
    ImageExtent size;
};

// The output first, so that no input is still bound for writing.
void Run(ID3D11DeviceContext* context, const Pass& pass) noexcept
{
    constexpr UINT kGroup = 8;
    context->CSSetUnorderedAccessViews(0, 1, &pass.output, nullptr);
    context->CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
    context->CSSetConstantBuffers(0, 1, &pass.constants);
    context->CSSetShader(pass.shader, nullptr, 0);
    context->Dispatch((pass.size[0] + kGroup - 1U) / kGroup, (pass.size[1] + kGroup - 1U) / kGroup, 1);
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, bool scaleFirst) noexcept
{
    const SoftGlowConstants values{.amount = static_cast<float>(g_activeSettings.softGlowPercent / 100.0),
        .scaleFirst = scaleFirst ? 1U : 0U};
    auto* buffer = g_softGlow.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

// Down to the widest level, back up through each, then into the bloom's own layout.
void DispatchLevels(ID3D11DeviceContext* context, ID3D11ShaderResourceView* bloom) noexcept
{
    const auto& glow = g_softGlow;
    const auto& levels = glow.levels;
    auto* constants = glow.constants.Get();
    Run(context, {glow.first.Get(), constants, {bloom}, levels[0].uav.Get(), glow.extents[0]});
    for (std::size_t level = 1; level < levels.size(); ++level)
        Run(context, {glow.down.Get(), constants, {levels[level - 1].srv.Get()}, levels[level].uav.Get(),
            glow.extents[level]});
    auto* wider = levels.back().srv.Get();
    for (std::size_t level = glow.glow.size(); level-- > 0;)
    {
        Run(context, {glow.up.Get(), glow.levelConstants[level].Get(), {levels[level].srv.Get(), wider},
            glow.glow[level].uav.Get(), glow.extents[level]});
        wider = glow.glow[level].srv.Get();
    }
    Run(context, {glow.combine.Get(), constants, {bloom, wider}, glow.bloom.uav.Get(), glow.size.bloom});
}

// Images of this size exist, and this frame's first tone map has not used them yet.
[[nodiscard]] bool Ready(const SoftGlowInput& input) noexcept
{
    auto& glow = g_softGlow;
    glow.requested = input.size;
    if (glow.bloom.srv == nullptr || glow.size != input.size) return false;
    const auto generation = g_evidence.resourceGeneration.load(std::memory_order_acquire);
    if (glow.ranFrame == g_frame && glow.ranGeneration == generation) return false;
    glow.ranFrame = g_frame;
    glow.ranGeneration = generation;
    return true;
}

} // namespace

ID3D11ShaderResourceView* RunSoftGlow(ID3D11DeviceContext* context, const SoftGlowInput& input) noexcept
{
    if (!Ready(input)) return nullptr;
    // Owned calls bypass observation, and the context stays owned until the borrowed state is back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready() || !PublishConstants(context, input.scaleFirst)) return nullptr;
    auto* context1 = g_rendererDevice.activeContext1.Get();
    // The general guard restores b0 only, so the game's b2 range has its own.
    ScopedD3D11ComputeConstantBuffer gameConstants;
    gameConstants.Capture(context, context1, 2);
    const BorrowedComputeState borrowed(context, context1);
    ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, 2)
        .Set(input.constants.GetAddressOf(), &input.first, &input.count);
    ComPtr<ID3D11SamplerState> gameSampler;
    context->CSGetSamplers(0, 1, &gameSampler);
    context->CSSetSamplers(0, 1, g_softGlow.sampler.GetAddressOf());
    DispatchLevels(context, input.bloom.Get());
    context->CSSetSamplers(0, 1, gameSampler.GetAddressOf());
    return g_softGlow.bloom.srv.Get();
}

} // namespace fo4hdr
