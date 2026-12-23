// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "NativeGradeReference.hpp"

namespace fo4hdr::tests::gpu {

double ImageControlLuminance(const NativeGradeRgb &v);

// Oklab from linear BT.709 and back, with Bjorn Ottosson's matrices, in double.
[[nodiscard]] NativeGradeRgb OklabFromBt709(const NativeGradeRgb &rgb);
[[nodiscard]] NativeGradeRgb Bt709FromOklab(const NativeGradeRgb &lab);

bool NeutralShadowContrast(double shadows, double contrast);

[[nodiscard]] NativeGradeRgb ApplyImageControlsOracle(NativeGradeRgb color, double shadows, double contrast,
                                                      double blacks);

[[nodiscard]] NativeGradeRgb ApplyVanillaGradeRemovalOracle(const NativeGradeRgb &hdr, const NativeGradeRgb &graded,
                                                            double luminanceRemoval, double colorRemoval);

}  // namespace fo4hdr::tests::gpu
