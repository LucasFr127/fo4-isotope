// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The interface of the GPL-3.0-only grain adaptation in src/tonemap/film/FilmGrain.cpp.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace fo4hdr {

inline constexpr std::uint32_t kFilmGrainTileEdge{256};
// The longer edge of the picture a sheet's scale is for. Grain is finer on film than a pixel, so
// its spread per pixel grows with the picture's size, as spektrafilm's does for one 35 mm frame.
inline constexpr double kFilmGrainReferenceEdge{2560.0};

// One film's grain as the shaders read it, R8G8B8A8_SNORM: rows 0 to 255 are a tile of noise that
// wraps, and row 256 is the grain's strength in each channel at 256 display codes. The codes are
// gamma 2.2, temporal AA's own: BT.2020 relative to the display peak in HDR, BT.709 in SDR.
struct FilmGrainSheet
{
    std::array<std::int8_t, std::size_t{kFilmGrainTileEdge} * (kFilmGrainTileEdge + 1U) * 4U> texels{};
    // Display codes per product of a noise and a strength texel, at kFilmGrainReferenceEdge.
    float scale{};
};

struct FilmGrainSource
{
    SpektrafilmParameters film{};
    // None is the SDR rendition.
    std::optional<double> displayPeakNits{};
    // Of the film's own blur and color.
    double sizePercent{100.0};
    double colorPercent{100.0};
    bool operator==(const FilmGrainSource&) const = default;
};

// spektrafilm's film and paper while it is the tone mapper. Every other tone mapper has no film
// behind its picture and takes spektrafilm's default pair.
[[nodiscard]] FilmGrainSource FilmGrainSourceFor(const HdrSettings& settings, bool sdr) noexcept;

// Null where the film cannot be printed for this display, or without memory.
[[nodiscard]] std::unique_ptr<const FilmGrainSheet> BuildFilmGrainSheet(
    const FilmGrainSource& source) noexcept;

// Film changes its grain with every frame, 24 times a second, whatever the game's frame rate.
inline constexpr double kFilmGrainFramesPerSecond{24.0};

// Where a film frame's tile starts. Mixing every bit of the number keeps the tile from sliding in
// a direction the eye can follow (the SplitMix64 finalizer).
[[nodiscard]] constexpr std::array<std::uint32_t, 2> FilmGrainOffset(std::uint64_t filmFrame) noexcept
{
    std::uint64_t mixed = (filmFrame + 1U) * 0x9E3779B97F4A7C15U;
    mixed = (mixed ^ (mixed >> 30U)) * 0xBF58476D1CE4E5B9U;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94D049BB133111EBU;
    mixed ^= mixed >> 31U;
    return {static_cast<std::uint32_t>(mixed % kFilmGrainTileEdge),
        static_cast<std::uint32_t>((mixed >> 32U) % kFilmGrainTileEdge)};
}

}  // namespace fo4hdr
