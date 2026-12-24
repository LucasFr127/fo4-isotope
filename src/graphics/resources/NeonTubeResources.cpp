// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonTubeResources.hpp"

#include "ReplacementShaders.hpp"

#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <span>
#include <utility>

namespace fo4hdr {

NeonTubeResources g_neonTubes;
std::atomic<bool> g_neonTubesActive{};

namespace {
using Microsoft::WRL::ComPtr;

[[nodiscard]] bool CreateMask(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = resources.size[0];
    description.Height = resources.size[1];
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_R8_UINT;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &texture)) &&
        SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, &resources.maskTarget)) &&
        SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &resources.mask));
}

[[nodiscard]] bool CreateDepthTest(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    D3D11_DEPTH_STENCIL_DESC description{};
    description.DepthEnable = TRUE;
    description.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    description.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    return SUCCEEDED(device->CreateDepthStencilState(&description, &resources.depthTest));
}

[[nodiscard]] bool CreateProgram(ID3D11Device* device, std::span<const std::byte> bytecode,
    ComPtr<ID3D11PixelShader>& program) noexcept
{
    return SUCCEEDED(device->CreatePixelShader(bytecode.data(), bytecode.size(), nullptr, &program));
}

[[nodiscard]] bool CreatePrograms(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    return CreateProgram(device, generated::kNeonTubeMask, resources.maskProgram) &&
        CreateProgram(device, generated::kNeonTube, resources.programs[0]) &&
        CreateProgram(device, generated::kNeonTubeVertexColor, resources.programs[1]);
}

[[nodiscard]] bool Create(ID3D11Device* device, NeonTubeResources& resources) noexcept
{
    return CreateMask(device, resources) && CreateDepthTest(device, resources) &&
        CreatePrograms(device, resources) &&
        CreateDynamicConstants(device, sizeof(NeonTubeConstants), resources.constants);
}

// Makes everything at the size of the frame's largest target, unless it is there or was refused.
void FitResources(ID3D11Device* device) noexcept
{
    const auto requested = std::exchange(g_neonTubes.requested, ImageExtent{});
    const bool current = g_neonTubes.device.Get() == device && g_neonTubes.size == requested;
    if (current || requested == ImageExtent{} || requested == g_neonTubes.refused) return;
    NeonTubeResources candidate;
    candidate.device = device;
    candidate.size = requested;
    g_neonTubes = Create(device, candidate) ? std::move(candidate) : NeonTubeResources{.refused = requested};
}

} // namespace

void CommitNeonTubesAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || active.lighting.neonRoundnessPercent <= 0.0)
    {
        ResetNeonTubeResources();
        return;
    }
    g_neonTubesActive.store(SettingsShapePicture(), std::memory_order_release);
    FitResources(device);
}

void ResetNeonTubeResources() noexcept
{
    g_neonTubesActive.store(false, std::memory_order_release);
    g_neonTubes = {};
}

} // namespace fo4hdr
