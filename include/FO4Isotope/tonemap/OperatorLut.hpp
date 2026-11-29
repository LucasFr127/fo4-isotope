// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <cstdint>
#include <atomic>
#include <array>
#include <vector>

namespace fo4hdr {

// Measured under the qualification rules, which a table meets at its
// defaults at 300-4000 nits and at every swept tick: broad and held-out p99
// within 1 and p99.9 within 3, every sample within 11 and gray within 2 display
// codes, searching from 54 per edge up to the size cap. ACES2's defaults
// qualify from 66, but its Look Intensity misses at 4000 nits at every edge up
// to the cap; it takes the edge with the fewest missing ticks, the cap, where
// one does. GT7's defaults qualify from 54 with its full ranges from 58, and
// AgX's from 60 with its full ranges from 61.
inline constexpr std::uint32_t kAces2OperatorLutEdge{96};
inline constexpr std::uint32_t kAgxOperatorLutEdge{61};
inline constexpr std::uint32_t kGt7OperatorLutEdge{58};
// The smallest SDR edges, searching from 32, at which the defaults and every
// SDR tick qualify by the same rules.
inline constexpr std::uint32_t kSdrAces2OperatorLutEdge{55};
inline constexpr std::uint32_t kSdrAgxOperatorLutEdge{43};
inline constexpr std::uint32_t kSdrGt7OperatorLutEdge{52};
// OpenDRT by the same rules: its defaults and full ranges qualify at the HDR
// search's start. In SDR its defaults qualify from 40 and every tick from 45.
inline constexpr std::uint32_t kOpenDrtOperatorLutEdge{54};
inline constexpr std::uint32_t kSdrOpenDrtOperatorLutEdge{45};
// spektrafilm's HDR and SDR edges for each film (row) and print (column), in
// profile order, by the same rules, except that HDR gray may move 3 codes. The
// pairs its sweeps take, every film printed on Portra Endura and every paper
// under Portra 400, take the smallest edge at which their defaults and every
// tick qualify on CPU and WARP. Where none up to the size cap does, and for every other pair,
// the table takes the cap, where misses are fewest;
// their misses are recorded.
inline constexpr std::array<std::array<std::array<std::uint32_t, 2>, kSpektrafilmPrintCount>,
    kSpektrafilmFilmCount>
    kSpektrafilmPairOperatorLutEdges{{
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {83, 81}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {83, 85}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 90}, {96, 95}, {96, 90}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {87, 83}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
    }};
// The default pair's: Portra 400 printed on Portra Endura.
inline constexpr std::uint32_t kSpektrafilmOperatorLutEdge{
    kSpektrafilmPairOperatorLutEdges[static_cast<std::size_t>(SpektrafilmFilm::kodakPortra400)]
                                    [static_cast<std::size_t>(SpektrafilmPrint::kodakPortraEndura)][0]};
inline constexpr std::uint32_t kSdrSpektrafilmOperatorLutEdge{
    kSpektrafilmPairOperatorLutEdges[static_cast<std::size_t>(SpektrafilmFilm::kodakPortra400)]
                                    [static_cast<std::size_t>(SpektrafilmPrint::kodakPortraEndura)][1]};
// Each AgX look's HDR and SDR edges, in look order, by the same rules. Punchy's
// guard rail and its lowest intensities need the larger grids.
inline constexpr std::array<std::array<std::uint32_t, 2>, kAgxLookCount> kAgxLookOperatorLutEdges{{
    {kAgxOperatorLutEdge, kSdrAgxOperatorLutEdge}, {68, 49}}};
// Each OpenDRT look's HDR and SDR edges, in look order, by the same rules.
// Dystopic's HDR defaults qualify only from 89 and its full ranges from 91.
inline constexpr std::array<std::array<std::uint32_t, 2>, kOpenDrtLookCount> kOpenDrtLookOperatorLutEdges{{
    {kOpenDrtOperatorLutEdge, kSdrOpenDrtOperatorLutEdge}, {63, 60}, {54, 46}, {54, 51}, {61, 46},
    {91, 56}, {54, 50}}};
inline constexpr std::uint32_t kOperatorLutCoefficientPadding{2};
// A valid table may hold any edge in this range, so qualification can measure
// candidates; the renderer publishes only the measured edge.
inline constexpr std::uint32_t kMinimumOperatorLutEdge{16};
inline constexpr std::uint32_t kMaximumOperatorLutEdge{128};
inline constexpr double kOperatorLutSceneMaximum{65504.0};

[[nodiscard]] std::uint32_t OperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm) noexcept;

[[nodiscard]] std::uint32_t SdrOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm) noexcept;

[[nodiscard]] double OperatorLutInputOffset(
    ProductionToneMapperAlgorithm algorithm) noexcept;

// GPU coefficients: angle gain, bias, log center, logarithmic gain.
[[nodiscard]] std::array<float, 4> OperatorLutShaperParameters(
    ProductionToneMapperAlgorithm algorithm, double displayPeakNits) noexcept;

enum class OperatorLutTarget : std::uint8_t
{
    hdr10,
    sdr
};

// The measured edge a table for this target and look renders with: AgX's look
// for AgX, OpenDRT's for OpenDRT. Each look has its own. spektrafilm's is its
// default pair's.
[[nodiscard]] std::uint32_t QualifiedOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target,
    AgxLook look = AgxLook::standard, OpenDrtLook openDrtLook = OpenDrtLook::standard) noexcept;
// The same for a table's settings, where spektrafilm's film and print pick its
// pair's edge; zero for a pair outside the table.
[[nodiscard]] std::uint32_t QualifiedOperatorLutEdge(ProductionToneMapperAlgorithm algorithm,
    OperatorLutTarget target, const ToneMapperParameters& parameters) noexcept;

// Fixed white of each operator's SDR configuration in nits: ACES2 100, AgX
// 203, GT7 250 and OpenDRT 100. Zero for any other algorithm.
[[nodiscard]] double SdrOperatorWhiteNits(
    ProductionToneMapperAlgorithm algorithm) noexcept;

// Owns tightly packed RGBA16F texels in D3D11 Texture3D order (x changes
// fastest, then y, then z). Tables consume scene-linear BT.709. HDR10 tables
// store uncontained absolute display-linear BT.2020 nits; SDR tables store
// uncontained relative display-linear BT.709 with white at 1, and their
// displayPeakNits is the SDR white. Sampling must apply the final containment
// AFTER interpolation. Negative lattice values and values above peak preserve
// the reference's boundary slopes. No PQ.
struct OperatorLutData
{
    std::vector<std::uint16_t> rgba16;
    // One coefficient ghost on each side makes textureEdge equal edge+2.
    std::uint32_t edge{};
    std::uint32_t textureEdge{};
    double inputShaperMinimum{};
    double inputShaperMaximum{};
    double inputOffset{};
    double displayPeakNits{};
    ProductionToneMapperAlgorithm algorithm{
        ProductionToneMapperAlgorithm::aces2};
    OperatorLutTarget target{OperatorLutTarget::hdr10};
    ToneMapperParameters toneMapperParameters{};

    [[nodiscard]] bool IsValid() const noexcept;
};

struct OperatorLutCancellation
{
    const std::atomic<std::uint64_t>* generation{};
    std::uint64_t expectedGeneration{};

    [[nodiscard]] bool IsCancelled() const noexcept
    {
        return generation != nullptr &&
            generation->load(std::memory_order_acquire) != expectedGeneration;
    }
};

// The coordinate mapping matches OperatorLut.hlsli.
// Every operator covers the entire nonnegative finite FP16 scene input.
// Initial generation finishes before graphics-hook installation. Device
// recreation uploads the retained CPU data. Live changes use the cancellable
// CPU worker, never the render path.
[[nodiscard]] OperatorLutData BuildOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits,
    const ToneMapperParameters& parameters = {},
    OperatorLutCancellation cancellation = {}) noexcept;

// The operator's SDR configuration at its fixed white.
[[nodiscard]] OperatorLutData BuildSdrOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters,
    OperatorLutCancellation cancellation = {}) noexcept;

// Final containment of an interpolated SDR sample. ACES2 clamps each channel
// to [0, 1] like its Rec.709 preset. AgX soft-clips each channel at zero and
// scales back to its BT.709 luminance, then contracts chroma toward that
// luminance with a 5% knee until the brightest channel fits. GT7 clips each
// BT.2020 channel at white like its official sample, then contracts BT.709
// chroma toward luminance with the same knee until it fits. Both keep a color's
// BT.709 luminance below white. Nonfinite input fails black.
[[nodiscard]] LinearRgb ContainSdrOperatorOutput(
    ProductionToneMapperAlgorithm algorithm, LinearRgb relativeBt709) noexcept;

[[nodiscard]] double DecodeOperatorLutCoordinate(
    double coordinate,
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept;

[[nodiscard]] double EncodeOperatorLutCoordinate(
    double value,
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept;

[[nodiscard]] double OperatorLutInputShaperMinimum(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept;

[[nodiscard]] double OperatorLutInputShaperMaximum(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept;

}  // namespace fo4hdr
