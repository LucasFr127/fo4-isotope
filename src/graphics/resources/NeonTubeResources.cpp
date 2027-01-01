// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonTubeResources.hpp"

#include "ReplacementShaders.hpp"
#include "../DxbcChecksum.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"

#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <utility>

namespace fo4hdr {

NeonTubeResources g_neonTubes;
std::atomic<bool> g_neonTubesActive{};

namespace {
using Microsoft::WRL::ComPtr;

[[nodiscard]] bool CreateImage(ID3D11Device* device, ImageExtent size, DXGI_FORMAT format, NeonImage& image) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = size[0];
    description.Height = size[1];
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &texture)) &&
        SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, image.target.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, image.view.ReleaseAndGetAddressOf()));
}

[[nodiscard]] bool CreateDepthTest(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    D3D11_DEPTH_STENCIL_DESC description{};
    description.DepthEnable = TRUE;
    description.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    description.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    return SUCCEEDED(device->CreateDepthStencilState(&description, &resources.depthTest));
}

[[nodiscard]] bool CreateMarking(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    CD3D11_BLEND_DESC description{CD3D11_DEFAULT{}};
    description.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_BLEND_ONE,
        D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_COLOR_WRITE_ENABLE_ALL};
    return SUCCEEDED(device->CreateBlendState(&description, &resources.marking));
}

[[nodiscard]] bool CreateBothSides(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    CD3D11_RASTERIZER_DESC description{CD3D11_DEFAULT{}};
    description.CullMode = D3D11_CULL_NONE;
    description.FrontCounterClockwise = TRUE;
    return SUCCEEDED(device->CreateRasterizerState(&description, &resources.bothSides));
}

// Each in the order of the array it fills.
constexpr std::array<std::span<const std::byte>, 2> kMaskShaders{
    generated::kNeonTubeMask, generated::kNeonTubeMaskTextured};
constexpr std::array<std::span<const std::byte>, kSolidDepthProgram + 1> kDepthShaders{generated::kNeonTubeDepth,
    generated::kNeonTubeDepthVertexColor, generated::kNeonTubeDepthTextured, generated::kNeonTubeDepthSolid};
constexpr std::array<std::span<const std::byte>, 3> kQuarterShaders{
    generated::kNeonTubeQuarter, generated::kNeonTubeQuarterAnyColor, generated::kNeonTubeQuarterSolid};
constexpr std::array<std::span<const std::byte>, kSolidDepthProgram + 1> kWideDepthShaders{
    generated::kNeonTubeWideDepth, generated::kNeonTubeWideDepthVertexColor, generated::kNeonTubeWideDepthTextured,
    generated::kNeonTubeWideDepthSolid};
constexpr std::array<std::span<const std::byte>, 4> kTubeShaders{generated::kNeonTube,
    generated::kNeonTubeVertexColor, generated::kNeonTubeTextured, generated::kNeonTubeTexturedVertexColor};

template <std::size_t Count>
[[nodiscard]] bool CreatePrograms(ID3D11Device* device, const std::array<std::span<const std::byte>, Count>& shaders,
    std::array<ComPtr<ID3D11PixelShader>, Count>& programs) noexcept
{
    for (std::size_t index = 0; index < Count; ++index)
        if (FAILED(device->CreatePixelShader(shaders[index].data(), shaders[index].size(), nullptr, &programs[index])))
            return false;
    return true;
}

[[nodiscard]] bool CreateAllPrograms(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    return CreatePrograms(device, kMaskShaders, resources.maskPrograms) &&
        CreatePrograms(device, kDepthShaders, resources.depthPrograms) &&
        CreatePrograms(device, kQuarterShaders, resources.quarterPrograms) &&
        CreatePrograms(device, kWideDepthShaders, resources.wideDepthPrograms) &&
        CreatePrograms(device, kTubeShaders, resources.programs);
}

[[nodiscard]] NeonTubeResources CreatePipeline(ID3D11Device* device) noexcept
{
    NeonTubeResources resources{.device = device};
    resources.ready = CreateDepthTest(device, resources) && CreateMarking(device, resources) &&
        CreateBothSides(device, resources) && CreateAllPrograms(device, resources) &&
        CreateDynamicConstants(device, sizeof(NeonTubeConstants), resources.constants);
    return resources;
}

void ReleaseImages() noexcept
{
    g_neonTubes.spans = {};
    g_neonTubes.depth = {};
    g_neonTubes.quarter = {};
    g_neonTubes.size = {};
}

void CreateImages(ID3D11Device* device, ImageExtent size) noexcept
{
    auto& tubes = g_neonTubes;
    const bool made = CreateImage(device, size, DXGI_FORMAT_R32G32_FLOAT, tubes.spans) &&
        CreateImage(device, size, DXGI_FORMAT_R32_UINT, tubes.depth) &&
        CreateImage(device, {(size[0] + 1U) / 2U, (size[1] + 1U) / 2U}, DXGI_FORMAT_R32_UINT, tubes.quarter);
    tubes.size = size;
    if (!made)
    {
        ReleaseImages();
        tubes.refused = size;
    }
    tubes.draw = 0;
    tubes.idleFrames = 0;
}

// Whether the images stay after a frame whose largest target had this size.
[[nodiscard]] bool KeepsImages(ImageExtent requested) noexcept
{
    auto& tubes = g_neonTubes;
    if (requested == tubes.size)
    {
        tubes.idleFrames = 0;
        return true;
    }
    return Texels(requested) < Texels(tubes.size) && ++tubes.idleFrames < kNeonIdleFrames;
}

// Makes the images at the size of the frame's largest target, unless they are there or were refused. The rest
// comes before any tube is in view, because the driver compiles the programs, which would hold up that frame.
void FitResources(ID3D11Device* device) noexcept
{
    auto& tubes = g_neonTubes;
    if (tubes.device.Get() != device) tubes = CreatePipeline(device);
    const auto requested = std::exchange(tubes.requested, ImageExtent{});
    if (requested == ImageExtent{} || requested == tubes.refused) return;
    if (tubes.ready && !KeepsImages(requested)) CreateImages(device, requested);
}

} // namespace

std::uint32_t NeonProgramsFor(std::span<const std::byte> shader) noexcept
{
    std::uint32_t programs{};
    for (std::size_t index = 0; index < kTubeShaders.size(); ++index)
        if (TakesPlaceOf(kTubeShaders[index], shader)) programs |= 1U << index;
    return programs;
}

bool NeonTubeResources::LitNow() const noexcept
{
    return litFrame == g_frame && litGeneration == g_evidence.resourceGeneration.load(std::memory_order_acquire);
}

void CommitNeonTubesAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    const auto changes = [](const HdrSettings& settings) {
        return NeonMarked(settings) || settings.lighting.neonBrightnessPercent != 100.0;
    };
    if (device == nullptr || !OnByDayOrNight(active, changes))
    {
        ResetNeonTubeResources();
        return;
    }
    g_neonTubesActive.store(changes(active) && SettingsShapePicture(), std::memory_order_release);
    g_neonTubes.scene.Reset();
    if (!OnByDayOrNight(active, NeonMarked)) ReleaseImages();
    FitResources(device);
}

void ResetNeonTubeResources() noexcept
{
    g_neonTubesActive.store(false, std::memory_order_release);
    g_neonTubes = {};
}

} // namespace fo4hdr
