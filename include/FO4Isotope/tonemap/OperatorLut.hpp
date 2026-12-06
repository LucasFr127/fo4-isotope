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
// defaults at 400-2000 nits and at every swept tick: broad and held-out p99
// within 1.05 and p99.9 within 3.05, every sample within 10.05 and gray within
// 2.05 display codes, searching from 32 per edge up to the size cap, on CPU and
// WARP. ACES2's defaults qualify from 60 with its full ranges from 64, AgX's
// from the search's start with its full ranges from 36, and GT7's from 38 with
// its full ranges from 43.
inline constexpr std::uint32_t kAces2OperatorLutEdge{64};
inline constexpr std::uint32_t kAgxOperatorLutEdge{36};
inline constexpr std::uint32_t kGt7OperatorLutEdge{43};
// The smallest SDR edges, searching from 32, at which the defaults and every
// SDR tick qualify by the same rules.
inline constexpr std::uint32_t kSdrAces2OperatorLutEdge{43};
inline constexpr std::uint32_t kSdrAgxOperatorLutEdge{35};
inline constexpr std::uint32_t kSdrGt7OperatorLutEdge{41};
// OpenDRT by the same rules: its defaults and full ranges qualify at the
// search's start in HDR and SDR.
inline constexpr std::uint32_t kOpenDrtOperatorLutEdge{32};
inline constexpr std::uint32_t kSdrOpenDrtOperatorLutEdge{32};
// spektrafilm's HDR and SDR edges for each film (row) and print (column), in
// profile order, by the same rules, except that HDR gray may move 3 codes: the
// smallest edge at which a pair's defaults and every tick of its controls
// qualify on CPU and WARP. Where none up to the size cap does, the table takes
// the cap, where misses are fewest;
// their misses are recorded.
inline constexpr std::array<std::array<std::array<std::uint32_t, 2>, kSpektrafilmPrintCount>,
    kSpektrafilmFilmCount>
    kSpektrafilmPairOperatorLutEdges{{
        {{{93, 96}, {94, 90}, {88, 82}, {90, 82}, {81, 71}, {88, 76}, {85, 75}, {86, 76}}},
        {{{71, 69}, {71, 69}, {64, 61}, {71, 64}, {64, 59}, {64, 62}, {75, 68}, {93, 71}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 88}, {96, 95}, {96, 94}, {96, 89}}},
        {{{81, 82}, {81, 84}, {74, 69}, {82, 73}, {69, 69}, {81, 74}, {92, 75}, {93, 79}}},
        {{{70, 69}, {69, 73}, {64, 59}, {71, 66}, {63, 59}, {64, 66}, {74, 68}, {83, 71}}},
        {{{75, 68}, {74, 73}, {64, 62}, {65, 67}, {60, 58}, {64, 68}, {78, 68}, {87, 71}}},
        {{{72, 65}, {71, 65}, {60, 58}, {66, 61}, {60, 56}, {65, 62}, {75, 67}, {81, 67}}},
        {{{80, 76}, {80, 76}, {75, 67}, {80, 72}, {74, 66}, {76, 66}, {91, 73}, {96, 78}}},
        {{{75, 69}, {74, 73}, {65, 64}, {70, 67}, {61, 60}, {65, 68}, {79, 67}, {87, 76}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}, {96, 96}}},
        {{{81, 72}, {75, 72}, {68, 62}, {80, 66}, {67, 62}, {66, 65}, {91, 68}, {92, 75}}},
        {{{69, 63}, {69, 62}, {61, 58}, {63, 58}, {61, 52}, {61, 60}, {81, 64}, {81, 69}}},
        {{{70, 65}, {65, 64}, {63, 52}, {64, 59}, {57, 52}, {61, 57}, {74, 59}, {88, 71}}},
        {{{68, 64}, {65, 67}, {60, 59}, {60, 60}, {55, 52}, {60, 64}, {64, 62}, {77, 67}}},
        {{{66, 61}, {64, 61}, {56, 55}, {59, 55}, {53, 48}, {57, 58}, {64, 59}, {82, 74}}},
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
    {kAgxOperatorLutEdge, kSdrAgxOperatorLutEdge}, {44, 35}}};
// Each OpenDRT look's HDR and SDR edges, in look order, by the same rules.
// Dystopic's HDR defaults qualify only from 52 and its full ranges from 55.
inline constexpr std::array<std::array<std::uint32_t, 2>, kOpenDrtLookCount> kOpenDrtLookOperatorLutEdges{{
    {kOpenDrtOperatorLutEdge, kSdrOpenDrtOperatorLutEdge}, {34, 32}, {32, 32}, {33, 36}, {32, 32},
    {55, 40}, {32, 34}}};
// darktable sigmoid's HDR and SDR edges by the same rules, Per Channel's then RGB
// Ratio's. RGB Ratio misses the gates even at its defaults at every edge, so its
// tables take the size cap.
inline constexpr std::array<std::array<std::uint32_t, 2>, kSigmoidColorProcessingCount>
    kSigmoidColorProcessingOperatorLutEdges{{{64, 45}, {96, 96}}};
inline constexpr std::uint32_t kSigmoidOperatorLutEdge{kSigmoidColorProcessingOperatorLutEdges[0][0]};
inline constexpr std::uint32_t kSdrSigmoidOperatorLutEdge{kSigmoidColorProcessingOperatorLutEdges[0][1]};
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
// default pair's, sigmoid's Per Channel's.
[[nodiscard]] std::uint32_t QualifiedOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target,
    AgxLook look = AgxLook::standard, OpenDrtLook openDrtLook = OpenDrtLook::standard) noexcept;
// The same for a table's settings, where spektrafilm's film and print pick its
// pair's edge and sigmoid's color processing its own; zero for a pair or mode
// outside the table.
[[nodiscard]] std::uint32_t QualifiedOperatorLutEdge(ProductionToneMapperAlgorithm algorithm,
    OperatorLutTarget target, const ToneMapperParameters& parameters) noexcept;

// Fixed white of each operator's SDR configuration in nits: ACES2 100, AgX
// 203, GT7 250, OpenDRT 100 and spektrafilm 100. Zero for any other algorithm.
[[nodiscard]] double SdrOperatorWhiteNits(
    ProductionToneMapperAlgorithm algorithm) noexcept;

// The offset of a table's stored values. OpenDRT and spektrafilm store each
// channel's log2(max(value, 0) + offset), with an offset of 0.01 nit (relative
// to the white in SDR tables), so their steep dark curves stay smooth between
// knots; the other operators store the value itself, and their offset is zero.
[[nodiscard]] double OperatorLutValueOffset(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target) noexcept;
[[nodiscard]] LinearRgb EncodeOperatorLutValue(LinearRgb value, double offset) noexcept;
// Samplers decode exp2(interpolated) - offset before the final containment.
[[nodiscard]] LinearRgb DecodeOperatorLutValue(LinearRgb stored, double offset) noexcept;

// Owns tightly packed RGBA16F texels in D3D11 Texture3D order (x changes
// fastest, then y, then z). Tables consume scene-linear BT.709. HDR10 tables
// hold uncontained absolute display-linear BT.2020 nits; SDR tables hold
// uncontained relative display-linear BT.709 with white at 1, and their
// displayPeakNits is the SDR white. Each channel is stored in its operator's
// form (OperatorLutValueOffset). Sampling must apply the final containment
// AFTER interpolation and decoding. Negative lattice values and values above
// peak preserve the reference's boundary slopes where values are stored
// directly. No PQ.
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

// How a bake runs: the cancellation it honors and how many threads, this one
// included, share its lattice. Any thread count bakes the same table bit for
// bit; helper threads run below normal priority.
struct OperatorLutBakeControl
{
    OperatorLutCancellation cancellation{};
    std::uint32_t threads{1};
};

// The threads a renderer bake uses: a quarter of the logical processors, one to
// four. Up to eight left a six-thread 60 fps load's frame times unchanged on
// eight cores; sixteen tripled its 99th-percentile frame time.
[[nodiscard]] std::uint32_t OperatorLutBakeThreadCount() noexcept;

// The coordinate mapping matches OperatorLut.hlsli.
// Every operator covers the entire nonnegative finite FP16 scene input.
// Initial generation finishes before graphics-hook installation. Device
// recreation uploads the retained CPU data. Live changes use the cancellable
// CPU worker, never the render path.
[[nodiscard]] OperatorLutData BuildOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits,
    const ToneMapperParameters& parameters = {},
    OperatorLutBakeControl control = {}) noexcept;

// The operator's SDR configuration at its fixed white.
[[nodiscard]] OperatorLutData BuildSdrOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters = kDefaultSdrToneMapperParameters,
    OperatorLutBakeControl control = {}) noexcept;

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
