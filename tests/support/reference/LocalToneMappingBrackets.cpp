// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingBrackets.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace fo4hdr::tests::gpu {
namespace {

constexpr double kLogFloor = 5.9604644775390625e-08;  // 2^-24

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

}  // namespace

LocalToneMappingRegions LocalToneMappingRecordRegions(const LocalToneMappingPlane &base,
                                                      const LocalToneMappingBracketConstants &constants)
{
    LocalToneMappingRegions regions{std::vector<int>(static_cast<std::size_t>(constants.bins)), 0.0};
    for (int y = 0; y < base.height; y += 2) {
        for (int x = 0; x < base.width; x += 2) {
            const double region = RegionMean(base, {x, y});
            const double position = (Stops(region, constants) - constants.binLow) / constants.binWidth;
            const auto bin = static_cast<int>(std::clamp(std::floor(position), 0.0, constants.bins - 1.0));
            ++regions.counts[static_cast<std::size_t>(bin)];
            regions.brightest = std::max(regions.brightest, region);
        }
    }
    return regions;
}

LocalToneMappingBrackets LocalToneMappingMeasure(const LocalToneMappingRegions &regions,
                                                 const LocalToneMappingBracketConstants &constants)
{
    const double target = constants.darkShare * std::accumulate(regions.counts.begin(), regions.counts.end(), 0);
    double dark = constants.binLow + constants.bins * constants.binWidth;
    double below = 0.0;
    for (std::size_t bin = 0; bin < regions.counts.size(); ++bin) {
        const double count = regions.counts[bin];
        if (count > 0.0 && below + count >= target) {
            dark = constants.binLow + (static_cast<double>(bin) + (target - below) / count) * constants.binWidth;
            break;
        }
        below += count;
    }
    const double bright = Stops(regions.brightest, constants);
    return {std::clamp(-constants.band - dark, 0.0, constants.maxShadowEv),
            std::clamp(bright - constants.band, 0.0, constants.maxHighlightEv)};
}

LocalToneMappingSettings LocalToneMappingWithBrackets(LocalToneMappingSettings settings,
                                                      LocalToneMappingBrackets brackets)
{
    settings.shadowExposureEv = std::min(settings.shadowExposureEv, brackets.shadowEv);
    settings.highlightExposureEv = std::min(settings.highlightExposureEv, brackets.highlightEv);
    return settings;
}

LocalToneMappingBrackets LocalToneMappingCapReach(LocalToneMappingBrackets measured,
                                                  const LocalToneMappingSettings &settings)
{
    return {std::min(measured.shadowEv, settings.shadowExposureEv),
            std::min(measured.highlightEv, settings.highlightExposureEv)};
}

double LocalToneMappingReachBlend(double seconds, const LocalToneMappingBracketConstants &constants)
{
    return seconds > 0.0 ? 1.0 - std::exp(-seconds / constants.reachSeconds) : 1.0;
}

LocalToneMappingBrackets LocalToneMappingFollowReach(LocalToneMappingBrackets stored,
                                                     LocalToneMappingBrackets measured, double blend)
{
    return {stored.shadowEv * (1.0 - blend) + measured.shadowEv * blend,
            stored.highlightEv * (1.0 - blend) + measured.highlightEv * blend};
}

}  // namespace fo4hdr::tests::gpu
