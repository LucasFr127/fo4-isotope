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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numeric>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// How much of the bloom's light each level takes, from the narrowest to the widest.
using Weights = std::array<double, kSoftGlowLevels>;

// At Soft Glow Size 100%, which leaves the widest level out.
constexpr std::array kWeights{0.20, 0.16, 0.13, 0.09, 0.07};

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

[[nodiscard]] bool Publish(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const SoftGlowConstants& values) noexcept
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

// Twice the size moves the weights one level wider. What would pass the widest level stays in it, and what falls short
// of the narrowest stays in the bloom.
[[nodiscard]] Weights WeightsFor(double sizePercent) noexcept
{
    Weights weights{};
    const double wider = std::log2(sizePercent / 100.0);
    for (std::size_t index = 0; index < kWeights.size(); ++index)
    {
        const double place = std::clamp(static_cast<double>(index) + wider, -1.0, kSoftGlowLevels - 1.0);
        const auto finer = static_cast<std::ptrdiff_t>(std::floor(place));
        const double share = place - static_cast<double>(finer);
        if (finer >= 0) weights[static_cast<std::size_t>(finer)] += (1.0 - share) * kWeights[index];
        if (share > 0.0) weights[static_cast<std::size_t>(finer + 1)] += share * kWeights[index];
    }
    return weights;
}

// The widest level that adds something, of the two at least that the passes need.
[[nodiscard]] std::size_t WidestLevel(const Weights& weights) noexcept
{
    std::size_t level = weights.size() - 1U;
    while (level > 1U && weights[level] == 0.0) --level;
    return level;
}

// Each level adds its own weight to the wider ones below it, and the last pair the widest one's too.
[[nodiscard]] bool PublishConstants(
    ID3D11DeviceContext* context, const Weights& weights, std::size_t widest, bool scaleFirst) noexcept
{
    const auto& glow = g_softGlow;
    for (std::size_t level = 0; level < widest; ++level)
    {
        const double wider = level + 1U == widest ? weights[widest] : 1.0;
        if (!Publish(context, glow.levelConstants[level].Get(),
                {.weight = static_cast<float>(weights[level]), .coarserWeight = static_cast<float>(wider)}))
            return false;
    }
    return Publish(context, glow.constants.Get(),
        {.weight = static_cast<float>(std::reduce(weights.begin(), weights.end())),
            .amount = static_cast<float>(g_activeSettings.softGlowPercent / 100.0),
            .scaleFirst = scaleFirst ? 1U : 0U});
}

// Down to the widest level, back up through each, then into the bloom's own layout.
void DispatchLevels(ID3D11DeviceContext* context, ID3D11ShaderResourceView* bloom, std::size_t widest) noexcept
{
    const auto& glow = g_softGlow;
    const auto& levels = glow.levels;
    auto* constants = glow.constants.Get();
    Run(context, {glow.first.Get(), constants, {bloom}, levels[0].uav.Get(), glow.extents[0]});
    for (std::size_t level = 1; level <= widest; ++level)
        Run(context, {glow.down.Get(), constants, {levels[level - 1].srv.Get()}, levels[level].uav.Get(),
            glow.extents[level]});
    auto* wider = levels[widest].srv.Get();
    for (std::size_t level = widest; level-- > 0;)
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
    const auto weights = WeightsFor(g_activeSettings.softGlowSizePercent);
    const auto widest = WidestLevel(weights);
    // Owned calls bypass observation, and the context stays owned until the borrowed state is back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready() || !PublishConstants(context, weights, widest, input.scaleFirst)) return nullptr;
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
    DispatchLevels(context, input.bloom.Get(), widest);
    context->CSSetSamplers(0, 1, gameSampler.GetAddressOf());
    return g_softGlow.bloom.srv.Get();
}

} // namespace fo4hdr
