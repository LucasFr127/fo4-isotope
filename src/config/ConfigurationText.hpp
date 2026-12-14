// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The INI's text for numbers and for the base curve's points, which PluginConfiguration.cpp
// reads and writes.
#pragma once

#include "FO4Isotope/config/BasecurveSettings.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace fo4hdr {

// A number as the file holds it: every digit while precise, else the menu's 0.001 steps
// without trailing zeros; empty past fixed notation's reach.
[[nodiscard]] std::string FormatNumber(double value, bool precise);
// A finite number, a leading plus sign allowed; nullopt for anything else.
[[nodiscard]] std::optional<double> ParseNumber(std::string_view text) noexcept;
// The value its saved text reads back as, so the file and the settings agree.
[[nodiscard]] double CanonicalNumber(double value, bool precise);

// The base curve's points: Input:Output pairs in percent, separated by commas, spaces allowed,
// with every digit kept. False, leaving target as it was, for a list IsValidBasecurveCurve
// rejects.
[[nodiscard]] bool ParseBasecurveCurve(std::string_view text, BasecurveParameters& target);
[[nodiscard]] std::string FormatBasecurveCurve(const BasecurveParameters& parameters);

}  // namespace fo4hdr
