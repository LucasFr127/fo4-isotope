// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "GameLights.hpp"
#include "GodRays.hpp"
#include "IdlePasses.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace fo4hdr::tests {
namespace {

using namespace game::detail;

constexpr std::uint32_t kTextured{0x2};  // Any bit the rule does not read.

// The brightness the game's effect shader draws for a strongest color of 1: its own decode, written out again.
[[nodiscard]] double DrawnPeak(std::uint32_t technique, const EffectColor& effect)
{
    if ((technique & kPaletteEffect) != 0) return effect.scale;
    return std::pow(static_cast<double>(effect.color[1]) * effect.scale, 2.2);
}

void CheckWhatGivesLight()
{
    FO4HDR_CHECK(GivesLight(kAdditiveEffect) && GivesLight(kAdditiveEffect | kPaletteEffect | kTextured));
    // Fire over a creature is additive, too, but its material is the creature's.
    FO4HDR_CHECK(!GivesLight(kAdditiveEffect | kTexturedEffect | kOverlayEffect));
    // Smoke, a lit fog beam, glass and no effect at all.
    for (const auto technique : {kTextured, kAdditiveEffect | kLitEffect, kAdditiveEffect | kReflectingEffect, 0U})
        FO4HDR_CHECK(!GivesLight(technique));
}

// The gain reaches the drawn picture whole from a peak of 2, in part from 1 and not below it, with and
// without a palette.
void CheckEffectScale()
{
    struct Case
    {
        double peak;
        double expected;
    };
    for (const auto technique : {kAdditiveEffect, kAdditiveEffect | kPaletteEffect})
    {
        const bool palette = (technique & kPaletteEffect) != 0;
        const auto check = [&](float gain, const Case& effect) {
            const auto scale = [&](double peak) {
                return static_cast<float>(palette ? peak : std::pow(peak, 1.0 / 2.2) / 0.5);
            };
            EffectColor color{{0.1F, 0.5F, 0.25F}, scale(effect.peak)};
            color.scale = LightEffectScale(technique, color, gain);
            FO4HDR_CHECK(std::abs(DrawnPeak(technique, color) / effect.expected - 1.0) < 1.0e-4);
        };
        for (const auto& effect : {Case{0.5, 0.5}, Case{1.0, 1.0}, Case{1.5, 3.0}, Case{2.0, 6.0}, Case{20.0, 60.0}})
            check(3.0F, effect);
        // Dimming stops at white paper's brightness, so no effect falls under a weaker one.
        for (const auto& effect : {Case{0.5, 0.5}, Case{1.5, 1.0}, Case{4.0, 1.0}, Case{20.0, 5.0}})
            check(0.25F, effect);
        check(0.0F, {20.0, 1.0});
    }
}

void CheckOddEffects()
{
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const EffectColor dark{{0.0F, 0.0F, 0.0F}, 8.0F}, negative{{0.5F, 0.5F, 0.5F}, -4.0F};
    FO4HDR_CHECK(LightEffectScale(kAdditiveEffect, dark, 4.0F) == 8.0F);
    FO4HDR_CHECK(LightEffectScale(kAdditiveEffect, negative, 4.0F) == -4.0F);
    FO4HDR_CHECK(LightEffectScale(kAdditiveEffect, {{1.0F, 1.0F, 1.0F}, infinity}, 0.5F) == infinity);
    FO4HDR_CHECK(LightEffectScale(kAdditiveEffect, {{1.0F, 1.0F, 1.0F}, 7.25F}, 1.0F) == 7.25F);
}

// The console may change the game's value at any time; the setting then changes the new one, and its default
// gives the game's own back.
void CheckChangedValue()
{
    ChangedValue<float> value;
    float game = 0.02F;
    const auto frame = [&](float scale) { game = value.Next(game, [scale](float own) { return own * scale; }); };
    frame(1.0F);
    FO4HDR_CHECK(game == 0.02F);
    frame(0.5F);
    frame(0.5F);
    FO4HDR_CHECK(game == 0.01F);
    frame(0.0F);
    FO4HDR_CHECK(game == 0.0F);
    frame(2.0F);
    FO4HDR_CHECK(game == 0.04F);
    game = 0.5F;
    frame(2.0F);
    FO4HDR_CHECK(game == 1.0F);
    frame(1.0F);
    FO4HDR_CHECK(game == 0.5F);

    // A value the game leaves at 0 has nothing to scale.
    ChangedValue<float> fill;
    game = 0.0F;
    const auto fillFrame = [&](float added) { game = fill.Next(game, [added](float own) { return own + added; }); };
    fillFrame(0.01F);
    fillFrame(0.01F);
    FO4HDR_CHECK(game == 0.01F);
    game = 0.25F;
    fillFrame(0.5F);
    FO4HDR_CHECK(game == 0.75F);
    fillFrame(0.0F);
    FO4HDR_CHECK(game == 0.25F);
}

// The game keeps the rim's strength before the fill's. The settings must not change places, and they work on what the
// console or another mod has set.
void CheckCharacterLightStrengths()
{
    constexpr CharacterLightStrengths own{0.02F, 0.0F};
    FO4HDR_CHECK((ChangeStrengths(own, 4.0F, 0.0F) == CharacterLightStrengths{0.08F, 0.0F}));
    FO4HDR_CHECK((ChangeStrengths(own, 0.0F, 2.0F) == CharacterLightStrengths{0.0F, 0.04F}));
    FO4HDR_CHECK(ChangeStrengths(own, 1.0F, 0.0F) == own);
    FO4HDR_CHECK((ChangeStrengths({0.04F, 0.01F}, 2.0F, 0.5F) == CharacterLightStrengths{0.08F, 0.02F}));
}

// Every light takes over the same strengths, and the game's own are back after each.
void CheckLentStrengths()
{
    CharacterLightStrengths stored{0.02F, 0.0F};
    for (int light = 0; light < 3; ++light)
    {
        CharacterLightStrengths taken{};
        LendStrengths(stored, ChangeStrengths(stored, 4.0F, 1.0F), [&] { taken = stored; });
        FO4HDR_CHECK((taken == CharacterLightStrengths{0.08F, 0.02F}));
        FO4HDR_CHECK((stored == CharacterLightStrengths{0.02F, 0.0F}));
    }
}

// The game may freeze the scene behind a book only while no setting needs it drawn, and then as the player had it. Drawn
// in place of the game's picture, the scene goes without anti-aliasing. Where the player's INI file has it drawn, it is
// the game's own.
void CheckSceneFreeze()
{
    // The game's setting, and how many reasons against anti-aliasing were added.
    using Game = std::pair<bool, int>;
    for (const bool players : {true, false})
    {
        SceneFreeze freeze;
        Game game{players, 0};
        const auto frame = [&](bool drawn) {
            const auto step = freeze.Change(game.first, drawn);
            return game = {step.allowed, game.second + step.unsmoothed};
        };
        const Game own{game};
        const Game held{false, players ? 1 : 0};
        FO4HDR_CHECK(frame(false) == own);
        FO4HDR_CHECK(frame(true) == held);
        FO4HDR_CHECK(frame(true) == held);
        FO4HDR_CHECK(frame(false) == own);
        // The console can switch it on at any time.
        (void)frame(true);
        game.first = true;
        FO4HDR_CHECK(frame(true) == Game(false, 1));
        FO4HDR_CHECK(frame(false) == Game(true, 0));
    }
}

// Mist is lit and soft, and its texture has it in the name.
void CheckMist()
{
    constexpr auto mist = kLitEffect | kSoftEffect | kTextured;
    FO4HDR_CHECK(MayBeMist(mist) && MayBeMist(mist | kPaletteEffect) && MayBeMist(mist | kAdditiveEffect));
    for (const auto technique : {kLitEffect, kSoftEffect, kAdditiveEffect | kSoftEffect, mist | kReflectingEffect,
             mist | kOverlayEffect, 0U})
        FO4HDR_CHECK(!MayBeMist(technique));
    for (const auto* texture : {"textures\\effects\\MistRolling01_d.dds", "mist", "Data/Textures/FXgroundMIST.dds"})
        FO4HDR_CHECK(NamesMist(texture));
    for (const auto* texture : {"textures\\effects\\smoke01.dds", "", "mis"}) FO4HDR_CHECK(!NamesMist(texture));
    // Denser mist hides no more than everything, unless the game's own number asks for it.
    FO4HDR_CHECK(MistOpacity(0.4F, 0.0F) == 0.0F && MistOpacity(0.4F, 2.0F) == 0.8F);
    FO4HDR_CHECK(MistOpacity(0.8F, 2.0F) == 1.0F);
    FO4HDR_CHECK(MistOpacity(1.5F, 2.0F) == 1.5F && MistOpacity(1.5F, 0.5F) == 0.75F);
}

// Four signs are told by their texture's file, in any folder and either case, or by their mesh.
void CheckNamedNeon()
{
    for (const auto* name : {"textures\\Architecture\\DiamondCity\\DmndSignPowerNoodles01_d.dds",
             "SetDressing/FiddersGreenSign/FIDDLERSGREENSIGN01_D.DDS", "WES_Jukebox:4"})
        FO4HDR_CHECK(NamedTubeWidth(name) == 6.0F);
    FO4HDR_CHECK(NamedTubeWidth("DLC02/SetDressing/Workshop/NeonSignage/NeonLetterKit01_d.dds") == 2.6F);
    for (const auto* name : {"", "textures\\effects\\GlowSoft01.dds", "WES_Jukebox:3", "NeonLetterKit01_n.dds",
             "kit01_d.dds", "neonletterkit01_d.dds.bak"})
        FO4HDR_CHECK(NamedTubeWidth(name) == 0.0F);
}

// The numbers are the game's own: 0x24 and 0x25 draw the signs with a texture, 0x21 the jukebox.
void CheckWhereNeonIsNamed()
{
    constexpr std::uint32_t skinned{0x2}, merged{0x20000000};
    for (const std::uint32_t technique : {0x24U, 0x25U, 0x24U | skinned, 0x25U | merged})
        FO4HDR_CHECK(NeonNameOf(technique) == NeonName::texture);
    for (const std::uint32_t technique : {0x20U, 0x21U, 0x21U | merged})
        FO4HDR_CHECK(NeonNameOf(technique) == NeonName::mesh);
    // Effects over a creature or an object, then smoke, a lit effect, glass and none.
    for (const std::uint32_t technique :
        {0x204U, 0x224U, 0x225U, 0x226U, 0x624U, 0x20000224U, 0x4U, 0x424U, 0x80024U, 0U})
        FO4HDR_CHECK(NeonNameOf(technique) == NeonName::none);
}

// Only the strength of the game's description changes, and only in the copy.
void CheckGodRays()
{
    GodRaysLook own{.first = {1.0F, 2.0F, 3.0F}, .strength = 4.0F};
    own.rest.fill(5.0F);
    const auto stronger = ChangeGodRays(&own, 2.5F);
    FO4HDR_CHECK(stronger.first == own.first && stronger.strength == 10.0F && stronger.rest == own.rest);
    FO4HDR_CHECK(own.strength == 4.0F);
    // At 0% nothing is drawn, except into the image of a mod that passes its blending.
    FO4HDR_CHECK(CanSkipGodRays(0.0F, nullptr) && !CanSkipGodRays(0.0F, &own));
    FO4HDR_CHECK(!CanSkipGodRays(0.01F, nullptr) && !CanSkipGodRays(1.0F, nullptr));
    FO4HDR_CHECK(ChangeGodRays(&own, 0.0F).strength == 0.0F);
}

// Only one kind of depth of field blurs the distance alone, whatever else its number holds, and none under water.
void CheckDistanceBlurMode()
{
    for (int number = 0; number < 64; ++number)
    {
        FO4HDR_CHECK(BlursDistanceAlone(static_cast<float>(number), false) == (number % 4 == 2));
        FO4HDR_CHECK(!BlursDistanceAlone(static_cast<float>(number), true));
    }
}

// The picture's width at the nearest point of a ball, for cameras turned about the vertical axis. A ball that
// reaches the camera has none, and a parallel view the same everywhere.
void CheckNearestViewWidth()
{
    constexpr float kHalfWidth{0.84F};
    for (const float turn : {0.0F, 0.7F, 2.5F})
    {
        const std::array<float, 3> right{std::cos(turn), std::sin(turn), 0.0F}, ahead{-right[1], right[0], 0.0F};
        ViewProjection matrix{};
        for (std::size_t axis = 0; axis < 3; ++axis)
            matrix[axis] = {right[axis] / kHalfWidth, axis == 2 ? 1.8F : 0.0F, ahead[axis], ahead[axis]};
        matrix[3][2] = -15.0F;
        const auto at = [&](float aside, float distance) {
            return std::array{aside * right[0] + distance * ahead[0], aside * right[1] + distance * ahead[1], 40.0F};
        };
        const auto width = NearestViewWidth(matrix, at(300.0F, 1100.0F), 100.0F);
        FO4HDR_CHECK(std::abs(width / (2.0F * kHalfWidth * 1000.0F) - 1.0F) < 1.0e-5F);
        FO4HDR_CHECK(NearestViewWidth(matrix, at(0.0F, 90.0F), 100.0F) == 0.0F);
        FO4HDR_CHECK(NearestViewWidth(matrix, at(0.0F, -900.0F), 100.0F) == 0.0F);
    }
    ViewProjection parallel{};
    parallel[0][0] = 0.01F;
    parallel[3][3] = 1.0F;
    FO4HDR_CHECK(std::abs(NearestViewWidth(parallel, {5.0F, 900.0F, 2.0F}, 100.0F) - 200.0F) < 1.0e-3F);
}

}  // namespace

void RunGameLightsTests()
{
    CheckWhatGivesLight();
    CheckEffectScale();
    CheckOddEffects();
    CheckChangedValue();
    CheckCharacterLightStrengths();
    CheckLentStrengths();
    CheckSceneFreeze();
    CheckMist();
    CheckNamedNeon();
    CheckWhereNeonIsNamed();
    CheckGodRays();
    CheckDistanceBlurMode();
    CheckNearestViewWidth();
}

}  // namespace fo4hdr::tests
