// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "ComputeImage.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace fo4hdr {

using LocalToneMappingExtent = ImageExtent;
using LocalToneMappingImage = ComputeImage;

// LocalToneMappingPass.hlsli's per-frame constants.
struct LocalToneMappingConstants
{
    float sceneExposure{1.0F};
    // The most the highlight and shadow exposures may reach, in stops.
    float highlightExposureEv{};
    float shadowExposureEv{};
    // Middle Gray as a factor on the stage's mid grey, which the passes take from the game's
    // exposure: 2 to the power of its stops.
    float middleGrayScale{1.0F};
    // How far this frame's measured reach moves the one the next frame uses; 1 replaces it.
    float reachBlend{1.0F};
    // The share of each pull-down that applies; LocalToneMappingHighlightWeight sets it.
    float highlightWeight{1.0F};
    // How far under and over mid grey, in stops, a region opens each exposure.
    float shadowThresholdEv{};
    float highlightThresholdEv{};
    // Regional Contrast's LocalToneMappingBlendDepth share and boost.
    float regionalShare{1.0F};
    float contrastBoost{};
    // The pixels the tone map draws, from the scene's top-left corner.
    std::array<std::uint32_t, 2> region{};
    // Halation's: what its film's red and green layers see of a scene color, the side of a guide
    // block in pixels, and its blur.
    std::array<float, 3> halationRedLayer{};
    std::uint32_t halationBlock{1};
    std::array<float, 3> halationGreenLayer{};
    // Pip-Boy Brightness as a factor, for the light its screen gives.
    float pipBoyBrightness{1.0F};
    std::array<HalationReading, kHalationReadings> halationReadings{};
    // The grid point at the far corner of the last guide block the tone map draws.
    std::array<std::uint32_t, 2> halationLastPoint{};
    // Dark Places and Bright Places, as the tone map has them.
    std::array<float, 2> autoExposurePlaces{};
};
static_assert(sizeof(LocalToneMappingConstants) == 144);

// The share of each pull-down the stage applies: all of it in SDR and on HDR
// displays up to a stop over the 203-nit reference white, where the tone mapper's shoulder
// still flattens highlights, and none from 1000 nits, scaled in stops between, as gain maps
// scale their gain with headroom. A lift always applies whole.
[[nodiscard]] float LocalToneMappingHighlightWeight(bool sdrMode, double displayPeakNits) noexcept;

// Halation's images and shaders. They exist while Halation is on, by day or at night, and
// share Local Tone Mapping's size, guide pass and constants.
struct HalationResources
{
    // What each guide block gives the grid points at its corners, in two film layers: the ends of
    // its upper edge, then of its lower.
    LocalToneMappingImage upper;
    LocalToneMappingImage lower;
    // The exposed luminance most of each block's light has, which sets its local gain, and the
    // share of the light that takes it.
    LocalToneMappingImage source;
    // One point more than the scene has blocks, each way: the light the tone map reads at t11, and
    // the same blurred along the rows alone.
    LocalToneMappingImage light;
    LocalToneMappingImage rows;
    // The guide pass that also fills upper, lower and source.
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> guide;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> gather;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> blurRows;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> blurColumns;
    // The settings the last commit saw, so that a failed creation is not tried every frame.
    bool wanted{};
};

// The average of every 4 by 4 pixels that the game makes of its scene for the bloom, as a frame's draws show it.
struct SceneAverage
{
    Microsoft::WRL::ComPtr<ID3D11Resource> scene;
    Microsoft::WRL::ComPtr<ID3D11Resource> image;
    // From the draw of the bloom that reads the image.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    std::uint64_t frame{};
    std::uint64_t generation{};
};

// Local Tone Mapping's images and shaders. They exist while the committed settings turn
// the stage on, or Halation by day or at night, at the presentation's size and the region its tone
// map draws. Present creates and releases them, and a tone map of another region makes the images again
// for its own draw.
// shortcut: Halation alone keeps the fusion's images too, about 10 MB at 1440p; split them if
// Halation without Local Tone Mapping becomes common.
struct LocalToneMappingResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // The scene's size, over which the coefficients keep one texel per guide block.
    LocalToneMappingExtent scene{};
    // The pixels the tone map draws from the scene's top-left corner: the whole scene, or
    // the render size under dynamic resolution. The guide and its pyramid derive from it.
    LocalToneMappingExtent region{};
    // The region the tone map last drew, which Present keeps the images at; until a draw
    // asks, the whole scene.
    LocalToneMappingExtent requested{};
    // The side of a guide block in pixels, from LocalToneMappingBlock or LocalToneMappingAveragedBlock.
    std::uint32_t block{};
    // The mean luminance of the exposed scene per guide block.
    LocalToneMappingImage base;
    // Per pyramid level, from the base down: its size, the three exposures, their weights
    // and the fused display value.
    std::vector<LocalToneMappingExtent> sizes;
    std::vector<LocalToneMappingImage> exposures;
    std::vector<LocalToneMappingImage> weights;
    std::vector<LocalToneMappingImage> fused;
    // This frame's log2 gain.
    LocalToneMappingImage logGain;
    // The (a, b) the tone map reads at t10.
    LocalToneMappingImage coefficients;
    // This frame's region histogram, then the same weighted as the game's exposure meter
    // weighs the frame, and each tile's brightest region, and the reach the next frame's
    // exposures use: the highlight exposure's per tile, then kLocalToneMappingFrameRows rows
    // whose first texels hold the shadow exposure's and what it follows (scene-adaptive brackets).
    LocalToneMappingImage statistics;
    LocalToneMappingImage tiles;
    LocalToneMappingImage brackets;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    // Every program made so far, by its bytecode. They outlast the images, because the driver compiles each one, and a
    // menu that pauses an upscaler would hold up the frame.
    std::vector<std::pair<const std::byte*, Microsoft::WRL::ComPtr<ID3D11ComputeShader>>> programs;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> prepare;
    // The guide pass from the game's average, for blocks of 4 and 8 pixels. Null for any other.
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> prepareAverage;
    SceneAverage average;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> downsample;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> blend;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> laplacian;
    // The Laplacian pass at a level the reconstruction takes only a share of.
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> laplacianShare;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> gain;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> fit;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> measure;
    // Whether the brackets hold a measured reach; until then they are set to the most the
    // settings allow, so the first frame fuses as it would without them.
    bool measured{};
    // Whether the next measurement moves the reach by the time since the last one, at this
    // performance counter, rather than replacing it.
    bool reachFollows{};
    std::int64_t measuredCounter{};
    // The frame and resource generation the stage last ran in: it runs once per frame.
    std::uint64_t ranFrame{};
    std::uint64_t ranGeneration{};
    // The frame the status line was last set in; Present shows waiting after one without.
    std::uint64_t statusFrame{};
    // A failed creation waits for a reset, another size or another guide block; without images no
    // draw asks for another region.
    LocalToneMappingExtent failed{};
    LocalToneMappingExtent failedRegion{};
    std::uint32_t failedBlock{};
    HalationResources halation;
};

extern LocalToneMappingResources g_localToneMapping;
// The stage's state: waiting or active, both info the menu leaves out, or why a full-size
// draw went without the stage, which the menu shows under the switch.
extern StatusMessage g_localToneMappingStatus;
inline constexpr StatusMessage kLocalToneMappingWaitingStatus{"Waiting for a scene draw."};
inline constexpr StatusMessage kLocalToneMappingFailedStatus{
    "Local Tone Mapping's images could not be created, so it cannot run.", StatusSeverity::error};

// The pixel slots of the stages before the tone mapper in the eight tone-map programs, bound
// together: the measured scene light and the game's depth (SceneLightResources.hpp), the
// coefficients, Halation's light, then the game's albedo, diffuse light, highlights and emitted light.
// One sampler reads the coefficients and Halation's light.
inline constexpr unsigned kSceneLightSlot = 8;
inline constexpr unsigned kLocalToneMappingSlot = 10;
inline constexpr unsigned kHalationSlot = 11;
inline constexpr unsigned kToneMapStageSlots = 8;
// Beside them the light and the highlights of the game's lamp pass, null in a frame without it.
inline constexpr unsigned kTiledLightSlot = 18;
inline constexpr unsigned kTiledLightSlots = 2;
inline constexpr unsigned kLocalToneMappingSamplerSlot = 4;
static_assert(kLocalToneMappingSlot == kSceneLightSlot + 2U && kHalationSlot == kLocalToneMappingSlot + 1U);

// Pyramid levels below the base, at most: Regional Contrast blends the exposures one to three
// levels under it. One level, an eighth of a 1440-row frame's size, is where RTX Remix blends
// (its mip 3); past three, halos widen fast while lamps gain little.
inline constexpr std::uint32_t kLocalToneMappingMaximumLevels = 3;

// Where Regional Contrast blends the exposures: `levels` below the base, the share the
// coarsest level's reconstruction takes at the level above it, whose own blend has the rest,
// so the depth moves smoothly from one to three levels, and the exponent on RTX Remix's local
// contrast boost, which grows alongside. 0% is one whole level without the boost.
struct LocalToneMappingBlendDepth
{
    std::uint32_t levels{1};
    float share{1.0F};
    float boost{};
};

[[nodiscard]] constexpr LocalToneMappingBlendDepth LocalToneMappingDepth(double regionalContrastPercent) noexcept
{
    const double contrast = std::clamp(regionalContrastPercent / 100.0, 0.0, 1.0);
    const std::uint32_t levels = contrast == 0.0 ? 1U : contrast <= 0.5 ? 2U : 3U;
    // The depth is 1 + 2 * contrast levels; the coarsest level's share is its fraction.
    return {levels, static_cast<float>(2.0 + 2.0 * contrast - levels), static_cast<float>(contrast)};
}

// The rows a base of the scene's pixels aims for, and the largest guide block the build compiles.
inline constexpr std::uint32_t kLocalToneMappingBaseRows = 360;
inline constexpr std::uint32_t kLocalToneMappingMaximumBlock = 8;

// The side of a guide block in pixels for a scene of this height: the whole number that
// brings the base nearest 360 rows, so the stage covers about the same share of the picture
// at every render size.
[[nodiscard]] constexpr std::uint32_t LocalToneMappingBlock(std::uint32_t sceneHeight) noexcept
{
    return std::clamp((sceneHeight + kLocalToneMappingBaseRows / 2U) / kLocalToneMappingBaseRows, 1U,
        kLocalToneMappingMaximumBlock);
}

// The side of the pixel blocks that the game averages.
inline constexpr std::uint32_t kSceneAverageBlock = 4;

// The same side where the game's average can stand in for the scene's pixels. Blocks of one or two of its
// texels cost next to nothing, so they are taken while they leave the base 240 rows and not many over 360.
[[nodiscard]] constexpr std::uint32_t LocalToneMappingAveragedBlock(std::uint32_t sceneHeight) noexcept
{
    constexpr std::uint32_t kFewestRows = 240;
    const auto nearest = LocalToneMappingBlock(sceneHeight);
    if (sceneHeight >= 2U * kSceneAverageBlock * kFewestRows) return 2U * kSceneAverageBlock;
    const bool oneTexel = nearest < kSceneAverageBlock && sceneHeight >= kSceneAverageBlock * kFewestRows;
    return oneTexel ? kSceneAverageBlock : nearest;
}

// The region histogram's bins, the side of a tile in base texels, and the brackets' rows under
// those of the tiles. Mirror LocalToneMappingStatistics.hlsli.
inline constexpr std::uint32_t kLocalToneMappingBins = 256;
inline constexpr std::uint32_t kLocalToneMappingTileTexels = 16;
inline constexpr std::uint32_t kLocalToneMappingFrameRows = 4;

[[nodiscard]] bool LocalToneMappingResourcesMatch(ID3D11Device*, LocalToneMappingExtent scene) noexcept;
// At the end of Present: creates everything at the presentation's size and the region a
// tone map requested inside it, or the whole presentation, while the settings turn the stage
// or Halation on, and releases it all once they do not; a frame without an eligible tone map
// shows the status as waiting, or as unavailable while creation stays refused and no images
// from before serve.
void CommitLocalToneMappingAtEndPresent(
    ID3D11Device*, const HdrSettings& active, LocalToneMappingExtent scene, std::uint64_t frame) noexcept;
// Before a tone map that draws another region than the images have: makes them again for it, Halation's
// too. False where they were refused, now or before.
[[nodiscard]] bool ResizeLocalToneMapping(const HdrSettings& active, LocalToneMappingExtent region) noexcept;
void SetLocalToneMappingStatus(const StatusMessage& status, std::uint64_t frame) noexcept;
void ResetLocalToneMappingResources() noexcept;
// Loads, fast travel and the main menu restart the reach's average: the next measurement replaces it.
void RestartLocalToneMappingReach() noexcept;

} // namespace fo4hdr
