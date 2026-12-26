// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light, mist and light shaft settings that the game's own drawing applies, as the game layer reads them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

namespace fo4hdr {

inline constexpr StatusMessage kLightEffectsMissingStatus{
    "Isotope could not hook the game's effects, so Light Effects Brightness does nothing. The log says why.",
    StatusSeverity::warning};

inline constexpr StatusMessage kCharacterLightMissingStatus{
    "Isotope could not reach the game's light on people, so Rim Light and Fill Light do nothing. The log says why.",
    StatusSeverity::warning};
inline constexpr StatusMessage kCharacterLightOffStatus{
    "The game's light on people is switched off, so the Character Light settings do nothing. Type cl on in the "
    "console to switch it on.",
    StatusSeverity::warning};

inline constexpr StatusMessage kMistMissingStatus{
    "Isotope could not hook the game's effects, so Mist does nothing. The log says why.", StatusSeverity::warning};
inline constexpr StatusMessage kGodRaysMissingStatus{
    "Isotope could not hook the game's god rays, so God Rays does nothing. The log says why.",
    StatusSeverity::warning};

// At the end of Present: the settings while they shape the picture, the game's own light otherwise.
void PublishGameLightGains(const HdrSettings& active) noexcept;
// No text while the setting works or is at its default.
[[nodiscard]] StatusMessage LightEffectsStatus() noexcept;
[[nodiscard]] StatusMessage CharacterLightStatus() noexcept;
[[nodiscard]] StatusMessage MistStatus() noexcept;
[[nodiscard]] StatusMessage GodRaysStatus() noexcept;

}  // namespace fo4hdr
