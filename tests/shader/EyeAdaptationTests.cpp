// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "EyeAdaptationFixture.hpp"
#include "PresentFrame.hpp"
#include "HostedPresentation.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <ranges>
#include <utility>

namespace fo4hdr::tests::gpu {
namespace {

// With the settings at their defaults, the game's own step.
void CheckGame(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent(1.0);
    fixture.Write(Packed(kDark));
    double expected = Kept(kDark);
    for (int frame = 0; frame < 60; ++frame)
    {
        expected = Kept(expected + (kLight - expected) * kShare);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(kLight)}), expected) <= kStep);
    }
    FO4HDR_WARP_CHECK(StopsApart(expected, kLight) > 0.5);
}

// From a dark place into the light and back, each frame's level is the model's.
void CheckModel(EyeAdaptationFixture& fixture, double speed)
{
    fixture.EndPresent(speed);
    fixture.Write(Packed(kDark));
    Adaptation model{.speed = speed, .game = Kept(kDark)};
    double worst{};
    for (const auto& [light, frames] : {std::pair{kDark, 130}, std::pair{kLight, 200}, std::pair{kDark, 200}})
        for (int count = 0; count < frames; ++count)
        {
            const Frame frame{Uneven(light)};
            worst = std::max(worst, StopsApart(fixture.Step(frame), model.Next(frame)));
        }
    if (!(worst <= kStep)) std::cerr << "Eye adaptation at " << speed << ": off by " << worst << " stops\n";
    FO4HDR_WARP_CHECK(worst <= kStep);
}

// A settled level is the texel that the game's own step keeps, so a speed next to 100% does not step away from it.
void CheckSettled(EyeAdaptationFixture& fixture)
{
    for (const double speed : {0.05, 0.99, 1.01})
    {
        fixture.EndPresent(speed);
        for (const double level : {0.004, 0.011, 0.02, 0.07, 0.13, 0.3, 0.9, 2.1})
        {
            fixture.Write(Packed(level));
            FO4HDR_WARP_CHECK(fixture.Stay({Even(level)}, 130) == Kept(level));
        }
    }
}

// Right under 100% the picture is at most two frames behind the game, also on the way into the dark, where the
// texture's rounding makes the game faster, the more so at many frames a second.
void CheckRightUnderDefault(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent(0.99);
    for (const auto& [from, to] : {std::pair{kLight, kDark}, std::pair{kDark, kLight}})
    {
        fixture.Write(Packed(from));
        (void)fixture.Stay({Even(from)}, 130);
        std::array game{Kept(from), Kept(from), Kept(from)};
        for (int frame = 0; frame < 400; ++frame)
        {
            game = {Kept(game[0] + (to - game[0]) * kFastShare), game[0], game[1]};
            const double level = fixture.Step({Even(to), kFastShare});
            FO4HDR_WARP_CHECK(StopsApart(level, game[0]) <= StopsApart(game[2], game[0]) + 2.0 * kStep);
        }
    }
}

// Above 100% the picture goes the game's way that many times as fast and ends where the game does, also at many frames
// a second, where the texture's rounding makes the game faster into the dark and ends it far short of a brighter level.
void CheckFaster(EyeAdaptationFixture& fixture)
{
    for (const double speed : {1.1, 1.5, 2.0, 4.0})
        for (const auto& [from, to] : {std::pair{kDark, kLight}, std::pair{kLight, kDark}})
        {
            fixture.EndPresent(speed);
            fixture.Write(Packed(from));
            double game = Kept(from);
            for (double due{}; const int frame : std::views::iota(0, 300))
            {
                for (due += speed; due >= 1.0; --due) game = Kept(game + (to - game) * kSlowShare);
                const double level = fixture.Step({Even(to), kSlowShare});
                if (StopsApart(level, game) <= kStep) continue;
                std::cerr << "Eye adaptation at " << speed << ", frame " << frame << ": " << level << " for " << game
                          << '\n';
                FO4HDR_WARP_CHECK(false);
                break;
            }
        }
}

// At 5%, a second of light hardly moves a level that had settled, where the game's goes most of the way.
void CheckFlash(EyeAdaptationFixture& fixture)
{
    const auto moved = [&](double speed, double dark) {
        fixture.EndPresent(speed);
        fixture.Write(Packed(dark));
        const double before = fixture.Stay({Even(dark)}, 130);
        const double after = fixture.Stay({Even(kLight)}, 60);
        // Once the light has gone, the picture does not go on darkening.
        for (int frame = 0; frame < 60; ++frame) FO4HDR_WARP_CHECK(fixture.Step({Even(dark)}) <= after);
        return StopsApart(after, before);
    };
    FO4HDR_WARP_CHECK(moved(1.0, kDark) > 2.0);
    // The texture's steps are coarser near black, down to the smallest level it holds.
    for (const double dark : {kDark, 1.0e-3, 2.0e-5, 1.0e-6}) FO4HDR_WARP_CHECK(moved(0.05, dark) < 0.7);
}

// A new place counts at once at any speed: the game writes its reading, and the level goes on from there at the
// game's speed until it has arrived or stops short, however far off that reading was.
void CheckLoadDoor(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent(0.05);
    for (const auto& [first, light] :
        {std::pair{kLight, kDark}, std::pair{kLight, 0.1}, std::pair{kDark, kLight}, std::pair{30.0, 0.1}})
    {
        fixture.Write(Packed(0.1));
        (void)fixture.Stay({Even(0.1)}, 130);
        fixture.Write(Packed(first));
        for (double expected = Kept(first), before{}; expected != before && StopsApart(expected, light) > 0.3;)
        {
            before = std::exchange(expected, Kept(expected + (light - expected) * kShare));
            FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(light)}), expected) <= kStep);
        }
    }
    // A new place as bright as the picture already is looks like none, while the game's step was still far ahead.
    fixture.Write(Packed(kDark));
    (void)fixture.Stay({Even(kDark)}, 130);
    const double shown = fixture.Stay({Even(kLight)}, 60);
    fixture.Write(Packed(shown));
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(shown)}, 60), shown) <= kStep);
    // A menu opened on the way stops the game's step, which is no arrival.
    fixture.EndPresent(0.05);
    fixture.Write(Packed(30.0));
    double game = Kept(30.0);
    for (int frame = 0; frame < 200; ++frame)
    {
        const float share = frame / 10 == 14 ? 0.0F : kShare;
        game = Kept(game + (0.1 - game) * share);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(0.1), share}), game) <= kStep);
    }
    // A place brighter than its first reading, where the game's step stops short: the slow speed begins there, and
    // a flash counts for little.
    fixture.Write(Packed(kDark));
    const double stopped = fixture.Stay({Even(kLight), kSlowShare}, 760);
    FO4HDR_WARP_CHECK(StopsApart(stopped, kLight) > 0.5);
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(4.0), kSlowShare}, 60), stopped) < 0.3);
    // In a strobe the level never comes near what it reads, and the slow speed begins all the same.
    fixture.Write(Packed(kDark));
    double strobe{};
    for (int frame = 0; frame < 400; ++frame) strobe = fixture.Step({Even(frame % 2 == 0 ? kDark : 4.0)});
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(4.0)}, 60), strobe) < 0.3);
}

// A menu pauses the game, whose share is then 0, and with it every speed.
void CheckPause(EyeAdaptationFixture& fixture)
{
    for (const double speed : {0.05, 4.0})
    {
        fixture.EndPresent(speed);
        fixture.Write(Packed(kDark));
        (void)fixture.Stay({Even(kDark)}, 130);
        const double level = fixture.Stay({Even(kLight)}, 20);
        for (int count = 0; count < 30; ++count) FO4HDR_WARP_CHECK(fixture.Step({Even(4.0), 0.0F}) == level);
    }
}

// Moving the slider does not move the picture by itself, which a paused game shows. The level goes on from where it
// was, no faster than the slider allows, also from under 100%, where the game's step is far ahead of it.
void CheckSliderMoves(EyeAdaptationFixture& fixture)
{
    constexpr std::array kSpeeds{0.05, 0.25, 0.99, 1.0, 1.01, 4.0};
    for (const double from : kSpeeds)
        for (const double to : kSpeeds)
        {
            fixture.EndPresent(from);
            fixture.Write(Packed(kDark));
            (void)fixture.Stay({Even(kDark)}, 130);
            const double level = fixture.Stay({Even(kLight)}, 20);
            fixture.EndPresent(to);
            FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(kLight), 0.0F}), level) <= kStep);
            const double next = Adaptation{.speed = std::max(to, 1.0), .game = level}.GameStep({Even(kLight)});
            const double stepped = fixture.Step({Even(kLight)});
            FO4HDR_WARP_CHECK(StopsApart(stepped, level) <= StopsApart(next, level) + 2.0 * kStep);
            FO4HDR_WARP_CHECK(to < 1.0 || StopsApart(stepped, next) <= 2.0 * kStep);
        }
}

// Past 100% and back in a pause, a slow level is as slow as before.
void CheckSliderAndBack(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent(0.05);
    fixture.Write(Packed(kDark));
    (void)fixture.Stay({Even(kDark)}, 130);
    const double level = fixture.Stay({Even(kLight)}, 20);
    for (const double speed : {4.0, 0.05})
    {
        fixture.EndPresent(speed);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(kLight), 0.0F}, 2), level) <= kStep);
    }
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(kLight)}, 60), level) < 0.7);
}

// Texels of the meter that are no number count as 0, as in the game's step, a level that is none gives way to the
// reading. After a share that is none the next frame starts from the reading, and one past the whole way changes
// nothing. The first frame of a black picture stays black.
void CheckBrokenLevels(EyeAdaptationFixture& fixture)
{
    constexpr float kNan{std::numeric_limits<float>::quiet_NaN()};
    constexpr float kInfinity{std::numeric_limits<float>::infinity()};
    constexpr Meter kBroken{0.5F, kNan, 0.25F, kInfinity, 1.0F, 0.125F};
    constexpr std::uint32_t kPackedNan{31U << 6U | 1U};
    // Between texels, linear sampling would spread what is no number to its neighbors.
    fixture.sampler = CreateClampPointSampler(*fixture.device.device.Get());
    for (const double speed : {0.05, 4.0})
    {
        ResetEyeAdaptation();
        fixture.EndPresent(speed);
        fixture.Write(0U);
        // After a long first frame.
        FO4HDR_WARP_CHECK(fixture.Step({Even(0.0), 0.96F}) == 0.0);
        fixture.Write(kPackedNan);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= kStep);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= 2.0 * kStep);
        (void)fixture.Step({kBroken, kNan});
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= kStep);
        // More than the whole way, as a mod's adaptation speed past 100 can ask for.
        const double settled = fixture.Stay({kBroken}, 130);
        (void)fixture.Step({kBroken, 1.2F});
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), settled) <= kStep);
    }
}

// Inside another mod's query, or under its predicate, owned work could change what the mod sees or be skipped.
void CheckForeignQueries(EyeAdaptationFixture& fixture)
{
    auto& gpu = *fixture.device.device.Get();
    auto& context = *fixture.device.context.Get();
    const D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(gpu.CreateQuery(&occlusion, &query), "Create eye adaptation query");
    context.Begin(query.Get());
    FO4HDR_WARP_CHECK(!fixture.Changes());
    context.End(query.Get());

    const D3D11_QUERY_DESC anything{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    ComPtr<ID3D11Predicate> predicate;
    CheckHresult(gpu.CreatePredicate(&anything, &predicate), "Create eye adaptation predicate");
    context.Begin(predicate.Get());
    (void)fixture.Changes();
    context.End(predicate.Get());
    // The draw above was seen, so draws go on.
    context.SetPredication(predicate.Get(), FALSE);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    context.SetPredication(nullptr, FALSE);
    FO4HDR_WARP_CHECK(fixture.Changes());
}

// What only the night needs is there by day without running, so that dusk makes nothing new. A device that refuses it
// keeps the game's step, and is not asked again.
void CheckResources(EyeAdaptationFixture& fixture)
{
    const auto endPresentRefused = [&] {
        const FailingDeviceCreation refusal(
            fixture.device.device.Get(), kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        fixture.EndPresent(4.0);
    };
    ResetEyeAdaptation();
    g_outdoorSettings[1].autoExposureSpeedPercent = 400.0;
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    endPresentRefused();
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_outdoorSettings = {};
    ResetEyeAdaptation();
    endPresentRefused();
    FO4HDR_WARP_CHECK(!fixture.Changes());
    fixture.EndPresent(4.0);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    ResetEyeAdaptation();
}

// Only the game's step changes, on the thread that presents, while the settings shape the picture, in every mode.
void CheckWhenItChanges(EyeAdaptationFixture& fixture)
{
    g_activeSettings.autoExposureSpeedPercent = 400.0;
    CompletePresentFrame(true, true);
    FO4HDR_WARP_CHECK(fixture.Changes());
    const auto game = std::exchange(
        fixture.step, CreatePixelShader(*fixture.device.device.Get(), generated::test::kEyeAdaptationPs));
    FO4HDR_WARP_CHECK(!fixture.Changes());
    fixture.step = game;
    g_observedPresentThread = GetCurrentThreadId() + 1U;
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_observedPresentThread = GetCurrentThreadId();
    CheckForeignQueries(fixture);
    fixture.EndPresent(1.0);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_gameplayReadyApplied = false;
    fixture.EndPresent(4.0);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_gameplayReadyApplied = true;

    g_hostedHdrActive = true;
    const bool hostMatched = g_hostedState.matches.exchange(true);
    fixture.EndPresent(4.0);
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_hostedState.matches = hostMatched;
    g_hostedHdrActive = false;

    SetSdrModeActive(true);
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    fixture.EndPresent(4.0);
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_replacements.sdrSubstitutionDisabled = true;
    fixture.EndPresent(4.0);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    SetSdrModeActive(false);
}

}  // namespace

void VerifyEyeAdaptation(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    EyeAdaptationFixture fixture(native);
    CheckGame(fixture);
    for (const double speed : {0.05, 0.25, 1.5, 4.0}) CheckModel(fixture, speed);
    CheckSettled(fixture);
    CheckRightUnderDefault(fixture);
    CheckFaster(fixture);
    CheckFlash(fixture);
    CheckLoadDoor(fixture);
    CheckPause(fixture);
    CheckSliderMoves(fixture);
    CheckSliderAndBack(fixture);
    CheckBrokenLevels(fixture);
    CheckResources(fixture);
    CheckWhenItChanges(fixture);
    std::cout << "Eye adaptation: Speed follows its model around the game's draw\n";
}

}  // namespace fo4hdr::tests::gpu
