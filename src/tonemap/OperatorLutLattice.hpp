// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <cstdint>
#include <vector>

namespace fo4hdr {

// A table request at an explicit lattice edge, for LUT-size qualification. Edge
// 0 selects the measured edge. An SDR table always takes its operator's fixed
// white, whatever displayPeakNits holds. The renderer publishes only the
// measured edge (PreparedOperatorLutMatches).
struct OperatorLutLatticeRequest
{
    ProductionToneMapperAlgorithm algorithm{ProductionToneMapperAlgorithm::aces2};
    OperatorLutTarget target{OperatorLutTarget::hdr10};
    double displayPeakNits{};
    ToneMapperParameters parameters{};
    std::uint32_t edge{};
};

// BuildOperatorLut and BuildSdrOperatorLut are this build at edge 0.
[[nodiscard]] OperatorLutData BuildOperatorLutAtEdge(
    const OperatorLutLatticeRequest& request,
    OperatorLutBakeControl control = {}) noexcept;

// The part of an HDR table's bake that no display peak changes, so that bakes
// of one table at several peaks do it once: spektrafilm's scanned print at every
// lattice node. The other operators' peaks reach into their whole transforms,
// so they have none. Prepare fills the cache on the control's threads, the same
// prints at any count; any number of threads may then bake from it.
class OperatorLutPeakCache
{
public:
    // Fills the cache for an HDR spektrafilm request. False, leaving the cache
    // empty, for any other request, or when it is invalid or cancelled.
    [[nodiscard]] bool Prepare(const OperatorLutLatticeRequest& request,
        OperatorLutBakeControl control = {}) noexcept;

    // The prepared prints when this table, at these lattice coordinates, is the
    // one the cache was prepared for at any peak; null otherwise.
    [[nodiscard]] const std::vector<LinearRgb>* PrintsFor(const OperatorLutData& table,
        const std::vector<double>& coordinates) const noexcept;

private:
    std::uint32_t edge_{};
    ToneMapperParameters parameters_{};
    std::vector<double> coordinates_;
    std::vector<LinearRgb> prints_;
};

// The same bake, bit for bit, taking the cache's prints when the cache serves
// this table.
[[nodiscard]] OperatorLutData BuildOperatorLutAtEdge(
    const OperatorLutLatticeRequest& request, const OperatorLutPeakCache& cache,
    OperatorLutBakeControl control = {}) noexcept;

}  // namespace fo4hdr
