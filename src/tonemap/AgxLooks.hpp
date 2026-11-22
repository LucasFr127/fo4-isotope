// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"

// Look-specific stages for the AgX looks; Agx.cpp composes them with its
// formation.
namespace fo4hdr {

// Blender's AgX Punchy look on linear formation input: two shadow curves and a
// power in a 25-stop AgX log, before the AgX curve. Intensity in (0, 1] blends
// that log from the input to the full look. A shadow fade of 0 keeps the look;
// one in (0, 1] keeps less of its shadow curves, a tenth of them at 1, and the
// power stays.
[[nodiscard]] LinearRgb ApplyPunchyLook(
    LinearRgb formation, double intensity, double shadowFade) noexcept;

}  // namespace fo4hdr
