// SPDX-License-Identifier: MIT
// Copyright (c) 2021 Björn Ottosson
// Upstream: bottosson/bottosson.github.io@7561fbab5c8b982020ed212aebb0b8620c44b228/posts/gamutclipping/index.html
// gamut_clip_project_to_L_cusp() and gamut_clip_preserve_chroma(), which Kinematic, Dynamic and
// 3DCF end with. Modified by FO4Isotope on 2026-12-13: see
// OklabGamutClip.cpp.
// See THIRD_PARTY_NOTICES.md for the MIT permission text.
#pragma once

#include <array>
#include <cstdint>

namespace fo4hdr::oklab {

// A gamut to fit into, in its own linear primaries with white at 1.
enum class Gamut : std::uint8_t
{
    bt709,
    bt2020
};

// Björn Ottosson's gamut clipping: a color within [0, 1], edges included, returns unchanged;
// any other moves at constant Oklab hue to the gamut's edge, from above its hue's cusp
// lightness toward it (gamut_clip_project_to_L_cusp), so a bright saturated color darkens
// instead of turning white, and from below at its own lightness (gamut_clip_preserve_chroma),
// so a dark one keeps its brightness. A near-neutral color, under 1e-5 of Oklab chroma,
// clamps. The step never moves a color outward. Within about half a degree of a blue
// primary's hue the gamut folds, so the result can sit slightly outside the gamut there and
// step by about 0.12 EV as the hue crosses the primary's.
[[nodiscard]] std::array<double, 3> ProjectToCusp(const std::array<double, 3>& rgb, Gamut gamut) noexcept;

}  // namespace fo4hdr::oklab
