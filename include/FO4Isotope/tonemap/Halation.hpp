// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only halation adaptation in src/tonemap/film/Halation.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace fo4hdr {

// A film's halation in linear BT.709 light, as the tone map adds it. The w lanes are padding.
struct HalationShaderConstants
{
    // What the film's red and green layers see of a color; white is 1 in each.
    std::array<float, 4> redLayer{};
    std::array<float, 4> greenLayer{};
    // The color that light returning to each layer adds.
    std::array<float, 4> redReturn{};
    std::array<float, 4> greenReturn{};
    bool operator==(const HalationShaderConstants&) const = default;
};

// spektrafilm's own film while it is the tone mapper; no other tone mapper has one behind its
// picture, so those take spektrafilm's default film. Null for a film that is not compiled in.
[[nodiscard]] std::optional<HalationShaderConstants> ComputeHalationShaderConstants(
    const HdrSettings& settings) noexcept;

// Half of the blur, from its middle outward. A reading's offset in grid points falls between
// two of them, so that one filtered read weighs both.
inline constexpr std::size_t kHalationReadings{6};
struct HalationReading
{
    float offset{};
    float weight{};
};

// The grid the returned light is worked out on: a point every so many pixels.
struct HalationGrid
{
    std::uint32_t pictureWidth{};
    std::uint32_t pointSpacing{1U};
};

// The same film's blur over that grid, less the spread that filling the grid and reading it
// back already give. The picture's width stands for a 35 mm frame's.
[[nodiscard]] std::array<HalationReading, kHalationReadings> ComputeHalationBlur(
    const HdrSettings& settings, const HalationGrid& grid) noexcept;

}  // namespace fo4hdr
