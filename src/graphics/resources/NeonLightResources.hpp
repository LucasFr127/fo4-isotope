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

// NeonLight.hlsli's constants.
struct NeonLightConstants
{
    std::array<float, 2> picture{};
    std::array<float, 2> scenePerPixel{};
    std::array<float, 2> depthScale{};
    std::array<float, 2> surfaceScale{};
    std::array<float, 2> place{};
    float strength{};
    float unused{};
    // The first cell with tubes, then the first one that their light reaches.
    std::array<std::uint32_t, 2> tubes{};
    std::array<std::uint32_t, 2> first{};
    // By a neon draw's number.
    std::array<float, 256> shares{};
};
static_assert(sizeof(NeonLightConstants) == 1088);

// NeonLight.cs.hlsl's levels, the first with a texel for each 8 by 8 pixels of the neon's picture.
inline constexpr std::uint32_t kNeonLightCell{8};
inline constexpr std::uint32_t kNeonLightLevels{5};
// How many cells past a tube its light can be seen: three times what the smallest level spreads it by.
inline constexpr std::uint32_t kNeonLightReach{48};

// One image in all its sizes, each written from the one before.
struct NeonLightChain
{
    std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, kNeonLightLevels> levels;
    std::array<Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>, kNeonLightLevels> outputs;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> all;
};

// What Neon Surface Light needs to light the surfaces behind neon tubes. It exists while the setting is
// above 0% by day or at night, its images once there has been neon to draw, whose images' size they take.
struct NeonLightResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // Whether everything but the images is there.
    bool ready{};
    // In cells, empty without images.
    ImageExtent size{};
    // A size that was refused, which is not tried again.
    ImageExtent refused{};
    // The tubes' light with how far it is from the surface, then how far that is from the camera.
    NeonLightChain cast, ahead;
    // Both mixed for the surfaces.
    ComputeImage mixed;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> gather, halve, mix;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> program;
    Microsoft::WRL::ComPtr<ID3D11BlendState> additive;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    // The scene it last drew to, first to read it.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> scene;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    // The frame and resource generation it last ran in: once a frame.
    std::uint64_t ranFrame{};
    std::uint64_t ranGeneration{};
};

extern NeonLightResources g_neonLight;
// The setting for which the game's own picture of its last world is right. It outlives the resources, as the picture
// that the game keeps for a menu does.
extern double g_keptNeonLightPercent;

[[nodiscard]] inline bool NeonLightActive(const HdrSettings& settings) noexcept
{
    return settings.lighting.neonSurfaceLightPercent > 0.0;
}

// At the end of Present: creates or releases everything as the settings and the neon's images need it.
void CommitNeonLightAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetNeonLightResources() noexcept;

} // namespace fo4hdr
