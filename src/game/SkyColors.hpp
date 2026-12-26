// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings of the Sky & Water page and of the fog, applied to what the game works out for its sky.
#pragma once

#include "ChangedValue.hpp"
#include "FO4Isotope/config/SkySettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>

namespace fo4hdr::game {

// Takes the update with which the game hands its sky's colors to the renderer.
[[nodiscard]] bool InitializeSkyColors(bool requested) noexcept;
// Finds the game's setting that narrows the sun's glow in the fog.
[[nodiscard]] bool InitializeSunGlow(bool requested) noexcept;
// Once a frame, from an engine pass. While a menu pauses the game its sky does not update, so what the user changes
// there takes effect here.
void RefreshPausedSky() noexcept;

namespace detail {

using Color = std::array<float, 3>;

// The game's table of the sky's colors has the order of its weather records.
inline constexpr std::size_t kSkyColorCount{19};
// Sun, stars, the sun's glare and the moon. The game adds each to the sky behind it.
inline constexpr std::array<std::size_t, 4> kSkyLights{5, 6, 15, 16};
// Over the water's own color, which is linear.
inline constexpr std::size_t kWaterMultiplier{14};
inline constexpr std::size_t kMaximumCloudLayers{32};
// The game's lengths are in 70ths of a meter.
inline constexpr float kMeter{70.0F};

// The game keeps these colors at gamma 2.2.
[[nodiscard]] inline Color ToLight(const Color& code) noexcept
{
    Color light;
    std::ranges::transform(code, light.begin(), [](float value) { return std::pow((std::max)(value, 0.0F), 2.2F); });
    return light;
}

[[nodiscard]] inline Color ToCode(const Color& light) noexcept
{
    Color code;
    std::ranges::transform(
        light, code.begin(), [](float value) { return std::pow((std::max)(value, 0.0F), 1.0F / 2.2F); });
    return code;
}

[[nodiscard]] inline Color Mixed(const Color& first, const Color& second, double share) noexcept
{
    Color mixed;
    std::ranges::transform(first, second, mixed.begin(),
        [share = static_cast<float>(share)](float a, float b) { return std::lerp(a, b, share); });
    return mixed;
}

[[nodiscard]] inline Color ChangeColor(const Color& own, const ColorMatrix& matrix) noexcept
{
    if (matrix == kSameColors) return own;
    const auto light = ToLight(own);
    Color changed;
    for (std::size_t row = 0; row < changed.size(); ++row)
    {
        const float* const weights = matrix.data() + 3 * row;
        changed[row] = weights[0] * light[0] + weights[1] * light[1] + weights[2] * light[2];
    }
    return ToCode(changed);
}

// The game's fog hides ((distance - start) / (end - start)) ^ power of what lies behind it, up to a limit. Between two
// heights it takes on two other colors and `density` times as much fog. It has one such pair of heights for near fog
// and one for its end, each as a middle and half the way between them.
struct FogShape
{
    float start{};
    float end{};
    float power{};
    float limit{1.0F};
    float middle{};
    float halfRange{};
    float farMiddle{};
    float farHalfRange{};
    float density{1.0F};
    // Toward the sun it takes the color of its light by max(0, dot(view, sun)) ^ this.
    float sunGlowPower{};
    bool operator==(const FogShape&) const = default;
};

// How far the fog has changed between two heights.
[[nodiscard]] inline double HeightShare(double middle, double halfRange, double height) noexcept
{
    // The game takes two zeros for heights that nothing reaches.
    if (middle == 0.0 && halfRange == 0.0) return 0.0;
    return std::clamp((height - middle + halfRange) / (std::max)(2.0 * halfRange, 1.0e-6), 0.0, 1.0);
}

// The share of something that the fog hides, as the game's shaders work it out.
[[nodiscard]] inline double HiddenShare(const FogShape& fog, double distance, double height) noexcept
{
    // A weather without fog.
    if (!(fog.end > fog.start)) return 0.0;
    const double way = (std::max)((distance - fog.start) / (static_cast<double>(fog.end) - fog.start), 0.0);
    const double inside = (std::min)(way, 1.0);
    const double limit = std::lerp(static_cast<double>(fog.limit), 1.0, std::clamp((way - 0.75) * 4.0, 0.0, 1.0));
    const double along = (std::min)(std::pow(inside, static_cast<double>(fog.power)), limit);
    const double up = std::lerp(HeightShare(fog.middle, fog.halfRange, height),
        HeightShare(fog.farMiddle, fog.farHalfRange, height), inside);
    const double fadeIn = (std::min)(inside / 0.015, 1.0);
    return along * std::lerp(1.0, static_cast<double>(fog.density), up) * fadeIn;
}

// Times the game's own fog, by which the end moves, and a twentieth of the way there.
struct FogAmount
{
    double end{1.0};
    double closeBy{1.0};
    bool operator==(const FogAmount&) const = default;
};

// Without a distance or a power there is no curve to change.
[[nodiscard]] inline bool HasCurve(const FogShape& fog) noexcept { return fog.power > 0.0F && fog.end > fog.start; }

// The curve for that much more or less fog in the air: where the game's hides a share h, `amount` times as much hides
// 1 - (1 - h) ^ amount. No curve of the game's form does so everywhere. This one does a twentieth of the way to its
// end, and the end moves by the root of the amount, which keeps the rest closest over the game's weathers.
[[nodiscard]] inline FogShape ChangeFog(const FogShape& own, const FogAmount& amount) noexcept
{
    if (!HasCurve(own) || amount == FogAmount{}) return own;
    constexpr double reference{0.05};
    // No fog at all would leave nothing to take a logarithm of.
    constexpr double least{1.0e-8};
    const double stretch = std::sqrt((std::max)(amount.end, least));
    const double hidden = -std::expm1(
        (std::max)(amount.closeBy, least) * std::log1p(-std::pow(reference, static_cast<double>(own.power))));
    if (!(hidden > 0.0)) return own;
    auto changed = own;
    changed.end = own.start + static_cast<float>((own.end - own.start) / stretch);
    // At a power of 0 the game's shaders have no number for the fog where it starts.
    changed.power = (std::max)(static_cast<float>(std::log(hidden) / std::log(reference * stretch)), 1.0e-4F);
    return changed;
}

// The ground that ground fog lies on: the world's sea level. A world without a sea keeps it far below its land.
[[nodiscard]] inline float GroundLevel(float land, float sea) noexcept
{
    return land - sea > 30.0F * kMeter ? land : sea;
}

// The changed fog with more of it up to a height above the ground, thinning out around that height.
[[nodiscard]] inline FogShape ChangeFog(
    const FogShape& game, const FogChanges& changes, std::optional<float> ground) noexcept
{
    auto own = game;
    own.sunGlowPower /= (std::max)(changes.sunGlow, 1.0e-4F);
    const double amount = changes.amount;
    const auto above = ChangeFog(own, {amount, amount * changes.closeBy});
    const bool added = ground && changes.ground > 0.0F;
    if (!added || !HasCurve(own)) return above;

    // The end stays where the fog above has it, or hills far away would lose theirs. Less than a quarter of the game's
    // fog would put it too far off for the layer, which then ends first.
    const double whole = amount + changes.ground;
    auto layer = ChangeFog(own, {(std::max)(amount, (std::min)(whole, 0.25)), whole * changes.closeBy});
    layer.density = 1.0F;
    layer.middle = *ground + changes.groundHeight;
    layer.halfRange = 0.5F * changes.groundHeight;
    const double low = layer.middle - layer.halfRange;
    const double high = layer.middle + layer.halfRange;
    // What the layer has to lose for the fog over it to be as it would without one.
    const auto excess = [&](double distance) {
        const double hidden = (std::max)(HiddenShare(layer, distance, low), 1.0e-6);
        return std::clamp(1.0 - HiddenShare(above, distance, high) / hidden, 0.0, 1.0);
    };
    // That is less at the end than close by, but the density is one. So the heights for the end lie further apart,
    // and `high` is only a part of the way up between them. The shaders mix what the two pairs take off by how far
    // along something lies, which makes the sum right a tenth of the way and at the end.
    constexpr double tenth{0.1};
    // Past its end the layer takes off no more, while the fog above may still grow over the land that is seen.
    const double atEnd = excess((std::max)(static_cast<double>(layer.end), double{3000.0F * kMeter}));
    const double closeBy =
        excess(std::lerp(static_cast<double>(layer.start), static_cast<double>(layer.end), tenth));
    const double taken = std::clamp((closeBy - tenth * atEnd) / (1.0 - tenth), 1.0e-6, 1.0);
    const double part = std::clamp(atEnd / taken, 1.0e-3, 1.0);
    // The lower of them moves up, as its color then has to do for the hills over the layer, too.
    const double farLow = std::lerp(static_cast<double>(layer.middle), low, part);
    layer.farHalfRange = static_cast<float>(0.5 * (high - farLow) / part);
    layer.farMiddle = static_cast<float>(farLow) + layer.farHalfRange;
    layer.density = static_cast<float>(1.0 - taken);
    return layer;
}

// What the settings change in the game's sky, and what else of it that takes.
struct SkyView
{
    std::span<Color, kSkyColorCount> colors;
    std::span<Color> clouds;
    std::span<float> cloudOpacities;
    FogShape* fog{};
    // The game brightens the sky by this, but not the fog.
    float scale{1.0F};
    // Outdoors only.
    std::optional<float> ground;
    float eyeHeight{};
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
    // Whether to leave the sky alone: nothing changes it, and it has its own colors back.
    [[nodiscard]] bool Idle(const SkyChanges& changes) const noexcept { return !changed_ && changes == SkyChanges{}; }

    void Change(const SkyView& sky, const SkyChanges& changes) noexcept
    {
        if (Idle(changes)) return;
        // During that fade the fog does not get its own numbers back, and the game never sets the glow's again.
        changed_ = changes != SkyChanges{} || (changed_ && sky.fogFades);
        const auto own = ChangeFogShape(sky, changes.fog);
        ChangeFogColors(sky, changes.fog, own);
        if (sky.visible) ChangeColors(sky, changes);
    }

private:
    // Each apart, since the game may set some of them and leave the others.
    static constexpr std::array kChangedFog{&FogShape::end, &FogShape::power, &FogShape::middle, &FogShape::halfRange,
        &FogShape::farMiddle, &FogShape::farHalfRange, &FogShape::density, &FogShape::sunGlowPower};

    // Two of the fog's colors, and the heights at which it has them.
    struct FogColors
    {
        std::size_t low;
        std::size_t high;
        float FogShape::* middle;
        float FogShape::* halfRange;
    };
    static constexpr FogColors kNearColors{1, 17, &FogShape::middle, &FogShape::halfRange};
    static constexpr FogColors kFarColors{12, 18, &FogShape::farMiddle, &FogShape::farHalfRange};

    // A part of the dome, how far its lines of sight go through the fog and how much they rise on the way.
    struct DomePart
    {
        std::size_t color;
        float distance;
        float rise;
    };
    static constexpr DomePart kHorizon{8, 3000.0F * kMeter, 0.0F};
    static constexpr DomePart kLowerSky{7, 1000.0F * kMeter, 140.0F * kMeter};
    static constexpr DomePart kUpperSky{0, 200.0F * kMeter, 200.0F * kMeter};

    // Returns the game's own.
    FogShape ChangeFogShape(const SkyView& sky, const FogChanges& changes) noexcept
    {
        auto own = *sky.fog;
        if (sky.fogFades) return own;
        for (std::size_t number = 0; number < kChangedFog.size(); ++number)
            own.*kChangedFog[number] = fog_[number].Own(own.*kChangedFog[number]);
        const auto changed = ChangeFog(own, changes, sky.ground);
        for (std::size_t number = 0; number < kChangedFog.size(); ++number)
            sky.fog->*kChangedFog[number] = fog_[number].Store(changed.*kChangedFog[number]);
        return own;
    }

    void ChangeFogColors(const SkyView& sky, const FogChanges& changes, const FogShape& own) noexcept
    {
        const auto& matrix = sky.lightsScene ? changes.outdoors : changes.rooms;
        for (const auto& pair : {kNearColors, kFarColors})
        {
            const auto [low, high] = ColorsAtHeights(
                {colors_[pair.low].Own(sky.colors[pair.low]), colors_[pair.high].Own(sky.colors[pair.high])},
                {own.*pair.middle, own.*pair.halfRange}, {sky.fog->*pair.middle, sky.fog->*pair.halfRange});
            sky.colors[pair.low] = colors_[pair.low].Store(ChangeColor(low, matrix));
            sky.colors[pair.high] = colors_[pair.high].Store(ChangeColor(high, matrix));
        }
    }

    struct Heights
    {
        double middle;
        double halfRange;
        bool operator==(const Heights&) const = default;
    };
    // Fog that changes between other heights keeps the colors that the game gives it there.
    [[nodiscard]] static std::array<Color, 2> ColorsAtHeights(
        const std::array<Color, 2>& own, const Heights& ownHeights, const Heights& heights) noexcept
    {
        if (heights == ownHeights) return own;
        const auto at = [&](double height) {
            return ToCode(Mixed(ToLight(own[0]), ToLight(own[1]),
                HeightShare(ownHeights.middle, ownHeights.halfRange, height)));
        };
        return {at(heights.middle - heights.halfRange), at(heights.middle + heights.halfRange)};
    }

    void ChangeColors(const SkyView& sky, const SkyChanges& changes) noexcept
    {
        const double covered = sky.lightsScene ? changes.fog.onSky : 0.0;
        const auto fog = LightOfSkyFog(sky);
        const auto change = [&](const DomePart& part, const ColorMatrix& matrix) {
            auto& color = sky.colors[part.color];
            color = colors_[part.color].Next(color, [&](const Color& own) {
                const auto changed = ChangeColor(own, matrix);
                if (covered == 0.0) return changed;
                return ToCode(Mixed(ToLight(changed), fog, covered * HiddenPart(sky, part)));
            });
        };
        change(kUpperSky, changes.sky);
        change(kLowerSky, changes.sky);
        change(kHorizon, sky.lightsScene ? changes.horizon : changes.sky);

        const auto shown = static_cast<float>(1.0 - covered * HiddenPart(sky, kLowerSky));
        for (const auto place : kSkyLights)
            sky.colors[place] = colors_[place].Next(sky.colors[place],
                [shown](const Color& own) { return shown == 1.0F ? own : ToCode(Mixed({}, ToLight(own), shown)); });
        ChangeClouds(sky, changes.sky, shown);
        auto& water = sky.colors[kWaterMultiplier];
        water = colors_[kWaterMultiplier].Next(water, [&](Color own) {
            std::ranges::transform(own, changes.water, own.begin(), std::multiplies{});
            return own;
        });
    }

    void ChangeClouds(const SkyView& sky, const ColorMatrix& matrix, float shown) noexcept
    {
        const auto layers = (std::min)(sky.clouds.size(), clouds_.size());
        for (std::size_t layer = 0; layer < layers; ++layer)
        {
            auto& color = sky.clouds[layer];
            color = clouds_[layer].Next(color, [&](const Color& own) { return ChangeColor(own, matrix); });
            auto& opacity = sky.cloudOpacities[layer];
            opacity = cloudOpacities_[layer].Next(opacity, [shown](float own) { return own * shown; });
        }
    }

    [[nodiscard]] static double HiddenPart(const SkyView& sky, const DomePart& part) noexcept
    {
        return HiddenShare(*sky.fog, part.distance, sky.eyeHeight + part.rise);
    }

    // What covers all of the dome: the color in which the fog, changed by now, ends over low land. High up the game's
    // fog is darker, and in that color the sky would stand out from the land before it.
    [[nodiscard]] static Color LightOfSkyFog(const SkyView& sky) noexcept
    {
        const double height = sky.ground ? *sky.ground + 20.0F * kMeter : sky.eyeHeight;
        auto fog = Mixed(ToLight(sky.colors[kFarColors.low]), ToLight(sky.colors[kFarColors.high]),
            HeightShare(sky.fog->farMiddle, sky.fog->farHalfRange, height));
        // At a scale of 0 the game draws the sky without one.
        for (auto& light : fog) light /= sky.scale > 0.0F ? sky.scale : 1.0F;
        return fog;
    }

    std::array<ChangedValue<Color>, kSkyColorCount> colors_;
    std::array<ChangedValue<Color>, kMaximumCloudLayers> clouds_;
    std::array<ChangedValue<float>, kMaximumCloudLayers> cloudOpacities_;
    std::array<ChangedValue<float>, kChangedFog.size()> fog_;
    bool changed_{};
};

}  // namespace detail
}  // namespace fo4hdr::game
