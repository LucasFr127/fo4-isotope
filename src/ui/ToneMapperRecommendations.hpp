// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

namespace fo4hdr {

struct ToneMapperRecommendedRange
{
    bool available{};
    double minimum{}, maximum{}, testedPeakNits{};
};

[[nodiscard]] ToneMapperRecommendedRange GetToneMapperRecommendedRange(
    ProductionToneMapperAlgorithm algorithm, double requestedPeakNits,
    double ToneMapperParameters::* parameter) noexcept;

// The same guidance for a control of an AgX look other than Default, from that
// look's own sweep.
[[nodiscard]] ToneMapperRecommendedRange GetAgxLookRecommendedRange(
    AgxLook look, double requestedPeakNits, double AgxLookParameters::* parameter) noexcept;

// A warning for a value outside the range, or null when none is needed.
[[nodiscard]] const char* ToneMapperRecommendationStatus(
    double value, const ToneMapperRecommendedRange& range) noexcept;

} // namespace fo4hdr
