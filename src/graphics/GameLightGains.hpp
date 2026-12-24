// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light settings the game's own drawing applies, as the game layer reads them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

namespace fo4hdr {

inline constexpr StatusMessage kLightEffectsMissingStatus{
    "Isotope could not hook the game's effects, so Light Effects Brightness does nothing. The log says why.",
    StatusSeverity::warning};

// At the end of Present: the settings while they shape the picture, the game's own light otherwise.
void PublishGameLightGains(const HdrSettings& active) noexcept;
// No text while Light Effects Brightness works or is at its default.
[[nodiscard]] StatusMessage LightEffectsStatus() noexcept;

}  // namespace fo4hdr
