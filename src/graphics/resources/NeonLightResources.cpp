// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonLightResources.hpp"

#include "NeonTubeResources.hpp"
#include "../LiveSettings.hpp"

#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace fo4hdr {

NeonLightResources g_neonLight;
double g_keptNeonLightPercent{};

namespace {
using Microsoft::WRL::ComPtr;

[[nodiscard]] bool CreateLevel(
    ID3D11Device* device, ID3D11Texture2D* texture, std::uint32_t level, NeonLightChain& chain) noexcept
{
    D3D11_SHADER_RESOURCE_VIEW_DESC read{};
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    read.Format = description.Format;
    read.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    read.Texture2D = {level, 1U};
    D3D11_UNORDERED_ACCESS_VIEW_DESC written{};
    written.Format = description.Format;
    written.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    written.Texture2D.MipSlice = level;
    return SUCCEEDED(device->CreateShaderResourceView(texture, &read, &chain.levels[level])) &&
        SUCCEEDED(device->CreateUnorderedAccessView(texture, &written, &chain.outputs[level]));
}

[[nodiscard]] bool CreateChain(
    ID3D11Device* device, ImageExtent size, DXGI_FORMAT format, NeonLightChain& chain) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = size[0];
    description.Height = size[1];
    description.MipLevels = kNeonLightLevels;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(device->CreateTexture2D(&description, nullptr, &texture))) return false;
    for (std::uint32_t level = 0; level < kNeonLightLevels; ++level)
        if (!CreateLevel(device, texture.Get(), level, chain)) return false;
    return SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &chain.all));
}

[[nodiscard]] bool CreatePrograms(ID3D11Device* device, NeonLightResources& resources) noexcept
{
    const auto compute = [device](std::span<const std::byte> code, ComPtr<ID3D11ComputeShader>& program) {
        return SUCCEEDED(device->CreateComputeShader(code.data(), code.size(), nullptr, &program));
    };
    const std::span<const std::byte> vertex{generated::kPresentTexcoordVs}, pixel{generated::kNeonLight};
    return compute(generated::kNeonLightGatherCs, resources.gather) &&
        compute(generated::kNeonLightHalveCs, resources.halve) &&
        compute(generated::kNeonLightMixCs, resources.mix) &&
        SUCCEEDED(device->CreateVertexShader(vertex.data(), vertex.size(), nullptr, &resources.vertex)) &&
        SUCCEEDED(device->CreatePixelShader(pixel.data(), pixel.size(), nullptr, &resources.program));
}

// Adds to the scene's color and leaves its alpha.
[[nodiscard]] bool CreateAdditive(ID3D11Device* device, NeonLightResources& resources) noexcept
{
    D3D11_BLEND_DESC description{};
    description.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
        D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD,
        D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE};
    return SUCCEEDED(device->CreateBlendState(&description, &resources.additive));
}

[[nodiscard]] NeonLightResources CreatePipeline(ID3D11Device* device) noexcept
{
    NeonLightResources resources{.device = device};
    resources.ready = CreatePrograms(device, resources) && CreateAdditive(device, resources) &&
        CreateLinearClampSampler(device, resources.sampler) &&
        CreateDynamicConstants(device, sizeof(NeonLightConstants), resources.constants);
    return resources;
}

void CreateImages(ID3D11Device* device, ImageExtent size) noexcept
{
    auto& light = g_neonLight;
    const bool made = CreateChain(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, light.cast) &&
        CreateChain(device, size, DXGI_FORMAT_R16_FLOAT, light.ahead) &&
        CreateComputeImage(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, light.mixed);
    if (!made)
    {
        light.cast = light.ahead = {};
        light.mixed = {};
        light.refused = size;
    }
    light.size = made ? size : ImageExtent{};
}

} // namespace

void CommitNeonLightAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || !OnByDayOrNight(active, NeonLightActive))
    {
        ResetNeonLightResources();
        return;
    }
    auto& light = g_neonLight;
    // Before any neon is in view, because the driver compiles the programs, which would hold up that frame.
    if (light.device.Get() != device) light = CreatePipeline(device);
    const auto cells = [](std::uint32_t pixels) { return (pixels + kNeonLightCell - 1U) / kNeonLightCell; };
    const ImageExtent size{cells(g_neonTubes.size[0]), cells(g_neonTubes.size[1])};
    const std::array settled{ImageExtent{}, light.size, light.refused};
    if (light.ready && std::ranges::find(settled, size) == settled.end()) CreateImages(device, size);
}

void ResetNeonLightResources() noexcept
{
    g_neonLight = {};
}

} // namespace fo4hdr
