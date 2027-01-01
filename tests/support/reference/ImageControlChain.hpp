// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "NativeGradeReference.hpp"
#include <array>

namespace fo4hdr::tests::gpu {

// White Balance, Color Balance, the range contrasts and Contrast, Density, Saturation and
// Shadow Saturation by luminance, Split Tone and Neon Colors, with the controls left out at
// their defaults.
struct ImageControlChain
{
    // White Balance's matrix, by rows.
    std::array<NativeGradeRgb, 3> colorAdaptation{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    NativeGradeRgb slope{1, 1, 1};
    NativeGradeRgb offset{};
    NativeGradeRgb power{1, 1, 1};
    double pivot{0.18};
    double shadowContrastSlope{1};
    double highlightContrastSlope{1};
    double contrastSlope{1};
    // Preserve Color off: Contrast takes each channel.
    bool contrastPerChannel{};
    double saturation{1};
    double shadowSaturation{1};
    double filmSaturation{};
    double densityExponent{1};
    bool densityPreserveLuminance{};
    double splitTonePivot{0.18};
    // -1 to 1: the crossover spans 4 * 2^smoothness stops.
    double splitToneSmoothness{};
    bool splitTonePreserveLuminance{};
    // The gains' luminances are the tints' strengths.
    bool splitToneColorize{};
    NativeGradeRgb splitToneShadowGain{1, 1, 1};
    NativeGradeRgb splitToneMidtoneGain{1, 1, 1};
    NativeGradeRgb splitToneHighlightGain{1, 1, 1};
    // Stops the shadow edge moves up, the midtone tint ends from the pivot and the highlight
    // edge moves down.
    std::array<double, 3> splitToneReach{0, 2, 0};
    // The stops that each tint adds, shadows first.
    NativeGradeRgb splitToneBrightness{};
    double neonColors{};
};

// Every step of the chain away from neutral, at values the shaders' float lanes hold
// exactly, so moving a step out of the shaders' order changes the result.
[[nodiscard]] ImageControlChain CombinedImageControlChain();

// The chain in the shaders' order, in double precision.
[[nodiscard]] NativeGradeRgb ApplyImageControlChain(NativeGradeRgb color, const ImageControlChain &chain);

}  // namespace fo4hdr::tests::gpu
