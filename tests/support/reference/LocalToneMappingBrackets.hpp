// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets in double precision, as
// LocalToneMappingStatistics.hlsli records the regions and LocalToneMappingMeasure.cs.hlsl
// turns them into the reach of the next frame's exposures, following its measurements.
#pragma once

#include "LocalToneMappingReference.hpp"

#include <vector>

namespace fo4hdr::tests::gpu {

struct LocalToneMappingBracketConstants {
    int bins = 256;
    // Eighth-stop bins of stops from mid grey, from 16 stops under it.
    double binLow = -16.0;
    double binWidth = 0.125;
    double midGrey = 0.18;
    // A bracket opens only for regions more than this many stops from mid grey.
    double band = 0.75;
    // The darkest share of the regions that sets the shadow reach.
    double darkShare = 0.02;
    double maxShadowEv = 4.0;
    double maxHighlightEv = 6.0;
    // Seconds over which the reach follows its measurements.
    double reachSeconds = 0.25;
    // The side of a tile in base texels, and the tiles over which a tile's highlight reach
    // falls to nothing.
    int tileTexels = 16;
    int reachTiles = 12;
};

// How far the exposures reach, in stops: the shadow exposure's for the frame, and the
// highlight exposure's per tile of base texels.
struct LocalToneMappingBrackets {
    double shadowEv = 0.0;
    LocalToneMappingPlane highlightEv;
};

// The regions, 2x2 base texels each: counts per bin, and the brightest mean per tile.
struct LocalToneMappingRegions {
    std::vector<int> counts;
    LocalToneMappingPlane brightest;
};

[[nodiscard]] LocalToneMappingRegions LocalToneMappingRecordRegions(const LocalToneMappingPlane &base,
                                                                    const LocalToneMappingBracketConstants &constants);
// The reach a frame's regions measure, each capped by its setting: the shadow reach from the
// darkest share, and per tile the largest highlight reach round it, each less the cap over
// `reachTiles` tiles of distance.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingMeasure(const LocalToneMappingRegions &regions,
                                                               const LocalToneMappingSettings &caps,
                                                               const LocalToneMappingBracketConstants &constants);
// One reach for every tile of a base, as before the first measurement.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingUniformReach(LocalToneMappingSize base, double shadowEv,
                                                                    double highlightEv,
                                                                    const LocalToneMappingBracketConstants &constants);
// How far a measurement moves the stored reach `seconds` after the last; with no time
// between them, as after a restart, it replaces it.
[[nodiscard]] double LocalToneMappingReachBlend(double seconds, const LocalToneMappingBracketConstants &constants);
// The stored reach moved toward a measurement by `blend`.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingFollowReach(const LocalToneMappingBrackets &stored,
                                                                   const LocalToneMappingBrackets &measured,
                                                                   double blend);
// The highlight reach at each base texel, between the centres of its four nearest tiles.
[[nodiscard]] LocalToneMappingPlane LocalToneMappingHighlightReach(const LocalToneMappingBrackets &brackets,
                                                                   LocalToneMappingSize base,
                                                                   const LocalToneMappingBracketConstants &constants);
// A frame at a reach: each exposure reaches as far as the brackets say and its setting allows.
[[nodiscard]] LocalToneMappingFrame EvaluateLocalToneMappingAtReach(const LocalToneMappingPlane &base,
                                                                    LocalToneMappingSettings settings,
                                                                    const LocalToneMappingBrackets &brackets,
                                                                    const LocalToneMappingConstants &constants);

}  // namespace fo4hdr::tests::gpu
