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

[[nodiscard]] std::array<FogPlace, 9> PlacesOf(FogShape& fog)
{
    return {{{&FogShape::start, &fog.start}, {&FogShape::end, &fog.end}, {&FogShape::power, &fog.power},
        {&FogShape::limit, &fog.limit}, {&FogShape::middle, &fog.middle}, {&FogShape::halfRange, &fog.halfRange},
        {&FogShape::farMiddle, &fog.farMiddle}, {&FogShape::farHalfRange, &fog.farHalfRange},
        {&FogShape::density, &fog.density}}};
}

// A sky with a color of its own in every place, as the game fills it before each update.
struct GameSky
{
    std::array<Color, kSkyColorCount> colors{};
    std::array<Color, 40> clouds{};
    std::array<float, 40> opacities{};
    // The game's own, and after an update what the renderer got.
    FogShape fog{};
    float sunGlowPower{8.0F};
    float scale{2.0F};
    std::optional<float> ground{kSea};
    bool visible{true};
    bool lightsScene{true};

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
        fog = {500.0F, 250000.0F, first, 0.85F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F};
    }

    // Each update hands the sky over once and leaves the game its own fog.
    void Update(SkyColors& changer, const SkyChanges& changes)
    {
        const auto own = fog;
        auto inSky = own;
        const auto places = PlacesOf(inSky);
        const SkyView view{.colors = colors, .clouds = clouds, .cloudOpacities = opacities, .fog = places,
            .sunGlowPower = &sunGlowPower, .scale = scale, .ground = ground, .eyeHeight = kSea + 100.0F,
            .visible = visible, .lightsScene = lightsScene};
        int times{};
        changer.Change(view, changes, [&] {
            fog = inSky;
            ++times;
        });
        FO4HDR_CHECK(times == 1 && inSky == own);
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
    // Ground fog goes by how much darker the game's far fog gets on the way up.
    own.colors[18] = {0.1F, 0.1F, 0.1F};
    SkyColors changer;
    auto changes = Brighter(0.5F);
    changes.fog = {.amount = 0.5F, .closeBy = 0.5F, .ground = 2.0F, .groundHeight = 2800.0F, .onSky = 0.5F,
        .sunGlow = 2.0F, .outdoors = Gain(0.5F)};
    changes.water = {0.5F, 0.5F, 0.5F};
    auto once = own;
    once.Update(changer, changes);
    auto sky = once;
    for (int update = 0; update < 3; ++update)
    {
        sky.fog = own.fog;
        sky.Update(changer, changes);
    }
    FO4HDR_CHECK(sky == once);
    for (int update = 0; update < 3; ++update)
    {
        sky = own;
        sky.Update(changer, changes);
    }
    FO4HDR_CHECK(sky == once);

    // New weather, while the settings stay, and then a slider moved in a paused game.
    own.Fill(0.3F);
    sky = own;
    sky.Update(changer, changes);
    sky.fog = own.fog;
    sky.Update(changer, Brighter(4.0F));
    auto brighter = own;
    SkyColors fresh;
    brighter.Update(fresh, Brighter(4.0F));
    FO4HDR_CHECK(sky == brighter);
    sky.Update(changer, {});
    FO4HDR_CHECK(sky == own);
}

// A fade between two fogs can pass through any numbers, also those that an earlier update handed over. Each update
// takes them for the game's own and does the same as a first one.
void CheckFadingFog()
{
    auto changes = Brighter(2.0F);
    changes.fog.amount = 0.5F;
    changes.fog.ground = 1.0F;
    changes.fog.groundHeight = 2800.0F;
    changes.fog.sunGlow = 2.0F;
    SkyColors changer;
    GameSky sky;
    for (int update = 0; update < 3; ++update)
    {
        SkyColors fresh;
        GameSky first;
        first.fog = sky.fog;
        first.Update(fresh, changes);
        FO4HDR_CHECK(first.fog != sky.fog);
        sky.Update(changer, changes);
        FO4HDR_CHECK(sky == first);
    }
}

// The settings go back to their defaults in a room, where most of the sky is out of reach. The sun's glow goes back
// there, too, although a room shows none.
void CheckResetInRoom()
{
    auto changes = Brighter(2.0F);
    changes.fog.rooms = Gain(0.5F);
    changes.fog.sunGlow = 2.0F;
    SkyColors changer;
    GameSky sky;
    sky.Update(changer, changes);
    GameSky room;
    room.sunGlowPower = sky.sunGlowPower;
    room.visible = room.lightsScene = false;
    room.Update(changer, changes);
    room.Update(changer, {});
    FO4HDR_CHECK(room.colors == GameSky{}.colors && room.sunGlowPower == 8.0F);
    GameSky outdoors;
    outdoors.Update(changer, {});
    FO4HDR_CHECK(outdoors == GameSky{});
}

// With the defaults the sky is handed over as it is. It is neither read nor written, so one without fog would do.
void CheckDefaults()
{
    GameSky sky;
    SkyColors changer;
    const auto untouched = [&] {
        FO4HDR_CHECK(changer.Idle({}));
        bool handedOver{};
        changer.Change({.colors = sky.colors, .visible = true, .lightsScene = true}, {}, [&] { handedOver = true; });
        FO4HDR_CHECK(handedOver);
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
// whose heights change only the color of the fog, and a clear day in Far Harbor, whose fog lies low by itself. Its mist
// ends after 100 m.
constexpr std::array kWeathers{FogShape{3000.0F, 250000.0F, 0.35F, 0.85F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{550.0F, 180000.0F, 0.14F, 1.0F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{800.0F, 250000.0F, 0.19F, 0.95F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{600.0F, 12000.0F, 0.45F, 1.0F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F},
    FogShape{3000.0F, 250000.0F, 0.35F, 0.85F, 600.0F, 800.0F, 2000.0F, 15000.0F, 0.25F},
    FogShape{356.0F, 7000.0F, 0.5F, 0.9F, 600.0F, 2600.0F, 600.0F, 768.0F, 0.9F}};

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
        // The game takes two zeros for heights that nothing reaches.
        if (middle == 0.0 && halfRange == 0.0) return 0.0;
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

[[nodiscard]] FogShape Changed(const FogShape& own, const FogChanges& changes, std::optional<float> ground = kSea)
{
    return ChangeFog(own, changes, ground).shape;
}

constexpr std::array kDistances{7000.0, 14000.0, 35000.0, 70000.0, 140000.0};
constexpr double kLow{-20000.0};

// A twentieth of the way to the end of the game's fog, low down.
[[nodiscard]] Place CloseBy(const FogShape& own) { return {own.start + 0.05 * (own.end - own.start), kLow}; }

// Half or twice the fog hides what half or twice as much of it in the air would, within the reach of the game's
// curve, and exactly so a twentieth of the way. Where the game's own hides everything, less of it may show more.
void CheckFogAmount(const FogShape& own, const FogChanges& changes)
{
    const auto changed = Changed(own, changes, std::nullopt);
    const auto error = [&](const Place& place) {
        const double ideal = Ideal(own, place, changes.amount);
        return std::abs(Hidden(changed, place) - std::min(ideal, static_cast<double>(own.limit)));
    };
    FO4HDR_CHECK(error(CloseBy(own)) < 1.0e-4);
    for (const double distance : kDistances)
        FO4HDR_CHECK(error({distance, kLow}) < 0.14 || Hidden(own, {distance, kLow}) == 1.0);
}

// Near Fog does the same a twentieth of the way, on top of Fog, and leaves the end where Fog has it. Its last percent
// takes away no more of the view than the one before.
void CheckNearFog(const FogShape& own)
{
    for (const float amount : {0.5F, 1.0F, 2.0F})
        for (const float closeBy : {0.0F, 0.25F, 0.5F, 2.0F, 4.0F})
        {
            const auto changed = Changed(own, {.amount = amount, .closeBy = closeBy}, std::nullopt);
            FO4HDR_CHECK(changed.end == Changed(own, {.amount = amount}, std::nullopt).end);
            const double ideal = std::min(Ideal(own, CloseBy(own), amount * closeBy), static_cast<double>(own.limit));
            FO4HDR_CHECK(std::abs(Hidden(changed, CloseBy(own)) - ideal) < (closeBy == 0.0F ? 0.012 : 1.0e-3));
            FO4HDR_CHECK(Hidden(changed, {own.end * 3.0, kLow}) == 1.0);
        }
    for (const double distance : kDistances)
    {
        const auto hidden = [&](float closeBy) { return Hidden(Changed(own, {.closeBy = closeBy}), {distance, kLow}); };
        FO4HDR_CHECK(hidden(0.01F) - hidden(0.0F) < 0.06);
    }
}

// Each step up of `raised` hides more, on top of `changes`, or nearly as much where the game's fog hides everything.
void CheckFogGrows(const FogShape& own, const FogChanges& changes, float FogChanges::* raised)
{
    for (const double distance : {7000.0, 70000.0})
    {
        double before = -1.0;
        for (const float amount : {0.0F, 0.1F, 0.5F, 1.0F, 1.5F, 4.0F})
        {
            auto next = changes;
            next.*raised = amount;
            const double now = Hidden(Changed(own, next), {distance, kSea});
            FO4HDR_CHECK(now >= before - (before > 0.98 ? 0.02 : 0.0));
            before = now;
        }
    }
}

// What stands over ground fog of that height: right over it, and land up to 250 m higher.
constexpr std::array kOverLayer{0.0, 100.0 * kMeter, 250.0 * kMeter};

// Up to half the height the air holds the added fog as well. What rises out of it has about the fog it would have
// without. If its color stays the same on the way up, that is exact right over the layer close by, and 100 m higher at
// the end.
void CheckGroundFog(const FogShape& own, const FogChanges& changes)
{
    const auto above = Changed(own, {.amount = changes.amount, .closeBy = changes.closeBy});
    const auto layered = Changed(own, changes);
    const double top = kSea + 1.5 * changes.groundHeight;
    const auto hiddenAt = [&](double distance, double part) {
        return Hidden(layered, {distance, kSea + part * changes.groundHeight});
    };
    const double nearby = CloseBy(own).distance;
    const double ideal = Ideal(own, CloseBy(own), (changes.amount + changes.ground) * changes.closeBy);
    FO4HDR_CHECK(std::abs(hiddenAt(nearby, 0.0) - std::min(ideal, static_cast<double>(own.limit))) < 1.0e-3);
    FO4HDR_CHECK(std::abs(hiddenAt(nearby, 0.5) - hiddenAt(nearby, 0.0)) < 1.0e-5);
    // In Far Harbor the game's own fog thins out on the way up, too, which one density cannot follow as well.
    const bool low = own.density < 1.0F;
    const auto error = [&](double distance, double over) {
        return std::abs(Hidden(layered, {distance, top + over}) - Hidden(above, {distance, top + over}));
    };
    FO4HDR_CHECK(error(std::lerp(double{layered.start}, double{layered.end}, 0.05), 0.0) < (low ? 0.02 : 0.002));
    if (!low) FO4HDR_CHECK(error(layered.end, kOverLayer[1]) < 0.002);
    for (const double distance : kDistances)
        for (const double over : kOverLayer)
            FO4HDR_CHECK(error(distance, over) < (low ? 0.24 : changes.ground > 1.0F ? 0.2 : 0.13));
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
    for (const float amount : {0.01F, 0.05F, 0.1F, 0.2F})
    {
        const auto above = Changed(own, {.amount = amount});
        const auto layered = Changed(own, {.amount = amount, .ground = 1.0F, .groundHeight = 2800.0F});
        for (const double distance : {7000.0, 35000.0, 70000.0, 140000.0, 210000.0, 280000.0})
            for (const double over : kOverLayer)
            {
                const Place hill{distance, kSea + 4200.0 + over};
                const double more = Hidden(layered, hill) - Hidden(above, hill);
                FO4HDR_CHECK(more < 0.25 && more > -0.42);
            }
    }
    // As much ground fog as there is fog above has a layer already.
    FO4HDR_CHECK(ChangeFog(own, FogChanges{.amount = 0.1F, .ground = 0.1F, .groundHeight = 2800.0F}, kSea).layerShare ==
        1.0);
    const auto alone = Changed(own, {.amount = 0.0F, .ground = 1.0F, .groundHeight = 2800.0F});
    FO4HDR_CHECK(Hidden(alone, {70000.0, kSea}) > 0.3 && Hidden(alone, {70000.0, kSea + 4200.0}) < 1.0e-3);
}

void CheckFog()
{
    for (const auto& weather : kWeathers)
    {
        FO4HDR_CHECK(Changed(weather, {}) == weather);
        for (const float amount : {0.25F, 0.5F, 2.0F}) CheckFogAmount(weather, {.amount = amount});
        CheckNearFog(weather);
        CheckFogGrows(weather, {}, &FogChanges::amount);
        CheckFogGrows(weather, {}, &FogChanges::closeBy);
        CheckFogGrows(weather, {.amount = 0.5F, .groundHeight = 2800.0F}, &FogChanges::ground);
        FO4HDR_CHECK(Hidden(Changed(weather, {.amount = 0.0F}), {70000.0, kSea}) < 1.0e-3);
        for (const float amount : {0.25F, 1.0F, 2.0F})
            for (const float ground : {0.5F, 1.0F, 4.0F})
                for (const float closeBy : {0.25F, 1.0F})
                    CheckGroundFog(weather,
                        {.amount = amount, .closeBy = closeBy, .ground = ground, .groundHeight = 2800.0F});
        CheckGroundFogOverThinFog(weather);
    }
}

// No fog at all, one the game switches off, and curves at the ends of what a mod may set.
void CheckOddFog()
{
    for (const auto& own : {FogShape{.end = 0.0F, .power = 1.0F}, FogShape{.end = -10.0F, .power = 1.0F},
             FogShape{.end = 5000.0F, .power = 0.0F}, FogShape{.end = 5000.0F, .power = 400.0F}})
        for (const float ground : {0.0F, 1.0F})
            FO4HDR_CHECK(Changed(own, {.amount = 0.5F, .ground = ground}).power == own.power);
    const auto steep = Changed({.end = 5000.0F, .power = 20.0F}, {.amount = 0.5F});
    FO4HDR_CHECK(std::isfinite(steep.power) && steep.power > 10.0F && steep.end > 5000.0F);
    // The shaders have no number for a power of 0, which the most fog there can be comes close to.
    FO4HDR_CHECK(Changed({.end = 5000.0F, .power = 0.01F},
        {.amount = 4.0F, .closeBy = 4.0F, .ground = 4.0F, .groundHeight = 700.0F}).power > 0.0F);
}

// Fog on the ground counts from the sea: in the Commonwealth and in London, whose land lies 24 m over it. In Diamond
// City the sea is 114 m under the field, so there it counts from the land.
void CheckGroundLevel()
{
    FO4HDR_CHECK(GroundLevel(0.0F, 450.0F) == 450.0F && GroundLevel(6500.0F, 4850.0F) == 4850.0F);
    FO4HDR_CHECK(GroundLevel(-2048.0F, -10000.0F) == -2048.0F);
}

// The light that the shaders mix from the fog's colors at a height, for near fog and for its end, in one channel.
struct MixedLight
{
    double close;
    double end;
};
[[nodiscard]] MixedLight FogLight(const GameSky& sky, double height, std::size_t channel = 1)
{
    const auto& fog = sky.fog;
    const auto light = [&](std::size_t place) { return Light(sky.colors[place][channel]); };
    return {std::lerp(light(1), light(17), HeightShare(fog.middle, fog.halfRange, height)),
        std::lerp(light(12), light(18), HeightShare(fog.farMiddle, fog.farHalfRange, height))};
}

// A sky whose fog has four colors that differ in each channel.
[[nodiscard]] GameSky ColorfulFog(const FogShape& fog)
{
    GameSky sky;
    sky.fog = fog;
    sky.colors[1] = {0.3F, 0.4F, 0.5F};
    sky.colors[12] = {0.8F, 0.7F, 0.6F};
    sky.colors[17] = {0.2F, 0.15F, 0.35F};
    sky.colors[18] = {0.5F, 0.25F, 0.45F};
    return sky;
}

[[nodiscard]] GameSky WithGroundFog(const GameSky& own, float ground)
{
    auto sky = own;
    SkyColors changer;
    sky.Update(changer, {.fog = {.ground = ground, .groundHeight = 2800.0F}});
    return sky;
}

// Between its new heights ground fog has the colors that the game's own has there. At its end those heights lie far
// apart, so there the color in the middle of the layer holds for low land.
void CheckGroundFogColors()
{
    const auto own = ColorfulFog(kWeathers[0]);
    const auto sky = WithGroundFog(own, 1.0F);
    FO4HDR_CHECK(sky.fog != own.fog && sky.colors[8] == own.colors[8]);
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto close = [channel](const GameSky& of, double height) { return FogLight(of, height, channel).close; };
        for (const double height : {kSea + 1400.0, kSea + 2800.0, kSea + 4200.0})
            FO4HDR_CHECK(std::abs(close(sky, height) - close(own, height)) < 1.0e-5);
        const double middle = FogLight(own, kSea + 2800.0, channel).end;
        FO4HDR_CHECK(std::abs(FogLight(sky, kSea, channel).end - middle) < 2.0e-3);
    }
}

// The picture that the fog makes of something dark: how much it hides, and in what light.
[[nodiscard]] double Veil(const GameSky& sky, const Place& place, std::size_t channel)
{
    const auto [close, end] = FogLight(sky, place.height, channel);
    const double way = std::clamp((place.distance - sky.fog.start) / (double{sky.fog.end} - sky.fog.start), 0.0, 1.0);
    return Hidden(sky.fog, place) * std::lerp(close, end, std::pow(way, static_cast<double>(sky.fog.power)));
}

constexpr std::array kViews{7000.0, 35000.0, 70000.0, 140000.0, 210000.0, 280000.0};

// The most that changes in what the fog makes of low land, hills and mountains.
[[nodiscard]] double LargestStep(const GameSky& before, const GameSky& after)
{
    double most = 0.0;
    for (const double distance : kViews)
        for (const double height : {0.0, 1400.0, 4200.0, 21700.0})
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const Place place{distance, kSea + height};
                most = (std::max)(most, std::abs(Veil(after, place, channel) - Veil(before, place, channel)));
            }
    return most;
}

[[nodiscard]] double LostOnLowLand(const FogShape& before, const FogShape& after)
{
    double most = 0.0;
    for (const double distance : kViews)
        for (const double height : {0.0, 1200.0})
        {
            const Place place{distance, kSea + height};
            most = (std::max)(most, Hidden(before, place) - Hidden(after, place));
        }
    return most;
}

// The first trace of ground fog changes nothing that shows, and more of it goes on in even steps, also where the
// game's own fog lies low. At its default height low land loses no fog on the way.
void CheckGroundFogSetsIn(const FogShape& weather)
{
    const auto own = ColorfulFog(weather);
    FO4HDR_CHECK(LargestStep(own, WithGroundFog(own, 0.001F)) < 0.004);
    auto before = own;
    for (float ground = 0.05F; ground < 1.01F; ground += 0.05F)
    {
        const auto after = WithGroundFog(own, ground);
        FO4HDR_CHECK(LargestStep(before, after) < (weather.density < 1.0F ? 0.075 : 0.05));
        FO4HDR_CHECK(LostOnLowLand(before.fog, after.fog) < 0.005);
        before = after;
    }
}

// The commonest weather by day, as the game has it: far away its fog is half as bright high up as over low land.
// Mountains keep about that color and most of their fog, while towers and hills close by still rise out of the layer.
void CheckHillsOverGroundFog()
{
    auto own = ColorfulFog({3000.0F, 250000.0F, 0.35F, 0.85F, 64.0F, 25000.0F, 64.0F, 15000.0F, 0.95F});
    own.colors[1] = {0.306F, 0.486F, 0.694F};
    own.colors[12] = {0.911F, 1.054F, 1.213F};
    own.colors[17] = {0.224F, 0.29F, 0.365F};
    own.colors[18] = {0.492F, 0.63F, 0.772F};
    const auto thin = WithGroundFog(own, 0.3F), thick = WithGroundFog(own, 1.0F);
    const Place hill{250000.0, kSea + 15000.0}, mountain{250000.0, kSea + 30000.0};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto brighter = [&](const GameSky& sky, const Place& place) {
            return FogLight(sky, place.height, channel).end / FogLight(own, place.height, channel).end;
        };
        FO4HDR_CHECK(std::abs(brighter(thin, hill) - 1.0) < 0.3 && std::abs(brighter(thin, mountain) - 1.0) < 0.02);
        FO4HDR_CHECK(brighter(thick, hill) < 1.75 && std::abs(brighter(thick, mountain) - 1.0) < 0.15);
    }
    for (const auto& place : {hill, mountain})
    {
        FO4HDR_CHECK(Hidden(own.fog, place) - Hidden(thin.fog, place) < 0.08);
        FO4HDR_CHECK(Hidden(own.fog, place) - Hidden(thick.fog, place) < 0.3);
    }
    for (const double distance : {7000.0, 14000.0, 35000.0})
    {
        const Place over{distance, kSea + 7000.0};
        FO4HDR_CHECK(Hidden(thick.fog, {distance, kSea}) - Hidden(thick.fog, over) > 0.15);
        FO4HDR_CHECK(Hidden(thick.fog, over) - Hidden(own.fog, over) < 0.1);
    }
    // Far fog that keeps its color on the way up, or has none, asks for no such give and take.
    for (const Color& far : {own.colors[12], Color{}})
    {
        own.colors[12] = own.colors[18] = far;
        FO4HDR_CHECK(std::abs(Hidden(own.fog, hill) - Hidden(WithGroundFog(own, 1.0F).fog, hill)) < 0.01);
    }
}

// Covered wholly, each part of the dome comes as close to the color in which the fog ends over low land as the fog
// hides something at its distance and height, without the brightening that the sky gets afterwards. Clouds turn clear
// and the sky's lights weaker by as much.
void CheckFogOnSky(const FogShape& weather)
{
    const auto own = ColorfulFog(weather);
    SkyColors none, half, whole;
    const auto covered = [&](SkyColors& changer, float share) {
        auto sky = own;
        sky.Update(changer, {.fog = {.amount = 4.0F, .onSky = share}});
        return sky;
    };
    const auto before = covered(none, 0.0F), partly = covered(half, 0.5F), after = covered(whole, 1.0F);
    constexpr double eye{kSea + 100.0};
    const double hidden = Hidden(after.fog, {70000.0, eye + 9800.0});
    FO4HDR_CHECK(hidden > 0.2);
    FO4HDR_CHECK(std::abs(after.opacities[3] / own.opacities[3] - (1.0 - hidden)) < 1.0e-3);
    FO4HDR_CHECK(std::abs(partly.opacities[3] / own.opacities[3] - (1.0 - 0.5 * hidden)) < 1.0e-3);
    for (const std::size_t light : {5, 6, 15, 16})
        FO4HDR_CHECK(Times(after.colors[light], own.colors[light], 1.0 - hidden));
    for (const auto& [part, place] : {std::pair{std::size_t{8}, Place{210000.0, eye}},
             {7, {70000.0, eye + 9800.0}}, {0, {14000.0, eye + 14000.0}}})
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto light = [part, channel](const GameSky& sky) { return Light(sky.colors[part][channel]); };
            const double fog = FogLight(after, kSea + 1400.0, channel).end / 2.0;
            FO4HDR_CHECK(std::abs(light(after) - std::lerp(light(own), fog, Hidden(after.fog, place))) < 1.0e-4);
            FO4HDR_CHECK(std::abs(light(partly) - 0.5 * (light(before) + light(after))) < 1.0e-5);
        }
    FO4HDR_CHECK(after.clouds == own.clouds && after.colors[14] == own.colors[14]);

    // At a sky scale of 0 the game draws its sky as at 1.
    std::array scaled{own, own};
    for (std::size_t scale = 0; scale < scaled.size(); ++scale)
    {
        scaled[scale].scale = static_cast<float>(scale);
        SkyColors changer;
        scaled[scale].Update(changer, {.fog = {.amount = 4.0F, .onSky = 1.0F}});
    }
    FO4HDR_CHECK(scaled[0].colors == scaled[1].colors);
}

// A cloud layer that the game clears while the fog hides all of the sky stays gone when the setting goes back.
void CheckClearedCloudsStayGone()
{
    GameSky sky;
    SkyColors changer;
    const auto thick = [&](float share) {
        sky.Update(changer, {.fog = {.amount = 4.0F, .closeBy = 4.0F, .onSky = share}});
    };
    sky.fog = {0.0F, 50000.0F, 0.1F, 1.0F, 0.0F, 10000.0F, 0.0F, 10000.0F, 1.0F};
    thick(1.0F);
    FO4HDR_CHECK(sky.opacities[3] < 1.0e-5F && sky.opacities[3] > 0.0F);
    sky.opacities[3] = 0.0F;
    thick(0.0F);
    FO4HDR_CHECK(sky.opacities[3] == 0.0F && sky.opacities[4] == GameSky{}.opacities[4]);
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

// The exponent falls as the glow widens, so 0% leaves almost none of it. The fog changes also in a game where the
// setting was not found.
void CheckSunGlow()
{
    for (const auto& [glow, power] : {std::pair{2.0F, 4.0F}, {0.5F, 16.0F}, {1.0F, 8.0F}})
    {
        GameSky sky;
        SkyColors changer;
        sky.Update(changer, {.fog = {.sunGlow = glow}});
        sky.Update(changer, {.fog = {.sunGlow = glow}});
        FO4HDR_CHECK(sky.sunGlowPower == power);
    }
    GameSky sky;
    SkyColors changer;
    sky.Update(changer, {.fog = {.sunGlow = 0.0F}});
    FO4HDR_CHECK(std::isfinite(sky.sunGlowPower) && std::pow(0.999, sky.sunGlowPower) < 1.0e-6);
    sky.Update(changer, {});
    FO4HDR_CHECK(sky == GameSky{});
    const auto places = PlacesOf(sky.fog);
    changer.Change({.colors = sky.colors, .fog = places}, {.fog = {.amount = 0.5F, .sunGlow = 2.0F}},
        [&] { FO4HDR_CHECK(sky.fog.end > GameSky{}.fog.end); });
    FO4HDR_CHECK(sky == GameSky{});
}

}  // namespace

void RunSkyColorsTests()
{
    CheckWhatChanges();
    CheckInteriors();
    CheckFogColor();
    CheckNothingAddsUp();
    CheckFadingFog();
    CheckResetInRoom();
    CheckDefaults();
    CheckChangedColors();
    CheckFog();
    CheckOddFog();
    CheckGroundLevel();
    CheckGroundFogColors();
    for (const auto& weather : kWeathers) CheckGroundFogSetsIn(weather);
    // In a mod's weather that has no heights, for near fog or at all.
    for (const float halfRange : {0.0F, 10000.0F})
        CheckGroundFogSetsIn({3000.0F, 250000.0F, 0.35F, 0.85F, 0.0F, halfRange, 0.0F, 0.0F, 0.9F});
    CheckHillsOverGroundFog();
    for (const auto& weather : {kWeathers[0], kWeathers[4]}) CheckFogOnSky(weather);
    CheckClearedCloudsStayGone();
    CheckClearSky();
    CheckSunGlow();
}

}  // namespace fo4hdr::tests
