// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings of the sky, the fog and the water on their way to the game's own sky, as the game layer reads them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

namespace fo4hdr {

inline constexpr StatusMessage kSkyMissingStatus{
    "Isotope could not reach the game's sky, so the settings on this page have no effect. FO4Isotope.log says why.",
    StatusSeverity::warning};

inline constexpr StatusMessage kFogMissingStatus{
    "Isotope could not reach the game's fog, so only Mist and God Rays work on this page. FO4Isotope.log says why.",
    StatusSeverity::warning};
inline constexpr StatusMessage kSunGlowMissingStatus{
    "Isotope could not reach the game's sun glow, so Sun Glow has no effect. FO4Isotope.log says why.",
    StatusSeverity::warning};

// At the end of Present: the settings while they shape the picture, the game's own colors otherwise.
void PublishSkyChanges(const HdrSettings& active) noexcept;
// No text while the settings work or are at their defaults.
[[nodiscard]] StatusMessage SkyStatus() noexcept;
[[nodiscard]] StatusMessage FogStatus() noexcept;
[[nodiscard]] StatusMessage SunGlowStatus() noexcept;

}  // namespace fo4hdr
