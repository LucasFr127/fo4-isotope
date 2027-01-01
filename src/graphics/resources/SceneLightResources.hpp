// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr {

// The textures the game's deferred composites make the lit surfaces from.
enum class SceneSurface : std::uint8_t
{
    albedo,
    // The diffuse light divided by 3, then the highlights.
    diffuse,
    specular,
    // What surfaces give off themselves. The game never clears it.
    emissive,
    depth,
    // The light and the highlights of plain lamps where the game lights them together in a compute pass, as
    // it does with 40 or more in view. The composites add them to the other two.
    tiledDiffuse,
    tiledSpecular,
    // Its alpha is the material tag.
    material
};
inline constexpr std::size_t kSceneSurfaceCount{static_cast<std::size_t>(SceneSurface::material) + 1};
// Those that every frame with composites has.
inline constexpr std::size_t kSteadySurfaceCount{static_cast<std::size_t>(SceneSurface::depth) + 1};

// This frame's surfaces, borrowed from the draws that read them until Present. In captured frames nothing
// writes to the steady ones between those draws and the tone map; no captured frame has the tiled ones.
struct SceneSurfaces
{
    std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, kSceneSurfaceCount> views;
    // The size of the area the composites drew, from the textures' top-left corner.
    std::array<float, 2> region{};
    // Whether the game blended its fog over the scene in a draw of its own, as it does with water in view.
    // Otherwise its last composite mixes the fog in.
    bool fogApart{};
    // Whether that fog drew with the limit on what bright surfaces resist it by.
    bool fogLimited{};
    // The pairs of textures that compute passes wrote in this frame, by identity only: the game's lamp pass, and other
    // mods' passes before or after it. An earlier frame's can stay bound where the composites would read them.
    std::array<std::array<const ID3D11Resource*, 2>, 8> writtenPairs{};
    std::size_t writtenPairCount{};
    std::uint64_t frame{};
    std::uint64_t generation{};

    [[nodiscard]] ID3D11ShaderResourceView* View(SceneSurface surface) const noexcept
    {
        return views[static_cast<std::size_t>(surface)].Get();
    }
    [[nodiscard]] std::span<const std::array<const ID3D11Resource*, 2>> WrittenPairs() const noexcept
    {
        return std::span{writtenPairs}.first(writtenPairCount);
    }
    // What the tone map hears of the fog: 1, or 2 where it had a draw of its own, and below zero with the limit.
    [[nodiscard]] float Fog() const noexcept
    {
        const float drawn = fogApart ? 2.0F : 1.0F;
        return fogLimited ? -drawn : drawn;
    }
    [[nodiscard]] bool Complete() const noexcept
    {
        return std::ranges::all_of(
            std::span{views}.first<kSteadySurfaceCount>(), [](const auto& view) { return view != nullptr; });
    }
};

// SceneLightMeasure.cs.hlsl's constants.
struct SceneLightConstants
{
    std::array<std::uint32_t, 2> region{};
    std::array<float, 2> scale{1.0F, 1.0F};
    // How far this frame moves the measured level, then the color; 1 replaces it.
    float blend{1.0F};
    float colorBlend{1.0F};
    // Auto White Balance as a fraction.
    float whiteBalance{};
    // SceneSurfaces::Fog.
    float fog{1.0F};
    // As scale, for the depth.
    std::array<float, 2> depthScale{1.0F, 1.0F};
    // 1 with the lamp pass's textures, else 0.
    float lampPass{};
    // 1 where the material tags have a texel for each pixel of the tone map, else 0.
    float tagsFill{};
};
static_assert(sizeof(SceneLightConstants) == 48);

// The float4s SceneLightMeasure.cs.hlsl keeps: the level, then Auto White Balance's gains and the light's
// color, which end in the width and height of a pixel as shares of the picture, and the depth's scale with
// lampPass.
inline constexpr UINT kSceneLightValues{4};

// What the tone maps need for the settings that read the surfaces. It exists while one of them is on, by day or
// at night.
struct SceneLightResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> measure;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11Buffer> light;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
    // Whether the next measurement follows the last one, taken at this performance counter, rather
    // than replacing it.
    bool follows{};
    std::int64_t measuredCounter{};
    // The frame and resource generation it last measured in: once a frame.
    std::uint64_t ranFrame{};
    std::uint64_t ranGeneration{};
    // The device that refused it, which is not asked again.
    ID3D11Device* refusedBy{};
    SceneSurfaces surfaces;
};

extern SceneLightResources g_sceneLight;
// Why the last gameplay tone map went without the surfaces the settings need; no text when it had them.
extern StatusMessage g_sceneLightStatus;
inline constexpr StatusMessage kSceneLightMissingStatus{
    "Isotope did not find the game's light in this picture, so Lamp Brightness, Light Contrast, Highlight Strength "
    "and Neon Surface Light have no effect.",
    StatusSeverity::warning};

// At the end of Present: gives the game its surfaces back, and creates or releases the rest as the
// settings need it.
void CommitSceneLightAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetSceneLightResources() noexcept;
// Loads, fast travel and the main menu: the next measurement replaces the last one.
void RestartSceneLight() noexcept;

} // namespace fo4hdr
