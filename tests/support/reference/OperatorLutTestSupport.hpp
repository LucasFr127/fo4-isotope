// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OpenDrt.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace fo4hdr::test {

[[nodiscard]] double HalfToDouble(std::uint16_t bits) noexcept;

// Independently sum all 64 coefficient-lattice contributions from the actual
// half-precision texture rather than sharing the shader's grouped fetches.
[[nodiscard]] LinearRgb SampleOperatorLut(
    const OperatorLutData& lut, LinearRgb scene) noexcept;

// Absolute BT.2020 nits for the quality metric. SDR output is relative BT.709;
// project policy reads it at the 203-nit scene reference white.
[[nodiscard]] LinearRgb OperatorLutMetricNits(
    const OperatorLutData& lut, LinearRgb value) noexcept;

// The analytical response a table approximates, in the table's own domain and
// with its final containment. The table must outlive the reference.
class OperatorLutReference
{
public:
    explicit OperatorLutReference(const OperatorLutData& lut) noexcept;
    [[nodiscard]] bool IsValid() const noexcept;
    [[nodiscard]] LinearRgb Map(LinearRgb scene) const noexcept;
    [[nodiscard]] const OperatorLutData& Data() const noexcept { return data_; }

private:
    [[nodiscard]] LinearRgb MapSdr(LinearRgb scene) const noexcept;

    const OperatorLutData& data_;
    Aces2TransformHandle aces2_;
    std::optional<AgxTransform> agx_;
    Gt7TransformHandle gt7_;
    OpenDrtTransformHandle openDrt_;
    SpektrafilmTransformHandle spektrafilm_;
};

// Every limit compares unrounded values. The maximum of 3 follows the display
// calibration tolerance in BT.2124 Annex 4; applying it to LUTs, and the size
// cap with its ceiling, is project policy, not a standard invisibility threshold.
// https://www.itu.int/rec/R-REC-BT.2124-0-201901-I/en
inline constexpr std::uint32_t kOperatorLutSizeCapEdge{96};
inline constexpr double kOperatorLutLimitDeltaEItp{3.0};
// Guards a table that meets the limit at no edge up to the size cap, at the edge
// whose maximum comes closest to it, against regressions; not a target.
inline constexpr double kOperatorLutSizeCapCeilingDeltaEItp{5.0};
inline constexpr double kOperatorLutPercentileDeltaEItp{1.0};
inline constexpr double kOperatorLutGoalDeltaEItp{1.0};

// The maximum a table at this logical edge may reach: the limit, or the ceiling
// for a table at the edge closest to the limit, and zero above the size cap,
// where no table may ship.
[[nodiscard]] double OperatorLutMaximumDeltaEItp(std::uint32_t edge, bool ceiling) noexcept;

// Whether a production table meets the limit at no edge up to the size cap, so
// that its edge is the one closest to the limit. The rule applies to every
// table; the list of such tables records the last edge search.
[[nodiscard]] bool UsesOperatorLutCeiling(const OperatorLutData& lut) noexcept;
// The maximum a production table's defaults may reach: the limit, the ceiling
// for a table at its closest edge, or the recorded maximum of such a table whose
// closest edge passes the ceiling.
[[nodiscard]] double OperatorLutMaximumDeltaEItp(const OperatorLutData& lut) noexcept;
// For a table offered although its defaults' gray tints
// above the neutral bound at every edge up to the size cap, its gray tint on both
// adapters in PQ codes, rounded up, which guards it in place of the bound; zero
// for every other table.
[[nodiscard]] double OperatorLutRecordedNeutralTintPqCodes(const OperatorLutData& lut) noexcept;

struct OperatorLutQuality
{
    bool available{};
    double maximumDeltaEItp{};
    double broadP99DeltaEItp{};
    double holdoutP99DeltaEItp{};
    std::uint32_t sampleCount{};

    [[nodiscard]] bool MeetsPracticalLimit(std::uint32_t edge, bool ceiling) const noexcept;
    // The limit that applies to this production table.
    [[nodiscard]] bool MeetsPracticalLimit(const OperatorLutData& lut) const noexcept;
    [[nodiscard]] bool MeetsFidelityGoal() const noexcept;
};

enum class OperatorLutQualityRegion : std::uint8_t
{
    broad,
    holdout,
    other
};

class OperatorLutQualityMeasurements
{
public:
    void Record(double error, OperatorLutQualityRegion region);
    [[nodiscard]] OperatorLutQuality Summary();

private:
    std::vector<double> broad_;
    std::vector<double> holdout_;
    double maximum_{};
    std::uint32_t sampleCount_{};
    bool invalid_{};
};

// Offline evaluation of actual half coefficients against the
// configured analytical response. Cancellation or invalid samples fail closed.
[[nodiscard]] OperatorLutQuality EvaluateOperatorLutQuality(
    const OperatorLutData& lut,
    OperatorLutCancellation cancellation = {}) noexcept;

// A default HDR table's neutral bounds in 10-bit PQ codes over gray inputs: a
// channel difference may move 1.25 from the response's, adjacent samples may
// jitter by half a code, and cumulative ripple has its own 1.75 budget.
inline constexpr std::size_t kOperatorLutNeutralSampleCount{4096};
inline constexpr double kOperatorLutNeutralTintPqCodes{1.25};
inline constexpr double kOperatorLutNeutralJitterPqCodes{0.5};
inline constexpr double kOperatorLutNeutralDrawdownPqCodes{1.75};

// Sampled gray outputs against the response, recorded in rising input order.
struct OperatorLutNeutralStatistics
{
    std::array<double, 3> previousPqCodes{};
    std::array<double, 3> runningMaximumPqCodes{};
    double maximumTintPqCodes{};
    double maximumAdjacentDecreasePqCodes{};
    double maximumDrawdownPqCodes{};
    double maximumErrorNits{};

    void Record(LinearRgb reference, LinearRgb sampled, std::size_t sampleIndex) noexcept;
    [[nodiscard]] bool Passes() const noexcept;
};

// Gray input of neutral sample index, from 2^-24 to the FP16 maximum.
[[nodiscard]] double OperatorLutNeutralSample(std::size_t index) noexcept;
// An HDR table's neutral statistics against its analytical response.
[[nodiscard]] OperatorLutNeutralStatistics EvaluateOperatorLutNeutrals(
    const OperatorLutData& lut) noexcept;

// Binary32 input corpora are shared by offline qualification and CPU/GPU
// checks; holdout generation stays independent of LUT knots and shapers.
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutCorpus(double peak);
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutHoldoutCorpus();
[[nodiscard]] std::vector<LinearRgb> BuildNearBlackOperatorCorpus();

} // namespace fo4hdr::test
