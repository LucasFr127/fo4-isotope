// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingBrackets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace fo4hdr::tests::gpu {
namespace {

constexpr double kLogFloor = 5.9604644775390625e-08;  // 2^-24
// Each tenth of the width's and sixth of the height's share at the 10x6 stage of Fallout 4's
// exposure meter, in whole numbers; a region weighs their product.
constexpr std::array<int, 10> kMeterColumns{4, 3, 3, 4, 2, 2, 4, 3, 3, 4};
constexpr std::array<int, 6> kMeterRows{3, 2, 3, 3, 2, 3};

// The meter weight of the region whose first base texel is `origin`, at the region's centre.
int MeterWeight(LocalToneMappingTexel origin, LocalToneMappingSize size)
{
    const auto cell = [](int first, int extent, int cells) {
        return std::min(static_cast<int>((first + 1.0) / extent * cells), cells - 1);
    };
    return kMeterColumns[static_cast<std::size_t>(cell(origin.x, size.width, 10))] *
           kMeterRows[static_cast<std::size_t>(cell(origin.y, size.height, 6))];
}

double Stops(double value, const LocalToneMappingBracketConstants &constants)
{
    return std::log2(std::max(value, kLogFloor)) - std::log2(constants.midGrey);
}

// The mean of a 2x2 block of base texels, without those past the edge.
double RegionMean(const LocalToneMappingPlane &base, LocalToneMappingTexel origin)
{
    double sum = 0.0;
    int count = 0;
    for (int y = origin.y; y < std::min(origin.y + 2, base.height); ++y) {
        for (int x = origin.x; x < std::min(origin.x + 2, base.width); ++x) {
            sum += base.At({x, y});
            ++count;
        }
    }
    return sum / count;
}

LocalToneMappingSize Tiles(LocalToneMappingSize base, const LocalToneMappingBracketConstants &constants)
{
    return {(base.width + constants.tileTexels - 1) / constants.tileTexels,
            (base.height + constants.tileTexels - 1) / constants.tileTexels};
}

// How far the darkest share of the regions sits beyond `threshold` stops under mid grey.
double ShadowReach(const std::vector<int> &counts, double threshold, const LocalToneMappingBracketConstants &constants)
{
    const double target = constants.darkShare * std::accumulate(counts.begin(), counts.end(), 0);
    double dark = constants.binLow + constants.bins * constants.binWidth;
    double below = 0.0;
    for (std::size_t bin = 0; bin < counts.size(); ++bin) {
        const double count = counts[bin];
        if (count > 0.0 && below + count >= target) {
            dark = constants.binLow + (static_cast<double>(bin) + (target - below) / count) * constants.binWidth;
            break;
        }
        below += count;
    }
    return std::clamp(-threshold - dark, 0.0, constants.maxShadowEv);
}

// Stops under a grey, or 0 when they are not a positive finite number.
double StopsUnder(double stops) { return std::isfinite(stops) ? std::max(stops, 0.0) : 0.0; }

// What the tone map divides Middle Gray by, with its guard against a zero measurement.
double Measured(const LocalToneMappingGameExposure &game) { return 0.00100000005 + game.measured; }

// The largest reach round a tile, each less the cap over the cone's radius.
double ConeReach(const LocalToneMappingPlane &own, LocalToneMappingTexel tile, double cap, int radius)
{
    double reach = 0.0;
    for (int y = std::max(tile.y - radius, 0); y <= std::min(tile.y + radius, own.height - 1); ++y) {
        for (int x = std::max(tile.x - radius, 0); x <= std::min(tile.x + radius, own.width - 1); ++x)
            reach = std::max(reach, own.At({x, y}) - cap * std::hypot(x - tile.x, y - tile.y) / radius);
    }
    return reach;
}

}  // namespace

double ToneMapExposure(const LocalToneMappingGameExposure &game)
{
    // fmin and fmax return the operand that is a number, as HLSL's min, max and clamp do, so
    // the Max wins over a larger Min.
    const double bounded = std::fmin(std::fmax(game.middleGrey / Measured(game), game.minimum), game.maximum);
    if (!(bounded > 0.0)) return bounded;
    const double middle = std::sqrt(std::min(std::max(game.minimum, 0.1), game.maximum) * game.maximum);
    return middle * std::pow(bounded / middle, bounded > middle ? game.darkPlaces : game.brightPlaces);
}

LocalToneMappingRegions LocalToneMappingRecordRegions(const LocalToneMappingPlane &base,
                                                      const LocalToneMappingBracketConstants &constants)
{
    const auto bins = static_cast<std::size_t>(constants.bins);
    LocalToneMappingRegions regions{std::vector<int>(bins), std::vector<int>(bins),
                                    LocalToneMappingPlane(Tiles(base.Size(), constants))};
    for (int y = 0; y < base.height; y += 2) {
        for (int x = 0; x < base.width; x += 2) {
            const double region = RegionMean(base, {x, y});
            const double position = (Stops(region, constants) - constants.binLow) / constants.binWidth;
            const auto bin = static_cast<int>(std::clamp(std::floor(position), 0.0, constants.bins - 1.0));
            ++regions.counts[static_cast<std::size_t>(bin)];
            regions.meterCounts[static_cast<std::size_t>(bin)] += MeterWeight({x, y}, base.Size());
            auto &brightest = regions.brightest[{x / constants.tileTexels, y / constants.tileTexels}];
            brightest = std::max(brightest, region);
        }
    }
    return regions;
}

double LocalToneMappingMidGrey(const LocalToneMappingGameExposure &game, double offsetEv)
{
    const double aim = std::isfinite(game.middleGrey) && game.middleGrey > 0.0 ? game.middleGrey : 0.18;
    const double key = ToneMapExposure(game) * Measured(game);
    const double grey = std::isfinite(key) ? std::clamp(key, std::min(aim, 0.18), std::max(aim, 0.18)) : 0.18;
    return grey * std::exp2(offsetEv);
}

LocalToneMappingHold LocalToneMappingHoldOf(const LocalToneMappingRegions &regions,
                                            const LocalToneMappingGameExposure &game,
                                            const LocalToneMappingBracketConstants &constants)
{
    double sum = 0.0;
    double total = 0.0;
    for (std::size_t bin = 0; bin < regions.meterCounts.size(); ++bin) {
        const double centre = constants.binLow + (static_cast<double>(bin) + 0.5) * constants.binWidth;
        sum += regions.meterCounts[bin] * std::exp2(centre);
        total += regions.meterCounts[bin];
    }
    const double mean = constants.midGrey * sum / std::max(total, 1.0);
    const auto stops = [](double exposure) { return std::log2(std::fmax(exposure, kLogFloor)); };
    auto view = game;
    view.measured =
        game.lightInView.value_or(mean / std::fmax(ToneMapExposure(game) * game.sceneExposure, kLogFloor));
    auto plain = view;
    plain.darkPlaces = plain.brightPlaces = 1.0;
    // The setting's Middle Gray, which mid grey already holds.
    const double offset = std::log2(constants.midGrey / LocalToneMappingMidGrey(game));
    const double grey = std::fmin(game.middleGrey, LocalToneMappingMidGrey(plain, offset));
    const double risen = std::fmin(ToneMapExposure(view) / ToneMapExposure(plain), 1.0);
    const double held = StopsUnder(std::log2(grey / (Measured(plain) * ToneMapExposure(plain)) * risen));
    return {held, stops(ToneMapExposure(game)), stops(ToneMapExposure(view))};
}

LocalToneMappingBrackets LocalToneMappingMeasure(const LocalToneMappingRegions &regions,
                                                 const LocalToneMappingSettings &caps,
                                                 const LocalToneMappingBracketConstants &constants,
                                                 const LocalToneMappingHold &hold)
{
    const double cap = caps.highlightExposureEv;
    LocalToneMappingPlane own(regions.brightest.Size());
    for (std::size_t i = 0; i < own.values.size(); ++i)
        own.values[i] =
            std::clamp(Stops(regions.brightest.values[i], constants) - caps.highlightThresholdEv, 0.0, cap);
    const double darkness =
        std::min(ShadowReach(regions.counts, caps.shadowThresholdEv, constants), caps.shadowExposureEv);
    const double held = std::min(hold.heldEv, caps.shadowExposureEv);
    LocalToneMappingBrackets brackets{std::max(darkness - held, 0.0), LocalToneMappingPlane(own.Size()), darkness,
                                      {held, hold.exposureEv, hold.endEv}};
    for (int y = 0; y < own.height; ++y)
        for (int x = 0; x < own.width; ++x)
            brackets.highlightEv[{x, y}] = ConeReach(own, {x, y}, cap, constants.reachTiles);
    return brackets;
}

LocalToneMappingBrackets LocalToneMappingUniformReach(LocalToneMappingSize base, double shadowEv, double highlightEv,
                                                      const LocalToneMappingBracketConstants &constants)
{
    return {shadowEv, LocalToneMappingPlane(Tiles(base, constants), highlightEv), shadowEv};
}

double LocalToneMappingReachBlend(double seconds, const LocalToneMappingBracketConstants &constants)
{
    return seconds > 0.0 ? 1.0 - std::exp(-seconds / constants.reachSeconds) : 1.0;
}

LocalToneMappingBrackets LocalToneMappingFollowReach(const LocalToneMappingBrackets &stored,
                                                     const LocalToneMappingBrackets &measured, double blend)
{
    const double way = measured.hold.endEv - stored.hold.exposureEv;
    const double gone = measured.hold.exposureEv - stored.hold.exposureEv;
    const bool moves = blend < 1.0 && std::abs(way) > 0.05;
    double share =
        moves ? std::max(std::clamp(gone / way, 0.0, 1.0), 1.0 - std::pow(1.0 - blend, 1.0 / 16.0)) : blend;
    const double change = measured.hold.heldEv - stored.hold.heldEv;
    if (change != 0.0)
        share = std::min(share, std::max(gone / change, blend));
    auto followed = measured;
    followed.darknessEv = stored.darknessEv * (1.0 - blend) + measured.darknessEv * blend;
    followed.hold.heldEv = stored.hold.heldEv * (1.0 - share) + measured.hold.heldEv * share;
    followed.shadowEv = std::max(followed.darknessEv - followed.hold.heldEv, 0.0);
    for (std::size_t i = 0; i < followed.highlightEv.values.size(); ++i)
        followed.highlightEv.values[i] =
            stored.highlightEv.values[i] * (1.0 - blend) + measured.highlightEv.values[i] * blend;
    return followed;
}

LocalToneMappingPlane LocalToneMappingHighlightReach(const LocalToneMappingBrackets &brackets,
                                                     LocalToneMappingSize base,
                                                     const LocalToneMappingBracketConstants &constants)
{
    LocalToneMappingPlane reach(base);
    for (int y = 0; y < base.height; ++y) {
        for (int x = 0; x < base.width; ++x) {
            const double px = (x + 0.5) / constants.tileTexels - 0.5;
            const double py = (y + 0.5) / constants.tileTexels - 0.5;
            const auto x0 = static_cast<int>(std::floor(px));
            const auto y0 = static_cast<int>(std::floor(py));
            const double tx = px - x0;
            const double ty = py - y0;
            const auto &tiles = brackets.highlightEv;
            const double top = std::lerp(tiles.At({x0, y0}), tiles.At({x0 + 1, y0}), tx);
            const double bottom = std::lerp(tiles.At({x0, y0 + 1}), tiles.At({x0 + 1, y0 + 1}), tx);
            reach[{x, y}] = std::lerp(top, bottom, ty);
        }
    }
    return reach;
}

LocalToneMappingFrame EvaluateLocalToneMappingAtReach(const LocalToneMappingPlane &base,
                                                      LocalToneMappingSettings settings,
                                                      const LocalToneMappingBrackets &brackets,
                                                      const LocalToneMappingConstants &constants)
{
    settings.shadowExposureEv = std::min(settings.shadowExposureEv, brackets.shadowEv);
    const auto reach = LocalToneMappingHighlightReach(brackets, base.Size(), LocalToneMappingBracketConstants{});
    return EvaluateLocalToneMapping(base, settings, constants, &reach);
}

}  // namespace fo4hdr::tests::gpu
