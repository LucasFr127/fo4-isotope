// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "EyeAdaptationPass.hpp"

#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ComputeImage.hpp"
#include "../resources/ReplacementShaders.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <atomic>
#include <cstring>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr UINT kGameConstantSlot{2};
// The registers of the draw's constants that EyeAdaptation.cs.hlsl reads.
constexpr UINT kGameConstantCount{24};

// EyeAdaptation.cs.hlsl's constants.
struct EyeAdaptationConstants
{
    float speed;
    float full;
    std::array<float, 2> unused;
};

struct EyeAdaptationResources
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ComputeShader> program;
    ComPtr<ID3D11Buffer> constants;
    ComputeImage level;
    ComputeImage state;
};

EyeAdaptationResources g_adaptation;
// Whether the draw needs a look at all; any thread's draws read it.
std::atomic<bool> g_changesAdaptation{};

[[nodiscard]] EyeAdaptationResources Create(ID3D11Device* device) noexcept
{
    EyeAdaptationResources resources{.device = device, .program = {}, .constants = {}, .level = {}, .state = {}};
    const auto& bytecode = generated::kEyeAdaptationCs;
    const bool made = CreateComputeImage(device, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, resources.level) &&
        CreateComputeImage(device, {5U, 1U}, DXGI_FORMAT_R32_FLOAT, resources.state) &&
        CreateDynamicConstants(device, sizeof(EyeAdaptationConstants), resources.constants) &&
        SUCCEEDED(device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &resources.program));
    if (!made) return {.device = device, .program = {}, .constants = {}, .level = {}, .state = {}};
    return resources;
}

[[nodiscard]] bool ChangesAdaptation(const HdrSettings& settings) noexcept
{
    return settings.autoExposureSpeedPercent != 100.0 || settings.autoExposureFullAdaptation;
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context) noexcept
{
    const EyeAdaptationConstants values{.speed = static_cast<float>(g_activeSettings.autoExposureSpeedPercent / 100.0),
        .full = g_activeSettings.autoExposureFullAdaptation ? 1.0F : 0.0F, .unused = {}};
    auto* const buffer = g_adaptation.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

// What the game's draw reads.
struct GameStep
{
    std::array<ComPtr<ID3D11ShaderResourceView>, 2> inputs;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> constants;
    UINT first{};
    UINT count{};
};

[[nodiscard]] bool ReadGameStep(ID3D11DeviceContext* context, GameStep& step) noexcept
{
    for (UINT slot = 0; slot < step.inputs.size(); ++slot) context->PSGetShaderResources(slot, 1, &step.inputs[slot]);
    context->PSGetSamplers(0, 1, &step.sampler);
    ConstantBufferRangeSlot(g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kGameConstantSlot)
        .Get(&step.constants, &step.first, &step.count);
    return step.inputs[0] && step.inputs[1] && step.constants && step.count >= kGameConstantCount;
}

void Dispatch(ID3D11DeviceContext* context, const GameStep& step) noexcept
{
    auto* const context1 = g_rendererDevice.activeContext1.Get();
    // The general guard restores neither these constants nor the sampler.
    ScopedD3D11ComputeConstantBuffer constants;
    constants.Capture(context, context1, kGameConstantSlot);
    ComPtr<ID3D11SamplerState> sampler;
    context->CSGetSamplers(0, 1, &sampler);
    {
        const BorrowedComputeState borrowed(context, context1);
        const std::array outputs{g_adaptation.level.uav.Get(), g_adaptation.state.uav.Get()};
        const std::array inputs{step.inputs[0].Get(), step.inputs[1].Get()};
        context->CSSetShader(g_adaptation.program.Get(), nullptr, 0);
        context->CSSetConstantBuffers(0, 1, g_adaptation.constants.GetAddressOf());
        ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, kGameConstantSlot)
            .Set(step.constants.GetAddressOf(), &step.first, &step.count);
        context->CSSetSamplers(0, 1, step.sampler.GetAddressOf());
        context->CSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context->CSSetUnorderedAccessViews(0, static_cast<UINT>(outputs.size()), outputs.data(), nullptr);
        context->Dispatch(1, 1, 1);
    }
    context->CSSetSamplers(0, 1, sampler.GetAddressOf());
}

[[nodiscard]] bool WriteLevel(ID3D11DeviceContext* context, const GameStep& step) noexcept
{
    // Owned calls bypass observation, and the context stays owned until the bindings are back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready() || !PublishConstants(context)) return false;
    Dispatch(context, step);
    return true;
}

} // namespace

ScopedEyeAdaptation::ScopedEyeAdaptation(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!record.currentPassKnown || record.currentPass != RenoDxShaderPass::eyeAdaptation) return;
    if (!g_changesAdaptation.load(std::memory_order_acquire)) return;
    // Present's thread owns the rest, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    GameStep step;
    if (!OwnedWorkSafe(context, record) || !ReadGameStep(context, step)) return;
    if (!WriteLevel(context, step)) return;
    const std::array level{g_adaptation.level.srv.Get(), g_adaptation.level.srv.Get()};
    context->PSSetShaderResources(0, static_cast<UINT>(level.size()), level.data());
    context_ = context;
    gameInputs_ = step.inputs;
}

ScopedEyeAdaptation::~ScopedEyeAdaptation() noexcept
{
    if (context_ == nullptr) return;
    const std::array inputs{gameInputs_[0].Get(), gameInputs_[1].Get()};
    context_->PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
}

void CommitEyeAdaptationAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || !OnByDayOrNight(active, ChangesAdaptation))
    {
        ResetEyeAdaptation();
        return;
    }
    if (g_adaptation.device.Get() != device) g_adaptation = Create(device);
    // Owned work in the middle of a frame needs the second context interface.
    const bool runs = g_adaptation.program && g_rendererDevice.activeContext1 && ChangesAdaptation(active);
    g_changesAdaptation.store(runs && SettingsShapePicture(), std::memory_order_release);
}

void ResetEyeAdaptation() noexcept
{
    g_changesAdaptation.store(false, std::memory_order_release);
    g_adaptation = {};
}

} // namespace fo4hdr
