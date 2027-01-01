// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The INI's text for numbers and for the points of the base curve and the Tone Curve, which PluginConfiguration.cpp
// reads and writes, and how it compares names. The names of its choices, the ToString
// functions of PluginConfiguration.hpp, are defined beside them.
#pragma once

#include "FO4Isotope/config/BasecurveSettings.hpp"
#include "FO4Isotope/config/ToneCurveSettings.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace fo4hdr {

[[nodiscard]] constexpr char AsciiLower(char value) noexcept
{
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

[[nodiscard]] constexpr bool EqualsIgnoreCase(std::string_view left, std::string_view right) noexcept
{
    return std::ranges::equal(left, right,
        [](char first, char second) { return AsciiLower(first) == AsciiLower(second); });
}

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

// A Tone Curve's points in the same form, in the menu's 0.001 steps. False, leaving target as it was, for a list that
// IsValidToneCurve rejects or that does not end here.
[[nodiscard]] bool ParseToneCurve(std::string_view text, double endPercent, ToneCurve& target);
[[nodiscard]] std::string FormatToneCurve(const ToneCurve& curve);

}  // namespace fo4hdr
