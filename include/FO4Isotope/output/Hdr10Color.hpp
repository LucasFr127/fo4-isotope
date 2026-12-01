// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <cstdint>

namespace fo4hdr {

inline constexpr double kSceneReferenceWhiteNits = 203.0;
// The operator LUTs are qualified across this range. AgX's +0.5 EV
// Middle Gray also needs more than 203 * sqrt(2), about 287 nits.
inline constexpr double kMinimumDisplayPeakNits = 400.0;
inline constexpr double kMaximumDisplayPeakNits = 2000.0;
// Menu & HUD White and Video White share these bounds; settings also keep both
// at or below the peak.
inline constexpr double kMinimumUiPaperWhiteNits = 80.0;
inline constexpr double kMaximumUiPaperWhiteNits = 500.0;


struct LinearRgb
{
    double red{};
    double green{};
    double blue{};
};

// D65 linear-light primary transforms. The inverse also converts SDR operator
// tables to BT.709.
[[nodiscard]] LinearRgb ConvertBt709ToBt2020(
    LinearRgb value) noexcept;
[[nodiscard]] LinearRgb ConvertBt2020ToBt709(
    LinearRgb value) noexcept;

// Contains each absolute linear BT.2020 channel to [0, displayPeakNits] at the
// physical display boundary. Display peaks outside (0, 10000] fail to black.
[[nodiscard]] LinearRgb ContainBt2020Nits(
    LinearRgb value,
    double displayPeakNits) noexcept;

// The scene format of a hosting presenter: signed gamma 2.2 with BT.709
// primaries, where 1.0 is the host's paper white. An invalid paper white gives
// black; NaN channels become zero. Containment contracts chroma about BT.709
// luminance until no channel is negative, for a target that cannot store
// negative values.
[[nodiscard]] LinearRgb EncodeHostedScene(
    LinearRgb bt2020Nits, double hostPaperWhiteNits, bool containBt709) noexcept;

// SMPTE ST 2084 maps absolute luminance in [0, 10000] nits to [0, 1]. The
// final output boundary clamps only this encoded result, never the FP16 scene.
[[nodiscard]] double EncodeSt2084Pq(double nits) noexcept;
[[nodiscard]] LinearRgb EncodeSt2084Pq(LinearRgb nits) noexcept;

// BT.2124 potential visibility metric for absolute linear BT.2020 nits.
// Invalid channels outside finite [0, 10000] return positive infinity.
[[nodiscard]] double DeltaEItpBt2020Nits(
    LinearRgb reference, LinearRgb candidate) noexcept;

[[nodiscard]] std::uint16_t QuantizeR10Unorm(double encoded) noexcept;
[[nodiscard]] double NormalizeR10Unorm(std::uint16_t code) noexcept;

}  // namespace fo4hdr
