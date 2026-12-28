// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "EyeAdaptationFixture.hpp"
#include "PresentFrame.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>

namespace fo4hdr::tests::gpu {
namespace {

// The rooms of Steady Exposure, each with something bright: a lamp, a window, both, light on more than a quarter of
// the view, and nothing that passes four times the rest.
constexpr Room kLamp{0.02, {60.0, 1, 1}};
constexpr Room kWindow{0.02, {0.5, 5, 6}};
constexpr Room kLampAndWindow{0.02, {20.0, 4, 6}, {0.4, 4, 6}};
constexpr Room kHalfLit{0.02, {0.5, 10, 12}};
constexpr Room kPlainRoom{0.1, {0.3, 5, 6}};
constexpr Room kDarkRoom{kDark};
constexpr Room kLightRoom{kLight};

// A fresh start in a menu, which takes no time: the level is the light in view at once.
void CheckLight(EyeAdaptationFixture& fixture, const Room& room)
{
    ResetEyeAdaptation();
    fixture.EndPresent(1.0);
    const auto seen = fixture.Look(room, 0.0F).value_or(SteadyTexel{});
    const double error = StopsApart(seen.light, room.Steady());
    if (error > 0.02)
        std::cerr << "Steady light " << seen.light << " for " << room.Steady() << ", " << room.Plain() << " plain\n";
    FO4HDR_WARP_CHECK(error <= 0.02);
    FO4HDR_WARP_CHECK(seen.level == seen.light);
    // Where nothing is that bright it is the game's own reading.
    if (room.Steady() == room.Plain()) FO4HDR_WARP_CHECK(StopsApart(seen.light, room.Plain()) <= 0.002);
}

void CheckSteadyLight(EyeAdaptationFixture& fixture)
{
    for (const auto& room : {kLamp, kWindow, kLampAndWindow, kHalfLit, kPlainRoom, kDarkRoom, Room{}})
        CheckLight(fixture, room);
    FO4HDR_WARP_CHECK(StopsApart(kLamp.Steady(), kLamp.Plain()) > 2.0);
    FO4HDR_WARP_CHECK(StopsApart(kWindow.Steady(), kWindow.Plain()) > 1.0);
    FO4HDR_WARP_CHECK(kHalfLit.Steady() == kHalfLit.Plain());
    FO4HDR_WARP_CHECK(kPlainRoom.Steady() == kPlainRoom.Plain());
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

// The level goes to the light in view as the game's goes to its reading, at every speed, while the game's texture keeps
// what it would have without it.
void CheckLevel(EyeAdaptationFixture& fixture, double speed)
{
    ResetEyeAdaptation();
    fixture.EndPresent(speed);
    fixture.Write(Packed(kDark));
    Adaptation game{.speed = speed, .game = Kept(kDark)};
    Adaptation model{.speed = speed, .game = kDark, .stops = std::log2(kDark + 0.001)};
    double worst{}, worstGame{};
    const auto look = [&](const Room& room) {
        const auto seen = fixture.Look(room).value_or(SteadyTexel{});
        (void)model.Next({Even(room.Steady())});
        worst = std::max(worst, StopsApart(seen.level, std::exp2(model.stops) - 0.001));
        const auto kept = ReadTexturePixels<std::uint32_t>(fixture.device, fixture.levels[fixture.last]).front();
        worstGame = std::max(worstGame, StopsApart(Unpacked(kept), game.Next({Even(room.Plain())})));
    };
    for (int frame = 0; frame < 130; ++frame) look(kDarkRoom);
    for (int frame = 0; frame < 100; ++frame) look(kWindow);
    for (int frame = 0; frame < 100; ++frame) look(kLamp);
    std::cout << "Steady level at " << speed << ": off by " << worst << " stops, the game's by " << worstGame << '\n';
    FO4HDR_WARP_CHECK(worst <= kStep);
    FO4HDR_WARP_CHECK(worstGame <= kStep);
}

// How far the level has moved after `kPaceFrames` frames of another room, after `settle` frames in the first.
constexpr double kFrame{1.0 / 60.0};
constexpr int kPaceFrames{20};
[[nodiscard]] double Moved(EyeAdaptationFixture& fixture, double speed, std::array<Room, 2> rooms, int settle)
{
    const auto& [from, to] = rooms;
    ResetEyeAdaptation();
    fixture.EndPresent(speed);
    fixture.Write(Packed(from.light));
    for (int frame = 0; frame < settle; ++frame) (void)fixture.Look(from);
    const double before = fixture.Look(from)->level;
    for (int frame = 1; frame < kPaceFrames; ++frame) (void)fixture.Look(to, kShare, kFrame);
    return StopsApart(fixture.Look(to, kShare, kFrame)->level, before);
}

// Toward light the level goes at most three stops a second, more with a faster Speed, but not before it has settled in
// a new place. Toward the dark, and while a menu pauses the game, the time makes no difference.
void CheckSteadyPace(EyeAdaptationFixture& fixture)
{
    // The test itself takes some of the time that counts.
    const auto check = [&fixture](double speed, double rate) {
        const double stops = Moved(fixture, speed, {kDarkRoom, kLightRoom}, 130) / (kFrame * kPaceFrames);
        FO4HDR_WARP_CHECK(stops > rate * 0.98);
        FO4HDR_WARP_CHECK(stops < rate * 1.2);
    };
    check(1.0, 3.0);
    check(1.5, 4.5);
    const auto game = [](double from, double to) {
        Adaptation model{.game = from};
        for (int frame = 0; frame < kPaceFrames; ++frame) (void)model.Next({Even(to)});
        return StopsApart(model.game, from);
    };
    FO4HDR_WARP_CHECK(
        std::abs(Moved(fixture, 1.0, {kDarkRoom, kLightRoom}, 0) - game(kDark, kLight)) <= kStep);
    FO4HDR_WARP_CHECK(
        std::abs(Moved(fixture, 1.0, {kLightRoom, kDarkRoom}, 130) - game(kLight, kDark)) <= kStep);
}

// A pause in the middle of a rise leaves the level where it is, whatever comes into view and wherever the slider goes.
// Then it goes on at no more than three stops a second.
void CheckPausedRise(EyeAdaptationFixture& fixture, double from, double to)
{
    const auto paused = [&fixture](double level) {
        for (const auto& room : {kLightRoom, kDarkRoom, kLightRoom})
            FO4HDR_WARP_CHECK(StopsApart(fixture.Look(room, 0.0F)->level, level) <= 1.0e-3);
    };
    (void)Moved(fixture, from, {kDarkRoom, kLightRoom}, 130);
    const double level = fixture.Look(kLightRoom, 0.0F)->level;
    paused(level);
    fixture.EndPresent(to);
    paused(level);
    for (int frame = 0; frame < kPaceFrames; ++frame) (void)fixture.Look(kLightRoom, kShare, kFrame);
    const double stops = StopsApart(fixture.Look(kLightRoom, 0.0F)->level, level);
    FO4HDR_WARP_CHECK(stops <= 3.0 * std::max(to, 1.0) * kFrame * kPaceFrames * 1.2);
}

// A start in a pause is one start: the light of its first frame.
void CheckPausedStart(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    fixture.EndPresent(0.5);
    const double level = fixture.Look(kDarkRoom, 0.0F)->level;
    FO4HDR_WARP_CHECK(fixture.Look(kLightRoom, 0.0F)->level == level);
}

// A load door brings the light of the new place at once. So does switching it on again, also where Speed has kept the
// pass running.
void CheckSteadyStarts(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    fixture.EndPresent(0.5);
    fixture.Write(Packed(kDark));
    for (int frame = 0; frame < 130; ++frame) (void)fixture.Look(kDarkRoom);
    fixture.Write(Packed(kWindow.Plain()));
    FO4HDR_WARP_CHECK(StopsApart(fixture.Look(kWindow)->level, kWindow.Steady()) <= 0.02);
    g_activeSettings.steadyExposure = false;
    fixture.EndPresent(0.5);
    for (int frame = 0; frame < 130; ++frame) FO4HDR_WARP_CHECK(!fixture.Look(kDarkRoom));
    g_activeSettings.steadyExposure = true;
    fixture.EndPresent(0.5);
    FO4HDR_WARP_CHECK(StopsApart(fixture.Look(kDarkRoom, 0.0F)->level, kDark) <= 0.02);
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
    CheckReads(fixture.Look(kWindow), true);
    // The other texture of the game's pair, and the same one in a frame whose step was left out, as at a load door.
    CheckReads(fixture.ToneMap(fixture.levels[1U - fixture.last]), false);
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), true);
    fixture.EndPresent(1.0);
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), false);
    // A step whose meter was not seen. The one after it starts again.
    (void)fixture.Step({Even(kDark)});
    CheckReads(fixture.ToneMap(fixture.levels[fixture.last]), false);
    CheckReads(fixture.Look(kWindow), true);
    g_observedPresentThread = GetCurrentThreadId() + 1U;
    FO4HDR_WARP_CHECK(!fixture.Look(kWindow));
    g_observedPresentThread = GetCurrentThreadId();
    CheckReads(fixture.Look(kWindow), true);
}

// Without a word in the menu where no picture is worth one, as in loading screens, and with one where the device
// refuses what it needs.
void CheckSteadyOff(EyeAdaptationFixture& fixture)
{
    g_gameplayReadyApplied = false;
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(!fixture.Look(kWindow));
    FO4HDR_WARP_CHECK(g_steadyExposureStatus.text == nullptr);
    g_gameplayReadyApplied = true;
    g_activeSettings.steadyExposure = false;
    fixture.EndPresent(0.5);
    FO4HDR_WARP_CHECK(!fixture.Look(kWindow));
    FO4HDR_WARP_CHECK(g_steadyExposureStatus.text == nullptr);
    g_activeSettings.steadyExposure = true;
    ResetEyeAdaptation();
    {
        const FailingDeviceCreation refusal(
            fixture.device.device.Get(), kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        fixture.EndPresent(1.0);
    }
    CheckReads(fixture.Look(kWindow), false);
}

// In SDR the game's own tone map reads the level too.
void CheckSteadySdr(EyeAdaptationFixture& fixture)
{
    ResetEyeAdaptation();
    SetSdrModeActive(true);
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    g_activeSettings.steadyExposure = true;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(fixture.Look(kWindow));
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
    for (const double speed : {0.25, 1.0, 4.0}) CheckLevel(fixture, speed);
    CheckSteadyPace(fixture);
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
