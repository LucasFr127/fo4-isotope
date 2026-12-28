// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// What the film grain cases share: a grain texture that shows which of its texels a program reads, and that
// texture's grain worked out for a picture pixel.
#pragma once

#include "d3d11/GpuHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace fo4hdr::tests::gpu {

using Codes = std::array<double, 3>;

// Larger than the noise tile, so a picture crosses its edge both ways.
inline constexpr UINT kPictureWidth = 264, kPictureHeight = 260;
inline constexpr std::size_t kPicturePixels = std::size_t{kPictureWidth} * kPictureHeight;
inline constexpr std::array<std::uint32_t, 2> kOffset{201, 77};
inline constexpr float kScale = 0.1F;

// How far FilmGrain.hlsli moves one copy of the noise tile, by the copy's column and row.
[[nodiscard]] constexpr std::array<std::uint32_t, 2> CopyShift(std::uint32_t column, std::uint32_t row)
{
    auto mixed = column * 0x9E3779B1U + row * 0x85EBCA77U;
    mixed = (mixed ^ (mixed >> 15U)) * 0xC2B2AE3DU;
    return {mixed >> 24U, (mixed >> 16U) % 256U};
}

// A sheet in which neighboring texels and channels all differ, so reading a wrong one shows. Like
// a film's, it has no strength at black and from entry 224 up.
struct TestSheet
{
    std::vector<std::int8_t> texels = std::vector<std::int8_t>(256U * 257U * 4U);
    ComPtr<ID3D11ShaderResourceView> srv;

    explicit TestSheet(ID3D11Device& gpu)
    {
        for (int row = 0; row < 257; ++row)
            for (int column = 0; column < 256; ++column)
                for (int channel = 0; channel < 4; ++channel)
                {
                    const int noise = (column * 73 + row * 151 + channel * 97) % 255 - 127;
                    const bool strong = column > 0 && column < 224;
                    const int strength = strong ? 30 + column * (channel + 2) % 90 : 0;
                    texels[At(row, column, channel)] = static_cast<std::int8_t>(row < 256 ? noise : strength);
                }
        const D3D11_SUBRESOURCE_DATA data{texels.data(), 256U * 4U, 0};
        srv = CreateSizedTexture(gpu, {256, 257, DXGI_FORMAT_R8G8B8A8_SNORM, D3D11_BIND_SHADER_RESOURCE, &data}).srv;
    }

    static std::size_t At(std::size_t row, std::size_t column, std::size_t channel)
    {
        return (row * 256U + column) * 4U + channel;
    }

    // The noise at a position of the moved picture: its copy's own, and over a copy's first 8
    // pixels a mix with the copies before it.
    [[nodiscard]] double Noise(std::uint32_t x, std::uint32_t y, std::size_t channel) const
    {
        const auto weights = [](std::uint32_t position) {
            const auto angle = std::min((position % 256U + 0.5) / 8.0, 1.0) * std::numbers::pi / 2.0;
            return std::array{std::sin(angle), std::cos(angle)};
        };
        const auto across = weights(x), down = weights(y);
        double noise{};
        for (std::uint32_t left = 0; left < 2U; ++left)
            for (std::uint32_t up = 0; up < 2U; ++up)
            {
                const auto shift = CopyShift(x / 256U - left, y / 256U - up);
                noise += across[left] * down[up] *
                    (texels[At((y + shift[1]) % 256U, (x + shift[0]) % 256U, channel)] / 127.0);
            }
        return noise;
    }

    // The noise at a pixel of the picture.
    [[nodiscard]] double Noise(std::size_t pixel, std::size_t channel) const
    {
        return Noise(static_cast<std::uint32_t>(pixel % kPictureWidth) + kOffset[0],
            static_cast<std::uint32_t>(pixel / kPictureWidth) + kOffset[1], channel);
    }

    // How far a noise of one moves a code. Where the code lies on the line between two strengths, `nudge` picks
    // the lower or the upper one.
    [[nodiscard]] double Strength(double code, std::size_t channel, double nudge) const
    {
        const auto entry = static_cast<std::size_t>(std::clamp(code + nudge, 0.0, 1.0) * 255.0 + 0.5);
        return texels[At(256U, entry, channel)] / 127.0 * kScale;
    }

    // FilmGrain.hlsli's sum.
    [[nodiscard]] double Grained(double code, std::size_t pixel, std::size_t channel, double nudge) const
    {
        return std::clamp(code + Noise(pixel, channel) * Strength(code, channel, nudge), 0.0, 1.0);
    }
};

}  // namespace fo4hdr::tests::gpu
