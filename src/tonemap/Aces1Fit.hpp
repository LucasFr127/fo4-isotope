// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// FO4Isotope's fit of the ACES 1.1 Output Transform tone scale (Y_MIN 0.0001, Y_MID 15,
// Y_MAX the display peak), which Kinematic and Dynamic run in HDR: a monotone
// cubic Hermite in log10 nits over log10 ACES exposure, whose knots' values and slopes
// were fitted to the tone scale's output at five peaks (Aces1Fit.generated.hpp). Each
// peak's fit minimizes the error in stops at 2001 exposures from 10^-5 to 10^5, weighting
// outputs below 0.01 nits by 0.05 and holding 0.18 at 15 nits; its values rise from the
// foot to the peak, which pins white, and each slope stays between 0 and 3 times its
// smaller neighbouring secant (Fritsch-Carlson), so every curve and every blend of two
// only rises. It stays within 0.0094 stops of the tone scale from 0.01 nits up. No Academy
// code.
#pragma once

#include <array>
#include <cstddef>

namespace fo4hdr::aces1 {

// The knots, uniform in log10 ACES exposure from -4.25 to 4.
inline constexpr std::size_t kFitKnots{11};
inline constexpr double kFitLowLog10{-4.25};
inline constexpr double kFitStepLog10{0.825};

// The curve at one peak: log10 nits and the slope in log10-log10 at each knot.
struct FittedToneScale
{
    std::array<double, kFitKnots> values{};
    std::array<double, kFitKnots> slopes{};
};

// The fitted peaks' curves blended linearly in log10 peak, which keeps them monotone;
// peaks clamp to the fitted 400-2000 nits, and one that is not positive, NaN included,
// takes 400.
[[nodiscard]] FittedToneScale FitToneScale(double peakNits) noexcept;

// ACES exposure to nits, flat outside the knots.
[[nodiscard]] double ToneScale(double aces, const FittedToneScale& curve) noexcept;

}  // namespace fo4hdr::aces1
