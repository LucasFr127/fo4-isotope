// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The two light settings the game's own drawing applies.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace fo4hdr::game {

// Takes the effect shader's SetupMaterial slot, where Light Effects Brightness acts.
[[nodiscard]] bool InitializeLightEffects(bool requested) noexcept;
// Finds the light the game puts on actors, whose strengths Rim Light and Fill Light change.
[[nodiscard]] bool InitializeCharacterLight(bool requested) noexcept;
// Once a frame, from an engine pass on the thread that draws.
void ApplyCharacterLight() noexcept;

namespace detail {

// Technique bits of the game's effect shader.
inline constexpr std::uint32_t kAdditiveEffect{0x20};
inline constexpr std::uint32_t kLitEffect{0x400};
inline constexpr std::uint32_t kPaletteEffect{0x2000};
inline constexpr std::uint32_t kReflectingEffect{0x80000};

// Fire, sparks, lasers and neon are added to the picture as they are. Smoke is blended, dust and fog
// beams take the scene's light, and glass reflects.
[[nodiscard]] constexpr bool GivesLight(std::uint32_t technique) noexcept
{
    return (technique & (kAdditiveEffect | kLitEffect | kReflectingEffect)) == kAdditiveEffect;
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

// One of the game's values, changed where it lies. The console can set it at any time, so a value other than
// the last one stored is the game's new own.
class ChangedValue
{
public:
    [[nodiscard]] float Change(float current, float scale, float added = 0.0F) noexcept
    {
        if (current != stored_) own_ = current;
        stored_ = own_ * scale + added;
        return stored_;
    }

private:
    float own_{};
    float stored_{std::numeric_limits<float>::quiet_NaN()};
};

// What the game starts the rim's strength with. The fill starts at 0, so its setting counts in this.
inline constexpr float kOwnRimStrength{0.02F};

// The two strengths of the game's character light, in its order: the rim's and then the fill's.
class CharacterLightStrengths
{
public:
    [[nodiscard]] std::array<float, 2> Change(
        const std::array<float, 2>& current, float rimGain, float fillGain) noexcept
    {
        return {rim_.Change(current[0], rimGain), fill_.Change(current[1], 1.0F, fillGain * kOwnRimStrength)};
    }

private:
    ChangedValue rim_;
    ChangedValue fill_;
};

}  // namespace detail
}  // namespace fo4hdr::game
