// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "ComputeImage.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>

namespace fo4hdr {

// NeonTubeConstants.hlsli's constants.
struct NeonTubeConstants
{
    std::uint32_t draw{};
    float roundness{};
    std::array<float, 2> picture{};
};
static_assert(sizeof(NeonTubeConstants) == 16);

// What Neon Roundness needs to draw a neon tube round. It exists while the setting is above 0%,
// at the size of the target the tubes are drawn to, so the first frame after a change draws the game's.
struct NeonTubeResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    ImageExtent size{};
    // The largest target of this frame's tubes.
    ImageExtent requested{};
    // A size that was refused, which is not tried again.
    ImageExtent refused{};
    // Each neon draw marks its pixels here with its own number, so one tube's edges are not another's.
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> maskTarget;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> mask;
    // The last draw's number, 1 to 255. The mask is cleared before they start again.
    std::uint32_t draw{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    // The game's depth test without its writes, which would hide what the draw itself has yet to add.
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthTest;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> maskProgram;
    // In the order of RuntimeProfile::neonTubeShaderHashes.
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, 2> programs;
};

extern NeonTubeResources g_neonTubes;
// Whether neon draws need a look at all; any thread's draws read it.
extern std::atomic<bool> g_neonTubesActive;

// At the end of Present: creates or releases everything as the settings and the last tube need it.
void CommitNeonTubesAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetNeonTubeResources() noexcept;

} // namespace fo4hdr
