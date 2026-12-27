// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Halation's light in double precision, one pixel after another, as an independent check
// of the passes that prepare it.
#pragma once

#include "LocalToneMappingReference.hpp"
#include "ShaderPixels.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fo4hdr::tests::gpu {

// The raw tag of the Pip-Boy's screen, which the tone map shows without exposure or local gain.
inline constexpr std::uint32_t kPipBoyTag = 0x04000000U;
inline constexpr std::uint32_t kPlainTag = 0xff000000U;

// A picture as the tone map reads it, the side of its guide blocks and what the tone map
// multiplies its scene by.
struct HalationPicture
{
    std::array<unsigned, 2> size{};
    unsigned block{1};
    double exposure{1.0};
    std::vector<Float4> pixels;
    std::vector<std::uint32_t> tags;

    [[nodiscard]] std::array<unsigned, 2> Blocks() const;
    // The guide block a pixel is in.
    [[nodiscard]] std::size_t BlockOf(std::size_t pixel) const;
    [[nodiscard]] bool PipBoy(std::size_t pixel) const { return tags[pixel] == kPipBoyTag; }
};

// The local gain of each guide block's light: the tone map's, at the exposed luminance that light
// has on average, but none for the part of it that comes from the Pip-Boy's screen.
[[nodiscard]] std::vector<double> HalationGains(
    const HalationPicture& picture, std::span<const LocalToneMappingCoefficient> fit);

using HalationLight = std::vector<std::array<double, 2>>;

// What the film's red and green layers get at the corners of the guide blocks: each pixel's light, up
// to a hundred times white, times its block's gain, shared between the block's corners by distance and
// averaged over the pixels a corner has.
[[nodiscard]] HalationLight HalationGathered(
    const HalationPicture& picture, const HalationShaderConstants& film, std::span<const double> gains);

// That light after the blur along the rows and then the columns, with the picture mirrored past its
// edges, which the last blocks may overhang.
[[nodiscard]] HalationLight HalationBlurred(const HalationPicture& picture, const HalationLight& light,
    std::span<const HalationReading, kHalationReadings> readings);

}  // namespace fo4hdr::tests::gpu
