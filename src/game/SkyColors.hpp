// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Sky & Water settings, applied to the colors the game works out for its sky.
#pragma once

#include "ChangedValue.hpp"
#include "FO4Isotope/config/SkySettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <span>

namespace fo4hdr::game {

// Takes the update with which the game hands its sky's colors to the renderer.
[[nodiscard]] bool InitializeSkyColors(bool requested) noexcept;
// Once a frame, from an engine pass. While a menu pauses the game its sky does not update, so what the user changes
// there takes effect here.
void RefreshPausedSky() noexcept;

namespace detail {

using Color = std::array<float, 3>;

// The game's table of the sky's colors has the order of its weather records.
inline constexpr std::size_t kSkyColorCount{19};
// The dome's upper and lower part and the horizon.
inline constexpr std::array<std::size_t, 3> kDomeColors{0, 7, 8};
// The fog near and far, close to the ground and high up. Over far land it must keep the sky's color, or the land
// would end in an edge.
inline constexpr std::array<std::size_t, 4> kFogColors{1, 12, 17, 18};
// Over the water's own color, which is linear.
inline constexpr std::size_t kWaterMultiplier{14};
inline constexpr std::size_t kMaximumCloudLayers{32};

// The game keeps these colors at gamma 2.2.
[[nodiscard]] inline Color ChangeColor(const Color& own, const std::array<float, 9>& matrix) noexcept
{
    if (matrix == SkyChanges{}.sky) return own;
    Color linear;
    std::ranges::transform(own, linear.begin(), [](float code) { return std::pow((std::max)(code, 0.0F), 2.2F); });
    Color changed;
    for (std::size_t row = 0; row < changed.size(); ++row)
    {
        const float* const weights = matrix.data() + 3 * row;
        const float light = weights[0] * linear[0] + weights[1] * linear[1] + weights[2] * linear[2];
        changed[row] = std::pow((std::max)(light, 0.0F), 1.0F / 2.2F);
    }
    return changed;
}

// The game's fog hides ((distance - start) / (end - start)) ^ power of what lies behind it, within limits.
struct FogCurve
{
    float end{};
    float power{};
    bool operator==(const FogCurve&) const = default;
};

// The curve for `amount` times as much fog in the air: where the game's hides a share h, that much hides
// 1 - (1 - h) ^ amount. No curve of the game's form does so everywhere. This one does a twentieth of the way to its
// end, and the end moves by the root of the amount, which keeps the rest closest over the game's weathers.
[[nodiscard]] inline FogCurve ChangeFog(const FogCurve& own, float start, float amount) noexcept
{
    // Without a distance or a power there is no curve to change.
    const bool foggy = own.power > 0.0F && own.end > start;
    if (amount == 1.0F || !foggy) return own;
    constexpr double reference{0.05};
    // No fog at all would leave nothing to take a logarithm of.
    const double present = (std::max)(static_cast<double>(amount), 1.0e-8);
    const double stretch = std::sqrt(present);
    const double hidden = -std::expm1(present * std::log1p(-std::pow(reference, own.power)));
    if (!(hidden > 0.0)) return own;
    return {start + static_cast<float>((own.end - start) / stretch),
        static_cast<float>(std::log(hidden) / std::log(reference * stretch))};
}

// What the settings change in the game's sky.
struct SkyView
{
    std::span<Color, kSkyColorCount> colors;
    std::span<Color> clouds;
    float fogNear{};
    float* fogFar{};
    float* fogPower{};
    // The fog has the sky's color only where the sky lights the scene. Rooms, and interiors that show the sky
    // through a window, have a color of their own for it.
    bool visible{};
    bool lightsScene{};
    // Whether the game fades to the fog from what it saved before it moved the player. It reads the fog back from
    // the sky for that, so a change would add up with every update.
    bool fogFades{};
};

class SkyColors
{
public:
    void Change(const SkyView& sky, const SkyChanges& changes) noexcept
    {
        // Leaves a sky alone that nothing changes, once it has its own colors back.
        const bool changing = changes != SkyChanges{};
        if (!changing && !changed_) return;
        changed_ = changing;
        if (!sky.fogFades) ChangeAmount(sky, changes.fog);
        if (sky.visible) ChangeColors(sky, changes);
    }

private:
    void ChangeAmount(const SkyView& sky, float amount) noexcept
    {
        // Apart, since the game may set one of the two and leave the other.
        const FogCurve own{fogFar_.Own(*sky.fogFar), fogPower_.Own(*sky.fogPower)};
        const auto fog = ChangeFog(own, sky.fogNear, amount);
        *sky.fogFar = fogFar_.Store(fog.end);
        *sky.fogPower = fogPower_.Store(fog.power);
    }

    void ChangeColors(const SkyView& sky, const SkyChanges& changes) noexcept
    {
        const auto recolor = [&](ChangedValue<Color>& known, Color& color) {
            color = known.Next(color, [&](const Color& own) { return ChangeColor(own, changes.sky); });
        };
        for (const auto place : kDomeColors) recolor(colors_[place], sky.colors[place]);
        if (sky.lightsScene)
            for (const auto place : kFogColors) recolor(colors_[place], sky.colors[place]);
        const auto layers = (std::min)(sky.clouds.size(), clouds_.size());
        for (std::size_t layer = 0; layer < layers; ++layer) recolor(clouds_[layer], sky.clouds[layer]);
        auto& water = sky.colors[kWaterMultiplier];
        water = colors_[kWaterMultiplier].Next(water, [&](Color own) {
            std::ranges::transform(own, changes.water, own.begin(), std::multiplies{});
            return own;
        });
    }

    std::array<ChangedValue<Color>, kSkyColorCount> colors_;
    std::array<ChangedValue<Color>, kMaximumCloudLayers> clouds_;
    ChangedValue<float> fogFar_;
    ChangedValue<float> fogPower_;
    bool changed_{};
};

}  // namespace detail
}  // namespace fo4hdr::game
