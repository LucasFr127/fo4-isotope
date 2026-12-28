// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "UpscaledGrainPass.hpp"

#include "../LiveSettings.hpp"
#include "../OperatorConstants.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedFullscreenState.hpp"
#include "../d3d11/ScopedD3D11PixelBindings.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ComputeImage.hpp"
#include "../resources/FilmGrainResources.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "../resources/SceneResources.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

struct UpscaledGrainResources
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11PixelShader> pictureProgram;
    ComPtr<ID3D11PixelShader> layerProgram;
    // The upscaler's own picture and the back buffer it copies that to.
    ComPtr<ID3D11ShaderResourceView> copied;
    ComPtr<ID3D11RenderTargetView> backBuffer;
    // The game's picture from before the clear.
    ComPtr<ID3D11Texture2D> kept;
    ComPtr<ID3D11ShaderResourceView> keptView;
};

enum class PictureGrain : std::uint8_t
{
    // The frame's LUT pass has yet to draw.
    noPicture,
    missing,
    added
};

// On Present's thread.
struct GrainFrame
{
    std::uintptr_t backBuffer{};
    // What the LUT pass drew of its target.
    std::array<UINT, 2> region{};
    PictureGrain grain{};
    bool handedOver{};
};

UpscaledGrainResources g_resources;
GrainFrame g_grainFrame;
// Whether any call needs a look at all; every thread's calls read it.
std::atomic<bool> g_followsUpscaler{};

// False without a complete set.
[[nodiscard]] bool Create(ID3D11Device* device, UpscaledGrainResources& resources) noexcept
{
    const auto& vertex = generated::kPresentTexcoordVs;
    const auto& picture = generated::kUpscaledGrainPs;
    const auto& layer = generated::kUpscaledGrainLayerPs;
    resources = {};
    resources.device = device;
    return CreateLinearClampSampler(device, resources.sampler) &&
        SUCCEEDED(device->CreateVertexShader(vertex.data(), vertex.size(), nullptr, &resources.vertex)) &&
        SUCCEEDED(device->CreatePixelShader(picture.data(), picture.size(), nullptr, &resources.pictureProgram)) &&
        SUCCEEDED(device->CreatePixelShader(layer.data(), layer.size(), nullptr, &resources.layerProgram));
}

[[nodiscard]] bool OnPresentThread() noexcept
{
    return g_followsUpscaler.load(std::memory_order_acquire) &&
        GetCurrentThreadId() == g_observedPresentThread.load(std::memory_order_acquire);
}

// Whether the call belongs to an upscaler and its picture still lacks the grain, which it then has. Between the LUT
// pass and the UI only an upscaler clears the back buffer or copies all of it.
[[nodiscard]] bool TakesGrain(ID3D11Resource* target) noexcept
{
    auto& frame = g_grainFrame;
    if (frame.grain == PictureGrain::noPicture || frame.backBuffer == 0) return false;
    if (CanonicalResourceIdentity(target) != frame.backBuffer) return false;
    frame.handedOver = true;
    return std::exchange(frame.grain, PictureGrain::added) == PictureGrain::missing;
}

[[nodiscard]] ComPtr<ID3D11Resource> ResourceOf(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    if (view != nullptr) view->GetResource(&resource);
    return resource;
}

// The back buffer and a whole copy's source are always textures.
[[nodiscard]] D3D11_TEXTURE2D_DESC DescribeTexture(ID3D11Resource* resource) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    static_cast<ID3D11Texture2D*>(resource)->GetDesc(&description);
    return description;
}

// The upscaler keeps its textures until the resolution changes.
[[nodiscard]] bool ViewCopy(ID3D11Resource* destination, ID3D11Resource* source) noexcept
{
    if ((DescribeTexture(source).BindFlags & D3D11_BIND_SHADER_RESOURCE) == 0U) return false;
    auto* const device = g_resources.device.Get();
    if (ResourceOf(g_resources.copied.Get()).Get() != source &&
        FAILED(device->CreateShaderResourceView(source, nullptr, g_resources.copied.ReleaseAndGetAddressOf())))
        return false;
    return RenderTargetMatchesResource(g_resources.backBuffer.Get(), destination) ||
        SUCCEEDED(device->CreateRenderTargetView(destination, nullptr, g_resources.backBuffer.ReleaseAndGetAddressOf()));
}

// What the bound viewport fills of a target, from its first corner.
[[nodiscard]] std::array<UINT, 2> DrawnRegion(ID3D11DeviceContext* context, ID3D11RenderTargetView* target) noexcept
{
    const auto resource = ResourceOf(target);
    if (!resource) return {};
    const auto size = DescribeTexture(resource.Get());
    UINT count{1};
    D3D11_VIEWPORT viewport{};
    context->RSGetViewports(&count, &viewport);
    return {std::min(static_cast<UINT>(viewport.Width), size.Width),
        std::min(static_cast<UINT>(viewport.Height), size.Height)};
}

// The layer's alpha needs the 8 bits that the game's back buffer has.
[[nodiscard]] bool PrepareKept(ID3D11Resource* target) noexcept
{
    auto wanted = DescribeTexture(target);
    const std::array fits{wanted.Format == DXGI_FORMAT_R8G8B8A8_UNORM || wanted.Format == DXGI_FORMAT_B8G8R8A8_UNORM,
        wanted.SampleDesc.Count == 1U, g_grainFrame.region[0] > 0U, g_grainFrame.region[1] > 0U,
        g_grainFrame.region[0] <= wanted.Width, g_grainFrame.region[1] <= wanted.Height};
    if (std::ranges::contains(fits, false)) return false;
    wanted.Width = g_grainFrame.region[0];
    wanted.Height = g_grainFrame.region[1];
    if (g_resources.keptView)
    {
        const auto kept = DescribeTexture(g_resources.kept.Get());
        if (std::array{kept.Width, kept.Height} == g_grainFrame.region && kept.Format == wanted.Format) return true;
    }
    wanted.MipLevels = wanted.ArraySize = 1;
    wanted.Usage = D3D11_USAGE_DEFAULT;
    wanted.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    wanted.CPUAccessFlags = wanted.MiscFlags = 0;
    auto* const device = g_resources.device.Get();
    g_resources.keptView.Reset();
    return SUCCEEDED(device->CreateTexture2D(&wanted, nullptr, g_resources.kept.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateShaderResourceView(g_resources.kept.Get(), nullptr, &g_resources.keptView));
}

// Copies the game's picture out of the back buffer.
[[nodiscard]] bool KeepPicture(ID3D11DeviceContext* context, ID3D11Resource* backBuffer) noexcept
{
    if (!PrepareKept(backBuffer)) return false;
    const ScopedPresentationContext presentation(context);
    if (!presentation.Ready()) return false;
    const D3D11_BOX drawn{0, 0, 0, g_grainFrame.region[0], g_grainFrame.region[1], 1};
    context->CopySubresourceRegion(g_resources.kept.Get(), 0, 0, 0, 0, backBuffer, 0, &drawn);
    return true;
}

[[nodiscard]] bool IsTransparent(const FLOAT* color) noexcept
{
    return color != nullptr && std::ranges::all_of(color, color + 4, [](FLOAT value) { return value == 0.0F; });
}

[[nodiscard]] bool LacksGrain(const DrawObservation& lut) noexcept
{
    return GrainReady() && SettingsShapePicture() && !LutDrawsGrain(lut);
}

// Upscaling Custom's frame generation takes every difference between the shown picture and the scene alone for UI, which
// it repeats instead of moving, and grain in the UI's layer would be one all over. Its menu writes that setting to its
// INI while the game runs.
class FrameGenerationSetting
{
public:
    // Present's thread. True until the INI has been read.
    [[nodiscard]] bool On() noexcept
    {
        const auto now = GetTickCount64();
        if (now >= nextLook_ && !looking_.exchange(true, std::memory_order_acquire))
        {
            nextLook_ = now + 1000U;
            if (!TrySubmitThreadpoolCallback(&Look, this, nullptr)) looking_.store(false, std::memory_order_release);
        }
        return on_.load(std::memory_order_relaxed);
    }

private:
    static void CALLBACK Look(PTP_CALLBACK_INSTANCE, void* setting) noexcept
    {
        auto& self = *static_cast<FrameGenerationSetting*>(setting);
        try { self.ReadChange(L"Data/MCM/Settings/Upscaling.ini"); }
        catch (...) {}
        self.looking_.store(false, std::memory_order_release);
    }

    // The mod cannot save while the file is open here, so each change is read once.
    void ReadChange(const std::filesystem::path& file)
    {
        std::error_code error;
        const auto written = std::filesystem::last_write_time(file, error);
        if (!error && written == read_) return;
        std::string text;
        if (!error)
        {
            std::ifstream stream(file, std::ios::binary);
            if (!stream) return;
            text.assign(std::istreambuf_iterator<char>(stream), {});
            read_ = written;
        }
        on_.store(UpscalingCustomGeneratesFrames(text), std::memory_order_relaxed);
    }

    std::atomic<bool> on_{true};
    std::atomic<bool> looking_{};
    std::uint64_t nextLook_{};
    std::filesystem::file_time_type read_{};
};
FrameGenerationSetting g_frameGeneration;

[[nodiscard]] bool Needed() noexcept
{
    return g_filmGrain.sheet && g_sdrModeActive.load(std::memory_order_acquire) && UpscalerFollowsLut();
}

struct GrainDraw
{
    ID3D11PixelShader* program;
    ID3D11ShaderResourceView* picture;
    ID3D11RenderTargetView* target;
};

void Draw(ID3D11DeviceContext* context, const GrainDraw& draw) noexcept
{
    const ScopedPresentationContext presentation(context);
    if (!presentation.Ready()) return;
    auto* const context1 = g_rendererDevice.activeContext1.Get();
    const auto target = ResourceOf(draw.target);
    const auto size = DescribeTexture(target.Get());
    const BorrowedFullscreenState borrowed(context, context1, target.Get());
    ScopedD3D11PixelBindings bindings;
    const bool bound = bindings.Bind(context, context1,
        {.constantBufferSlot = kProductionOperatorConstantSlot, .constantBuffer = TemporalStoreConstants(),
        .shaderResourceSlot = kProductionOperatorLutSlot, .shaderResource = draw.picture,
        .samplerSlot = kProductionOperatorSamplerSlot, .sampler = g_resources.sampler.Get(), .bindShaderResource = true,
        .extraShaderResourceSlot = kFilmGrainSlot, .extraShaderResource = g_filmGrain.sheet.Get(),
        .rejectExtraShaderResourceCollision = false});
    if (!borrowed.Ready() || !bound) return;
    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(size.Width), static_cast<float>(size.Height), 0, 1};
    context->OMSetRenderTargets(1, &draw.target, nullptr);
    context->OMSetBlendState(nullptr, nullptr, UINT(-1));
    context->OMSetDepthStencilState(nullptr, 0);
    context->RSSetState(nullptr);
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(g_resources.vertex.Get(), nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(draw.program, nullptr, 0);
    context->Draw(3, 0);
}

} // namespace

bool UpscalerFollowsLut() noexcept { return GetModuleHandleW(L"Upscaling.dll") != nullptr; }

void ObserveUpscaledGrain(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (!record.currentPassKnown || !OnPresentThread()) return;
    switch (record.currentPass)
    {
    case RenoDxShaderPass::lut:
        g_grainFrame.grain = LacksGrain(record) ? PictureGrain::missing : PictureGrain::added;
        g_grainFrame.region = DrawnRegion(context, record.currentPrimaryRtv);
        break;
    // The game's own temporal AA runs only where no upscaler does, and its program adds the grain.
    case RenoDxShaderPass::taa:
    case RenoDxShaderPass::taa2: g_grainFrame.grain = PictureGrain::added; break;
    default: break;
    }
}

void AddGrainToUpscaledCopy(ID3D11DeviceContext* context, const DrawObservation& record, ID3D11Resource* destination,
    ID3D11Resource* source) noexcept
{
    if (!OnPresentThread() || !TakesGrain(destination)) return;
    if (OwnedWorkSafe(context, record) && ViewCopy(destination, source))
        Draw(context, {g_resources.pictureProgram.Get(), g_resources.copied.Get(), g_resources.backBuffer.Get()});
}

bool KeepClearedPicture(ID3D11DeviceContext* context, const DrawObservation& record, ID3D11RenderTargetView* target,
    const FLOAT* color) noexcept
{
    if (!OnPresentThread() || !IsTransparent(color)) return false;
    const auto buffer = ResourceOf(target);
    if (!TakesGrain(buffer.Get()) || g_frameGeneration.On()) return false;
    return OwnedWorkSafe(context, record) && KeepPicture(context, buffer.Get());
}

void AddGrainToClearedTarget(ID3D11DeviceContext* context, ID3D11RenderTargetView* target) noexcept
{
    Draw(context, {g_resources.layerProgram.Get(), g_resources.keptView.Get(), target});
}

void EndUpscaledGrainFrame(IDXGISwapChain* swapChain) noexcept
{
    g_filmGrain.upscaled = std::exchange(g_grainFrame.handedOver, false);
    g_grainFrame.grain = PictureGrain::noPicture;
    auto* const device = g_rendererDevice.activeDevice;
    if (device == nullptr || !Needed())
    {
        if (g_resources.device) ResetUpscaledGrain();
        return;
    }
    if (g_resources.device.Get() != device)
        g_followsUpscaler.store(Create(device, g_resources), std::memory_order_release);
    ComPtr<ID3D11Texture2D> buffer;
    const bool read = SUCCEEDED(swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer)));
    g_grainFrame.backBuffer = read ? CanonicalResourceIdentity(buffer.Get()) : 0;
}

void ResetUpscaledGrain() noexcept
{
    g_followsUpscaler.store(false, std::memory_order_release);
    g_resources = {};
    g_grainFrame = {};
}

} // namespace fo4hdr
