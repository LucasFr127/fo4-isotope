// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Tone Curve's graph and what the pointer does on it. Nothing here knows the program that draws it.
#pragma once

#include "FO4Isotope/config/ToneCurveSettings.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace fo4hdr {

// From the graph's lower left corner to the right and up, in shares of its side: levels in shares of the highest one.
struct GraphPlace
{
    double x{};
    double y{};
};

[[nodiscard]] GraphPlace PlaceOnGraph(const ToneCurvePoint& point) noexcept;

inline constexpr std::size_t kToneCurveSamples{129};
using GraphLine = std::array<GraphPlace, kToneCurveSamples>;
[[nodiscard]] GraphLine ToneCurveLine(const ToneCurve& curve) noexcept;

// The pointer in one frame.
struct GraphPointer
{
    GraphPlace at{};
    // How high a line of the menu's text is, in the same shares.
    double line{};
    bool pressed{};
    bool held{};
    double seconds{};
    // For a drag only up and down, only sideways, and in small steps.
    bool keepsInput{};
    bool keepsOutput{};
    bool fine{};
};

// What a press here takes of the curve on the graph: a point, or a place on its line where one can be added.
[[nodiscard]] std::optional<std::size_t> ToneCurvePointUnder(const GraphPointer& pointer) noexcept;
[[nodiscard]] std::optional<GraphPlace> ToneCurveLineUnder(const GraphPointer& pointer) noexcept;

// Takes every frame's pointer in turn, and selects, adds, moves and removes points as it asks.
void DragOnToneCurve(const GraphPointer& pointer) noexcept;

}  // namespace fo4hdr
