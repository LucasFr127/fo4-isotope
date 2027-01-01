// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light settings that the game's own drawing applies, and Mist, whose sheets it draws with the same
// shader as its lights.
#pragma once

#include "ChangedValue.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace fo4hdr::game {

// Takes the effect shader's SetupMaterial slot, where Light Effects Brightness and Mist act.
[[nodiscard]] bool InitializeLightEffects(bool requested) noexcept;
// Takes the light shader's SetupGeometry slot, where Rim Light and Fill Light change the strengths of the light the
// game puts on actors.
[[nodiscard]] bool InitializeCharacterLight(bool requested) noexcept;
// Takes the effect shader's SetupGeometry slot, to tell the renderer how far a neon tube is, which part of the picture
// it lies in and which neon only its name tells from other effects.
[[nodiscard]] bool InitializeEffectDistance(bool requested) noexcept;
// Once a frame, from an engine pass on the thread that draws: whether the game draws that light.
void ObserveCharacterLight() noexcept;
// Behind a book or a lock the game draws the scene once and then only shows that picture, for which the light settings
// have no surfaces. While one of them is on, it draws the scene there as behind its pause menu. Only for the tone map's
// pass: when the later effects start, the game has settled which of them is the last and fills the screen.
void DrawSceneBehindMenus() noexcept;

namespace detail {

// Technique bits of the game's effect shader.
inline constexpr std::uint32_t kVertexColorEffect{0x1};
inline constexpr std::uint32_t kTexturedEffect{0x4};
inline constexpr std::uint32_t kAdditiveEffect{0x20};
// Fire, frost and the like over a lit mesh, such as a creature. That draw keeps the mesh's own material, which holds
// other things where an effect's has its color and the path of its texture.
inline constexpr std::uint32_t kOverlayEffect{0x200};
inline constexpr std::uint32_t kLitEffect{0x400};
inline constexpr std::uint32_t kSoftEffect{0x1000};
inline constexpr std::uint32_t kPaletteEffect{0x2000};
inline constexpr std::uint32_t kReflectingEffect{0x80000};
// Skinned meshes, the sky, decals and merged meshes, for which the pixel shader is the same.
inline constexpr std::uint32_t kPlacedEffect{0x2U | 0x40000U | 0x10000000U | 0x20000000U};

// Fire, sparks, lasers and neon are added to the picture as they are. Smoke is blended, dust and fog
// beams take the scene's light, and glass reflects.
[[nodiscard]] constexpr bool GivesLight(std::uint32_t technique) noexcept
{
    return (technique & (kAdditiveEffect | kOverlayEffect | kLitEffect | kReflectingEffect)) == kAdditiveEffect;
}

// Whether an effect is lit by the scene and fades out where it cuts into something, as mist is. So are smoke and dust,
// which only their textures tell from it.
[[nodiscard]] constexpr bool MayBeMist(std::uint32_t technique) noexcept
{
    return (technique & (kOverlayEffect | kLitEffect | kSoftEffect | kReflectingEffect)) == (kLitEffect | kSoftEffect);
}

inline constexpr auto kSmallLetter = [](char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
};

[[nodiscard]] inline bool NamesMist(std::string_view texture) noexcept
{
    constexpr std::string_view name{"mist"};
    return !std::ranges::search(texture, name, {}, kSmallLetter).empty();
}

// Where the name stands that may tell an effect as neon. Without a texture it is the material's, or the mesh's where
// that has no material of its own.
enum class NeonName : std::uint8_t
{
    none,
    texture,
    material
};

[[nodiscard]] constexpr NeonName NeonNameOf(std::uint32_t technique) noexcept
{
    if (!GivesLight(technique)) return NeonName::none;
    return (technique & kTexturedEffect) != 0 ? NeonName::texture : NeonName::material;
}

// Which of the game's neon tube shaders it draws the effect with, in the order of RuntimeProfile::neonTubeShaderHashes.
// No other of its effect shaders has these techniques, and another mod's version of one keeps the technique.
[[nodiscard]] constexpr std::optional<std::size_t> NeonShaderOf(std::uint32_t technique) noexcept
{
    constexpr std::uint32_t kKinds = kVertexColorEffect | kTexturedEffect;
    if ((technique & ~(kPlacedEffect | kKinds)) != kAdditiveEffect) return std::nullopt;
    return ((technique & kTexturedEffect) != 0 ? 2U : 0U) + ((technique & kVertexColorEffect) != 0 ? 1U : 0U);
}

struct NamedNeon
{
    // The end of that name in small letters.
    std::string_view name;
    // In game units, full shading up to three quarters of it. Every draw costs two more up to the distance at which
    // this width is too thin to shade, so the many letters of a settlement keep the usual one.
    float widestTube{};
};

// The workshop's neon letters, Power Noodles in Diamond City, Fiddler's Green and the jukebox. The first three share
// their shader with flames and lamp glow, and the last has wider tubes than any other neon. Then the game's materials
// for its other signs, whose strokes are wider than the usual limit where they meet and seen from aside.
inline constexpr std::array kNamedNeon{NamedNeon{"neonletterkit01_d.dds", 2.6F},
    NamedNeon{"dmndsignpowernoodles01_d.dds", 6.0F}, NamedNeon{"fiddlersgreensign01_d.dds", 6.0F},
    NamedNeon{"wes_jukebox:4", 6.0F}, NamedNeon{"neonred01.bgem", 3.6F}, NamedNeon{"neonreddim01.bgem", 3.6F},
    NamedNeon{"neonblue01.bgem", 3.6F}, NamedNeon{"neonbluedim01.bgem", 3.6F}};

// The widest tube of the neon with this name, or 0 for any other effect.
[[nodiscard]] constexpr float NamedTubeWidth(std::string_view name) noexcept
{
    for (const auto& neon : kNamedNeon)
        if (name.size() >= neon.name.size() &&
            std::ranges::equal(name.substr(name.size() - neon.name.size()), neon.name, {}, kSmallLetter))
            return neon.widestTube;
    return 0.0F;
}

// An opacity past 1 would take away more than all of what lies behind.
[[nodiscard]] inline float MistOpacity(float own, float gain) noexcept
{
    return (std::min)(own * gain, (std::max)(own, 1.0F));
}

// How many times brighter an effect of this peak gets. Up to white paper's brightness, 1, nothing
// changes, because dust and faint glows are drawn like light too. From 2 the gain is whole. An effect the
// game animates must not grow darker while the game makes it brighter, so a gain under 1 stops at 1.
[[nodiscard]] inline float LightChange(float peak, float gain) noexcept
{
    if (!(peak > 1.0F)) return 1.0F;
    if (gain < 1.0F) return (std::max)(gain, 1.0F / peak);
    return std::lerp(1.0F, gain, (std::min)(peak - 1.0F, 1.0F));
}

struct EffectColor
{
    std::array<float, 3> color{};
    float scale{};
};

// The color scale that draws the effect this much brighter. The game decodes color and scale together at
// gamma 2.2, but multiplies a palette's decoded color by the scale as it is.
[[nodiscard]] inline float LightEffectScale(std::uint32_t technique, const EffectColor& effect, float gain) noexcept
{
    const bool palette = (technique & kPaletteEffect) != 0;
    const float strongest = palette ? 1.0F : std::ranges::max(effect.color);
    const float exponent = palette ? 1.0F : 2.2F;
    const float change = LightChange(std::pow(strongest * effect.scale, exponent), gain);
    return effect.scale * std::pow(change, 1.0F / exponent);
}

// What the game starts the rim's strength with. The fill starts at 0, so its setting counts in this.
inline constexpr float kOwnRimStrength{0.02F};

// The two strengths of the game's character light, in its order: the rim's and then the fill's.
using CharacterLightStrengths = std::array<float, 2>;

[[nodiscard]] constexpr CharacterLightStrengths ChangeStrengths(
    const CharacterLightStrengths& own, float rimGain, float fillGain) noexcept
{
    return {own[0] * rimGain, own[1] + fillGain * kOwnRimStrength};
}

// Has the game take over the changed strengths from where its own lie. Its console and other mods set them there too,
// so its own are back after the call.
template <class TakeOver>
void LendStrengths(CharacterLightStrengths& stored, const CharacterLightStrengths& changed, TakeOver takeOver)
{
    const auto own = std::exchange(stored, changed);
    takeOver();
    stored = own;
}

// Whether the game may show a picture of the scene behind some menus instead of drawing it.
class SceneFreeze
{
public:
    struct Step
    {
        bool allowed;
        // What to add to the game's count of reasons against temporal anti-aliasing. It has none behind its picture,
        // where that would shift and blur the page or the lock, too.
        int unsmoothed;
    };
    [[nodiscard]] Step Change(bool current, bool drawn) noexcept
    {
        const bool own = allowed_.Own(current);
        const bool held = std::exchange(held_, own && drawn);
        return {allowed_.Store(own && !drawn), held_ - held};
    }

private:
    ChangedValue<bool> allowed_;
    bool held_{};
};

}  // namespace detail
}  // namespace fo4hdr::game
