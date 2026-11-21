// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <cstdint>
#include <atomic>
#include <array>
#include <vector>

namespace fo4hdr {

// Measured under a single limit of 3, from 64 per edge up to the size
// cap. ACES2 meets it at no edge up to the cap, so it takes the edge whose
// maximum comes closest to it, under the ceiling; GT7 qualifies at the minimum.
// AgX's CPU search gives 64, where the hardware sampler loses Curve Contrast
// 2.20-2.29 at 2000 nits; 66 keeps every AgX control's full range.
inline constexpr std::uint32_t kAces2OperatorLutEdge{94};
inline constexpr std::uint32_t kAgxOperatorLutEdge{66};
inline constexpr std::uint32_t kGt7OperatorLutEdge{64};
// Smallest measured SDR grids, starting at 32 per edge, at which every SDR
// control keeps its full recommended range. ACES2's CPU search gives 62, where
// the hardware sampler loses Contrast Look 97-100%; 63-66 lose it on CPU.
inline constexpr std::uint32_t kSdrAces2OperatorLutEdge{67};
inline constexpr std::uint32_t kSdrAgxOperatorLutEdge{45};
inline constexpr std::uint32_t kSdrGt7OperatorLutEdge{52};
// Each AgX look's HDR and SDR edges, in look order, by the same full-range
// rule. Punchy's guard rail and its lowest intensities need the larger grids.
inline constexpr std::array<std::array<std::uint32_t, 2>, kAgxLookCount> kAgxLookOperatorLutEdges{{
    {kAgxOperatorLutEdge, kSdrAgxOperatorLutEdge}, {84, 56}}};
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

// The measured edge a table for this target and AgX look renders with; each
// look has its own.
[[nodiscard]] std::uint32_t QualifiedOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target,
    AgxLook look = AgxLook::standard) noexcept;

// Fixed white of each operator's SDR configuration in nits: ACES2 100, AgX
// 203 and GT7 250. Zero for any other algorithm.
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
