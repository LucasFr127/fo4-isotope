// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "ComputeImage.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// How much of the bloom's light each level takes, from the narrowest to the widest: 0.65 together
// (SoftGlow.cs.hlsl). The first has 180 rows and each other half its finer one's, whatever the size of
// the picture.
inline constexpr std::array<float, 5> kSoftGlowWeights{0.20F, 0.16F, 0.13F, 0.09F, 0.07F};
inline constexpr std::uint32_t kSoftGlowRows{180};

// SoftGlow.cs.hlsl's constants.
struct SoftGlowConstants
{
    float weight{};
    float coarserWeight{1.0F};
    float amount{};
    // 1 where the tone map keeps the bloom's scale in cb2[4].xy, 0 where it is in zw.
    std::uint32_t scaleFirst{};
};
static_assert(sizeof(SoftGlowConstants) == 16);

// The bloom texture's size and the picture's, whose shape the levels take.
struct SoftGlowSize
{
    ImageExtent bloom{};
    ImageExtent picture{};
    bool operator==(const SoftGlowSize&) const = default;
};

// Soft Glow's images and programs. They exist while it is above 0% by day or at night, at
// the size the last tone map asked for, so the first frame after a change draws the game's bloom.
struct SoftGlowResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    SoftGlowSize size{};
    SoftGlowSize requested{};
    // A size that was refused, which is not tried again.
    SoftGlowSize refused{};
    std::array<ImageExtent, kSoftGlowWeights.size()> extents{};
    std::array<ComputeImage, kSoftGlowWeights.size()> levels;
    // Each level but the widest with the wider ones added.
    std::array<ComputeImage, kSoftGlowWeights.size() - 1> glow;
    // What the tone map reads in place of the game's bloom.
    ComputeImage bloom;
    std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, kSoftGlowWeights.size() - 1> levelConstants;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> first;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> down;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> up;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> combine;
    // The frame and resource generation it last ran in: once a frame.
    std::uint64_t ranFrame{};
    std::uint64_t ranGeneration{};
};

extern SoftGlowResources g_softGlow;

// At the end of Present: creates or releases everything as the settings and the last tone map need it.
void CommitSoftGlowAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetSoftGlowResources() noexcept;

} // namespace fo4hdr
