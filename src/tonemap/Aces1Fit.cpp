// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "Aces1Fit.hpp"

#include "Aces1Fit.generated.hpp"

#include <algorithm>
#include <cmath>

namespace fo4hdr::aces1 {

FittedToneScale FitToneScale(double peakNits) noexcept
{
    const auto& peaks = fit::kPeaks;
    const double lowest = peaks.front().log10Peak;
    const double logPeak = std::clamp(peakNits > 0.0 ? std::log10(peakNits) : lowest, lowest, peaks.back().log10Peak);
    std::size_t low{};
    while (low + 2U < peaks.size() && logPeak > peaks[low + 1U].log10Peak) ++low;
    const auto& [lowLog10, lowCurve] = peaks[low];
    const auto& [highLog10, highCurve] = peaks[low + 1U];
    const double weight = (logPeak - lowLog10) / (highLog10 - lowLog10);
    FittedToneScale curve;
    for (std::size_t knot = 0; knot < kFitKnots; ++knot)
    {
        curve.values[knot] = std::lerp(lowCurve.values[knot], highCurve.values[knot], weight);
        curve.slopes[knot] = std::lerp(lowCurve.slopes[knot], highCurve.slopes[knot], weight);
    }
    return curve;
}

double ToneScale(double aces, const FittedToneScale& curve) noexcept
{
    // NaN and values at or below 0 take the foot.
    const double logAces = aces > 0.0 ? std::log10(aces) : kFitLowLog10;
    const double last = static_cast<double>(kFitKnots - 1U);
    const double position = std::clamp((logAces - kFitLowLog10) / kFitStepLog10, 0.0, last);
    const auto segment = std::min(static_cast<std::size_t>(position), kFitKnots - 2U);
    const double t = position - static_cast<double>(segment);
    const double t2 = t * t;
    const double t3 = t2 * t;
    const auto& [values, slopes] = curve;
    // From the segment's start, so a flat segment stays exactly flat.
    const double rise = (3.0 * t2 - 2.0 * t3) * (values[segment + 1U] - values[segment]);
    const double bend = ((t3 - 2.0 * t2 + t) * slopes[segment] + (t3 - t2) * slopes[segment + 1U]) * kFitStepLog10;
    return std::pow(10.0, values[segment] + rise + bend);
}

}  // namespace fo4hdr::aces1
