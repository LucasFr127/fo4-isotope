// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets in double precision, as
// LocalToneMappingStatistics.hlsli records the regions and LocalToneMappingMeasure.cs.hlsl
// turns them into the reach of the next frame's exposures, following its measurements.
#pragma once

#include "LocalToneMappingReference.hpp"

#include <optional>
#include <vector>

namespace fo4hdr::tests::gpu {

struct LocalToneMappingBracketConstants {
    int bins = 256;
    // Eighth-stop bins of stops from mid grey, from 16 stops under it.
    double binLow = -16.0;
    double binWidth = 0.125;
    // The stage's mid grey, which LocalToneMappingMidGrey takes from the game's exposure.
    double midGrey = 0.18;
    // The darkest share of the regions that sets the shadow reach.
    double darkShare = 0.02;
    double maxShadowEv = 4.0;
    double maxHighlightEv = 4.0;
    // Seconds over which the reach follows its measurements.
    double reachSeconds = 0.25;
    // The side of a tile in base texels, and the tiles over which a tile's highlight reach
    // falls to nothing.
    int tileTexels = 16;
    int reachTiles = 12;
};

// What the tone map's exposure comes from: the game's adapted luminance, the ImageSpace's
// Middle Gray and Auto Exposure Min and Max, Isotope's Exposure EV multiplier, its Dark
// Places and Bright Places as fractions of the game's own, and the light in view where the
// Steady Exposure has read it.
struct LocalToneMappingGameExposure {
    double measured = 0.25;
    double middleGrey = 0.18;
    double minimum = 0.25;
    double maximum = 4.0;
    double sceneExposure = 1.0;
    double darkPlaces = 1.0;
    double brightPlaces = 1.0;
    std::optional<double> lightInView = std::nullopt;
};

// The tone map's exposure without Exposure EV: Middle Gray over the measured luminance, within
// Min and Max, then as many times as far from their middle, in stops, as Dark Places above it
// or Bright Places below it.
[[nodiscard]] double ToneMapExposure(const LocalToneMappingGameExposure &game);

// The stage's mid grey: where the game's exposure puts the luminance it measured, which is
// the ImageSpace's Middle Gray inside the exposure's bounds, kept between 0.18 and that Middle
// Gray, then moved by `offsetEv` stops of Middle Gray. 0.18 for a Middle Gray or key that is
// not a positive finite number.
[[nodiscard]] double LocalToneMappingMidGrey(const LocalToneMappingGameExposure &game, double offsetEv = 0.0);

// What the game's exposure means for a view: the stops its limits hold the view under the stage's mid
// grey, and the stops of the tone map's exposure, now and once it has followed the view.
struct LocalToneMappingHold {
    double heldEv = 0.0;
    double exposureEv = 0.0;
    double endEv = 0.0;
};

// How far the exposures reach, in stops: the shadow exposure's for the frame, and the
// highlight exposure's per tile of base texels. The shadow reach is what the view's darkness asks
// for less the held stops.
struct LocalToneMappingBrackets {
    double shadowEv = 0.0;
    LocalToneMappingPlane highlightEv;
    double darknessEv = 0.0;
    LocalToneMappingHold hold;
};

// The regions, 2x2 base texels each: counts per bin, the same weighted as Fallout 4's
// exposure meter weighs the frame, and the brightest mean per tile.
struct LocalToneMappingRegions {
    std::vector<int> counts;
    std::vector<int> meterCounts;
    LocalToneMappingPlane brightest;
};

[[nodiscard]] LocalToneMappingRegions LocalToneMappingRecordRegions(const LocalToneMappingPlane &base,
                                                                    const LocalToneMappingBracketConstants &constants);
// How the game's exposure holds a view, by the light of its regions before the exposure: their mean
// as the game's meter weighs them, each bin at its centre, unless Steady Exposure has read it. The
// held stops count from the stage's mid grey, or from the ImageSpace's Middle Gray where that is
// lower, to where the game's own exposure would put that light, less the stops that Dark Places keeps
// it from rising. 0 where they are not a positive finite number.
[[nodiscard]] LocalToneMappingHold LocalToneMappingHoldOf(const LocalToneMappingRegions &regions,
                                                          const LocalToneMappingGameExposure &game,
                                                          const LocalToneMappingBracketConstants &constants);
// The reach a frame's regions measure, each capped by its setting: the shadow reach from the
// darkest share, less the held stops, and per tile the largest highlight reach round it, each
// less the cap over `reachTiles` tiles of distance.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingMeasure(const LocalToneMappingRegions &regions,
                                                               const LocalToneMappingSettings &caps,
                                                               const LocalToneMappingBracketConstants &constants,
                                                               const LocalToneMappingHold &hold = {});
// One reach for every tile of a base, as before the first measurement.
[[nodiscard]] LocalToneMappingBrackets LocalToneMappingUniformReach(LocalToneMappingSize base, double shadowEv,
                                                                    double highlightEv,
                                                                    const LocalToneMappingBracketConstants &constants);
// How far a measurement moves the stored reach `seconds` after the last; with no time
// between them, as after a restart, it replaces it.
[[nodiscard]] double LocalToneMappingReachBlend(double seconds, const LocalToneMappingBracketConstants &constants);
// The stored reach moved toward a measurement by `blend`. The held stops instead go the share of
// their way that the exposure has gone of its own since the stored measurement, or sixteen times
// as slowly as the rest if that is more, unless the exposure is within 0.05 stops of its end. They
// never move by more stops than the exposure has, or than `blend` moves them.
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
