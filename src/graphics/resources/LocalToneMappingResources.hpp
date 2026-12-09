// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <vector>

namespace fo4hdr {

// A width and height in texels.
using LocalToneMappingExtent = std::array<std::uint32_t, 2>;

// An image of Local Tone Mapping with its shader and unordered-access views.
struct LocalToneMappingImage
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
};

// LocalToneMappingPass.hlsli's per-frame constants.
struct LocalToneMappingConstants
{
    float sceneExposure{1.0F};
    float highlightFactor{1.0F};
    float shadowFactor{1.0F};
    float strength{};
    float historyBlend{1.0F};
    std::array<float, 3> reserved{};
};
static_assert(sizeof(LocalToneMappingConstants) == 32);

// Local Tone Mapping's images, shaders and running average. They exist while
// the committed settings turn the stage on, at the presentation's size. Present creates
// and releases them, so the first frame after a change draws without the stage.
struct LocalToneMappingResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // The scene's size; every image derives from it.
    LocalToneMappingExtent scene{};
    // The quarter-resolution mean luminance of the exposed scene.
    LocalToneMappingImage base;
    // Per pyramid level, from the base down: its size, the three exposures, their weights
    // and the fused display value.
    std::vector<LocalToneMappingExtent> sizes;
    std::vector<LocalToneMappingImage> exposures;
    std::vector<LocalToneMappingImage> weights;
    std::vector<LocalToneMappingImage> fused;
    // The running log2 gain, written alternately.
    std::array<LocalToneMappingImage, 2> logGain;
    // The (a, b) the tone map reads at t10.
    LocalToneMappingImage coefficients;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> prepare;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> downsample;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> blend;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> laplacian;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> gain;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> fit;
    // The log-gain image holding the latest average, whether it may be averaged into, and
    // the performance counter when it was written.
    std::uint32_t latest{};
    bool historyValid{};
    std::int64_t historyCounter{};
    // The frame and resource generation the stage last ran in: it runs once per frame.
    std::uint64_t ranFrame{};
    std::uint64_t ranGeneration{};
    // The frame the status line was last set in; Present shows waiting after one without.
    std::uint64_t statusFrame{};
    // A failed creation waits for a reset or another size.
    LocalToneMappingExtent failed{};
};

extern LocalToneMappingResources g_localToneMapping;
// The menu's status line: waiting, active, or why a full-size draw went without the stage.
extern StatusMessage g_localToneMappingStatus;
inline constexpr StatusMessage kLocalToneMappingWaitingStatus{"Waiting for a scene draw."};
inline constexpr StatusMessage kLocalToneMappingFailedStatus{
    "Unavailable: its images could not be created.", StatusSeverity::error};

// The pixel slots of the coefficients and their sampler in the eight tone-map programs.
inline constexpr unsigned kLocalToneMappingSlot = 10;
inline constexpr unsigned kLocalToneMappingSamplerSlot = 4;

// Pyramid levels below the quarter-resolution base: the exposures blend an eighth of the
// frame's size, where RTX Remix blends (its mip 3). A deeper blend lifts small bright areas
// in dark scenes.
inline constexpr std::uint32_t kLocalToneMappingLevels = 1;

[[nodiscard]] bool LocalToneMappingResourcesMatch(ID3D11Device*, LocalToneMappingExtent scene) noexcept;
// At the end of Present: creates everything at the presentation's size while the settings
// turn the stage on, and releases it all once they do not; a frame without a full-screen
// tone map shows the status as waiting, or as unavailable while creation stays refused.
void CommitLocalToneMappingAtEndPresent(
    ID3D11Device*, const HdrSettings& active, LocalToneMappingExtent scene, std::uint64_t frame) noexcept;
void SetLocalToneMappingStatus(const StatusMessage& status, std::uint64_t frame) noexcept;
void ResetLocalToneMappingResources() noexcept;
// Loads, fast travel and menus restart the running average.
void ResetLocalToneMappingHistory() noexcept;

} // namespace fo4hdr
