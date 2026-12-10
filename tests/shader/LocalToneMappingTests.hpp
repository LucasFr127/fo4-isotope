// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the Local Tone Mapping cases share: the exposure their scenes bind, the model's reach,
// their error measures and texture readback.
#pragma once

#include "d3d11/GpuHarness.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/ShaderPixels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <vector>

namespace fo4hdr::tests::gpu {

// The CPU model's settings and constants; the renderer's own share their names.
using CpuSettings = LocalToneMappingSettings;
using CpuConstants = LocalToneMappingConstants;

using Extent = std::array<UINT, 2>;
using Pixels = std::array<Float4, kWidth>;

// The game's measured exposure and the tone map's ImageSpace exposure bounds, as every
// Local Tone Mapping scene binds them.
inline constexpr float kMeasuredExposure = 0.25F;
inline constexpr Float4 kExposureBounds{4.0F, 0.25F, 0.18F, 0.0F};

// The worst difference over a set, printed when it exceeds its bound.
struct Worst
{
    const char* name;
    double bound;
    double value{};

    void Add(double actual, double expected) { value = std::max(value, std::abs(actual - expected)); }
    [[nodiscard]] bool Within() const
    {
        if (value > bound) std::cerr << "Local Tone Mapping " << name << ": " << value << " > " << bound << '\n';
        return value <= bound;
    }
};

// The largest absolute value of a plane.
[[nodiscard]] double LargestMove(const LocalToneMappingPlane& logGain);
// The largest absolute difference between matching values.
[[nodiscard]] double LargestChange(const std::vector<double>& before, const std::vector<double>& after);

// What the scenes' tone map takes its exposure from, at an Exposure EV multiplier.
[[nodiscard]] LocalToneMappingGameExposure SceneGame(float sceneExposure, float measured = kMeasuredExposure);
// The reach a frame's own regions measure, each capped by its setting. Given the game's
// exposure, they count from the mid grey it gives with the settings' Middle Gray, and the
// shadow reach is less the stops it holds the frame; without it, from 0.18 moved by Middle Gray.
[[nodiscard]] LocalToneMappingBrackets MeasuredReach(const LocalToneMappingPlane& base,
    const CpuSettings& settings = {}, const LocalToneMappingGameExposure* game = nullptr);
// The model's settings for a frame under the game's exposure: their Middle Gray, which the
// renderer's constants take as the setting, becomes the stage's mid grey in stops from 0.18.
[[nodiscard]] CpuSettings AtGameKey(const CpuSettings& settings, const LocalToneMappingGameExposure& game);
// The reach before the first measurement: as far as the settings allow, everywhere.
[[nodiscard]] LocalToneMappingBrackets FullReach(const LocalToneMappingPlane& base);
// A frame at a reach, each exposure capped by its setting.
[[nodiscard]] LocalToneMappingFrame AtReach(
    const LocalToneMappingPlane& base, const CpuSettings& settings, const LocalToneMappingBrackets& reach);

// The tone map's bounded exposure times the scene exposure, in the shader's precision.
[[nodiscard]] double GameExposure(const LocalToneMappingGameExposure& game);
[[nodiscard]] double GameExposure(float sceneExposure, float measured = kMeasuredExposure);

[[nodiscard]] Texture CreatePixels(ID3D11Device& device, const Pixels& pixels);

template <class Texel>
[[nodiscard]] std::vector<Texel> ReadTexels(ID3D11DeviceContext& context, ID3D11Texture2D* texture, Extent size)
{
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    description.MiscFlags = 0;
    ComPtr<ID3D11Device> device;
    context.GetDevice(&device);
    ComPtr<ID3D11Texture2D> staging;
    CheckHresult(device->CreateTexture2D(&description, nullptr, &staging), "Create Local Tone Mapping readback");
    context.CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map Local Tone Mapping readback");
    std::vector<Texel> texels(static_cast<std::size_t>(size[0]) * size[1]);
    for (UINT y = 0; y < size[1]; ++y)
        std::memcpy(texels.data() + static_cast<std::size_t>(y) * size[0],
            static_cast<const std::byte*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
            size[0] * sizeof(Texel));
    context.Unmap(staging.Get(), 0);
    return texels;
}

}  // namespace fo4hdr::tests::gpu
