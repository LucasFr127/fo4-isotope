// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "ComputeImage.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fo4hdr {

// NeonTubeConstants.hlsli's constants.
struct NeonTubeConstants
{
    std::uint32_t draw{};
    float roundness{};
    std::array<float, 2> picture{};
    float widestTube{};
    // 0 or 1.
    std::uint32_t hidesOverlaps{};
    std::uint32_t smoothsBends{};
    float unused{};
};
static_assert(sizeof(NeonTubeConstants) == 32);

// From here on the shaders in RuntimeProfile::neonTubeShaderHashes have a texture. The second of each kind has vertex
// colors.
inline constexpr std::size_t kTexturedNeonShader{2};

// A picture of one number a pixel, drawn by one pass and read by the next.
struct NeonImage
{
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
};

[[nodiscard]] constexpr std::uint64_t Texels(ImageExtent size) noexcept
{
    return std::uint64_t{size[0]} * size[1];
}

// The frames in a row whose tubes are all in smaller targets, before the images take that size. A sign seen
// now in the scene and now only in a reflection would otherwise make them again and again.
inline constexpr std::uint32_t kNeonIdleFrames{600};

// What Neon Roundness needs to draw a neon tube round. It exists while that or Neon Surface Light, which
// takes the tubes' places from it, is above 0% by day or at night. The images have the size of the target
// the tubes are drawn to, so the first frame after a change draws the game's.
struct NeonTubeResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // Whether everything but the images is there.
    bool ready{};
    // Empty without images.
    ImageExtent size{};
    // The largest target of this frame's tubes.
    ImageExtent requested{};
    // Sizes that were refused, which are not tried again: of all images, then of `nearest` alone.
    ImageExtent refused{}, refusedNearest{};
    std::uint32_t idleFrames{};
    // Each neon draw marks its pixels here with its own number, so one tube's edges are not another's.
    NeonImage mask;
    // How deep each pixel lies in its draw's shape, as NeonTubeDepth.ps.hlsl packs it.
    NeonImage depth;
    // The draw's number plus how near its nearest part is, as NeonTubeConstants.hlsli packs it. It is there only while
    // overlaps are hidden or neon lights surfaces.
    NeonImage nearest;
    // The last draw's number, 1 to 255. All images are cleared before they start again.
    std::uint32_t draw{};
    // For Neon Surface Light: the last frame that had neon near enough, with its resource generation, because frames
    // count from 1 again after a load; the size of the picture it was drawn to, the part of it that it lies in, as in
    // EffectDraw, and how much of each draw's light counts, by its number, below zero where any color does.
    std::uint64_t litFrame{};
    std::uint64_t litGeneration{};
    std::array<float, 2> picture{};
    std::array<float, 4> area{};
    std::array<float, 256> shares{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    // The game's depth test without its writes, which would hide what the draw itself has yet to add.
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthTest;
    // Replaces the mask and keeps the highest value of the other image.
    Microsoft::WRL::ComPtr<ID3D11BlendState> marking;
    // Without a texture and with one.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 2> maskPrograms;
    // Takes the grooves between the strokes of a sign out of the mask.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 1> groovePrograms;
    // Without a texture as below, then with one, which needs no vertex colors.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, kTexturedNeonShader + 1> depthPrograms;
    // In the order of RuntimeProfile::neonTubeShaderHashes.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 4> programs;

    // Whether this frame has had neon that lights surfaces.
    [[nodiscard]] bool LitNow() const noexcept;
};

extern NeonTubeResources g_neonTubes;
// Whether neon draws need a look at all; any thread's draws read it.
extern std::atomic<bool> g_neonTubesActive;

// At the end of Present: creates or releases everything as the settings and the last tube need it.
void CommitNeonTubesAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetNeonTubeResources() noexcept;

} // namespace fo4hdr
