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
inline constexpr std::size_t kSun{5}, kStars{6}, kSunGlare{15}, kMoon{16};
// The game adds each to the sky behind it.
inline constexpr std::array kSkyLights{kSun, kStars, kSunGlare, kMoon};
// Over the water's own color, which is linear.
inline constexpr std::size_t kWaterMultiplier{14};
inline constexpr std::size_t kMaximumCloudLayers{32};
// The game's lengths are in 70ths of a meter.
inline constexpr float kMeter{70.0F};
// Land beyond this is seldom seen.
inline constexpr float kFarLand{3000.0F * kMeter};
// The part of the way to the fog's end that the settings count as close by.
inline constexpr double kCloseBy{0.05};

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

[[nodiscard]] inline double Brightness(const Color& code) noexcept
{
    const auto light = ToLight(code);
    return 0.2126 * light[0] + 0.7152 * light[1] + 0.0722 * light[2];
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
    // No fog at all would leave nothing to take a logarithm of.
    constexpr double least{1.0e-8};
    const double stretch = std::sqrt((std::max)(amount.end, least));
    const double hidden = -std::expm1(
        (std::max)(amount.closeBy, least) * std::log1p(-std::pow(kCloseBy, static_cast<double>(own.power))));
    if (!(hidden > 0.0)) return own;
    auto changed = own;
    changed.end = own.start + static_cast<float>((own.end - own.start) / stretch);
    // At a power of 0 the game's shaders have no number for the fog where it starts.
    changed.power = (std::max)(static_cast<float>(std::log(hidden) / std::log(kCloseBy * stretch)), 1.0e-4F);
    return changed;
}

// The ground that ground fog lies on: the world's sea level. A world without a sea keeps it far below its land.
[[nodiscard]] inline float GroundLevel(float land, float sea) noexcept
{
    return land - sea > 30.0F * kMeter ? land : sea;
}

// Ground fog as thick as it is on low ground, and the heights over which it is to thin out.
[[nodiscard]] inline FogShape LowGroundFog(
    const FogShape& own, const FogShape& above, const FogChanges& changes, float ground) noexcept
{
    const double amount = changes.amount;
    const double whole = amount + changes.ground;
    // The end stays where the fog above has it, or hills far away would lose theirs. Thin fog has it too far off for
    // the layer, which then ends where a quarter of the game's fog does, unless far land still disappears in the fog
    // above.
    const double thinnest = std::lerp(0.25, amount, HiddenShare(above, kFarLand, ground));
    auto layer = ChangeFog(own, {(std::max)(amount, (std::min)(whole, thinnest)), whole * changes.closeBy});
    layer.density = 1.0F;
    layer.middle = ground + changes.groundHeight;
    layer.halfRange = 0.5F * changes.groundHeight;
    return layer;
}

// The brightness of the game's fog at its end, below the heights that it has there and above them.
struct FarLight
{
    double low{1.0};
    double high{1.0};
};

// Ground fog that thins out over its heights into the fog `above`.
[[nodiscard]] inline FogShape ThinOut(
    FogShape layer, const FogShape& own, const FogShape& above, const FarLight& light) noexcept
{
    const double low = layer.middle - layer.halfRange;
    const double high = layer.middle + layer.halfRange;
    // What the layer has to lose at a height for the fog there to be as it would without one.
    const auto excess = [&](double distance, double height) {
        const double hidden = (std::max)(HiddenShare(layer, distance, low), 1.0e-6);
        return std::clamp(1.0 - HiddenShare(above, distance, height) / hidden, 0.0, 1.0);
    };
    // That is less at the end than close by, but the density is one. So the heights for the end lie further apart,
    // and land over the layer is only a part of the way up between them. The shaders mix what the two pairs take off
    // by how far along something lies, which makes the sum right close by and at the end.
    const double ownTop = static_cast<double>(own.farMiddle) + own.farHalfRange;
    const double land = (std::max)(high + 100.0F * kMeter, ownTop);
    // Past its end the layer takes off no more, while the fog above may still grow over the land that is seen.
    const double atEnd = excess((std::max)(layer.end, kFarLand), land);
    const double closeBy = excess(std::lerp(double{layer.start}, double{layer.end}, kCloseBy), high);
    const double exact = std::clamp((closeBy - kCloseBy * atEnd) / (1.0 - kCloseBy), 0.01, 1.0);
    // But the fog changes its color between the same heights. Where the game's gets darker on the way up, mountains
    // in the pale color of low land would vanish in the sky. The more it does, the more the heights for the end keep
    // to the game's, and the less the layer loses at all, as mountains then lose it, too. That leaves fog on hills
    // close by, which fill far more of a view, so the color has a third of the weight.
    const auto lightAt = [&](double height) {
        return std::lerp(light.low, light.high, HeightShare(own.farMiddle, own.farHalfRange, height));
    };
    const double below = lightAt(layer.middle);
    const double darker = std::clamp((below - lightAt(land)) / (std::max)(below, 1.0e-6), 0.0, 1.0);
    const double colored = darker * darker / (darker * darker + 3.0 * exact * exact);
    const double least = std::clamp(atEnd / exact, 0.0, 1.0);
    const double more = (1.0 - least) * colored;
    const double taken = exact / (1.0 + 4.0 * more * more);
    const double part = std::clamp((std::max)(atEnd / taken, least + more), 1.0e-3, 1.0);
    // If land that far away has to lose as much as close by, they are the layer's own. Otherwise the lower is in its
    // middle, as its color has to do for the hills over the layer, too.
    const double alike = least * (1.0 - colored);
    const double farLow = std::lerp(static_cast<double>(layer.middle), low, alike);
    const double farHigh = std::lerp(land, high, alike);
    layer.farHalfRange = static_cast<float>(0.5 * (farHigh - farLow) / part);
    layer.farMiddle = static_cast<float>(farLow) + layer.farHalfRange;
    layer.density = static_cast<float>(1.0 - taken);
    return layer;
}

// The layer's curve, with the heights and the density a share of the way from the game's own to the layer's.
[[nodiscard]] inline FogShape TowardLayer(const FogShape& own, const FogShape& layer, double share) noexcept
{
    if (share == 1.0) return layer;
    auto fog = layer;
    // The density comes in later, or land between the game's heights and the layer's would lose fog on the way.
    fog.density = std::lerp(own.density, layer.density, static_cast<float>(share * share));
    // Heights would not go evenly: some of the layer's lie so far apart that the first bit of the way to them would
    // be all of it. How much the fog changes with each step up, and how much it has changed at a height of 0, do.
    const auto mix = [&](float FogShape::* middle, float FogShape::* halfRange) {
        // Heights that nothing reaches have neither.
        const auto rise = [&](const FogShape& of) { return of.*halfRange > 0.0F ? 0.5 / of.*halfRange : 0.0; };
        const auto atZero = [&](const FogShape& of) {
            return of.*halfRange > 0.0F ? 0.5 - of.*middle * rise(of) : 0.0;
        };
        const double mixedRise = std::lerp(rise(own), rise(layer), share);
        fog.*halfRange = static_cast<float>(0.5 / mixedRise);
        fog.*middle = static_cast<float>((0.5 - std::lerp(atZero(own), atZero(layer), share)) / mixedRise);
    };
    mix(&FogShape::middle, &FogShape::halfRange);
    mix(&FogShape::farMiddle, &FogShape::farHalfRange);
    return fog;
}

struct ChangedFog
{
    // As the game has it, and as the settings do.
    FogShape own;
    FogShape shape;
    // Ground fog by itself, and how far its heights have replaced the game's.
    FogShape layer;
    double layerShare{};
};

// The fog with the settings' changes, over a ground if any may lie on it.
[[nodiscard]] inline ChangedFog ChangeFog(const FogShape& own, FogChanges changes, std::optional<float> ground,
    const FarLight& light = {}) noexcept
{
    // Less than this would push all of the fog out to its end within the last percent of the setting.
    changes.closeBy = (std::max)(changes.closeBy, 0.005F);
    const auto above = ChangeFog(own, {changes.amount, static_cast<double>(changes.amount) * changes.closeBy});
    const bool added = ground && changes.ground > 0.0F;
    if (!added || !HasCurve(own)) return {.own = own, .shape = above};

    const auto layer = ThinOut(LowGroundFog(own, above, changes, *ground), own, above, light);
    // At once they would change the colors of the whole view with the first trace of ground fog.
    const double share =
        (std::min)(static_cast<double>(changes.ground) / (std::min)(changes.amount, 0.3F), 1.0);
    return {own, TowardLayer(own, layer, share), layer, share};
}

// One of the fog's numbers, and where the game's sky has it.
struct FogPlace
{
    float FogShape::* number;
    float* stored;
};

[[nodiscard]] inline FogShape ReadFog(std::span<const FogPlace> places) noexcept
{
    FogShape fog;
    for (const auto& [number, stored] : places) fog.*number = *stored;
    return fog;
}

inline void WriteFog(std::span<const FogPlace> places, const FogShape& fog) noexcept
{
    for (const auto& [number, stored] : places) *stored = fog.*number;
}

// What the settings change in the game's sky, and what else of it that takes.
struct SkyView
{
    std::span<Color, kSkyColorCount> colors;
    std::span<Color> clouds;
    std::span<float> cloudOpacities;
    // Every time the game's own. The colors may still be the ones stored last.
    std::span<const FogPlace> fog;
    // Toward the sun the fog takes the color of its light by max(0, dot(view, sun)) ^ this, a setting of the game.
    float* sunGlowPower{};
    // The game brightens the sky by this, but not the fog.
    float scale{1.0F};
    // Outdoors only.
    std::optional<float> ground;
    float eyeHeight{};
    // The fog has the sky's color only where the sky lights the scene. Rooms, and interiors that show the sky
    // through a window, have a color of their own for it.
    bool visible{};
    bool lightsScene{};
};

class SkyColors
{
public:
    // Whether to leave the sky alone: nothing changes it, and it has its own colors back.
    [[nodiscard]] bool Idle(const SkyChanges& changes) const noexcept { return !changed_ && changes == SkyChanges{}; }

    // Has `handOver` give the renderer the sky with the changes. The colors stay changed, since the clouds, the moon and
    // the water read theirs later. Nothing else reads the fog's numbers but the game's fade from one fog to another,
    // which has to find its own.
    template <class HandOver>
    void Change(const SkyView& sky, const SkyChanges& changes, HandOver handOver) noexcept
    {
        if (Idle(changes)) return handOver();
        changed_ = changes != SkyChanges{};
        ChangeSunGlow(sky, changes.fog.sunGlow);
        const auto fog = ChangeFogShape(sky, changes.fog);
        ChangeFogColors(sky, changes.fog, fog);
        if (sky.visible) ChangeColors(sky, changes, fog.shape);
        WriteFog(sky.fog, fog.shape);
        handOver();
        WriteFog(sky.fog, fog.own);
    }

private:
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
    static constexpr DomePart kHorizon{8, kFarLand, 0.0F};
    static constexpr DomePart kLowerSky{7, 1000.0F * kMeter, 140.0F * kMeter};
    static constexpr DomePart kUpperSky{0, 200.0F * kMeter, 200.0F * kMeter};

    void ChangeSunGlow(const SkyView& sky, float glow) noexcept
    {
        if (!sky.sunGlowPower) return;
        *sky.sunGlowPower = sunGlowPower_.Next(
            *sky.sunGlowPower, [glow](float own) { return own / (std::max)(glow, 1.0e-4F); });
    }

    [[nodiscard]] ChangedFog ChangeFogShape(const SkyView& sky, const FogChanges& changes) noexcept
    {
        const auto brightness = [&](std::size_t place) { return Brightness(colors_[place].Own(sky.colors[place])); };
        return ChangeFog(
            ReadFog(sky.fog), changes, sky.ground, {brightness(kFarColors.low), brightness(kFarColors.high)});
    }

    void ChangeFogColors(const SkyView& sky, const FogChanges& changes, const ChangedFog& fog) noexcept
    {
        const auto& matrix = sky.lightsScene ? changes.outdoors : changes.rooms;
        for (const auto& pair : {kNearColors, kFarColors})
        {
            const auto [low, high] = ColorsTowardLayer(
                {colors_[pair.low].Own(sky.colors[pair.low]), colors_[pair.high].Own(sky.colors[pair.high])}, pair,
                fog);
            sky.colors[pair.low] = colors_[pair.low].Store(ChangeColor(low, matrix));
            sky.colors[pair.high] = colors_[pair.high].Store(ChangeColor(high, matrix));
        }
    }

    // Ground fog has the colors that the game gives its fog at the same heights.
    [[nodiscard]] static std::array<Color, 2> ColorsTowardLayer(
        const std::array<Color, 2>& own, const FogColors& pair, const ChangedFog& fog) noexcept
    {
        if (fog.layerShare == 0.0) return own;
        const auto low = ToLight(own[0]);
        const auto high = ToLight(own[1]);
        const auto at = [&](double height) {
            return Mixed(low, high, HeightShare(fog.own.*pair.middle, fog.own.*pair.halfRange, height));
        };
        const double middle = fog.layer.*pair.middle;
        const double halfRange = fog.layer.*pair.halfRange;
        return {ToCode(Mixed(low, at(middle - halfRange), fog.layerShare)),
            ToCode(Mixed(high, at(middle + halfRange), fog.layerShare))};
    }

    void ChangeColors(const SkyView& sky, const SkyChanges& changes, const FogShape& shape) noexcept
    {
        const double covered = sky.lightsScene ? changes.fog.onSky : 0.0;
        const auto fog = LightOfSkyFog(sky, shape);
        const auto hidden = [&](const DomePart& part) {
            return HiddenShare(shape, part.distance, sky.eyeHeight + part.rise);
        };
        const auto change = [&](const DomePart& part, const ColorMatrix& matrix) {
            auto& color = sky.colors[part.color];
            color = colors_[part.color].Next(color, [&](const Color& own) {
                const auto changed = ChangeColor(own, matrix);
                if (covered == 0.0) return changed;
                return ToCode(Mixed(ToLight(changed), fog, covered * hidden(part)));
            });
        };
        change(kUpperSky, changes.sky);
        change(kLowerSky, changes.sky);
        change(kHorizon, sky.lightsScene ? changes.horizon : changes.sky);

        // Never quite nothing, or a layer of clouds that the game clears would pass for one that the fog hides.
        const auto shown = (std::max)(static_cast<float>(1.0 - covered * hidden(kLowerSky)), 1.0e-6F);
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

    // What covers all of the dome: the color in which the fog, changed by now, ends over low land. High up the game's
    // fog is darker, and in that color the sky would stand out from the land before it.
    [[nodiscard]] static Color LightOfSkyFog(const SkyView& sky, const FogShape& shape) noexcept
    {
        const double height = sky.ground ? *sky.ground + 20.0F * kMeter : sky.eyeHeight;
        auto fog = Mixed(ToLight(sky.colors[kFarColors.low]), ToLight(sky.colors[kFarColors.high]),
            HeightShare(shape.farMiddle, shape.farHalfRange, height));
        // At a scale of 0 the game draws the sky without one.
        for (auto& light : fog) light /= sky.scale > 0.0F ? sky.scale : 1.0F;
        return fog;
    }

    std::array<ChangedValue<Color>, kSkyColorCount> colors_;
    std::array<ChangedValue<Color>, kMaximumCloudLayers> clouds_;
    std::array<ChangedValue<float>, kMaximumCloudLayers> cloudOpacities_;
    ChangedValue<float> sunGlowPower_;
    bool changed_{};
};

}  // namespace detail
}  // namespace fo4hdr::game
