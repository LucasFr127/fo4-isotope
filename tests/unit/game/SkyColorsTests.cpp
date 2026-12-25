// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "SkyColors.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace fo4hdr::tests {
namespace {

using namespace game::detail;

[[nodiscard]] double Light(float code) { return std::pow(static_cast<double>(code), 2.2); }

// A sky with a color of its own in every place, as the game fills it before each update.
struct GameSky
{
    std::array<Color, kSkyColorCount> colors{};
    std::array<Color, 40> clouds{};
    float reach{};
    float power{};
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
        reach = 250000.0F;
        power = first;
    }

    void Update(SkyColors& changer, const SkyChanges& changes)
    {
        changer.Change({.colors = colors, .clouds = clouds, .fogNear = 500.0F, .fogFar = &reach, .fogPower = &power,
            .visible = visible, .lightsScene = lightsScene, .fogFades = fogFades}, changes);
    }

    bool operator==(const GameSky&) const = default;
};

[[nodiscard]] SkyChanges Brighter(float gain)
{
    SkyChanges changes{};
    for (const std::size_t diagonal : {0, 4, 8}) changes.sky[diagonal] = gain;
    return changes;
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
    const auto doubled = [](const Color& now, const Color& before) {
        return std::ranges::equal(
            now, before, [](float a, float b) { return std::abs(Light(a) / Light(b) - 2.0) < 1.0e-5; });
    };
    for (std::size_t place = 0; place < kSkyColorCount; ++place)
        FO4HDR_CHECK(std::ranges::contains(kSkyAndFog, place) ? doubled(sky.colors[place], own.colors[place]) :
            sky.colors[place] == own.colors[place]);
    for (std::size_t layer = 0; layer < own.clouds.size(); ++layer)
        FO4HDR_CHECK(layer < kLayers ? doubled(sky.clouds[layer], own.clouds[layer]) :
            sky.clouds[layer] == own.clouds[layer]);
    FO4HDR_CHECK(sky.reach == own.reach && sky.power == own.power);

    // The water's multiplier is linear and has its own gains.
    sky = own;
    sky.Update(changer, {.water = {0.5F, 1.0F, 3.0F}});
    auto expected = own;
    const auto& water = own.colors[kWater];
    expected.colors[kWater] = {water[0] * 0.5F, water[1], water[2] * 3.0F};
    FO4HDR_CHECK(sky == expected);
}

// A room has no sky, and its fog keeps the room's color. So does the fog of an interior that shows the sky, whose
// sky, clouds and water change.
void CheckInteriors()
{
    auto changes = Brighter(2.0F);
    changes.fog = 2.0F;
    changes.water = {2.0F, 2.0F, 2.0F};
    GameSky outdoors;
    SkyColors changer;
    outdoors.Update(changer, changes);
    FO4HDR_CHECK(outdoors.reach < GameSky{}.reach && outdoors.power < GameSky{}.power);
    for (const bool visible : {false, true})
    {
        GameSky own;
        own.visible = visible;
        own.lightsScene = false;
        auto room = own;
        room.Update(changer, changes);
        FO4HDR_CHECK(room.reach == outdoors.reach && room.power == outdoors.power);
        FO4HDR_CHECK(room.clouds == (visible ? outdoors : own).clouds);
        for (std::size_t place = 0; place < kSkyColorCount; ++place)
        {
            const bool fog = std::ranges::contains(std::array<std::size_t, 4>{1, 12, 17, 18}, place);
            FO4HDR_CHECK(room.colors[place] == (visible && !fog ? outdoors : own).colors[place]);
        }
    }
}

// The game works its colors out anew for each update, except while a menu pauses it. Either way a setting changes
// the game's own color, not the one it changed before, and its default gives the game's own back.
void CheckNothingAddsUp()
{
    GameSky own;
    SkyColors changer;
    auto changes = Brighter(0.5F);
    changes.fog = 0.5F;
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

    // The game sets one of the fog's two numbers and leaves the other.
    sky.reach = own.reach;
    sky.Update(changer, changes);
    FO4HDR_CHECK(sky == once);
    sky.power = own.power;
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
    changes.fog = 0.5F;
    SkyColors changer;
    GameSky sky;
    sky.Update(changer, changes);
    const auto changed = sky;
    sky.fogFades = true;
    changes.fog = 4.0F;
    for (int update = 0; update < 3; ++update)
    {
        sky.colors = GameSky{}.colors;
        sky.Update(changer, changes);
        FO4HDR_CHECK(sky.reach == changed.reach && sky.power == changed.power && sky.colors == changed.colors);
    }
    GameSky after;
    after.Update(changer, changes);
    FO4HDR_CHECK(after.reach < GameSky{}.reach && after.power < GameSky{}.power);
}

// The settings go back to their defaults in a room, where most of the sky is out of reach.
void CheckResetInRoom()
{
    auto changes = Brighter(2.0F);
    changes.fog = 0.5F;
    SkyColors changer;
    GameSky sky;
    sky.Update(changer, changes);
    GameSky room;
    room.visible = room.lightsScene = false;
    room.Update(changer, changes);
    room.Update(changer, {});
    FO4HDR_CHECK(room.reach == GameSky{}.reach && room.power == GameSky{}.power && room.colors == GameSky{}.colors);
    GameSky outdoors;
    outdoors.Update(changer, {});
    FO4HDR_CHECK(outdoors == GameSky{});
}

// With the defaults the sky is neither read nor written, so one without fog would do.
void CheckDefaults()
{
    GameSky sky;
    SkyColors changer;
    const auto untouched = [&] { changer.Change({.colors = sky.colors, .visible = true, .lightsScene = true}, {}); };
    untouched();
    sky.Update(changer, Brighter(2.0F));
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

// By day, in the units the game measures distances in.
struct Weather
{
    float start;
    FogCurve fog;
    double limit;
};

// A clear day, fog, rain and an overcast day in the Glowing Sea.
constexpr std::array kWeathers{Weather{3000.0F, {250000.0F, 0.35F}, 0.85}, Weather{550.0F, {180000.0F, 0.14F}, 1.0},
    Weather{800.0F, {250000.0F, 0.19F}, 0.95}, Weather{600.0F, {12000.0F, 0.45F}, 1.0}};

// The share of what lies at a distance that the fog hides, as the game's shaders work it out.
[[nodiscard]] double Hidden(const Weather& weather, const FogCurve& fog, double distance)
{
    const double way = (distance - weather.start) / (static_cast<double>(fog.end) - weather.start);
    const double along = std::clamp(way, 0.0, 1.0);
    const double limit = std::lerp(weather.limit, 1.0, std::clamp((way - 0.75) / 0.25, 0.0, 1.0));
    return std::min(std::pow(along, static_cast<double>(fog.power)), limit) * std::min(along * 66.7, 1.0);
}

// Half or twice the fog hides what half or twice as much of it in the air would, within the reach of the game's
// curve, and exactly so a twentieth of the way. Where the game's own hides everything, less of it may show more.
void CheckFogAmount(const Weather& weather, float amount)
{
    const auto& own = weather.fog;
    const auto changed = ChangeFog(own, weather.start, amount);
    const auto error = [&](double distance) {
        const double ideal = 1.0 - std::pow(1.0 - Hidden(weather, own, distance), static_cast<double>(amount));
        return std::abs(Hidden(weather, changed, distance) - std::min(ideal, weather.limit));
    };
    FO4HDR_CHECK(error(weather.start + 0.05 * (own.end - weather.start)) < 1.0e-4);
    for (const double distance : {7000.0, 14000.0, 35000.0, 70000.0, 140000.0})
        FO4HDR_CHECK(error(distance) < 0.14 || Hidden(weather, own, distance) == 1.0);
}

// Each step up hides more, from nothing at 0%.
void CheckFogGrows(const Weather& weather, double distance)
{
    double before = -1.0;
    for (const float amount : {0.0F, 0.1F, 0.5F, 1.0F, 1.5F, 4.0F})
    {
        const double now = Hidden(weather, ChangeFog(weather.fog, weather.start, amount), distance);
        FO4HDR_CHECK(now >= before && (amount > 0.0F || now < 1.0e-3));
        before = now;
    }
}

void CheckFog()
{
    for (const auto& weather : kWeathers)
    {
        FO4HDR_CHECK(ChangeFog(weather.fog, weather.start, 1.0F) == weather.fog);
        for (const float amount : {0.25F, 0.5F, 2.0F}) CheckFogAmount(weather, amount);
        for (const double distance : {7000.0, 70000.0}) CheckFogGrows(weather, distance);
    }
    // No fog at all, one the game switches off, and curves at the ends of what a mod may set.
    for (const auto& own : {FogCurve{0.0F, 1.0F}, FogCurve{-10.0F, 1.0F}, FogCurve{5000.0F, 0.0F},
             FogCurve{5000.0F, 400.0F}})
        FO4HDR_CHECK(ChangeFog(own, 0.0F, 0.5F) == own);
    const auto steep = ChangeFog({5000.0F, 20.0F}, 0.0F, 0.5F);
    FO4HDR_CHECK(std::isfinite(steep.power) && steep.power > 10.0F && steep.end > 5000.0F);
}

}  // namespace

void RunSkyColorsTests()
{
    CheckWhatChanges();
    CheckInteriors();
    CheckNothingAddsUp();
    CheckFogFade();
    CheckResetInRoom();
    CheckDefaults();
    CheckChangedColors();
    CheckFog();
}

}  // namespace fo4hdr::tests
