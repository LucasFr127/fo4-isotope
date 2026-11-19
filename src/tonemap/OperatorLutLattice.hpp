// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <cstdint>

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
    OperatorLutCancellation cancellation = {}) noexcept;

}  // namespace fo4hdr
