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
    double band = 0.5;
    // The darkest share of the regions that sets the shadow reach.
    double darkShare = 0.02;
    double maxShadowEv = 4.0;
    double maxHighlightEv = 6.0;
    // Seconds over which the reach follows its measurements.
    double reachSeconds = 0.25;
};

// How far the shadow and highlight exposures reach, in stops.
struct LocalToneMappingBrackets {
    double shadowEv = 0.0;
    double highlightEv = 0.0;
};

// The 8x8-pixel regions, 2x2 base texels each: counts per bin and the brightest mean.
struct LocalToneMappingRegions {
    std::vector<int> counts;
    double brightest = 0.0;
};

[[nodiscard]] LocalToneMappingRegions LocalToneMappingRecordRegions(const LocalToneMappingPlane &base,
                                                                    const LocalToneMappingBracketConstants &constants);
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingMeasure(const LocalToneMappingRegions &regions,
                                                               const LocalToneMappingBracketConstants &constants);
// The settings with each exposure capped at the measured reach.
[[nodiscard]] LocalToneMappingSettings LocalToneMappingWithBrackets(LocalToneMappingSettings settings,
                                                                    LocalToneMappingBrackets brackets);
// The measured reach capped by the settings, as the measure pass stores it.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingCapReach(LocalToneMappingBrackets measured,
                                                                const LocalToneMappingSettings &settings);
// How far a measurement moves the stored reach `seconds` after the last; with no time
// between them, as after a restart, it replaces it.
[[nodiscard]] double LocalToneMappingReachBlend(double seconds, const LocalToneMappingBracketConstants &constants);
// The stored reach moved toward a capped measurement by `blend`.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingFollowReach(LocalToneMappingBrackets stored,
                                                                   LocalToneMappingBrackets measured, double blend);

}  // namespace fo4hdr::tests::gpu
