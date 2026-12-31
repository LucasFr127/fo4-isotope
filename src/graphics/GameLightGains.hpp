// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light, mist and light shaft settings that the game's own drawing applies, as the game layer reads them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <array>

namespace fo4hdr {

inline constexpr StatusMessage kLightEffectsMissingStatus{
    "Isotope could not reach the game's light effects, so Light Effects Brightness and Neon Brightness have no effect. "
    "See FO4Isotope.log.",
    StatusSeverity::warning};

inline constexpr StatusMessage kCharacterLightMissingStatus{
    "Isotope could not reach the game's light on people, so Rim Light and Fill Light have no effect. See "
    "FO4Isotope.log.",
    StatusSeverity::warning};
inline constexpr StatusMessage kCharacterLightOffStatus{
    "The game's light on people is switched off, so the Character Light settings have no effect. If Community "
    "Shaders' Subsurface Scattering is on, turn on Enable Character Lighting there. Otherwise, type cl on in the "
    "console.",
    StatusSeverity::warning};

inline constexpr StatusMessage kMistMissingStatus{
    "Isotope could not reach the game's mist, so Mist has no effect. See FO4Isotope.log.", StatusSeverity::warning};
inline constexpr StatusMessage kGodRaysMissingStatus{
    "Isotope could not reach the game's god rays, so God Rays has no effect. See FO4Isotope.log.",
    StatusSeverity::warning};

// What the game last took over for a light, or zeros before the first.
[[nodiscard]] std::array<float, 2> ReadCharacterLightStrengths() noexcept;
// At the end of Present: the settings while they shape the picture, the game's own light otherwise.
void PublishGameLightGains(const HdrSettings& active) noexcept;
// No text while the setting works or is at its default.
[[nodiscard]] StatusMessage LightEffectsStatus() noexcept;
[[nodiscard]] StatusMessage CharacterLightStatus() noexcept;
[[nodiscard]] StatusMessage MistStatus() noexcept;
[[nodiscard]] StatusMessage GodRaysStatus() noexcept;

}  // namespace fo4hdr
