// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "CharacterLightPass.hpp"

#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ComputeImage.hpp"
#include "../resources/ReplacementShaders.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// Where the game's character light reads the light level.
constexpr UINT kLightLevelSlot{8};

struct CharacterLightFade
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ComputeShader> program;
    ComputeImage level;
};

CharacterLightFade g_fade;
// Whether draws need a look at all; any thread's draws read it.
std::atomic<bool> g_fades{};

[[nodiscard]] CharacterLightFade Create(ID3D11Device* device) noexcept
{
    CharacterLightFade fade{.device = device, .program = {}, .level = {}};
    const auto& bytecode = generated::kCharacterLightFadeCs;
    const bool made = CreateComputeImage(device, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, fade.level) &&
        SUCCEEDED(device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &fade.program));
    return made ? fade : CharacterLightFade{.device = device, .program = {}, .level = {}};
}

// The game's other textures of one texel are plain colors, which no floating-point format holds.
[[nodiscard]] bool HoldsLightLevel(ID3D11ShaderResourceView* view) noexcept
{
    if (view == nullptr) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC description{};
    view->GetDesc(&description);
    constexpr std::array kFormats{DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R32_FLOAT,
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT};
    if (std::ranges::find(kFormats, description.Format) == kFormats.end()) return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC texels{};
    texture->GetDesc(&texels);
    return texels.Width == 1U && texels.Height == 1U;
}

// The compute bindings the fade takes, put back at its end. The game's targets stay bound, for this runs in the
// middle of its light pass.
class ScopedFadeBindings
{
public:
    explicit ScopedFadeBindings(ID3D11DeviceContext* context) noexcept : context_(context)
    {
        context_->CSGetShader(&shader_, classes_.data(), &classCount_);
        context_->CSGetShaderResources(0, 1, &input_);
        context_->CSGetUnorderedAccessViews(0, 1, &output_);
    }
    ~ScopedFadeBindings() noexcept
    {
        constexpr UINT kKeepCounter{UINT(-1)};
        context_->CSSetUnorderedAccessViews(0, 1, output_.GetAddressOf(), &kKeepCounter);
        context_->CSSetShaderResources(0, 1, input_.GetAddressOf());
        context_->CSSetShader(shader_.Get(), classes_.data(), classCount_);
        for (auto* instance : std::span{classes_}.first(classCount_))
            if (instance != nullptr) instance->Release();
    }
    ScopedFadeBindings(const ScopedFadeBindings&) = delete;
    ScopedFadeBindings& operator=(const ScopedFadeBindings&) = delete;

private:
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11ComputeShader> shader_;
    std::array<ID3D11ClassInstance*, D3D11_SHADER_MAX_INTERFACES> classes_{};
    UINT classCount_{D3D11_SHADER_MAX_INTERFACES};
    ComPtr<ID3D11ShaderResourceView> input_;
    ComPtr<ID3D11UnorderedAccessView> output_;
};

[[nodiscard]] bool RunFade(ID3D11DeviceContext* context, ID3D11ShaderResourceView* level) noexcept
{
    // Owned calls bypass observation, and the context stays owned until the bindings are back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready()) return false;
    const ScopedFadeBindings bindings(context);
    context->CSSetUnorderedAccessViews(0, 1, g_fade.level.uav.GetAddressOf(), nullptr);
    context->CSSetShaderResources(0, 1, &level);
    context->CSSetShader(g_fade.program.Get(), nullptr, 0);
    context->Dispatch(1, 1, 1);
    return true;
}

} // namespace

void ScopedCharacterLightFade::Begin(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!g_fades.load(std::memory_order_acquire)) return;
    // Present's thread owns the fade, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    ComPtr<ID3D11ShaderResourceView> level;
    context->PSGetShaderResources(kLightLevelSlot, 1, &level);
    if (!HoldsLightLevel(level.Get()) || !OwnedWorkSafe(context, record)) return;
    if (!RunFade(context, level.Get())) return;
    context->PSSetShaderResources(kLightLevelSlot, 1, g_fade.level.srv.GetAddressOf());
    context_ = context;
    level_ = std::move(level);
}

void ScopedCharacterLightFade::End() noexcept
{
    context_->PSSetShaderResources(kLightLevelSlot, 1, level_.GetAddressOf());
}

void CommitCharacterLightFadeAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || !active.lighting.characterLightFades)
    {
        ResetCharacterLightFade();
        return;
    }
    if (g_fade.device.Get() != device) g_fade = Create(device);
    g_fades.store(g_fade.program && SettingsShapePicture(), std::memory_order_release);
}

void ResetCharacterLightFade() noexcept
{
    g_fades.store(false, std::memory_order_release);
    g_fade = {};
}

} // namespace fo4hdr
