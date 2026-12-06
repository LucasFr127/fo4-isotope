// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OpenDrt.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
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

// The unrounded display codes of a table's output, which the gray bounds count:
// 10-bit PQ codes of its absolute nits in HDR, and in SDR 8-bit gamma 2.2 codes
// of its contained relative BT.709, the codes the game shows it in.
[[nodiscard]] std::array<double, 3> OperatorLutDisplayCodes(
    const OperatorLutData& lut, LinearRgb output) noexcept;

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
    SigmoidTransformHandle sigmoid_;
};

// Every limit compares unrounded values and is project policy, not a standard
// invisibility threshold; one Delta E ITP unit is about one just-noticeable
// difference (BT.2124). A table at its defaults or at any swept setting keeps
// its broad and held-out p99 within 1.05, their p99.9 within 3.05 and every
// sample within the limit, up to the size cap.
// https://www.itu.int/rec/R-REC-BT.2124-0-201901-I/en
inline constexpr std::uint32_t kOperatorLutSizeCapEdge{96};
inline constexpr double kOperatorLutLimitDeltaEItp{10.05};
inline constexpr double kOperatorLutPercentileDeltaEItp{1.05};
inline constexpr double kOperatorLutTailPercentileDeltaEItp{3.05};
inline constexpr double kOperatorLutGoalDeltaEItp{1.0};

// The maximum a table at this logical edge may reach: the limit, and zero above
// the size cap, where no table may ship.
[[nodiscard]] double OperatorLutMaximumDeltaEItp(std::uint32_t edge) noexcept;

// spektrafilm's own settings, both scanner corrections off: its defaults with
// every control tuned in game back at spektrafilm's
// values.
inline constexpr SpektrafilmParameters kSpektrafilmOwnSettings{.filmExposureEv = 0.0,
    .couplersAmount = 1.0, .interLayerInhibition = 1.0, .printExposure = 1.0,
    .preflashExposure = 0.0, .gammaFactorFast = 1.0, .whiteCorrection = false,
    .blackCorrection = false, .blackLevel = 0.01};

// The settings a target's tables are qualified at: its defaults, except that
// spektrafilm's are qualified at its own settings, not at the defaults' scanner
// corrections and tuning.
[[nodiscard]] ToneMapperParameters OperatorLutQualificationDefaults(OperatorLutTarget target) noexcept;

struct OperatorLutQuality
{
    bool available{};
    double maximumDeltaEItp{};
    double broadP99DeltaEItp{};
    double holdoutP99DeltaEItp{};
    std::uint32_t sampleCount{};
    // Later fields come last so positional initializers keep theirs.
    double broadP999DeltaEItp{};
    double holdoutP999DeltaEItp{};

    [[nodiscard]] bool MeetsPracticalLimit(std::uint32_t edge) const noexcept;
    // The limit at this production table's edge.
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

// A table's neutral bounds over gray inputs, in its display codes: at any
// setting a channel difference may move 2.05 codes from the response's, 3.05 in
// spektrafilm's HDR tables, whose piecewise-linear curves ripple along the gray
// ramp about 60 times a stop, finer than any table follows; at the defaults
// adjacent samples may also jitter by 0.55 code, and the table may add 1.80
// codes of cumulative ripple to the response's own.
inline constexpr std::size_t kOperatorLutNeutralSampleCount{4096};
inline constexpr double kOperatorLutNeutralTintCodes{2.05};
inline constexpr double kSpektrafilmHdrNeutralTintCodes{3.05};
inline constexpr double kOperatorLutNeutralJitterCodes{0.55};
inline constexpr double kOperatorLutNeutralDrawdownCodes{1.80};

// The gray tint bound of a table's operator and target.
[[nodiscard]] double OperatorLutNeutralTintCodes(const OperatorLutData& lut) noexcept;

// Sampled gray outputs against the response, recorded in rising input order in
// the table's display codes; the error is in the quality metric's nits.
struct OperatorLutNeutralStatistics
{
    std::array<double, 3> previousCodes{};
    std::array<double, 3> runningMaximumCodes{};
    double maximumTintCodes{};
    double maximumAdjacentDecreaseCodes{};
    // The table's largest fall below its running maximum beyond the response's
    // own fall at the same gray.
    double maximumDrawdownCodes{};
    double maximumErrorNits{};
    // Later fields come last so positional initializers keep theirs.
    std::array<double, 3> referenceRunningMaximumCodes{};
    // The recorded table's tint bound.
    double tintLimitCodes{kOperatorLutNeutralTintCodes};

    // The response's and the table's outputs at one gray input.
    void Record(const OperatorLutData& lut, LinearRgb reference, LinearRgb sampled,
        std::size_t sampleIndex) noexcept;
    [[nodiscard]] bool Passes() const noexcept;
    // The bound every swept setting keeps. Jitter and drawdown hold only at the
    // defaults; jitter needs the response's own grays to rise steadily, which a
    // creative setting need not keep.
    [[nodiscard]] bool TintPasses() const noexcept;
};

// Gray input of neutral sample index, from 2^-24 to the FP16 maximum.
[[nodiscard]] double OperatorLutNeutralSample(std::size_t index) noexcept;
// A table's neutral statistics against its analytical response.
[[nodiscard]] OperatorLutNeutralStatistics EvaluateOperatorLutNeutrals(
    const OperatorLutData& lut) noexcept;

// A table configuration's analytical response over the quality corpora, mapped
// once in the metric's nits, and over the neutral ramp: algorithm, target, peak
// and parameters, at any edge. Measuring tables of that configuration against it
// gives the same results as measuring against the response itself.
class OperatorLutPreparedReference
{
public:
    struct Sample
    {
        LinearRgb scene;
        LinearRgb metricNits;
        OperatorLutQualityRegion region;
    };

    // Maps the corpora for this table's configuration. False, leaving the
    // reference empty, for an invalid table or response, or when cancelled.
    [[nodiscard]] bool Prepare(const OperatorLutData& lut, OperatorLutCancellation cancellation = {}) noexcept;
    [[nodiscard]] bool Serves(const OperatorLutData& lut) const noexcept;
    // In measuring order: the broad, holdout and near-black corpora, then the
    // neutral ramp.
    [[nodiscard]] std::span<const Sample> Samples() const noexcept { return samples_; }
    // The neutral ramp's response by sample index, in the table's own output.
    [[nodiscard]] std::span<const LinearRgb> Neutrals() const noexcept { return neutrals_; }

private:
    ProductionToneMapperAlgorithm algorithm_{};
    OperatorLutTarget target_{};
    double displayPeakNits_{};
    ToneMapperParameters parameters_{};
    std::vector<Sample> samples_;
    std::vector<LinearRgb> neutrals_;
};

// Against a prepared reference: unavailable when it does not serve the table.
[[nodiscard]] OperatorLutQuality EvaluateOperatorLutQuality(const OperatorLutData& lut,
    const OperatorLutPreparedReference& reference, OperatorLutCancellation cancellation = {}) noexcept;
// Against a prepared reference, or the response itself when it does not serve
// the table.
[[nodiscard]] OperatorLutNeutralStatistics EvaluateOperatorLutNeutrals(
    const OperatorLutData& lut, const OperatorLutPreparedReference& reference) noexcept;

// Binary32 input corpora are shared by offline qualification and CPU/GPU
// checks; holdout generation stays independent of LUT knots and shapers.
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutCorpus(double peak);
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutHoldoutCorpus();
[[nodiscard]] std::vector<LinearRgb> BuildNearBlackOperatorCorpus();

} // namespace fo4hdr::test
