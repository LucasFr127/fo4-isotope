// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "EyeAdaptationFixture.hpp"
#include "PresentFrame.hpp"
#include "VanillaSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <random>

namespace fo4hdr::tests::gpu {
namespace {

// The rooms of Steady Exposure: a lamp, a window, both, a lamp and neon lights so bright that they count for only a stop
// less, the bright side of the neon lights' room and a dark wall of it, light on more than a quarter of the view beside
// what is just brighter than the dark room, and nothing that passes four times the rest.
constexpr Room kLamp{0.02, {2.0, 1, 1}};
constexpr Room kWindow{0.02, {0.3, 5, 6}};
constexpr Room kLampAndWindow{0.02, {1.0, 1, 1}, {0.2, 4, 6}};
constexpr Room kStrongLamp{0.02, {60.0, 1, 1}};
constexpr Room kNeon{0.004, {6.0, 2, 1}};
constexpr Room kBrightSide{0.12, {8.0, 1, 1}};
constexpr Room kDarkWall{0.004};
constexpr Room kPartLit{0.024, {0.5, 8, 12}};
constexpr Room kPlainRoom{0.1, {0.3, 5, 6}};
constexpr Room kDarkRoom{kDark};
constexpr Room kLightRoom{kLight};

// From black, in a menu, which takes no time: the level heads for the least that it needs.
void CheckLight(EyeAdaptationFixture& fixture, const Room& room)
{
    ResetEyeAdaptation();
    fixture.EndPresent(1.0);
    fixture.Write(Packed(0.0));
    const auto seen = fixture.Look({room, 0.0F}).value_or(SteadyTexel{1.0});
    const double error = StopsApart(seen.light, room.Least());
    if (error > 0.02)
        std::cerr << "Steady light " << seen.light << " for " << room.Least() << ", " << room.Plain() << " plain\n";
    FO4HDR_WARP_CHECK(error <= 0.02);
    FO4HDR_WARP_CHECK(StopsApart(seen.level, 0.0) <= 1.0e-3);
    // Where nothing is that bright it is the game's own reading.
    if (room.Steady() == room.Plain()) FO4HDR_WARP_CHECK(StopsApart(seen.light, room.Plain()) <= 0.002);
}

void CheckSteadyLight(EyeAdaptationFixture& fixture)
{
    for (const auto& room : {kLamp, kWindow, kLampAndWindow, kStrongLamp, kNeon, kPartLit, kPlainRoom, kDarkRoom, Room{}})
        CheckLight(fixture, room);
    for (const auto& room : {kLamp, kWindow, kLampAndWindow})
    {
        const double less = StopsApart(room.Steady(), room.Plain());
        FO4HDR_WARP_CHECK(less > 0.4 && less < 0.9);
    }
    for (const auto& room : {kStrongLamp, kNeon}) FO4HDR_WARP_CHECK(StopsApart(room.Steady(), room.Plain()) > 3.0);
    for (const auto& room : {kPartLit, kPlainRoom}) FO4HDR_WARP_CHECK(room.Steady() == room.Plain());
}

// Texels that are no number count as black, in the block of four that they share.
void CheckBrokenTexels(EyeAdaptationFixture& fixture)
{
    auto broken = kDarkRoom.Picture();
    broken[kAverageWidth + 1U].red = std::numeric_limits<float>::quiet_NaN();
    broken[5].green = std::numeric_limits<float>::infinity();
    broken[9] = {-4.0F, -4.0F, -4.0F, 1.0F};
    ResetEyeAdaptation();
    fixture.EndPresent(1.0);
    fixture.DrawMeter(broken);
    (void)fixture.Step({Even(kDark)});
    const auto seen = fixture.ToneMap(fixture.levels[fixture.last]).value_or(SteadyTexel{});
    FO4HDR_WARP_CHECK(StopsApart(seen.light, kDark) <= 0.02);
}

[[nodiscard]] double GameLevel(EyeAdaptationFixture& fixture)
{
    return Unpacked(ReadTexturePixels<std::uint32_t>(fixture.device, fixture.levels[fixture.last]).front());
}

constexpr double kFrame{1.0 / 60.0};

// The level takes the game's steps, but none for bright spots alone, through random views, frames and pauses, while the
// game's texture keeps what it would have without it.
void CheckLevel(EyeAdaptationFixture& fixture, double speed)
{
    ResetEyeAdaptation();
    fixture.EndPresent(speed);
    fixture.Write(Packed(kDark));
    Adaptation game{.speed = speed, .game = Kept(kDark)};
    double worst{}, worstGame{};
    const auto look = [&](const Sight& sight) {
        const auto seen = fixture.Look(sight).value_or(SteadyTexel{});
        const double kept = game.Next({Even(sight.room.Plain()), sight.share});
        worstGame = std::max(worstGame, StopsApart(GameLevel(fixture), kept));
        return seen;
    };
    for (int frame = 0; frame < 130; ++frame) (void)look({kDarkRoom});
    SteadyAdaptation model{game};
    constexpr std::array kRooms{
        kWindow, kStrongLamp, kNeon, kBrightSide, kDarkWall, kPartLit, kPlainRoom, kDarkRoom, kLightRoom, kLightRoom};
    // Now and then a frame takes long.
    constexpr std::array kSeconds{1.0 / 144.0, kFrame, kFrame, kFrame, kFrame, 0.3};
    const std::array shares{0.0F, kFastShare, kShare, 0.1F, 0.3F};
    std::mt19937 random(1);
    const auto pick = [&random](const auto& from) { return from[random() % from.size()]; };
    for (int view = 0; view < 60; ++view)
    {
        const Room room = pick(kRooms);
        const float share = pick(shares);
        for (auto frames = random() % 25U + 1U; frames > 0U; --frames)
        {
            const auto seen = look({room, share, pick(kSeconds)});
            const double level = model.Next({room, share, fixture.gone}, game);
            worst = std::max(worst, StopsApart(seen.level, level));
            // Within its two limits the level heads for itself.
            worst = std::max(worst, StopsApart(seen.light, std::clamp(level, room.Least(), room.Plain())));
        }
    }
    std::cout << "Steady level at " << speed << ": off by " << worst << " stops, the game's by " << worstGame << '\n';
    FO4HDR_WARP_CHECK(worst <= kStep);
    FO4HDR_WARP_CHECK(worstGame <= kStep);
}

// From the bright side of a room to neon lights in the dark and back the level keeps to the game's, which takes both for
// about as bright. A look at a dark wall on the way costs a stop at most, and the bright side's own lamp half a one.
void CheckTurns(EyeAdaptationFixture& fixture, double speed)
{
    ResetEyeAdaptation();
    fixture.EndPresent(speed);
    fixture.Write(Packed(kBrightSide.Plain()));
    // How far the level is under the game's at most, and at the end.
    const auto under = [&fixture](const Room& room, int frames) {
        std::array<double, 2> stops{};
        for (int frame = 0; frame < frames; ++frame)
        {
            const double level = fixture.Look({room})->level;
            stops[1] = std::log2((GameLevel(fixture) + 0.001) / (level + 0.001));
            stops[0] = std::max(stops[0], stops[1]);
        }
        return stops;
    };
    (void)under(kBrightSide, 130);
    FO4HDR_WARP_CHECK(under(kNeon, 150)[0] <= kStep);
    FO4HDR_WARP_CHECK(under(kBrightSide, 100)[0] <= 0.5);
    (void)under(kDarkWall, 150);
    FO4HDR_WARP_CHECK(under(kNeon, 300)[1] <= 1.0 + kStep);
    FO4HDR_WARP_CHECK(under(kBrightSide, 100)[0] <= 1.0 + 2.0 * kStep);
}

// How far some frames move the level, and the seconds that it had for it.
struct Move
{
    double stops{};
    double seconds{};
};

[[nodiscard]] Move Follow(EyeAdaptationFixture& fixture, const Sight& sight, int frames)
{
    const double before = fixture.Look({sight.room, 0.0F})->level;
    Move move;
    for (int frame = 0; frame < frames; ++frame)
    {
        move.stops = StopsApart(fixture.Look(sight)->level, before);
        move.seconds += fixture.gone;
    }
    return move;
}

// From one room into another, after so many frames in the first.
constexpr int kPaceFrames{20};
struct Change
{
    Room from;
    Room to;
    double speed{1.0};
    int settle{130};
    int frames{kPaceFrames};
};

[[nodiscard]] Move Moved(EyeAdaptationFixture& fixture, const Change& change)
{
    ResetEyeAdaptation();
    fixture.EndPresent(change.speed);
    fixture.Write(Packed(change.from.light));
    for (int frame = 0; frame < change.settle; ++frame) (void)fixture.Look({change.from});
    return Follow(fixture, {change.to, kShare, kFrame}, change.frames);
}

// So few frames never count for as long as a flash may take, also where the test is held up.
constexpr int kFlashFrames{4};

// Toward light the level goes at most three stops a second, more with a faster Speed, but no longer than a flash takes
// and not before it has settled in a new place. Toward the dark the time makes no difference.
void CheckSteadyPace(EyeAdaptationFixture& fixture)
{
    const auto check = [&fixture](const Change& change, double rate) {
        const auto move = Moved(fixture, change);
        FO4HDR_WARP_CHECK(std::abs(move.stops / move.seconds / rate - 1.0) <= 0.02);
    };
    for (const auto& room : {kPartLit, kLightRoom})
    {
        check({.from = kDarkRoom, .to = room, .frames = kFlashFrames}, 3.0);
        check({.from = kDarkRoom, .to = room, .speed = 1.5, .frames = kFlashFrames}, 4.5);
        // Half a second of it, in which that pace would take 1.5 stops.
        FO4HDR_WARP_CHECK(Moved(fixture, {.from = kDarkRoom, .to = room, .frames = 30}).stops > 2.0);
    }
    const auto game = [](double from, double to) {
        Adaptation model{.game = from};
        for (int frame = 0; frame < kPaceFrames; ++frame) (void)model.Next({Even(to)});
        return StopsApart(model.game, from);
    };
    const auto door = Moved(fixture, {.from = kDarkRoom, .to = kLightRoom, .settle = 0});
    FO4HDR_WARP_CHECK(std::abs(door.stops - game(kDark, kLight)) <= kStep);
    const auto dark = Moved(fixture, {.from = kLightRoom, .to = kDarkRoom});
    FO4HDR_WARP_CHECK(std::abs(dark.stops - game(kLight, kDark)) <= kStep);
}

// The texture ends the steps to a brighter level early. After a flash the level without it is above the light, which it
// reaches from there, and Steady Exposure's follows.
void CheckAfterFlash(EyeAdaptationFixture& fixture)
{
    constexpr Room kEvenRoom{0.1};
    (void)Moved(fixture, {.from = kDarkRoom, .to = kLightRoom, .frames = 0});
    (void)Follow(fixture, {kLightRoom, 0.3F, kFrame}, 6);
    (void)Follow(fixture, {kEvenRoom, kFastShare, kFrame}, 500);
    FO4HDR_WARP_CHECK(StopsApart(fixture.Look({kEvenRoom, 0.0F})->level, GameLevel(fixture)) <= kStep);
}

// Where the texture holds it short of the light, it is as safe from a flash as where it has arrived.
void CheckHeldShort(EyeAdaptationFixture& fixture)
{
    constexpr Room kEvenRoom{0.12};
    (void)Moved(fixture, {.from = kDarkRoom, .to = kEvenRoom, .frames = 0});
    (void)Follow(fixture, {kEvenRoom, kSlowShare, kFrame}, 80);
    FO4HDR_WARP_CHECK(StopsApart(GameLevel(fixture), kEvenRoom.light) > 1.0);
    const auto flash = Follow(fixture, {kLightRoom, kShare, kFrame}, kFlashFrames);
    FO4HDR_WARP_CHECK(flash.stops <= 3.0 * flash.seconds * 1.02);
}

// Under 100% the picture is behind, and something bright that has gone again leaves the stage before it over the light.
// The picture is on its way at its own speed all the same.
void CheckBehind(EyeAdaptationFixture& fixture)
{
    (void)Moved(fixture, {.from = kDarkWall, .to = Room{8.0}, .speed = 0.5, .frames = 18});
    const auto move = Follow(fixture, {Room{0.3}, kShare, kFrame}, 40);
    FO4HDR_WARP_CHECK(move.stops > 3.0 * move.seconds * 1.2);
}

// A pause in the middle of a rise leaves the level where it is, whatever comes into view and wherever the slider goes.
// Then it goes on by no more than the game's steps from there.
void CheckPausedRise(EyeAdaptationFixture& fixture, double from, double to)
{
    const auto paused = [&fixture](double level) {
        for (const auto& room : {kPartLit, kDarkRoom, kLightRoom, kPartLit})
            FO4HDR_WARP_CHECK(StopsApart(fixture.Look({room, 0.0F})->level, level) <= 1.0e-3);
    };
    (void)Moved(fixture, {.from = kDarkRoom, .to = kPartLit, .speed = from});
    const double level = fixture.Look({kPartLit, 0.0F})->level;
    paused(level);
    fixture.EndPresent(to);
    paused(level);
    const double step = (kPartLit.Plain() - level) * kShare * std::ceil(to);
    FO4HDR_WARP_CHECK(fixture.Look({kPartLit, kShare, kFrame})->level <= (level + step) * 1.001);
}

// It starts from the game's level, so switching it on in a menu leaves the picture as it is.
void CheckPausedStart(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    fixture.EndPresent(0.5);
    fixture.Write(Packed(kLight));
    for (const auto& room : {kDarkRoom, kNeon, kLightRoom})
        FO4HDR_WARP_CHECK(StopsApart(fixture.Look({room, 0.0F})->level, kLight) <= 1.0e-3);
}

// So does a load door, and switching it on again where Speed has kept the pass running.
void CheckSteadyStarts(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    fixture.EndPresent(0.5);
    fixture.Write(Packed(kDark));
    for (int frame = 0; frame < 130; ++frame) (void)fixture.Look({kDarkRoom});
    fixture.Write(Packed(kNeon.Plain()));
    FO4HDR_WARP_CHECK(StopsApart(fixture.Look({kNeon})->level, kNeon.Plain()) <= kStep);
    g_activeSettings.steadyExposure = false;
    fixture.EndPresent(0.5);
    for (int frame = 0; frame < 130; ++frame) FO4HDR_WARP_CHECK(!fixture.Look({kDarkRoom}));
    g_activeSettings.steadyExposure = true;
    fixture.EndPresent(0.5);
    FO4HDR_WARP_CHECK(StopsApart(fixture.Look({kDarkRoom, 0.0F})->level, kDark) <= 0.02);
}

// A tone map that reads Steady Exposure's level, or the game's, of which the menu then tells.
void CheckReads(const std::optional<SteadyTexel>& seen, bool reads)
{
    FO4HDR_WARP_CHECK(seen.has_value() == reads);
    FO4HDR_WARP_CHECK(g_steadyExposureStatus.text == (reads ? nullptr : kSteadyExposureMissingStatus.text));
}

// Only a tone map that would read the level written in this frame reads Steady Exposure's, and only where the meter
// was seen.
void CheckSteadyDraws(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    fixture.EndPresent(1.0);
    CheckReads(fixture.Look({kWindow}), true);
    // The other texture of the game's pair, and the same one in a frame whose step was left out, as at a load door.
    CheckReads(fixture.ToneMap(fixture.levels[1U - fixture.last]), false);
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), true);
    fixture.EndPresent(1.0);
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), false);
    // A step whose meter was not seen. The one after it starts again.
    (void)fixture.Step({Even(kDark)});
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), false);
    CheckReads(fixture.Look({kWindow}), true);
    g_observedPresentThread = GetCurrentThreadId() + 1U;
    FO4HDR_WARP_CHECK(!fixture.Look({kWindow}));
    g_observedPresentThread = GetCurrentThreadId();
    CheckReads(fixture.Look({kWindow}), true);
}

// Without a word in the menu where no picture is worth one, as in loading screens, and with one where the device
// refuses what it needs.
void CheckSteadyOff(EyeAdaptationFixture& fixture)
{
    g_gameplayReadyApplied = false;
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(!fixture.Look({kWindow}));
    FO4HDR_WARP_CHECK(g_steadyExposureStatus.text == nullptr);
    g_gameplayReadyApplied = true;
    g_activeSettings.steadyExposure = false;
    fixture.EndPresent(0.5);
    FO4HDR_WARP_CHECK(!fixture.Look({kWindow}));
    FO4HDR_WARP_CHECK(g_steadyExposureStatus.text == nullptr);
    g_activeSettings.steadyExposure = true;
    ResetEyeAdaptation();
    {
        const FailingDeviceCreation refusal(
            fixture.device.device.Get(), kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        fixture.EndPresent(1.0);
    }
    CheckReads(fixture.Look({kWindow}), false);
}

// In SDR the game's own tone map reads the level too.
void CheckSteadySdr(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    SetSdrModeActive(true);
    g_activeSettings = VanillaSdrSettings();
    g_activeSettings.steadyExposure = true;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(fixture.Look({kWindow}));
    FO4HDR_WARP_CHECK(fixture.record->expectedBoundShader == fixture.toneMap.Get());
    SetSdrModeActive(false);
}

}  // namespace

void VerifySteadyExposure(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    EyeAdaptationFixture fixture(native);
    g_activeSettings.steadyExposure = true;
    CheckSteadyLight(fixture);
    CheckBrokenTexels(fixture);
    for (const double speed : {0.05, 0.25, 0.5, 0.99, 1.0, 1.5, 4.0}) CheckLevel(fixture, speed);
    for (const double speed : {0.2, 0.5, 1.0}) CheckTurns(fixture, speed);
    CheckSteadyPace(fixture);
    CheckAfterFlash(fixture);
    CheckHeldShort(fixture);
    CheckBehind(fixture);
    for (const double from : {0.05, 0.5, 1.0})
        for (const double to : {0.5, 0.99, 1.0, 1.5}) CheckPausedRise(fixture, from, to);
    CheckPausedStart(fixture);
    CheckSteadyStarts(fixture);
    CheckSteadyDraws(fixture);
    CheckSteadyOff(fixture);
    CheckSteadySdr(fixture);
    std::cout << "Steady Exposure: its light and level follow their model, for the tone maps alone\n";
}

}  // namespace fo4hdr::tests::gpu
