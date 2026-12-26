// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "CharacterLightPass.hpp"

#include "../GameLightGains.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ComputeImage.hpp"
#include "../resources/ReplacementShaders.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// Where the game's character light reads the light level.
constexpr UINT kLightLevelSlot{8};

// CharacterLightLevel.cs.hlsl's constants.
struct CharacterLightConstants
{
    float highestLevel;
    float fades;
    std::array<float, 2> unused;
};

struct CharacterLightLevel
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ComputeShader> program;
    ComPtr<ID3D11Buffer> constants;
    ComputeImage image;
};

CharacterLightLevel g_level;
// Whether draws need a look at all; any thread's draws read it.
std::atomic<bool> g_replacesLevel{};

[[nodiscard]] CharacterLightLevel Create(ID3D11Device* device) noexcept
{
    CharacterLightLevel level{.device = device, .program = {}, .constants = {}, .image = {}};
    const auto& bytecode = generated::kCharacterLightLevelCs;
    const bool made = CreateComputeImage(device, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, level.image) &&
        CreateDynamicConstants(device, sizeof(CharacterLightConstants), level.constants) &&
        SUCCEEDED(device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &level.program));
    return made ? level : CharacterLightLevel{.device = device, .program = {}, .constants = {}, .image = {}};
}

// How strong the light is on a whole person, 1 as in the game. A body seen from the front catches three times as much
// of the fill as of the rims.
[[nodiscard]] double Strength(double rim, double fill) noexcept { return rim + 3.0 * fill; }

[[nodiscard]] double Strength(const LightingSettings& lighting) noexcept
{
    return Strength(lighting.rimLightPercent / 100.0, lighting.fillLightPercent / 100.0);
}

// The strength to end the growth of, which another mod or the console can raise further. While the settings do not
// make the light stronger than the game's, it is not for them to limit.
[[nodiscard]] double StrengthToLimit(const LightingSettings& lighting) noexcept
{
    const double chosen = Strength(lighting);
    const auto [rim, fill] = ReadCharacterLightStrengths();
    return chosen > 1.0 ? std::max(chosen, Strength(rim, fill)) : chosen;
}

// The level up to which the light grows. The game's light meter sees people too, so a much stronger light would raise
// its own level without end while someone in white fills the view. With this it stays about as strong as the game's own
// at a level of 1.5. The Institute's is 0.18.
[[nodiscard]] float HighestLevel(double strength) noexcept
{
    return strength > 1.0 ? static_cast<float>(1.5 / strength) : std::numeric_limits<float>::max();
}

[[nodiscard]] bool NeedsOwnLevel(const LightingSettings& lighting) noexcept
{
    return lighting.characterLightFades || Strength(lighting) > 1.0;
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, const LightingSettings& lighting) noexcept
{
    const CharacterLightConstants values{.highestLevel = HighestLevel(StrengthToLimit(lighting)),
        .fades = lighting.characterLightFades ? 1.0F : 0.0F, .unused = {}};
    auto* buffer = g_level.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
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

// The compute bindings this takes, put back at its end. The game's targets stay bound, for this runs in the
// middle of its light pass.
class ScopedLevelBindings
{
public:
    explicit ScopedLevelBindings(ID3D11DeviceContext* context) noexcept : context_(context)
    {
        constants_.Capture(context_, g_rendererDevice.activeContext1.Get(), 0);
        context_->CSGetShader(&shader_, classes_.data(), &classCount_);
        context_->CSGetShaderResources(0, 1, &input_);
        context_->CSGetUnorderedAccessViews(0, 1, &output_);
    }
    ~ScopedLevelBindings() noexcept
    {
        constexpr UINT kKeepCounter{UINT(-1)};
        context_->CSSetUnorderedAccessViews(0, 1, output_.GetAddressOf(), &kKeepCounter);
        context_->CSSetShaderResources(0, 1, input_.GetAddressOf());
        context_->CSSetShader(shader_.Get(), classes_.data(), classCount_);
        for (auto* instance : std::span{classes_}.first(classCount_))
            if (instance != nullptr) instance->Release();
    }
    ScopedLevelBindings(const ScopedLevelBindings&) = delete;
    ScopedLevelBindings& operator=(const ScopedLevelBindings&) = delete;

private:
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11ComputeShader> shader_;
    std::array<ID3D11ClassInstance*, D3D11_SHADER_MAX_INTERFACES> classes_{};
    UINT classCount_{D3D11_SHADER_MAX_INTERFACES};
    ComPtr<ID3D11ShaderResourceView> input_;
    ComPtr<ID3D11UnorderedAccessView> output_;
    ScopedD3D11ComputeConstantBuffer constants_;
};

[[nodiscard]] bool WriteLevel(ID3D11DeviceContext* context, ID3D11ShaderResourceView* gameLevel) noexcept
{
    // Owned calls bypass observation, and the context stays owned until the bindings are back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready() || !PublishConstants(context, g_activeSettings.lighting)) return false;
    const ScopedLevelBindings bindings(context);
    context->CSSetConstantBuffers(0, 1, g_level.constants.GetAddressOf());
    context->CSSetUnorderedAccessViews(0, 1, g_level.image.uav.GetAddressOf(), nullptr);
    context->CSSetShaderResources(0, 1, &gameLevel);
    context->CSSetShader(g_level.program.Get(), nullptr, 0);
    context->Dispatch(1, 1, 1);
    return true;
}

} // namespace

void ScopedCharacterLightLevel::Begin(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!g_replacesLevel.load(std::memory_order_acquire)) return;
    // Present's thread owns the rest, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    ComPtr<ID3D11ShaderResourceView> level;
    context->PSGetShaderResources(kLightLevelSlot, 1, &level);
    if (!HoldsLightLevel(level.Get()) || !OwnedWorkSafe(context, record)) return;
    if (!WriteLevel(context, level.Get())) return;
    context->PSSetShaderResources(kLightLevelSlot, 1, g_level.image.srv.GetAddressOf());
    context_ = context;
    level_ = std::move(level);
}

void ScopedCharacterLightLevel::End() noexcept
{
    context_->PSSetShaderResources(kLightLevelSlot, 1, level_.GetAddressOf());
}

void CommitCharacterLightLevelAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    const auto needed = [](const HdrSettings& settings) { return NeedsOwnLevel(settings.lighting); };
    if (device == nullptr || !OnByDayOrNight(active, needed))
    {
        ResetCharacterLightLevel();
        return;
    }
    if (g_level.device.Get() != device) g_level = Create(device);
    // Owned work in the middle of a frame needs the second context interface.
    const bool runs = g_level.program && g_rendererDevice.activeContext1 && needed(active);
    g_replacesLevel.store(runs && SettingsShapePicture(), std::memory_order_release);
}

bool CharacterLightSettles(const LightingSettings& lighting) noexcept
{
    return Strength(lighting) <= 1.0 || g_replacesLevel.load(std::memory_order_acquire);
}

void ResetCharacterLightLevel() noexcept
{
    g_replacesLevel.store(false, std::memory_order_release);
    g_level = {};
}

} // namespace fo4hdr
