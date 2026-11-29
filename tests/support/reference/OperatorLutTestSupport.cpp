// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "OperatorLutTestSupport.hpp"

#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>

namespace fo4hdr::test {

namespace {

[[nodiscard]] double ConvertHalf(std::uint16_t bits) noexcept
{
    const auto negative = (bits & 0x8000U) != 0U;
    const auto exponent = (bits >> 10U) & 0x1FU;
    const auto mantissa = bits & 0x3FFU;
    double value{};
    if (exponent == 0U)
        value = std::ldexp(static_cast<double>(mantissa), -24);
    else if (exponent == 0x1FU)
        value = mantissa == 0U ?
            std::numeric_limits<double>::infinity() :
            std::numeric_limits<double>::quiet_NaN();
    else
        value = std::ldexp(
            1.0 + static_cast<double>(mantissa) / 1024.0,
            static_cast<int>(exponent) - 15);
    return negative ? -value : value;
}

// Every half's double from ConvertHalf. Measuring a table decodes 192 texels per
// sample, and a lookup costs far less than the conversion's ldexp.
struct HalfDoubles
{
    HalfDoubles() noexcept
    {
        for (std::size_t bits = 0; bits < values.size(); ++bits)
            values[bits] = ConvertHalf(static_cast<std::uint16_t>(bits));
    }

    std::array<double, 65536> values{};
};

} // namespace

[[nodiscard]] double HalfToDouble(std::uint16_t bits) noexcept
{
    static const HalfDoubles table;
    return table.values[bits];
}

namespace {

[[nodiscard]] LinearRgb ContainSampledOperatorLut(
    const OperatorLutData& lut, LinearRgb mapped) noexcept
{
    if (lut.target == OperatorLutTarget::sdr)
        return ContainSdrOperatorOutput(lut.algorithm, mapped);
    if (lut.algorithm == ProductionToneMapperAlgorithm::agX)
        return ApplyAgxDisplayGamut(mapped, lut.displayPeakNits);
    return ContainBt2020Nits(mapped, lut.displayPeakNits);
}

// The shader's black endpoint reads texel (0,0,0)'s alpha: zero marks a table
// whose black is lifted, which looks exact black up like any other input.
[[nodiscard]] bool KeepsExactBlack(const OperatorLutData& lut) noexcept
{
    return lut.rgba16.size() >= 4U && HalfToDouble(lut.rgba16[3]) > 0.5;
}

} // namespace

LinearRgb OperatorLutMetricNits(const OperatorLutData& lut, LinearRgb value) noexcept
{
    if (lut.target != OperatorLutTarget::sdr) return value;
    const auto bt2020 = ConvertBt709ToBt2020(value);
    return {bt2020.red * kSceneReferenceWhiteNits, bt2020.green * kSceneReferenceWhiteNits,
        bt2020.blue * kSceneReferenceWhiteNits};
}

std::array<double, 3> OperatorLutDisplayCodes(const OperatorLutData& lut, LinearRgb output) noexcept
{
    if (lut.target != OperatorLutTarget::sdr)
        return {1023.0 * EncodeSt2084Pq(output.red), 1023.0 * EncodeSt2084Pq(output.green),
            1023.0 * EncodeSt2084Pq(output.blue)};
    // The game's LUT pass reads SDR display codes as gamma 2.2.
    const auto code = [](double value) noexcept {
        return 255.0 * std::pow(std::clamp(value, 0.0, 1.0), 1.0 / 2.2);
    };
    return {code(output.red), code(output.green), code(output.blue)};
}

// Independently sum all 64 coefficient-lattice contributions from the actual
// half-precision texture rather than sharing the shader's grouped fetches.
[[nodiscard]] LinearRgb SampleOperatorLut(
    const OperatorLutData& lut, LinearRgb scene) noexcept
{
    const auto coordinate = [&lut](double value) noexcept {
        const auto shaped = EncodeOperatorLutCoordinate(
            value, lut.algorithm, lut.displayPeakNits);
        return shaped * static_cast<double>(lut.edge - 1U);
    };
    const std::array position{
        coordinate(scene.red), coordinate(scene.green),
        coordinate(scene.blue)};
    // The production exact-black bypass applies after input sanitization.
    if (position == std::array{0.0, 0.0, 0.0} && KeepsExactBlack(lut)) return {};
    std::array<std::uint32_t, 3> base{};
    std::array<std::array<double, 4>, 3> weights{};
    for (std::size_t axis = 0; axis < 3U; ++axis)
    {
        base[axis] = std::min(
            static_cast<std::uint32_t>(std::floor(position[axis])),
            lut.edge - 2U);
        const auto t = position[axis] - base[axis];
        const auto t2 = t * t;
        const auto t3 = t2 * t;
        const auto oneMinusT = 1.0 - t;
        weights[axis] = {
            oneMinusT * oneMinusT * oneMinusT / 6.0,
            (3.0 * t3 - 6.0 * t2 + 4.0) / 6.0,
            (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) / 6.0,
            t3 / 6.0};
    }
    const auto fetch = [&lut](std::uint32_t x, std::uint32_t y,
                           std::uint32_t z, std::size_t channel) noexcept {
        const auto texel = (static_cast<std::size_t>(z) * lut.textureEdge *
            lut.textureEdge + static_cast<std::size_t>(y) *
            lut.textureEdge + x) * 4U;
        return HalfToDouble(lut.rgba16[texel + channel]);
    };
    std::array<double, 3> result{};
    for (std::size_t channel = 0; channel < result.size(); ++channel)
    {
        for (std::uint32_t coefficient = 0; coefficient < 64U; ++coefficient)
        {
            const auto x = coefficient % 4U;
            const auto y = (coefficient / 4U) % 4U;
            const auto z = coefficient / 16U;
            result[channel] += weights[0][x] * weights[1][y] *
                weights[2][z] * fetch(base[0] + x,
                    base[1] + y, base[2] + z, channel);
        }
    }
    return ContainSampledOperatorLut(lut, {result[0], result[1], result[2]});
}

namespace {

[[nodiscard]] bool IsFiniteRgb(LinearRgb value) noexcept
{
    return std::isfinite(value.red) && std::isfinite(value.green) &&
        std::isfinite(value.blue);
}

[[nodiscard]] bool IsExactBlack(LinearRgb value) noexcept
{
    return value.red == 0.0 && value.green == 0.0 && value.blue == 0.0;
}

// Infinity reads as NaN here, unlike HalfToDouble; finite halves decode alike.
[[nodiscard]] double DecodeHalf(std::uint16_t value) noexcept
{
    if (((value >> 10U) & 31U) == 31U) return std::numeric_limits<double>::quiet_NaN();
    return HalfToDouble(value);
}

struct SampleAxis
{
    std::uint32_t base{};
    std::array<double, 4> weight{};
};

[[nodiscard]] SampleAxis PrepareAxis(const OperatorLutData& lut, double value) noexcept
{
    const auto position = EncodeOperatorLutCoordinate(value, lut.algorithm,
        lut.displayPeakNits) * static_cast<double>(lut.edge - 1U);
    const auto base = std::min(static_cast<std::uint32_t>(std::floor(position)),
        lut.edge - 2U);
    const auto t = position - base;
    const auto t2 = t * t;
    const auto t3 = t2 * t;
    const auto inverse = 1.0 - t;
    return {base, {inverse * inverse * inverse / 6.0,
        (3.0 * t3 - 6.0 * t2 + 4.0) / 6.0,
        (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) / 6.0,
        t3 / 6.0}};
}

[[nodiscard]] LinearRgb ReconstructOperatorLut(
    const OperatorLutData& lut, LinearRgb scene) noexcept
{
    // Match the shader's exact-black endpoint without flattening colored shadows.
    if (IsExactBlack(scene) && KeepsExactBlack(lut)) return {};
    const auto red = PrepareAxis(lut, scene.red);
    const auto green = PrepareAxis(lut, scene.green);
    const auto blue = PrepareAxis(lut, scene.blue);
    LinearRgb mapped{};
    for (std::size_t z = 0; z < 4U; ++z)
        for (std::size_t y = 0; y < 4U; ++y)
            for (std::size_t x = 0; x < 4U; ++x)
            {
                const auto texel = (((blue.base + z) * lut.textureEdge +
                    green.base + y) * lut.textureEdge + red.base + x) * 4U;
                const auto weight = red.weight[x] * green.weight[y] * blue.weight[z];
                mapped.red += weight * DecodeHalf(lut.rgba16[texel]);
                mapped.green += weight * DecodeHalf(lut.rgba16[texel + 1U]);
                mapped.blue += weight * DecodeHalf(lut.rgba16[texel + 2U]);
            }
    // Presentation containment sanitizes nonfinite inputs, so reject them first.
    if (!IsFiniteRgb(mapped)) return mapped;
    return ContainSampledOperatorLut(lut, mapped);
}

[[nodiscard]] Aces2TransformHandle CreateReferenceAces2(const OperatorLutData& lut) noexcept
{
    return lut.target == OperatorLutTarget::sdr ?
        CreateSdrAces2Transform() : CreateAces2Transform(lut.displayPeakNits);
}

[[nodiscard]] std::optional<AgxTransform> CreateReferenceAgx(const OperatorLutData& lut) noexcept
{
    return lut.target == OperatorLutTarget::sdr ?
        CreateSdrAgxTransform(lut.toneMapperParameters) :
        CreateAgxTransform(lut.displayPeakNits, lut.toneMapperParameters);
}

[[nodiscard]] Gt7TransformHandle CreateReferenceGt7(const OperatorLutData& lut) noexcept
{
    return lut.target == OperatorLutTarget::sdr ?
        CreateSdrGt7Transform(lut.toneMapperParameters) :
        CreateGt7Transform(lut.displayPeakNits, lut.toneMapperParameters);
}

[[nodiscard]] OpenDrtTransformHandle CreateReferenceOpenDrt(const OperatorLutData& lut) noexcept
{
    return lut.target == OperatorLutTarget::sdr ?
        CreateSdrOpenDrtTransform(lut.toneMapperParameters) :
        CreateOpenDrtTransform(lut.displayPeakNits, lut.toneMapperParameters);
}

[[nodiscard]] SpektrafilmTransformHandle CreateReferenceSpektrafilm(
    const OperatorLutData& lut) noexcept
{
    return lut.target == OperatorLutTarget::sdr ?
        CreateSdrSpektrafilmTransform(lut.toneMapperParameters) :
        CreateSpektrafilmTransform(lut.displayPeakNits, lut.toneMapperParameters);
}

// The nearest-rank percentile that leaves 1/fraction of the errors above it:
// ceil((1-1/fraction)*N)-1 without floating-point rounding or an integer product.
[[nodiscard]] double NearestRank(std::vector<double>& errors, std::size_t fraction)
{
    const auto rank = errors.size() - errors.size() / fraction - 1U;
    const auto selected = errors.begin() + static_cast<std::ptrdiff_t>(rank);
    std::nth_element(errors.begin(), selected, errors.end());
    return *selected;
}

[[nodiscard]] bool IsValidError(double error) noexcept
{
    return std::isfinite(error) && error >= 0.0;
}

[[nodiscard]] bool IsValidQuality(const OperatorLutQuality& quality) noexcept
{
    return quality.available && quality.sampleCount != 0U &&
        IsValidError(quality.maximumDeltaEItp) && IsValidError(quality.broadP99DeltaEItp) &&
        IsValidError(quality.holdoutP99DeltaEItp) && IsValidError(quality.broadP999DeltaEItp) &&
        IsValidError(quality.holdoutP999DeltaEItp);
}

// Valid quality within this maximum and the unrounded p99 and p99.9 gates.
[[nodiscard]] bool IsWithin(const OperatorLutQuality& quality, double maximum) noexcept
{
    return IsValidQuality(quality) && quality.maximumDeltaEItp <= maximum &&
        quality.broadP99DeltaEItp <= kOperatorLutPercentileDeltaEItp &&
        quality.holdoutP99DeltaEItp <= kOperatorLutPercentileDeltaEItp &&
        quality.broadP999DeltaEItp <= kOperatorLutTailPercentileDeltaEItp &&
        quality.holdoutP999DeltaEItp <= kOperatorLutTailPercentileDeltaEItp;
}

// Each quality sample's scene and region in measuring order, until visit returns false.
template <class Visit>
[[nodiscard]] bool VisitQualityScenes(double peak, Visit&& visit)
{
    const auto corpus = [&visit](std::span<const LinearRgb> scenes, OperatorLutQualityRegion region) {
        return std::ranges::all_of(scenes, [&](LinearRgb scene) { return visit(scene, region); });
    };
    if (!corpus(BuildOperatorLutCorpus(peak), OperatorLutQualityRegion::broad)) return false;
    if (!corpus(BuildOperatorLutHoldoutCorpus(), OperatorLutQualityRegion::holdout)) return false;
    if (!corpus(BuildNearBlackOperatorCorpus(), OperatorLutQualityRegion::other)) return false;
    for (std::size_t index = 0; index < kOperatorLutNeutralSampleCount; ++index)
    {
        const auto value = OperatorLutNeutralSample(index);
        if (!visit({value, value, value}, OperatorLutQualityRegion::other)) return false;
    }
    return true;
}

} // namespace

OperatorLutReference::OperatorLutReference(const OperatorLutData& lut) noexcept :
    data_(lut),
    aces2_(lut.algorithm == ProductionToneMapperAlgorithm::aces2 ?
        CreateReferenceAces2(lut) : Aces2TransformHandle{}),
    agx_(lut.algorithm == ProductionToneMapperAlgorithm::agX ?
        CreateReferenceAgx(lut) : std::optional<AgxTransform>{}),
    gt7_(lut.algorithm == ProductionToneMapperAlgorithm::gt7 ?
        CreateReferenceGt7(lut) : Gt7TransformHandle{}),
    openDrt_(lut.algorithm == ProductionToneMapperAlgorithm::openDrt ?
        CreateReferenceOpenDrt(lut) : OpenDrtTransformHandle{}),
    spektrafilm_(lut.algorithm == ProductionToneMapperAlgorithm::spektrafilm ?
        CreateReferenceSpektrafilm(lut) : SpektrafilmTransformHandle{})
{}

bool OperatorLutReference::IsValid() const noexcept
{
    return aces2_ != nullptr || agx_.has_value() || gt7_ != nullptr || openDrt_ != nullptr ||
        spektrafilm_ != nullptr;
}

LinearRgb OperatorLutReference::Map(LinearRgb scene) const noexcept
{
    if (data_.target == OperatorLutTarget::sdr) return MapSdr(scene);
    if (aces2_ != nullptr)
        return MapAdaptedAces2ToBt2020Nits(*aces2_, scene,
            data_.toneMapperParameters.acesLookIntensity,
            data_.toneMapperParameters.acesShadowLift);
    if (agx_.has_value()) return MapAgxToBt2020Nits(*agx_, scene);
    if (spektrafilm_ != nullptr)
        return ContainBt2020Nits(
            EvaluateSpektrafilmLutNits(*spektrafilm_, scene), data_.displayPeakNits);
    return ContainBt2020Nits(openDrt_ != nullptr ? EvaluateOpenDrtLutNits(*openDrt_, scene) :
        EvaluateGt7LutNits(*gt7_, scene), data_.displayPeakNits);
}

// ACES2's, OpenDRT's and spektrafilm's SDR transforms emit Rec.709 nits; the others
// emit BT.2020.
LinearRgb OperatorLutReference::MapSdr(LinearRgb scene) const noexcept
{
    LinearRgb bt709{};
    if (aces2_ != nullptr)
        bt709 = EvaluateAdaptedAces2LutNits(*aces2_, scene,
            data_.toneMapperParameters.acesLookIntensity,
            data_.toneMapperParameters.acesShadowLift);
    else if (openDrt_ != nullptr)
        bt709 = EvaluateOpenDrtLutNits(*openDrt_, scene);
    else if (spektrafilm_ != nullptr)
        bt709 = EvaluateSpektrafilmLutNits(*spektrafilm_, scene);
    else
        bt709 = ConvertBt2020ToBt709(agx_.has_value() ?
            EvaluateAgxLutNits(*agx_, scene) : EvaluateGt7LutNits(*gt7_, scene));
    const auto white = SdrOperatorWhiteNits(data_.algorithm);
    return ContainSdrOperatorOutput(data_.algorithm,
        {bt709.red / white, bt709.green / white, bt709.blue / white});
}

double OperatorLutMaximumDeltaEItp(std::uint32_t edge) noexcept
{
    return edge > kOperatorLutSizeCapEdge ? 0.0 : kOperatorLutLimitDeltaEItp;
}

namespace {

struct RecordedPair
{
    SpektrafilmFilm film;
    SpektrafilmPrint print;
    OperatorLutTarget target;
};

using enum SpektrafilmFilm;
using enum SpektrafilmPrint;
constexpr auto kHdr = OperatorLutTarget::hdr10;
constexpr auto kSdr = OperatorLutTarget::sdr;
// Portra 800 Push 2 on every paper but 2393, X-Tra 400 on Endura Premier and
// Supra Endura, and Portra 800 Push 1 on Endura Premier: the three films whose
// uninhibited curves are steepest.
constexpr std::array<RecordedPair, 17> kRecordedSpektrafilmPairs{{
    {fujifilmXtra400, kodakEnduraPremier, kHdr}, {fujifilmXtra400, kodakEnduraPremier, kSdr},
    {fujifilmXtra400, kodakSupraEndura, kHdr}, {kodakPortra800Push1, kodakEnduraPremier, kHdr},
    {kodakPortra800Push2, kodakUltraEndura, kHdr}, {kodakPortra800Push2, kodakUltraEndura, kSdr},
    {kodakPortra800Push2, kodakEnduraPremier, kHdr}, {kodakPortra800Push2, kodakEnduraPremier, kSdr},
    {kodakPortra800Push2, kodakEktacolorEdge, kHdr}, {kodakPortra800Push2, kodakEktacolorEdge, kSdr},
    {kodakPortra800Push2, kodakSupraEndura, kHdr}, {kodakPortra800Push2, kodakSupraEndura, kSdr},
    {kodakPortra800Push2, kodakPortraEndura, kHdr},
    {kodakPortra800Push2, fujifilmCrystalArchiveTypeII, kHdr},
    {kodakPortra800Push2, fujifilmCrystalArchiveTypeII, kSdr},
    {kodakPortra800Push2, kodak2383, kHdr}, {kodakPortra800Push2, kodak2383, kSdr},
}};

}  // namespace

bool IsRecordedOperatorLutException(const OperatorLutData& lut) noexcept
{
    const auto& pair = lut.toneMapperParameters.spektrafilm;
    return lut.algorithm == ProductionToneMapperAlgorithm::spektrafilm &&
        std::ranges::any_of(kRecordedSpektrafilmPairs, [&](const RecordedPair& recorded) {
            return recorded.film == pair.film && recorded.print == pair.print && recorded.target == lut.target;
        });
}

bool OperatorLutQuality::MeetsPracticalLimit(std::uint32_t edge) const noexcept
{
    return edge <= kOperatorLutSizeCapEdge && IsWithin(*this, OperatorLutMaximumDeltaEItp(edge));
}

bool OperatorLutQuality::MeetsPracticalLimit(const OperatorLutData& lut) const noexcept
{
    return MeetsPracticalLimit(lut.edge);
}

bool OperatorLutQuality::MeetsFidelityGoal() const noexcept
{
    return IsWithin(*this, kOperatorLutGoalDeltaEItp);
}

void OperatorLutQualityMeasurements::Record(double error, OperatorLutQualityRegion region)
{
    if (!IsValidError(error))
    {
        invalid_ = true;
        return;
    }
    if (sampleCount_ == std::numeric_limits<std::uint32_t>::max())
    {
        invalid_ = true;
        return;
    }
    ++sampleCount_;
    maximum_ = std::max(maximum_, error);
    if (region == OperatorLutQualityRegion::broad) broad_.push_back(error);
    if (region == OperatorLutQualityRegion::holdout) holdout_.push_back(error);
}

OperatorLutQuality OperatorLutQualityMeasurements::Summary()
{
    if (invalid_) return {};
    if (broad_.empty()) return {};
    if (holdout_.empty()) return {};
    return {true, maximum_, NearestRank(broad_, 100U), NearestRank(holdout_, 100U), sampleCount_,
        NearestRank(broad_, 1000U), NearestRank(holdout_, 1000U)};
}

namespace {

// The response over every quality scene in the metric's nits, in measuring
// order; empty when cancelled.
[[nodiscard]] std::vector<OperatorLutPreparedReference::Sample> MapQualityScenes(const OperatorLutData& lut,
    const OperatorLutReference& reference, OperatorLutCancellation cancellation)
{
    std::vector<OperatorLutPreparedReference::Sample> samples;
    std::size_t count{};
    const auto mapped = VisitQualityScenes(lut.displayPeakNits,
        [&](LinearRgb scene, OperatorLutQualityRegion region) {
            if ((count++ % 128U) == 0U && cancellation.IsCancelled()) return false;
            samples.push_back({scene, OperatorLutMetricNits(lut, reference.Map(scene)), region});
            return true;
        });
    if (!mapped || cancellation.IsCancelled()) samples.clear();
    return samples;
}

// A table's quality against mapped samples; unavailable when cancelled or when
// a sample's error is not finite.
[[nodiscard]] OperatorLutQuality MeasurePreparedSamples(const OperatorLutData& lut,
    std::span<const OperatorLutPreparedReference::Sample> samples, OperatorLutCancellation cancellation)
{
    OperatorLutQualityMeasurements measurements;
    std::size_t count{};
    for (const auto& [scene, metricNits, region] : samples)
    {
        if ((count++ % 128U) == 0U && cancellation.IsCancelled()) return {};
        const auto error = DeltaEItpBt2020Nits(
            metricNits, OperatorLutMetricNits(lut, ReconstructOperatorLut(lut, scene)));
        measurements.Record(error, region);
        if (!std::isfinite(error)) return {};
    }
    return cancellation.IsCancelled() ? OperatorLutQuality{} : measurements.Summary();
}

// The response's own output over the neutral ramp, by sample index.
[[nodiscard]] std::vector<LinearRgb> MapNeutralRamp(const OperatorLutReference& reference)
{
    std::vector<LinearRgb> outputs;
    outputs.reserve(kOperatorLutNeutralSampleCount);
    for (std::size_t index = 0; index < kOperatorLutNeutralSampleCount; ++index)
    {
        const auto value = OperatorLutNeutralSample(index);
        outputs.push_back(reference.Map({value, value, value}));
    }
    return outputs;
}

}  // namespace

bool OperatorLutPreparedReference::Prepare(
    const OperatorLutData& lut, OperatorLutCancellation cancellation) noexcept
{
    samples_.clear();
    neutrals_.clear();
    if (cancellation.IsCancelled() || !lut.IsValid()) return false;
    try
    {
        const OperatorLutReference reference(lut);
        if (reference.IsValid()) samples_ = MapQualityScenes(lut, reference, cancellation);
        if (samples_.empty()) return false;
        neutrals_ = MapNeutralRamp(reference);
        algorithm_ = lut.algorithm;
        target_ = lut.target;
        displayPeakNits_ = lut.displayPeakNits;
        parameters_ = lut.toneMapperParameters;
        return true;
    }
    catch (...)
    {
        samples_.clear();
        neutrals_.clear();
        return false;
    }
}

bool OperatorLutPreparedReference::Serves(const OperatorLutData& lut) const noexcept
{
    return !samples_.empty() && lut.algorithm == algorithm_ && lut.target == target_ &&
        lut.displayPeakNits == displayPeakNits_ && lut.toneMapperParameters == parameters_;
}

OperatorLutQuality EvaluateOperatorLutQuality(const OperatorLutData& lut,
    const OperatorLutPreparedReference& reference, OperatorLutCancellation cancellation) noexcept
{
    const bool measurable = lut.IsValid() && reference.Serves(lut);
    if (cancellation.IsCancelled() || !measurable) return {};
    try
    {
        return MeasurePreparedSamples(lut, reference.Samples(), cancellation);
    }
    catch (...)
    {
        return {};
    }
}

OperatorLutQuality EvaluateOperatorLutQuality(
    const OperatorLutData& lut, OperatorLutCancellation cancellation) noexcept
{
    OperatorLutPreparedReference reference;
    if (!reference.Prepare(lut, cancellation)) return {};
    return EvaluateOperatorLutQuality(lut, reference, cancellation);
}

void OperatorLutNeutralStatistics::Record(const OperatorLutData& lut, LinearRgb reference,
    LinearRgb sampled, std::size_t sampleIndex) noexcept
{
    const auto referenceNits = OperatorLutMetricNits(lut, reference);
    const auto sampledNits = OperatorLutMetricNits(lut, sampled);
    maximumErrorNits = std::max({maximumErrorNits, std::abs(sampledNits.red - referenceNits.red),
        std::abs(sampledNits.green - referenceNits.green), std::abs(sampledNits.blue - referenceNits.blue)});
    const auto referenceCodes = OperatorLutDisplayCodes(lut, reference);
    const auto sampledCodes = OperatorLutDisplayCodes(lut, sampled);
    tintLimitCodes = OperatorLutNeutralTintCodes(lut);
    for (std::size_t first = 0; first < 3U; ++first)
    {
        if (sampleIndex != 0U)
            maximumAdjacentDecreaseCodes = std::max(maximumAdjacentDecreaseCodes,
                previousCodes[first] - sampledCodes[first]);
        previousCodes[first] = sampledCodes[first];
        runningMaximumCodes[first] = std::max(runningMaximumCodes[first], sampledCodes[first]);
        referenceRunningMaximumCodes[first] =
            std::max(referenceRunningMaximumCodes[first], referenceCodes[first]);
        maximumDrawdownCodes = std::max(maximumDrawdownCodes,
            (runningMaximumCodes[first] - sampledCodes[first]) -
                (referenceRunningMaximumCodes[first] - referenceCodes[first]));
        for (std::size_t second = first + 1U; second < 3U; ++second)
            maximumTintCodes = std::max(maximumTintCodes,
                std::abs((sampledCodes[first] - sampledCodes[second]) -
                    (referenceCodes[first] - referenceCodes[second])));
    }
}

bool OperatorLutNeutralStatistics::Passes() const noexcept
{
    return TintPasses() && maximumAdjacentDecreaseCodes <= kOperatorLutNeutralJitterCodes &&
        maximumDrawdownCodes <= kOperatorLutNeutralDrawdownCodes;
}

bool OperatorLutNeutralStatistics::TintPasses() const noexcept
{
    return maximumTintCodes <= tintLimitCodes;
}

double OperatorLutNeutralTintCodes(const OperatorLutData& lut) noexcept
{
    return lut.algorithm == ProductionToneMapperAlgorithm::spektrafilm && lut.target == OperatorLutTarget::hdr10 ?
        kSpektrafilmHdrNeutralTintCodes : kOperatorLutNeutralTintCodes;
}

double OperatorLutNeutralSample(std::size_t index) noexcept
{
    const auto maximumEv = std::log2(kOperatorLutSceneMaximum);
    const auto fraction = static_cast<double>(index) /
        static_cast<double>(kOperatorLutNeutralSampleCount - 1U);
    return static_cast<double>(static_cast<float>(std::exp2(-24.0 + (maximumEv + 24.0) * fraction)));
}

OperatorLutNeutralStatistics EvaluateOperatorLutNeutrals(const OperatorLutData& lut) noexcept
{
    const OperatorLutReference reference(lut);
    OperatorLutNeutralStatistics statistics;
    for (std::size_t index = 0; index < kOperatorLutNeutralSampleCount; ++index)
    {
        const auto value = OperatorLutNeutralSample(index);
        const LinearRgb scene{value, value, value};
        statistics.Record(lut, reference.Map(scene), SampleOperatorLut(lut, scene), index);
    }
    return statistics;
}

OperatorLutNeutralStatistics EvaluateOperatorLutNeutrals(
    const OperatorLutData& lut, const OperatorLutPreparedReference& reference) noexcept
{
    if (!reference.Serves(lut)) return EvaluateOperatorLutNeutrals(lut);
    OperatorLutNeutralStatistics statistics;
    const auto neutrals = reference.Neutrals();
    for (std::size_t index = 0; index < neutrals.size(); ++index)
    {
        const auto value = OperatorLutNeutralSample(index);
        statistics.Record(lut, neutrals[index], SampleOperatorLut(lut, {value, value, value}), index);
    }
    return statistics;
}

[[nodiscard]] std::vector<LinearRgb> BuildNearBlackOperatorCorpus()
{
    std::vector<LinearRgb> result;
    result.reserve(8192);
    constexpr std::array directions{LinearRgb{1, 1, 1}, LinearRgb{1, 0, 0},
        LinearRgb{0, 1, 0}, LinearRgb{0, 0, 1}, LinearRgb{1, 0.25, 0.0625},
        LinearRgb{0.0625, 1, 0.25}, LinearRgb{0.25, 0.0625, 1},
        LinearRgb{1, 0, 1}};
    // Positive logarithmic samples expose dark interpolation error without
    // the exact-black endpoint or bright samples hiding it in a global mean.
    for (unsigned step = 0; step < 1024; ++step)
    {
        const auto level = std::exp2(-24.0 + 20.0 * step / 1023.0);
        for (const auto direction : directions)
            result.push_back({static_cast<float>(level * direction.red),
                static_cast<float>(level * direction.green),
                static_cast<float>(level * direction.blue)});
    }
    return result;
}

// Deterministic held-out colors use a distinct random sequence and generation
// patterns from BuildOperatorLutCorpus. Keep this independent of LUT knots and
// shapers so representation changes cannot tune against the validation set.
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutHoldoutCorpus()
{
    constexpr std::size_t independentCount{16384};
    constexpr std::size_t hueCount{8192};
    constexpr std::size_t faceCount{8192};
    constexpr double minimumEv{-24.0};
    const auto exposureRangeEv = std::log2(65504.0) - minimumEv;
    std::vector<LinearRgb> result;
    result.reserve(independentCount + hueCount + faceCount);
    const auto add = [&result](double r, double g, double b) {
        result.push_back({static_cast<float>(r), static_cast<float>(g),
            static_cast<float>(b)});
    };
    std::uint32_t seed{0xC93A7F15U};
    const auto random = [&seed] {
        seed = seed * 747796405U + 2891336453U;
        auto word = ((seed >> ((seed >> 28U) + 4U)) ^ seed) * 277803737U;
        word = (word >> 22U) ^ word;
        return static_cast<double>(word >> 8U) / 16777216.0;
    };
    const auto logValue = [&random, exposureRangeEv] {
        return std::exp2(minimumEv + exposureRangeEv * random());
    };

    for (std::size_t sample = 0; sample < independentCount; ++sample)
    {
        const auto red = logValue();
        const auto green = logValue();
        const auto blue = logValue();
        add(red, green, blue);
    }

    // A single exposure scales each colored ray. Varying saturation keeps this
    // distinct from the exact zero-channel faces below.
    for (std::size_t sample = 0; sample < hueCount; ++sample)
    {
        const auto hue = 6.0 * random();
        const auto x = 1.0 - std::abs(std::fmod(hue, 2.0) - 1.0);
        const std::array colors{LinearRgb{1, x, 0}, LinearRgb{x, 1, 0},
            LinearRgb{0, 1, x}, LinearRgb{0, x, 1},
            LinearRgb{x, 0, 1}, LinearRgb{1, 0, x}};
        const auto hueColor = colors[std::min(
            static_cast<std::size_t>(hue), colors.size() - 1U)];
        const auto saturation = 0.25 + 0.74 * random();
        const auto exposure = logValue();
        add(exposure * (1.0 - saturation + saturation * hueColor.red),
            exposure * (1.0 - saturation + saturation * hueColor.green),
            exposure * (1.0 - saturation + saturation * hueColor.blue));
    }

    for (std::size_t sample = 0; sample < faceCount; ++sample)
    {
        std::array channels{logValue(), logValue(), logValue()};
        channels[sample % channels.size()] = 0.0;
        add(channels[0], channels[1], channels[2]);
    }
    return result;
}

namespace {

template <class AddColor>
void AppendOperatorHueSweep(double peak, const AddColor& add)
{
    // Dense saturated hue sweeps cover exposure and operator-domain boundaries.
    const std::array intensities{0.001, 0.01, 0.18, 1.0, 4.0, 5.638,
        8.0, 16.0, 16.291740, 20.0, 32.0, 39.217, 64.0, 128.0,
        512.0, 2048.0, 16384.0, 65504.0, 9.0 * peak / 203.0};
    for (const auto intensity : intensities)
        for (unsigned hue = 0; hue < 360; ++hue)
        {
            const auto h = static_cast<double>(hue) / 60.0;
            const auto x = 1.0 - std::abs(std::fmod(h, 2.0) - 1.0);
            const std::array colors{LinearRgb{1, x, 0}, LinearRgb{x, 1, 0},
                LinearRgb{0, 1, x}, LinearRgb{0, x, 1},
                LinearRgb{x, 0, 1}, LinearRgb{1, 0, x}};
            const auto rgb = colors[static_cast<unsigned>(h)];
            add(rgb.red * intensity, rgb.green * intensity,
                rgb.blue * intensity);
        }
}

template <class AddColor>
void AppendOperatorCorpusAnchors(const AddColor& add)
{
    // These vectors expose premature per-channel clipping and saturated transitions.
    add(64, 0, 57.6);
    add(32, 2, 0.1);
    add(16, 2, 0.1);
    add(0.0056, 0.0665, 5.785);
    add(0.000286, 0.000044, 39.217);
    // Keep explicit anchors even where they overlap the sweeps so adjusting
    // sweep spacing cannot remove their coverage. CPU and GPU use the same inputs.
    constexpr std::array legacy{
        LinearRgb{0.0, 0.0, 0.0},
        LinearRgb{0.000001, 0.000001, 0.000001},
        LinearRgb{0.00001, 0.00001, 0.00001},
        LinearRgb{0.0001, 0.0001, 0.0001},
        LinearRgb{0.001, 0.001, 0.001},
        LinearRgb{0.01, 0.01, 0.01},
        LinearRgb{0.1, 0.1, 0.1},
        LinearRgb{0.18, 0.18, 0.18},
        LinearRgb{0.5, 0.5, 0.5},
        LinearRgb{0.97784, 0.97784, 0.97784},
        LinearRgb{1.0, 1.0, 1.0},
        LinearRgb{2.0, 2.0, 2.0},
        LinearRgb{4.0, 4.0, 4.0},
        LinearRgb{8.0, 8.0, 8.0},
        LinearRgb{16.0, 16.0, 16.0},
        LinearRgb{0.18, 0.0, 0.0},
        LinearRgb{0.0, 0.18, 0.0},
        LinearRgb{0.0, 0.0, 0.18},
        LinearRgb{0.18, 0.18, 0.0},
        LinearRgb{0.0, 0.18, 0.18},
        LinearRgb{0.18, 0.0, 0.18},
        LinearRgb{1.0, 0.0, 0.0},
        LinearRgb{0.0, 1.0, 0.0},
        LinearRgb{0.0, 0.0, 1.0},
        LinearRgb{1.0, 1.0, 0.0},
        LinearRgb{0.0, 1.0, 1.0},
        LinearRgb{1.0, 0.0, 1.0},
        LinearRgb{8.0, 0.0, 0.0},
        LinearRgb{0.0, 8.0, 0.0},
        LinearRgb{0.0, 0.0, 8.0},
        LinearRgb{8.0, 8.0, 0.0},
        LinearRgb{0.0, 8.0, 8.0},
        LinearRgb{8.0, 0.0, 8.0},
        LinearRgb{4.0, 2.0, 0.0},
        LinearRgb{2.0, 4.0, 0.0},
        LinearRgb{0.0, 4.0, 2.0},
        LinearRgb{0.0, 2.0, 4.0},
        LinearRgb{2.0, 0.0, 4.0},
        LinearRgb{4.0, 0.0, 2.0},
        LinearRgb{4.0, 1.0, 0.25},
        LinearRgb{2.03125, 0.6875, 0.53125},
        LinearRgb{16.0, 2.0, 0.1}
    };
    for (const auto color : legacy) add(color.red, color.green, color.blue);
}

} // namespace

// Shared CPU/GPU coverage, deliberately independent of LUT knots and shapers.
// Binary32 inputs make CPU and GPU compare the same color. This is an
// interpolation regression corpus, not a replacement for upstream oracles.
[[nodiscard]] std::vector<LinearRgb> BuildOperatorLutCorpus(double peak)
{
    std::vector<LinearRgb> result;
    result.reserve(40000);
    const auto add = [&result](double r, double g, double b) {
        result.push_back({static_cast<float>(r), static_cast<float>(g),
            static_cast<float>(b)});
    };
    constexpr std::array levels{0.0, 0.0001, 0.001, 0.01, 0.18, 1.0,
        4.0, 16.0, 20.0, 32.0, 64.0, 256.0, 4096.0, 65504.0};
    for (const auto r : levels)
        for (const auto g : levels)
            for (const auto b : levels) add(r, g, b);

    AppendOperatorHueSweep(peak, add);

    std::uint32_t seed{0x71A5C3E9U};
    const auto random = [&seed] {
        seed = seed * 1664525U + 1013904223U;
        return static_cast<double>(seed >> 8U) / 16777216.0;
    };
    // Sample channels logarithmically from 2^-16 to each maximum. Separate
    // ordinary-scene and highlight sweeps keep high values from diluting
    // ordinary-scene coverage; explicit near-black anchors follow below.
    for (const auto maximum : {16.0, 65504.0})
        for (unsigned i = 0; i < 12000; ++i)
        {
            const auto channel = [&] {
                return std::exp2(-16.0 + (std::log2(maximum) + 16.0) * random());
            };
            const auto r = channel();
            const auto g = channel();
            const auto b = channel();
            add(r, g, b);
        }
    AppendOperatorCorpusAnchors(add);
    return result;
}

} // namespace fo4hdr::test
