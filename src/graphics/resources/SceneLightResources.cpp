// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SceneLightResources.hpp"

#include "ComputeImage.hpp"
#include "../LiveSettings.hpp"
#include "../OperatorConstants.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <utility>

namespace fo4hdr {
namespace {

[[nodiscard]] bool CreateLight(ID3D11Device* device, SceneLightResources& resources) noexcept
{
    constexpr UINT kStride = 4U * sizeof(float);
    // Zeros until the first measurement, which the tone maps take for none.
    constexpr std::array<std::array<float, 4>, kSceneLightValues> kNone{};
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = kSceneLightValues * kStride;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    description.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    description.StructureByteStride = kStride;
    const D3D11_SUBRESOURCE_DATA none{kNone.data(), 0, 0};
    return SUCCEEDED(device->CreateBuffer(&description, &none, &resources.light)) &&
        SUCCEEDED(device->CreateShaderResourceView(resources.light.Get(), nullptr, &resources.srv)) &&
        SUCCEEDED(device->CreateUnorderedAccessView(resources.light.Get(), nullptr, &resources.uav));
}

[[nodiscard]] bool Create(ID3D11Device* device, SceneLightResources& resources) noexcept
{
    resources.device = device;
    const auto& bytecode = generated::kSceneLightMeasureCs;
    return CreateLight(device, resources) &&
        CreateDynamicConstants(device, sizeof(SceneLightConstants), resources.constants) &&
        SUCCEEDED(device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &resources.measure));
}

} // namespace

SceneLightResources g_sceneLight;
StatusMessage g_sceneLightStatus;

void CommitSceneLightAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    auto& resources = g_sceneLight;
    resources.surfaces = {};
    const auto readsSurfaces = [](const HdrSettings& settings) { return SurfaceControls(settings) != 0U; };
    if (device == nullptr || !OnByDayOrNight(active, readsSurfaces))
    {
        ResetSceneLightResources();
        return;
    }
    if (resources.device.Get() != device && resources.refusedBy != device)
    {
        ResetSceneLightResources();
        SceneLightResources candidate;
        if (Create(device, candidate))
            resources = std::move(candidate);
        else
            resources.refusedBy = device;
    }
    // The menu's note is about settings that are on now. With a meter, the tone map keeps it up to date.
    if (!readsSurfaces(active))
        g_sceneLightStatus = {};
    else if (resources.refusedBy == device)
        g_sceneLightStatus = kSceneLightMissingStatus;
}

void ResetSceneLightResources() noexcept
{
    g_sceneLight = {};
    g_sceneLightStatus = {};
}

void RestartSceneLight() noexcept
{
    g_sceneLight.follows = false;
}

} // namespace fo4hdr
