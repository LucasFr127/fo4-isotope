// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "SkyColors.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace fo4hdr::tests {
namespace {

using namespace game::detail;

[[nodiscard]] double Light(float code) { return std::pow(static_cast<double>(code), 2.2); }

constexpr float kSea{450.0F};

// A sky with a color of its own in every place, as the game fills it before each update.
struct GameSky
{
    std::array<Color, kSkyColorCount> colors{};
    std::array<Color, 40> clouds{};
    std::array<float, 40> opacities{};
    FogShape fog{};
    std::optional<float> ground{kSea};
    bool visible{true};
    bool lightsScene{true};
    bool fogFades{};

    GameSky() { Fill(0.2F); }

    void Fill(float first)
    {
        const auto fill = [first](auto& places, float step) {
            float shift = 0.0F;
            for (auto& color : places)
            {
                color = {first + shift, 0.5F, 0.9F - shift};
                shift += step;
            }
        };
        fill(colors, 0.01F);
        fill(clouds, 0.005F);
        opacities.fill(first);
        fog = {500.0F, 250000.0F, first, 0.85F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F, 8.0F};
    }

    void Update(SkyColors& changer, const SkyChanges& changes)
    {
        changer.Change({.colors = colors, .clouds = clouds, .cloudOpacities = opacities, .fog = &fog,
            .scale = 2.0F, .ground = ground, .eyeHeight = kSea + 100.0F, .visible = visible,
            .lightsScene = lightsScene, .fogFades = fogFades}, changes);
    }

    bool operator==(const GameSky&) const = default;
};

[[nodiscard]] ColorMatrix Gain(float gain) { return {gain, 0.0F, 0.0F, 0.0F, gain, 0.0F, 0.0F, 0.0F, gain}; }

// As a brighter sky changes the horizon and the fog with it.
[[nodiscard]] SkyChanges Brighter(float gain)
{
    SkyChanges changes{.sky = Gain(gain), .horizon = Gain(gain)};
    changes.fog.outdoors = Gain(gain);
    return changes;
}

[[nodiscard]] bool Times(const Color& now, const Color& before, double gain)
{
    return std::ranges::equal(
        now, before, [gain](float a, float b) { return std::abs(Light(a) / Light(b) - gain) < 1.0e-5; });
}

// By the order of the game's weather records: upper sky, fog near, lower sky, horizon, fog far, and the fog high
// up near and far. The eighth thing changed is the water's multiplier.
constexpr std::array<std::size_t, 7> kSkyAndFog{0, 1, 7, 8, 12, 17, 18};
constexpr std::size_t kWater{14};
constexpr std::size_t kLayers{32};

// Doubling the light reaches the dome, the fog and the clouds the game counts, 32 at most, and nothing else.
void CheckWhatChanges()
{
    const GameSky own;
    auto sky = own;
    SkyColors changer;
    sky.Update(changer, Brighter(2.0F));
    const auto doubled = [](const Color& now, const Color& before) { return Times(now, before, 2.0); };
    for (std::size_t place = 0; place < kSkyColorCount; ++place)
        FO4HDR_CHECK(std::ranges::contains(kSkyAndFog, place) ? doubled(sky.colors[place], own.colors[place]) :
            sky.colors[place] == own.colors[place]);
    for (std::size_t layer = 0; layer < own.clouds.size(); ++layer)
        FO4HDR_CHECK(layer < kLayers ? doubled(sky.clouds[layer], own.clouds[layer]) :
            sky.clouds[layer] == own.clouds[layer]);
    FO4HDR_CHECK(sky.fog == own.fog && sky.opacities == own.opacities);

    // The water's multiplier is linear and has its own gains.
    sky = own;
    sky.Update(changer, {.water = {0.5F, 1.0F, 3.0F}});
    auto expected = own;
    const auto& water = own.colors[kWater];
    expected.colors[kWater] = {water[0] * 0.5F, water[1], water[2] * 3.0F};
    FO4HDR_CHECK(sky == expected);
}

constexpr std::array<std::size_t, 4> kFog{1, 12, 17, 18};

// A room has no sky, and its fog takes only the fog's own color. So does the fog of an interior that shows the sky,
// whose sky, clouds and water change. Neither is covered by the fog.
void CheckInteriors()
{
    auto changes = Brighter(2.0F);
    changes.fog.amount = 2.0F;
    changes.fog.rooms = Gain(0.25F);
    changes.water = {2.0F, 2.0F, 2.0F};
    GameSky outdoors;
    SkyColors changer;
    outdoors.Update(changer, changes);
    FO4HDR_CHECK(outdoors.fog.end < GameSky{}.fog.end && outdoors.fog.power < GameSky{}.fog.power);
    changes.fog.onSky = 1.0F;
    for (const bool visible : {false, true})
    {
        GameSky own;
        own.visible = visible;
        own.lightsScene = false;
        own.ground = std::nullopt;
        auto room = own;
        room.Update(changer, changes);
        FO4HDR_CHECK(room.fog == outdoors.fog && room.opacities == own.opacities);
        FO4HDR_CHECK(room.clouds == (visible ? outdoors : own).clouds);
        for (std::size_t place = 0; place < kSkyColorCount; ++place)
            FO4HDR_CHECK(std::ranges::contains(kFog, place) ? Times(room.colors[place], own.colors[place], 0.25) :
                room.colors[place] == (visible ? outdoors : own).colors[place]);
    }
}

// The horizon and the fog have matrices of their own, and the rest of the dome keeps the sky's.
void CheckFogColor()
{
    auto changes = Brighter(1.0F);
    changes.horizon = Gain(3.0F);
    changes.fog.outdoors = Gain(0.5F);
    const GameSky own;
    auto sky = own;
    SkyColors changer;
    sky.Update(changer, changes);
    for (std::size_t place = 0; place < kSkyColorCount; ++place)
    {
        const double gain = place == 8 ? 3.0 : std::ranges::contains(kFog, place) ? 0.5 : 1.0;
        FO4HDR_CHECK(gain == 1.0 ? sky.colors[place] == own.colors[place] :
            Times(sky.colors[place], own.colors[place], gain));
    }
    FO4HDR_CHECK(sky.clouds == own.clouds && sky.fog == own.fog);
}

// The game works its colors out anew for each update, except while a menu pauses it. Either way a setting changes
// the game's own color, not the one it changed before, and its default gives the game's own back.
void CheckNothingAddsUp()
{
    GameSky own;
    SkyColors changer;
    auto changes = Brighter(0.5F);
    changes.fog = {.amount = 0.5F, .closeBy = 0.5F, .ground = 2.0F, .groundHeight = 2800.0F, .onSky = 0.5F,
        .sunGlow = 2.0F, .outdoors = Gain(0.5F)};
    changes.water = {0.5F, 0.5F, 0.5F};
    auto once = own;
    once.Update(changer, changes);
    auto sky = once;
    for (int update = 0; update < 3; ++update) sky.Update(changer, changes);
    FO4HDR_CHECK(sky == once);
    for (int update = 0; update < 3; ++update)
    {
        sky = own;
        sky.Update(changer, changes);
    }
    FO4HDR_CHECK(sky == once);

    // The game sets some of the fog's numbers and leaves the others.
    sky.fog.end = own.fog.end;
    sky.Update(changer, changes);
    FO4HDR_CHECK(sky == once);
    sky.fog.power = own.fog.power;
    sky.fog.density = own.fog.density;
    sky.Update(changer, changes);
    FO4HDR_CHECK(sky == once);

    // New weather, while the settings stay, and then a slider moved in a paused game.
    own.Fill(0.3F);
    sky = own;
    sky.Update(changer, changes);
    sky.Update(changer, Brighter(4.0F));
    auto brighter = own;
    SkyColors fresh;
    brighter.Update(fresh, Brighter(4.0F));
    FO4HDR_CHECK(sky == brighter);
    sky.Update(changer, {});
    FO4HDR_CHECK(sky == own);
}

// After it moves the player through some doors the game fades from the fog it saved to the one in the sky, which it
// then does not work out anew.
void CheckFogFade()
{
    auto changes = Brighter(2.0F);
    changes.fog.amount = 0.5F;
    SkyColors changer;
    GameSky sky;
    sky.Update(changer, changes);
    const auto changed = sky;
    sky.fogFades = true;
    changes.fog.amount = 4.0F;
    changes.fog.ground = 1.0F;
    changes.fog.groundHeight = 2800.0F;
    for (int update = 0; update < 3; ++update)
    {
        sky.colors = GameSky{}.colors;
        sky.Update(changer, changes);
        FO4HDR_CHECK(sky.fog == changed.fog && sky.colors == changed.colors);
    }
    GameSky after;
    after.Update(changer, changes);
    FO4HDR_CHECK(after.fog.end < GameSky{}.fog.end && after.fog.power < GameSky{}.fog.power);

    // Back at the defaults during the fade. The game works the fog out anew afterwards, but not how the sun glows in
    // it.
    changes.fog.sunGlow = 2.0F;
    after.Update(changer, changes);
    after.fogFades = true;
    after.Update(changer, {});
    const float glow = after.fog.sunGlowPower;
    after = {};
    after.fog.sunGlowPower = glow;
    after.Update(changer, {});
    FO4HDR_CHECK(after == GameSky{} && changer.Idle({}));
}

// The settings go back to their defaults in a room, where most of the sky is out of reach.
void CheckResetInRoom()
{
    auto changes = Brighter(2.0F);
    changes.fog.amount = 0.5F;
    changes.fog.rooms = Gain(0.5F);
    SkyColors changer;
    GameSky sky;
    sky.Update(changer, changes);
    GameSky room;
    room.visible = room.lightsScene = false;
    room.Update(changer, changes);
    room.Update(changer, {});
    FO4HDR_CHECK(room.fog == GameSky{}.fog && room.colors == GameSky{}.colors);
    GameSky outdoors;
    outdoors.Update(changer, {});
    FO4HDR_CHECK(outdoors == GameSky{});
}

// With the defaults the sky is neither read nor written, so one without fog would do.
void CheckDefaults()
{
    GameSky sky;
    SkyColors changer;
    const auto untouched = [&] {
        FO4HDR_CHECK(changer.Idle({}));
        changer.Change({.colors = sky.colors, .visible = true, .lightsScene = true}, {});
    };
    untouched();
    sky.Update(changer, Brighter(2.0F));
    FO4HDR_CHECK(!changer.Idle({}));
    sky.Update(changer, {});
    untouched();
    FO4HDR_CHECK(sky == GameSky{});
}

// Each row of the matrix makes one channel. A saturated blue pushed further has less than no red, which has no code.
void CheckChangedColors()
{
    const auto moved = ChangeColor({0.1F, 0.2F, 0.9F}, {0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F});
    FO4HDR_CHECK(std::ranges::equal(
        moved, Color{0.2F, 0.9F, 0.1F}, [](float a, float b) { return std::abs(a - b) < 1.0e-5F; }));
    const std::array<float, 9> stronger{1.8F, -0.7F, -0.1F, -0.2F, 1.3F, -0.1F, -0.2F, -0.7F, 1.9F};
    const auto changed = ChangeColor({0.1F, 0.2F, 0.9F}, stronger);
    FO4HDR_CHECK(changed[0] == 0.0F && changed[2] > 0.9F);
    const auto odd = ChangeColor({-0.5F, 0.0F, 0.5F}, stronger);
    FO4HDR_CHECK(std::ranges::none_of(odd, [](float code) { return std::isnan(code); }));
}

// By day, in the units the game measures lengths in: a clear day, fog, rain and an overcast day in the Glowing Sea,
// whose heights change only the color of the fog, and a clear day in Far Harbor, whose fog lies low by itself.
constexpr std::array kWeathers{FogShape{3000.0F, 250000.0F, 0.35F, 0.85F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{550.0F, 180000.0F, 0.14F, 1.0F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{800.0F, 250000.0F, 0.19F, 0.95F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{600.0F, 12000.0F, 0.45F, 1.0F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{3000.0F, 250000.0F, 0.35F, 0.85F, 600.0F, 800.0F, 2000.0F, 15000.0F, 0.25F}};

// Something seen through the fog.
struct Place
{
    double distance;
    double height;
};

// The share of it that the fog hides, as the game's shaders work it out.
[[nodiscard]] double Hidden(const FogShape& fog, const Place& place)
{
    const double way = (place.distance - fog.start) / (static_cast<double>(fog.end) - fog.start);
    const double along = std::clamp(way, 0.0, 1.0);
    const double limit = std::lerp(static_cast<double>(fog.limit), 1.0, std::clamp((way - 0.75) / 0.25, 0.0, 1.0));
    const auto ramp = [height = place.height](double middle, double halfRange) {
        return std::clamp((height - (middle - halfRange)) / (2.0 * halfRange), 0.0, 1.0);
    };
    const double up = std::lerp(ramp(fog.middle, fog.halfRange), ramp(fog.farMiddle, fog.farHalfRange), along);
    const double thinned = 1.0 + (static_cast<double>(fog.density) - 1.0) * up;
    return std::min(std::pow(along, static_cast<double>(fog.power)), limit) * thinned * std::min(along * 66.7, 1.0);
}

// What `amount` times as much fog in the air would hide of it.
[[nodiscard]] double Ideal(const FogShape& own, const Place& place, double amount)
{
    return 1.0 - std::pow(1.0 - Hidden(own, place), amount);
}

constexpr std::array kDistances{7000.0, 14000.0, 35000.0, 70000.0, 140000.0};
constexpr double kLow{-20000.0};

// A twentieth of the way to the end of the game's fog, low down.
[[nodiscard]] Place CloseBy(const FogShape& own) { return {own.start + 0.05 * (own.end - own.start), kLow}; }

// Half or twice the fog hides what half or twice as much of it in the air would, within the reach of the game's
// curve, and exactly so a twentieth of the way. Where the game's own hides everything, less of it may show more.
void CheckFogAmount(const FogShape& own, const FogChanges& changes)
{
    const auto changed = ChangeFog(own, changes, std::nullopt);
    const auto error = [&](const Place& place) {
        const double ideal = Ideal(own, place, changes.amount);
        return std::abs(Hidden(changed, place) - std::min(ideal, static_cast<double>(own.limit)));
    };
    FO4HDR_CHECK(error(CloseBy(own)) < 1.0e-4);
    for (const double distance : kDistances)
        FO4HDR_CHECK(error({distance, kLow}) < 0.14 || Hidden(own, {distance, kLow}) == 1.0);
}

// Near Fog does the same a twentieth of the way, on top of Fog, and leaves the end where Fog has it.
void CheckNearFog(const FogShape& own)
{
    for (const auto& changes : {FogChanges{.closeBy = 0.25F}, FogChanges{.closeBy = 2.0F},
             FogChanges{.amount = 2.0F, .closeBy = 0.5F}, FogChanges{.amount = 0.5F, .closeBy = 0.0F}})
    {
        const auto changed = ChangeFog(own, changes, std::nullopt);
        FO4HDR_CHECK(changed.end == ChangeFog(own, FogChanges{.amount = changes.amount}, std::nullopt).end);
        const double ideal = Ideal(own, CloseBy(own), changes.amount * changes.closeBy);
        FO4HDR_CHECK(std::abs(Hidden(changed, CloseBy(own)) - ideal) < 1.0e-3);
        FO4HDR_CHECK(Hidden(changed, {own.end * 3.0, kLow}) == 1.0);
    }
}

// Each step up of `raised` hides more, on top of `changes`.
void CheckFogGrows(const FogShape& own, const FogChanges& changes, float FogChanges::* raised)
{
    for (const double distance : {7000.0, 70000.0})
    {
        double before = -1.0;
        for (const float amount : {0.0F, 0.1F, 0.5F, 1.0F, 1.5F, 4.0F})
        {
            auto next = changes;
            next.*raised = amount;
            const double now = Hidden(ChangeFog(own, next, kSea), {distance, kSea});
            FO4HDR_CHECK(now >= before);
            before = now;
        }
    }
}

// Up to half the height the air holds the added fog as well, and from one and a half times it the fog is as it was
// without: exactly a tenth of the way and at the end, and nearly so between them.
void CheckGroundFog(const FogShape& own, const FogChanges& changes)
{
    const auto above = ChangeFog(own, FogChanges{.amount = changes.amount}, kSea);
    const auto layered = ChangeFog(own, changes, kSea);
    const auto hiddenAt = [&](double distance, double part) {
        return Hidden(layered, {distance, kSea + part * changes.groundHeight});
    };
    const double nearby = CloseBy(own).distance;
    const double ideal = Ideal(own, CloseBy(own), changes.amount + changes.ground);
    FO4HDR_CHECK(std::abs(hiddenAt(nearby, 0.0) - std::min(ideal, static_cast<double>(own.limit))) < 1.0e-3);
    FO4HDR_CHECK(std::abs(hiddenAt(nearby, 0.5) - hiddenAt(nearby, 0.0)) < 1.0e-5);
    const auto error = [&](double distance) {
        return std::abs(hiddenAt(distance, 1.5) - Hidden(above, {distance, kSea + 1.5 * changes.groundHeight}));
    };
    FO4HDR_CHECK(error(std::lerp(double{layered.start}, double{layered.end}, 0.1)) < 0.002);
    FO4HDR_CHECK(error(layered.end) < 0.002);
    for (const double distance : kDistances) FO4HDR_CHECK(error(distance) < (changes.ground > 1.0F ? 0.18 : 0.12));
    // It thins out on the way up.
    double below = 1.0;
    for (const double part : {0.0, 0.5, 0.75, 1.0, 1.25, 1.5, 3.0})
    {
        const double now = hiddenAt(14000.0, part);
        FO4HDR_CHECK(now <= below);
        below = now;
    }
}

// Fog too thin to end where land is still seen goes on growing behind the layer's end, and hills there with it. Under
// clear air the layer is all there is.
void CheckGroundFogOverThinFog(const FogShape& own)
{
    constexpr double hill{kSea + 4200.0};
    for (const float amount : {0.05F, 0.1F, 0.2F})
    {
        const auto above = ChangeFog(own, FogChanges{.amount = amount}, kSea);
        const auto layered =
            ChangeFog(own, FogChanges{.amount = amount, .ground = 1.0F, .groundHeight = 2800.0F}, kSea);
        for (const double distance : {70000.0, 140000.0, 210000.0, 280000.0})
            FO4HDR_CHECK(Hidden(above, {distance, hill}) - Hidden(layered, {distance, hill}) < 0.12);
    }
    const auto alone = ChangeFog(own, FogChanges{.amount = 0.0F, .ground = 1.0F, .groundHeight = 2800.0F}, kSea);
    FO4HDR_CHECK(Hidden(alone, {70000.0, kSea}) > 0.3 && Hidden(alone, {70000.0, hill}) < 1.0e-3);
}

void CheckFog()
{
    for (const auto& weather : kWeathers)
    {
        FO4HDR_CHECK(ChangeFog(weather, FogChanges{}, kSea) == weather);
        for (const float amount : {0.25F, 0.5F, 2.0F}) CheckFogAmount(weather, {.amount = amount});
        CheckNearFog(weather);
        CheckFogGrows(weather, {}, &FogChanges::amount);
        CheckFogGrows(weather, {}, &FogChanges::closeBy);
        CheckFogGrows(weather, {.amount = 0.5F, .groundHeight = 2800.0F}, &FogChanges::ground);
        FO4HDR_CHECK(Hidden(ChangeFog(weather, FogChanges{.amount = 0.0F}, kSea), {70000.0, kSea}) < 1.0e-3);
        for (const float amount : {0.25F, 1.0F, 2.0F})
            for (const float ground : {0.5F, 1.0F, 4.0F})
                CheckGroundFog(weather, {.amount = amount, .ground = ground, .groundHeight = 2800.0F});
        CheckGroundFogOverThinFog(weather);
    }
}

// No fog at all, one the game switches off, and curves at the ends of what a mod may set.
void CheckOddFog()
{
    for (const auto& own : {FogShape{.end = 0.0F, .power = 1.0F}, FogShape{.end = -10.0F, .power = 1.0F},
             FogShape{.end = 5000.0F, .power = 0.0F}, FogShape{.end = 5000.0F, .power = 400.0F}})
        for (const float ground : {0.0F, 1.0F})
            FO4HDR_CHECK(ChangeFog(own, FogChanges{.amount = 0.5F, .ground = ground}, kSea).power == own.power);
    const auto steep = ChangeFog({.end = 5000.0F, .power = 20.0F}, FogChanges{.amount = 0.5F}, std::nullopt);
    FO4HDR_CHECK(std::isfinite(steep.power) && steep.power > 10.0F && steep.end > 5000.0F);
    // The shaders have no number for a power of 0, which the most fog there can be comes close to.
    FO4HDR_CHECK(ChangeFog({.end = 5000.0F, .power = 0.01F},
        FogChanges{.amount = 4.0F, .closeBy = 4.0F, .ground = 4.0F, .groundHeight = 700.0F}, kSea).power > 0.0F);
}

// Fog on the ground counts from the sea: in the Commonwealth and in London, whose land lies 24 m over it. In Diamond
// City the sea is 114 m under the field, so there it counts from the land.
void CheckGroundLevel()
{
    FO4HDR_CHECK(GroundLevel(0.0F, 450.0F) == 450.0F && GroundLevel(6500.0F, 4850.0F) == 4850.0F);
    FO4HDR_CHECK(GroundLevel(-2048.0F, -10000.0F) == -2048.0F);
}

// The colors that the shaders mix at a height, for near fog and for its end.
struct MixedLight
{
    double close;
    double end;
};
[[nodiscard]] MixedLight FogLight(const GameSky& sky, double height)
{
    const auto& fog = sky.fog;
    const auto light = [&sky](std::size_t place) { return Light(sky.colors[place][1]); };
    return {std::lerp(light(1), light(17), HeightShare(fog.middle, fog.halfRange, height)),
        std::lerp(light(12), light(18), HeightShare(fog.farMiddle, fog.farHalfRange, height))};
}

// Between its new heights ground fog has the colors that the game's own has there. At its end those heights lie far
// apart, so there the color in the middle of the layer holds for all of them.
void CheckGroundFogColors()
{
    GameSky own;
    for (const std::size_t high : {17, 18}) own.colors[high] = {0.8F, 0.1F, 0.4F};
    auto sky = own;
    SkyColors changer;
    sky.Update(changer, {.fog = {.ground = 1.0F, .groundHeight = 2800.0F}});
    FO4HDR_CHECK(sky.fog != own.fog && sky.colors[8] == own.colors[8]);
    for (const double height : {kSea + 1400.0, kSea + 2800.0, kSea + 4200.0})
    {
        FO4HDR_CHECK(std::abs(FogLight(sky, height).close - FogLight(own, height).close) < 1.0e-5);
        FO4HDR_CHECK(std::abs(FogLight(sky, height).end - FogLight(own, kSea + 2800.0).end) < 2.0e-3);
    }
}

// Covered wholly, each part of the dome comes as close to the color in which the fog ends over low land as the fog
// hides something at its distance, without the brightening that the sky gets afterwards. Clouds turn clear and the
// sky's lights weaker by as much.
void CheckFogOnSky()
{
    const GameSky own;
    SkyColors none, half, whole;
    const auto covered = [&](SkyColors& changer, float share) {
        auto sky = own;
        sky.Update(changer, {.fog = {.amount = 4.0F, .onSky = share}});
        return sky;
    };
    const auto before = covered(none, 0.0F), partly = covered(half, 0.5F), after = covered(whole, 1.0F);
    const double hidden = Hidden(after.fog, {70000.0, kSea + 100.0 + 9800.0});
    FO4HDR_CHECK(hidden > 0.8);
    FO4HDR_CHECK(std::abs(after.opacities[3] / own.opacities[3] - (1.0 - hidden)) < 1.0e-3);
    FO4HDR_CHECK(std::abs(partly.opacities[3] / own.opacities[3] - (1.0 - 0.5 * hidden)) < 1.0e-3);
    for (const std::size_t light : {5, 6, 15, 16})
        FO4HDR_CHECK(Times(after.colors[light], own.colors[light], Light(after.colors[light][1]) /
            Light(own.colors[light][1])) && Light(after.colors[light][1]) / Light(own.colors[light][1]) < 0.2);
    const double fog = FogLight(after, kSea + 1400.0).end / 2.0;
    for (const auto& [part, place] : {std::pair{std::size_t{8}, Place{210000.0, kSea + 100.0}},
             {7, {70000.0, kSea + 100.0 + 9800.0}}, {0, {14000.0, kSea + 100.0 + 14000.0}}})
        FO4HDR_CHECK(std::abs(Light(after.colors[part][1]) -
            std::lerp(Light(own.colors[part][1]), fog, Hidden(after.fog, place))) < 1.0e-4);
    for (const std::size_t part : {0, 7, 8})
    {
        const auto light = [part](const GameSky& sky) { return Light(sky.colors[part][1]); };
        FO4HDR_CHECK(std::abs(light(partly) - 0.5 * (light(before) + light(after))) < 1.0e-5);
        FO4HDR_CHECK(light(after) < light(before));
    }
    FO4HDR_CHECK(after.clouds == own.clouds && after.colors[14] == own.colors[14]);
}

// Where a weather has no fog, none covers its sky.
void CheckClearSky()
{
    for (const float end : {0.0F, -10.0F, 500.0F})
    {
        GameSky own;
        own.fog.end = end;
        auto sky = own;
        SkyColors changer;
        sky.Update(changer, {.fog = {.onSky = 1.0F}});
        FO4HDR_CHECK(sky.opacities == own.opacities && sky.colors[5] == own.colors[5]);
        for (const std::size_t part : {0, 7, 8}) FO4HDR_CHECK(Times(sky.colors[part], own.colors[part], 1.0));
    }
}

// The exponent falls as the glow widens, so 0% leaves almost none of it.
void CheckSunGlow()
{
    for (const auto& [glow, power] : {std::pair{2.0F, 4.0F}, {0.5F, 16.0F}, {1.0F, 8.0F}})
    {
        GameSky sky;
        SkyColors changer;
        sky.Update(changer, {.fog = {.sunGlow = glow}});
        sky.Update(changer, {.fog = {.sunGlow = glow}});
        FO4HDR_CHECK(sky.fog.sunGlowPower == power);
    }
    GameSky sky;
    SkyColors changer;
    sky.Update(changer, {.fog = {.sunGlow = 0.0F}});
    FO4HDR_CHECK(std::isfinite(sky.fog.sunGlowPower) && std::pow(0.999, sky.fog.sunGlowPower) < 1.0e-6);
    sky.Update(changer, {});
    FO4HDR_CHECK(sky == GameSky{});
}

}  // namespace

void RunSkyColorsTests()
{
    CheckWhatChanges();
    CheckInteriors();
    CheckFogColor();
    CheckNothingAddsUp();
    CheckFogFade();
    CheckResetInRoom();
    CheckDefaults();
    CheckChangedColors();
    CheckFog();
    CheckOddFog();
    CheckGroundLevel();
    CheckGroundFogColors();
    CheckFogOnSky();
    CheckClearSky();
    CheckSunGlow();
}

}  // namespace fo4hdr::tests
