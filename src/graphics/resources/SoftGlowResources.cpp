// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SoftGlowResources.hpp"

#include "../LiveSettings.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kFormat{DXGI_FORMAT_R16G16B16A16_FLOAT};

[[nodiscard]] constexpr std::uint32_t Halved(std::uint32_t size) noexcept { return (size + 1U) / 2U; }

// The first level's size: its rows, and columns for the picture's shape.
[[nodiscard]] constexpr ImageExtent FirstExtent(ImageExtent picture) noexcept
{
    return {std::max((picture[0] * kSoftGlowRows + picture[1] / 2U) / picture[1], 1U), kSoftGlowRows};
}

[[nodiscard]] bool CreateImages(ID3D11Device* device, SoftGlowResources& resources) noexcept
{
    auto extent = FirstExtent(resources.size.picture);
    for (std::size_t level = 0; level < resources.levels.size(); ++level)
    {
        resources.extents[level] = extent;
        if (!CreateComputeImage(device, extent, kFormat, resources.levels[level])) return false;
        if (level < resources.glow.size() && !CreateComputeImage(device, extent, kFormat, resources.glow[level]))
            return false;
        extent = {Halved(extent[0]), Halved(extent[1])};
    }
    return CreateComputeImage(device, resources.size.bloom, kFormat, resources.bloom);
}

// Each level adds its own weight to the wider ones below it, and the last pair the widest one's too.
[[nodiscard]] bool CreateLevelConstants(ID3D11Device* device, SoftGlowResources& resources) noexcept
{
    constexpr D3D11_BUFFER_DESC kDescription{
        sizeof(SoftGlowConstants), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    for (std::size_t level = 0; level < resources.levelConstants.size(); ++level)
    {
        const bool widest = level + 2U == kSoftGlowWeights.size();
        const SoftGlowConstants values{
            .weight = kSoftGlowWeights[level], .coarserWeight = widest ? kSoftGlowWeights.back() : 1.0F};
        const D3D11_SUBRESOURCE_DATA data{&values, 0, 0};
        if (FAILED(device->CreateBuffer(&kDescription, &data, &resources.levelConstants[level]))) return false;
    }
    return true;
}

[[nodiscard]] bool CreatePrograms(ID3D11Device* device, SoftGlowResources& resources) noexcept
{
    struct Program
    {
        std::span<const std::byte> bytecode;
        ComPtr<ID3D11ComputeShader> SoftGlowResources::*destination;
    };
    const std::array programs{Program{generated::kSoftGlowFirstCs, &SoftGlowResources::first},
        Program{generated::kSoftGlowDownCs, &SoftGlowResources::down},
        Program{generated::kSoftGlowUpCs, &SoftGlowResources::up},
        Program{generated::kSoftGlowCombineCs, &SoftGlowResources::combine}};
    return std::ranges::all_of(programs, [&](const Program& program) {
        return SUCCEEDED(device->CreateComputeShader(program.bytecode.data(), program.bytecode.size(), nullptr,
            (resources.*program.destination).ReleaseAndGetAddressOf()));
    });
}

[[nodiscard]] bool Create(ID3D11Device* device, SoftGlowResources& resources) noexcept
{
    return CreateImages(device, resources) && CreateLevelConstants(device, resources) &&
        CreatePrograms(device, resources) && CreateLinearClampSampler(device, resources.sampler) &&
        CreateDynamicConstants(device, sizeof(SoftGlowConstants), resources.constants);
}

} // namespace

SoftGlowResources g_softGlow;

void CommitSoftGlowAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept
{
    if (device == nullptr || !OnByDayOrNight(active, SoftGlowActive))
    {
        ResetSoftGlowResources();
        return;
    }
    const auto requested = g_softGlow.requested;
    const bool current = g_softGlow.device.Get() == device && g_softGlow.size == requested;
    if (current || requested == SoftGlowSize{} || requested == g_softGlow.refused) return;
    SoftGlowResources candidate;
    candidate.device = device;
    candidate.size = candidate.requested = requested;
    if (Create(device, candidate))
    {
        g_softGlow = std::move(candidate);
        return;
    }
    ResetSoftGlowResources();
    g_softGlow.requested = g_softGlow.refused = requested;
}

void ResetSoftGlowResources() noexcept
{
    g_softGlow = {};
}

} // namespace fo4hdr
