// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Split Tone's part of the settings' math.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

namespace fo4hdr {

// Amount 0% removes every tint, as three strengths of 0% without a brightness do.
[[nodiscard]] bool SplitToneNeutral(const SplitToneSettings& split) noexcept;
void DeriveSplitTone(const SplitToneSettings& split, HdrSettingsMath& result) noexcept;

}  // namespace fo4hdr
