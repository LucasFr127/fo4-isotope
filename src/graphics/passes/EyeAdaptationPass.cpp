// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "EyeAdaptationPass.hpp"

#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "../resources/SceneResources.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr UINT kGameConstantSlot{2};
// The registers of the draw's constants that EyeAdaptation.cs.hlsl reads.
constexpr UINT kGameConstantCount{24};
// Where the tone maps read the level.
constexpr UINT kToneMapLevelSlot{2};
// LightMeter.hlsli's bins, with a row for their weights and one for their light.
constexpr ImageExtent kHistogramSize{128U, 2U};
// The most stops a second that Steady Exposure goes toward light, as Unreal Engine and Bevy do by default. A faster
// Speed takes more.
constexpr double kStopsPerSecond{3.0};

// EyeAdaptation.cs.hlsl's constants.
struct EyeAdaptationConstants
{
    float speed;
    float steady;
    float pace;
    float unused{};
};

struct EyeAdaptationResources
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ComputeShader> program;
    ComPtr<ID3D11Buffer> constants;
    ComputeImage level;
    ComputeImage state;
    // Steady Exposure's: the program that sorts the light in view, its sampler and what it fills.
    ComPtr<ID3D11ComputeShader> meter;
    ComPtr<ID3D11SamplerState> sampler;
    ComputeImage histogram;
    // The game's average of its scene, from the draw that reads it to the one that moves the level.
    ComPtr<ID3D11ShaderResourceView> average;
};

EyeAdaptationResources g_adaptation;
// Whether the draws need a look at all; any thread's draws read these.
std::atomic<bool> g_changesAdaptation{};
std::atomic<bool> g_steadyOn{};

[[nodiscard]] bool CreatePrograms(ID3D11Device* device, EyeAdaptationResources& resources) noexcept
{
    const auto& adaptation = generated::kEyeAdaptationCs;
    const auto& meter = generated::kLightMeterCs;
    return SUCCEEDED(device->CreateComputeShader(meter.data(), meter.size(), nullptr, &resources.meter)) &&
        SUCCEEDED(device->CreateComputeShader(adaptation.data(), adaptation.size(), nullptr, &resources.program));
}

void Create(ID3D11Device* device) noexcept
{
    ResetEyeAdaptation();
    EyeAdaptationResources resources;
    ComputeImage steady;
    const bool made = CreateComputeImage(device, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, resources.level) &&
        CreateComputeImage(device, {8U, 1U}, DXGI_FORMAT_R32_FLOAT, resources.state) &&
        CreateComputeImage(device, kHistogramSize, DXGI_FORMAT_R32_UINT, resources.histogram) &&
        CreateComputeImage(device, {1U, 1U}, DXGI_FORMAT_R16G16B16A16_FLOAT, steady) &&
        CreateDynamicConstants(device, sizeof(EyeAdaptationConstants), resources.constants) &&
        CreateLinearClampSampler(device, resources.sampler) && CreatePrograms(device, resources);
    if (made)
    {
        g_adaptation = std::move(resources);
        g_steadyExposure.level = std::move(steady);
    }
    g_adaptation.device = device;
}

[[nodiscard]] bool ChangesSpeed(const HdrSettings& settings) noexcept
{
    return settings.autoExposureSpeedPercent != 100.0;
}

[[nodiscard]] bool NeedsLevel(const HdrSettings& settings) noexcept
{
    return ChangesSpeed(settings) || settings.steadyExposure;
}

[[nodiscard]] ComPtr<ID3D11Resource> ResourceOf(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    if (view != nullptr) view->GetResource(&resource);
    return resource;
}

[[nodiscard]] ImageExtent SizeOf(ID3D11ShaderResourceView* view) noexcept
{
    ComPtr<ID3D11Texture2D> texture;
    D3D11_TEXTURE2D_DESC description{};
    if (const auto resource = ResourceOf(view); resource && SUCCEEDED(resource.As(&texture)))
        texture->GetDesc(&description);
    return {description.Width, description.Height};
}

// How far Steady Exposure's level may go toward light since it last moved, in stops.
[[nodiscard]] float Pace() noexcept
{
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const auto last = std::exchange(g_steadyExposure.counter, now.QuadPart);
    const double seconds = static_cast<double>(now.QuadPart - last) / static_cast<double>(frequency.QuadPart);
    // More than the range of any light, after which the number's size is no matter.
    constexpr double kAnyStops{64.0};
    const double speed = std::max(g_activeSettings.autoExposureSpeedPercent / 100.0, 1.0);
    return static_cast<float>(std::clamp(kStopsPerSecond * speed * seconds, 0.0, kAnyStops));
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context) noexcept
{
    const bool steady = g_adaptation.average != nullptr;
    const EyeAdaptationConstants values{.speed = static_cast<float>(g_activeSettings.autoExposureSpeedPercent / 100.0),
        .steady = steady ? 1.0F : 0.0F, .pace = steady ? Pace() : 0.0F};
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

// Sorts the light of the game's average by its brightness.
void DispatchMeter(ID3D11DeviceContext* context) noexcept
{
    constexpr UINT kGroup{8};
    const auto size = SizeOf(g_adaptation.average.Get());
    // A thread for every two texels each way.
    const auto groups = [](UINT texels) { return (texels + 2U * kGroup - 1U) / (2U * kGroup); };
    constexpr std::array<UINT, 4> zero{};
    context->ClearUnorderedAccessViewUint(g_adaptation.histogram.uav.Get(), zero.data());
    context->CSSetShader(g_adaptation.meter.Get(), nullptr, 0);
    context->CSSetSamplers(0, 1, g_adaptation.sampler.GetAddressOf());
    context->CSSetUnorderedAccessViews(0, 1, g_adaptation.histogram.uav.GetAddressOf(), nullptr);
    context->CSSetShaderResources(0, 1, g_adaptation.average.GetAddressOf());
    context->Dispatch(groups(size[0]), groups(size[1]), 1);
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
        if (g_adaptation.average) DispatchMeter(context);
        const std::array outputs{
            g_adaptation.level.uav.Get(), g_adaptation.state.uav.Get(), g_steadyExposure.level.uav.Get()};
        const std::array inputs{step.inputs[0].Get(), step.inputs[1].Get(), g_adaptation.histogram.srv.Get()};
        context->CSSetShader(g_adaptation.program.Get(), nullptr, 0);
        context->CSSetConstantBuffers(0, 1, g_adaptation.constants.GetAddressOf());
        ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, kGameConstantSlot)
            .Set(step.constants.GetAddressOf(), &step.first, &step.count);
        context->CSSetSamplers(0, 1, step.sampler.GetAddressOf());
        // First the outputs, so that the histogram is no longer bound for writing.
        context->CSSetUnorderedAccessViews(0, static_cast<UINT>(outputs.size()), outputs.data(), nullptr);
        context->CSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context->Dispatch(1, 1, 1);
    }
    context->CSSetSamplers(0, 1, sampler.GetAddressOf());
}

// Works out the levels in front of the game's step, and gives what that draw reads.
[[nodiscard]] bool WriteLevel(ID3D11DeviceContext* context, const DrawObservation& record, GameStep& step) noexcept
{
    if (!OwnedWorkSafe(context, record) || !ReadGameStep(context, step)) return false;
    // Owned calls bypass observation, and the context stays owned until the bindings are back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready() || !PublishConstants(context)) return false;
    Dispatch(context, step);
    return true;
}

[[nodiscard]] bool Draws(const DrawObservation& record, RenoDxShaderPass pass) noexcept
{
    return record.currentPassKnown && record.currentPass == pass;
}

// Present's thread owns all but the flags, so nothing else is read before this.
[[nodiscard]] bool Wanted(const std::atomic<bool>& flag) noexcept
{
    return flag.load(std::memory_order_acquire) &&
        GetCurrentThreadId() == g_observedPresentThread.load(std::memory_order_acquire);
}

// Whether the game wrote this level in this frame, with ours beside it.
[[nodiscard]] bool WrittenNow(ID3D11ShaderResourceView* level) noexcept
{
    return g_steadyExposure.frame == g_frame && g_steadyExposure.gameLevel &&
        SameResourceObjects(ResourceOf(level).Get(), g_steadyExposure.gameLevel.Get());
}

void CommitStatus(const HdrSettings& active) noexcept
{
    if (!active.steadyExposure)
        g_steadyExposureStatus = {};
    else if (!g_adaptation.program)
        g_steadyExposureStatus = kSteadyExposureMissingStatus;
}

} // namespace

SteadyExposure g_steadyExposure;
StatusMessage g_steadyExposureStatus;

void ObserveLightMeter(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (Draws(record, RenoDxShaderPass::sceneLuminance) && Wanted(g_steadyOn))
        context->PSGetShaderResources(0, 1, g_adaptation.average.ReleaseAndGetAddressOf());
}

ScopedEyeAdaptation::ScopedEyeAdaptation(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!Draws(record, RenoDxShaderPass::eyeAdaptation)) return;
    const bool changes = Wanted(g_changesAdaptation);
    if (!changes && !Wanted(g_steadyOn)) return;
    GameStep step;
    if (!WriteLevel(context, record, step)) return;
    // Each of the game's meters has its own draws, so the next one starts without this one's average.
    if (std::exchange(g_adaptation.average, nullptr))
    {
        g_steadyExposure.gameLevel = ResourceOf(record.currentPrimaryRtv);
        g_steadyExposure.frame = g_frame;
    }
    if (!changes) return;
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

ScopedSteadyExposure::ScopedSteadyExposure(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const bool toneMaps = record.currentPassKnown && IsToneMap(record.currentPass);
    if (!toneMaps || !Wanted(g_steadyOn)) return;
    ComPtr<ID3D11ShaderResourceView> level;
    context->PSGetShaderResources(kToneMapLevelSlot, 1, &level);
    const bool written = WrittenNow(level.Get());
    if (g_gameplayReadyApplied.load(std::memory_order_acquire))
        g_steadyExposureStatus = written ? StatusMessage{} : kSteadyExposureMissingStatus;
    if (!written) return;
    context->PSSetShaderResources(kToneMapLevelSlot, 1, g_steadyExposure.level.srv.GetAddressOf());
    context_ = context;
    gameLevel_ = std::move(level);
}

ScopedSteadyExposure::~ScopedSteadyExposure() noexcept
{
    if (context_ != nullptr) context_->PSSetShaderResources(kToneMapLevelSlot, 1, gameLevel_.GetAddressOf());
}

void CommitEyeAdaptationAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || !OnByDayOrNight(active, NeedsLevel))
    {
        ResetEyeAdaptation();
        return;
    }
    if (g_adaptation.device.Get() != device) Create(device);
    g_adaptation.average.Reset();
    g_steadyExposure.gameLevel.Reset();
    // Owned work in the middle of a frame needs the second context interface.
    const bool runs = g_adaptation.program && g_rendererDevice.activeContext1 && SettingsShapePicture();
    g_changesAdaptation.store(runs && ChangesSpeed(active), std::memory_order_release);
    g_steadyOn.store(runs && active.steadyExposure, std::memory_order_release);
    CommitStatus(active);
}

void ResetEyeAdaptation() noexcept
{
    g_changesAdaptation.store(false, std::memory_order_release);
    g_steadyOn.store(false, std::memory_order_release);
    g_adaptation = {};
    g_steadyExposure = {};
    g_steadyExposureStatus = {};
}

} // namespace fo4hdr
