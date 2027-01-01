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
#include <span>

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
    std::uint32_t solid{};
    float brightness{1.0F};
    float brightest{};
    std::array<float, 2> unused{};
};
static_assert(sizeof(NeonTubeConstants) == 48);

// From here on the shaders in RuntimeProfile::neonTubeShaderHashes have a texture. The second of each kind has vertex
// colors.
inline constexpr std::size_t kTexturedNeonShader{2};
// The depth program that tells the solids of a sign apart, after those that go by the outline alone.
inline constexpr std::size_t kSolidDepthProgram{kTexturedNeonShader + 1};

// Drawn by one pass and read by the next.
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
// takes the tubes' places from it, is above 0% by day or at night, and without the images while only Neon
// Brightness is not at 100%. The images have the size of the target the tubes are drawn to, so the first frame after a
// change draws them flat.
struct NeonTubeResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // Whether everything but the images is there.
    bool ready{};
    // Empty without images.
    ImageExtent size{};
    // The largest target of this frame's tubes.
    ImageExtent requested{};
    // A size that was refused, which is not tried again.
    ImageExtent refused{};
    std::uint32_t idleFrames{};
    // Each neon draw marks its pixels here with its own number, so one tube's edges are not another's, plus where the
    // view enters its nearest solid and where it leaves it, as NeonTubeConstants.hlsli packs them.
    NeonImage spans;
    // How deep each pixel lies in its draw's shape, as NeonTubeDepth.ps.hlsl packs it.
    NeonImage depth;
    // The same for one pixel of every four, half as wide and high, from which wide tubes take their depths.
    NeonImage quarter;
    // The last draw's number, 1 to 255. All images are cleared before they start again.
    std::uint32_t draw{};
    // For Neon Surface Light: the last frame that had neon near enough, with its resource generation, because frames
    // count from 1 again after a load; the game's target it was drawn to, until Present, the size of the picture there,
    // the part of it that it lies in, as in EffectDraw, and how much of each draw's light counts, by its number, below
    // zero where any color does.
    std::uint64_t litFrame{};
    std::uint64_t litGeneration{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> scene;
    std::array<float, 2> picture{};
    std::array<float, 4> area{};
    std::array<float, 256> shares{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    // The game's depth test without its writes, which would hide what the draw itself has yet to add.
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthTest;
    // Keeps the highest value of each of the spans' numbers.
    Microsoft::WRL::ComPtr<ID3D11BlendState> marking;
    // The one that the game draws neon with, but for the far sides of the meshes, which this one draws, too.
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> bothSides;
    // Without a texture and with one.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 2> maskPrograms;
    // Without a texture as below, then with one, which needs no vertex colors, then for solids.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, kSolidDepthProgram + 1> depthPrograms;
    // For wide tubes: the quarter without a texture, with one or with vertex colors, and for solids, then the depths
    // from it in the order above.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 3> quarterPrograms;
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, kSolidDepthProgram + 1> wideDepthPrograms;
    // In the order of RuntimeProfile::neonTubeShaderHashes.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 4> programs;

    // Whether this frame has had neon that lights surfaces.
    [[nodiscard]] bool LitNow() const noexcept;
};

extern NeonTubeResources g_neonTubes;
// Whether neon draws are marked in the images.
[[nodiscard]] inline bool NeonMarked(const HdrSettings& settings) noexcept
{
    return settings.lighting.neonRoundnessPercent > 0.0 || settings.lighting.neonSurfaceLightPercent > 0.0;
}

// Which of NeonTubeResources::programs can be drawn in place of this pixel shader, a bit for each.
[[nodiscard]] std::uint32_t NeonProgramsFor(std::span<const std::byte> shader) noexcept;

// Whether neon draws need a look at all; any thread's draws read it.
extern std::atomic<bool> g_neonTubesActive;

// At the end of Present: creates or releases everything as the settings and the last tube need it.
void CommitNeonTubesAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetNeonTubeResources() noexcept;

} // namespace fo4hdr
