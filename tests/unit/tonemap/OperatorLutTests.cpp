// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "reference/OperatorLutTestSupport.hpp"
#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "OperatorLutLattice.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>

namespace fo4hdr::tests {
namespace {

void CheckRgb(LinearRgb actual, LinearRgb expected, double tolerance)
{
    FO4HDR_CHECK(test::Approx(actual.red, expected.red, tolerance));
    FO4HDR_CHECK(test::Approx(actual.green, expected.green, tolerance));
    FO4HDR_CHECK(test::Approx(actual.blue, expected.blue, tolerance));
}

using test::EvaluateOperatorLutQuality;
using test::HalfToDouble;
using test::OperatorLutQualityMeasurements;
using test::OperatorLutQualityRegion;
using test::SampleOperatorLut;

constexpr auto nan = std::numeric_limits<double>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<double>::infinity();
constexpr auto invalidAlgorithm =
    static_cast<ProductionToneMapperAlgorithm>(0xFF);
constexpr std::array algorithms{
    ProductionToneMapperAlgorithm::aces2,
    ProductionToneMapperAlgorithm::agX,
    ProductionToneMapperAlgorithm::gt7};

void TestInterpolationFixture()
{
    // A small padded coefficient texture isolates interpolation from operator
    // math. Each slice is constant in x/y; the reconstructed 1500-nit blue is
    // contained only after the coefficient lattice has been evaluated.
    OperatorLutData interpolationFixture;
    interpolationFixture.edge = 4U;
    interpolationFixture.textureEdge =
        interpolationFixture.edge + kOperatorLutCoefficientPadding;
    interpolationFixture.displayPeakNits = 1000.0;
    const auto physicalEdge = interpolationFixture.textureEdge;
    interpolationFixture.rgba16.resize(
        static_cast<std::size_t>(physicalEdge) * physicalEdge *
        physicalEdge * 4U);
    constexpr std::array<std::uint16_t, 6> fixtureRed{
        0x0000U, 0x4900U, 0x4D00U, 0x4F80U, 0x4D00U, 0x4900U};
    for (std::uint32_t z = 0U; z < physicalEdge; ++z)
        for (std::uint32_t texel = 0U;
             texel < physicalEdge * physicalEdge; ++texel)
        {
            const auto index = (z * physicalEdge * physicalEdge + texel) * 4U;
            interpolationFixture.rgba16[index] = fixtureRed[z];
            interpolationFixture.rgba16[index + 1U] = 0x0000U;
            interpolationFixture.rgba16[index + 2U] = 0x65DCU; // 1500
            interpolationFixture.rgba16[index + 3U] = 0x3C00U;
        }
    constexpr LinearRgb reconstructed{1180.0 / 48.0, 0.0, 1500.0};
    FO4HDR_CHECK(reconstructed.blue > interpolationFixture.displayPeakNits);
    for (const auto algorithm : algorithms)
    {
        interpolationFixture.algorithm = algorithm;
        CheckRgb(SampleOperatorLut(interpolationFixture, {}), {}, 0.0);
        CheckRgb(SampleOperatorLut(interpolationFixture,
            {nan, -infinity, -1.0}), {}, 0.0);
        const auto sceneBlue = DecodeOperatorLutCoordinate(
            0.5, algorithm, interpolationFixture.displayPeakNits);
        const auto sampled = SampleOperatorLut(
            interpolationFixture, {0.0, 0.0, sceneBlue});
        const auto contained = algorithm == ProductionToneMapperAlgorithm::agX ?
            ApplyAgxDisplayGamut(reconstructed, 1000.0) :
            ContainBt2020Nits(reconstructed, 1000.0);
        CheckRgb(sampled, contained, 1.0e-9);
        for (const auto channel : {sampled.red, sampled.green, sampled.blue})
            FO4HDR_CHECK(std::isfinite(channel) && channel >= 0.0 &&
                channel <= interpolationFixture.displayPeakNits);
    }
    // ACES, like AgX and GT7, takes positive infinity to the input endpoint.
    interpolationFixture.algorithm = ProductionToneMapperAlgorithm::aces2;
    CheckRgb(SampleOperatorLut(interpolationFixture, {nan, -infinity, infinity}),
        SampleOperatorLut(interpolationFixture, {0.0, 0.0, 65504.0}), 0.0);
}

void TestInvalidOperatorLuts()
{
    FO4HDR_CHECK(!OperatorLutData{}.IsValid());
    FO4HDR_CHECK(!BuildOperatorLut(invalidAlgorithm, 1000.0).IsValid());
    FO4HDR_CHECK(OperatorLutInputShaperMinimum(
        invalidAlgorithm, 1000.0) == 0.0);
    FO4HDR_CHECK(OperatorLutInputShaperMaximum(
        invalidAlgorithm, 1000.0) == 0.0);
    FO4HDR_CHECK(DecodeOperatorLutCoordinate(
        0.5, invalidAlgorithm, 1000.0) == 0.0);
    FO4HDR_CHECK(EncodeOperatorLutCoordinate(
        1.0, invalidAlgorithm, 1000.0) == 0.0);

    for (const auto algorithm : algorithms)
    {
        // The shaper also serves the 100-250-nit SDR whites, so only HDR
        // builds reject 399 nits.
        FO4HDR_CHECK(!BuildOperatorLut(algorithm, 399.0).IsValid());
        for (const auto invalidPeak :
             {nan, infinity, -infinity, -1.0, 0.0, 99.0, 2001.0})
        {
            FO4HDR_CHECK(!BuildOperatorLut(algorithm, invalidPeak).IsValid());
            FO4HDR_CHECK(OperatorLutInputShaperMinimum(
                algorithm, invalidPeak) == 0.0);
            FO4HDR_CHECK(OperatorLutInputShaperMaximum(
                algorithm, invalidPeak) == 0.0);
            FO4HDR_CHECK(EncodeOperatorLutCoordinate(
                1.0, algorithm, invalidPeak) == 0.0);
            FO4HDR_CHECK(DecodeOperatorLutCoordinate(
                0.5, algorithm, invalidPeak) == 0.0);
        }
    }
}

void CheckShaperContract(ProductionToneMapperAlgorithm algorithm, double peak)
{
    constexpr auto maximumInput = 65504.0;
    FO4HDR_CHECK(OperatorLutInputShaperMinimum(algorithm, peak) <
        OperatorLutInputShaperMaximum(algorithm, peak));
    for (const auto invalidCoordinate : {nan, infinity, -infinity})
        FO4HDR_CHECK(DecodeOperatorLutCoordinate(
            invalidCoordinate, algorithm, peak) == 0.0);
    FO4HDR_CHECK(DecodeOperatorLutCoordinate(
        -1.0, algorithm, peak) == 0.0);
    FO4HDR_CHECK(DecodeOperatorLutCoordinate(
        0.0, algorithm, peak) == 0.0);
    FO4HDR_CHECK(std::abs(DecodeOperatorLutCoordinate(
        1.0, algorithm, peak) - maximumInput) <= 1.0e-8);
    FO4HDR_CHECK(std::abs(DecodeOperatorLutCoordinate(
        2.0, algorithm, peak) - maximumInput) <= 1.0e-8);
    FO4HDR_CHECK(EncodeOperatorLutCoordinate(
        65504.0, algorithm, peak) == 1.0);
    FO4HDR_CHECK(EncodeOperatorLutCoordinate(
        131008.0, algorithm, peak) == 1.0);
    // Every operator, ACES included, takes positive infinity to the endpoint.
    FO4HDR_CHECK(EncodeOperatorLutCoordinate(
        infinity, algorithm, peak) == 1.0);
    const auto shaper = OperatorLutShaperParameters(algorithm, peak);
    FO4HDR_CHECK(std::isfinite(shaper[0]) && shaper[0] > 0.0F && shaper[0] < 1.0F);
    FO4HDR_CHECK(std::isfinite(shaper[1]) && shaper[1] > 0.0F);

    double previous{-1.0};
    double previousDarkCoordinate = -1.0;
    for (unsigned step = 0; step <= 1024; ++step)
    {
        const auto value = 0.0625 * step / 1024.0;
        const auto coordinate = EncodeOperatorLutCoordinate(value, algorithm, peak);
        FO4HDR_CHECK(coordinate > previousDarkCoordinate);
        FO4HDR_CHECK(std::abs(DecodeOperatorLutCoordinate(coordinate, algorithm, peak) -
            value) < 1.0e-10);
        previousDarkCoordinate = coordinate;
    }
    for (const auto value : {0.0, 0.000001, 0.001, 0.18, 1.0,
             16.0, 20.0, 32.0, 64.0, 256.0, 4096.0, 65504.0})
    {
        const auto encoded = EncodeOperatorLutCoordinate(
            value, algorithm, peak);
        FO4HDR_CHECK(encoded >= previous);
        if (value < maximumInput) FO4HDR_CHECK(encoded > previous);
        previous = encoded;
        const auto decoded = DecodeOperatorLutCoordinate(
            encoded, algorithm, peak);
        FO4HDR_CHECK(std::abs(decoded - std::min(value, maximumInput)) <=
            1.0e-10 * std::max(value, 1.0));
    }
}

[[nodiscard]] bool HasNegativeChannel(LinearRgb value)
{
    return value.red < 0.0 || value.green < 0.0 || value.blue < 0.0;
}

struct CorpusStatistics
{
    double peak;
    std::uint32_t edge;
    bool ceiling;
    double maximumError{};
    LinearRgb maximumErrorScene{};
    std::size_t maximumErrorChannel{};
    double broadTotalError{};
    double holdoutTotalError{};
    bool outsideBt709Observed{};
    bool finiteAndContained{true};
    OperatorLutQualityMeasurements quality;

    void Record(LinearRgb scene, LinearRgb sampled, LinearRgb analytic, bool broadSample)
    {
        const auto bt709 = ConvertBt2020ToBt709(sampled);
        outsideBt709Observed = outsideBt709Observed || HasNegativeChannel(bt709);
        const std::array expected{
            analytic.red, analytic.green, analytic.blue};
        const std::array actual{
            sampled.red, sampled.green, sampled.blue};
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            finiteAndContained = finiteAndContained &&
                std::isfinite(actual[channel]) &&
                actual[channel] >= 0.0 && actual[channel] <= peak;
            const auto error = std::abs(
                actual[channel] - expected[channel]);
            if (error > maximumError)
            {
                maximumError = error;
                maximumErrorScene = scene;
                maximumErrorChannel = channel;
            }
            if (broadSample)
                broadTotalError += error;
            else
                holdoutTotalError += error;
        }
    }

    void Report(ProductionToneMapperAlgorithm algorithm, AgxLook look,
        std::size_t broadCount, std::size_t holdoutCount)
    {
        const auto measured = quality.Summary();
        const auto broadMeanError = broadTotalError /
            static_cast<double>(broadCount * 3U);
        const auto holdoutMeanError = holdoutTotalError /
            static_cast<double>(holdoutCount * 3U);
        std::fprintf(stdout,
            "operator LUT CPU %s: algorithm=%u look=%u peak=%.0f "
            "broadSamples=%zu holdoutSamples=%zu "
            "allMaxNits=%.9f broadMeanNits=%.9f "
            "holdoutMeanNits=%.9f max_delta_e_itp=%.9f "
            "broad_p99_delta_e_itp=%.9f holdout_p99_delta_e_itp=%.9f "
            "scene=(%.6f,%.6f,%.6f) channel=%zu\n",
            "parity",
            static_cast<unsigned>(algorithm), static_cast<unsigned>(look), peak, broadCount,
            holdoutCount, maximumError, broadMeanError, holdoutMeanError,
            measured.maximumDeltaEItp, measured.broadP99DeltaEItp,
            measured.holdoutP99DeltaEItp,
            maximumErrorScene.red, maximumErrorScene.green,
            maximumErrorScene.blue, maximumErrorChannel);
        FO4HDR_CHECK(measured.MeetsPracticalLimit(edge, ceiling));
        FO4HDR_CHECK(outsideBt709Observed);
        FO4HDR_CHECK(finiteAndContained);
    }
};

struct NeutralStatistics
{
    std::array<double, 3> previousNeutralPqCodes{};
    std::array<double, 3> runningNeutralMaximumPqCodes{};
    double maximumNeutralTintPqCodes{};
    double maximumNeutralAdjacentDecreasePqCodes{};
    double maximumNeutralDrawdownPqCodes{};
    double maximumNeutralErrorNits{};

    void Record(LinearRgb reference, LinearRgb sampled, std::size_t sampleIndex)
    {
        maximumNeutralErrorNits = std::max({maximumNeutralErrorNits,
            std::abs(sampled.red - reference.red),
            std::abs(sampled.green - reference.green),
            std::abs(sampled.blue - reference.blue)});
        const std::array referencePqCodes{
            1023.0 * EncodeSt2084Pq(reference.red),
            1023.0 * EncodeSt2084Pq(reference.green),
            1023.0 * EncodeSt2084Pq(reference.blue)};
        const std::array sampledPqCodes{
            1023.0 * EncodeSt2084Pq(sampled.red),
            1023.0 * EncodeSt2084Pq(sampled.green),
            1023.0 * EncodeSt2084Pq(sampled.blue)};
        for (std::size_t first = 0; first < 3U; ++first)
        {
            if (sampleIndex != 0U)
                maximumNeutralAdjacentDecreasePqCodes = std::max(
                    maximumNeutralAdjacentDecreasePqCodes,
                    previousNeutralPqCodes[first] -
                        sampledPqCodes[first]);
            previousNeutralPqCodes[first] = sampledPqCodes[first];
            runningNeutralMaximumPqCodes[first] = std::max(
                runningNeutralMaximumPqCodes[first],
                sampledPqCodes[first]);
            maximumNeutralDrawdownPqCodes = std::max(
                maximumNeutralDrawdownPqCodes,
                runningNeutralMaximumPqCodes[first] -
                    sampledPqCodes[first]);
            for (std::size_t second = first + 1U;
                 second < 3U; ++second)
            {
                const auto sourceDifference =
                    referencePqCodes[first] -
                    referencePqCodes[second];
                const auto sampledDifference =
                    sampledPqCodes[first] - sampledPqCodes[second];
                maximumNeutralTintPqCodes = std::max(
                    maximumNeutralTintPqCodes,
                    std::abs(sampledDifference - sourceDifference));
            }
        }
    }

    void Report(ProductionToneMapperAlgorithm algorithm, AgxLook look, double peak) const
    {
        constexpr std::size_t neutralSampleCount{4096};
        constexpr double neutralTintBoundPqCodes{1.25};
        // Adjacent reconstructed samples may jitter by half a 10-bit
        // code; cumulative ripple has a separate two-endpoint budget.
        constexpr double adjacentJitterBoundPqCodes{0.5};
        constexpr double neutralRippleBoundPqCodes{1.75};
        std::fprintf(stdout,
            "neutral LUT CPU algorithm=%u look=%u peak=%.0f samples=%zu "
            "max_nits=%.9f "
            "tint_max_pq_codes=%.9f/%.2f "
            "adjacent_jitter_max_pq_codes=%.9f/%.2f "
            "running_max_drawdown_pq_codes=%.9f/%.2f\n",
            static_cast<unsigned>(algorithm), static_cast<unsigned>(look), peak, neutralSampleCount,
            maximumNeutralErrorNits,
            maximumNeutralTintPqCodes, neutralTintBoundPqCodes,
            maximumNeutralAdjacentDecreasePqCodes,
            adjacentJitterBoundPqCodes,
            maximumNeutralDrawdownPqCodes,
            neutralRippleBoundPqCodes);
        FO4HDR_CHECK(maximumNeutralTintPqCodes <=
            neutralTintBoundPqCodes);
        FO4HDR_CHECK(maximumNeutralAdjacentDecreasePqCodes <=
            adjacentJitterBoundPqCodes);
        FO4HDR_CHECK(maximumNeutralDrawdownPqCodes <=
            neutralRippleBoundPqCodes);
    }
};

struct LutTestCase
{
    ProductionToneMapperAlgorithm algorithm;
    double peak;
    OperatorLutData& lut;
    const Aces2Transform* aces2;
    const ToneMapperParameters& parameters;

    [[nodiscard]] LinearRgb MapAnalytic(LinearRgb scene) const noexcept
    {
        if (algorithm == ProductionToneMapperAlgorithm::aces2)
            return aces2 != nullptr ?
                MapAdaptedAces2ToBt2020Nits(*aces2, scene) : LinearRgb{};
        if (algorithm == ProductionToneMapperAlgorithm::agX)
            return MapAgxToBt2020Nits(scene, peak, parameters);
        if (algorithm == ProductionToneMapperAlgorithm::gt7)
            return MapGt7ToBt2020Nits(scene, peak);
        return {};
    }

    void CheckMetadata() const
    {
        FO4HDR_CHECK(lut.algorithm == algorithm);
        FO4HDR_CHECK(lut.edge == QualifiedOperatorLutEdge(algorithm, OperatorLutTarget::hdr10,
            parameters.agxLook));
        FO4HDR_CHECK(lut.edge >= 64U);
        FO4HDR_CHECK(lut.textureEdge ==
            lut.edge + kOperatorLutCoefficientPadding);
        FO4HDR_CHECK(lut.inputShaperMinimum ==
            OperatorLutInputShaperMinimum(algorithm, peak));
        FO4HDR_CHECK(lut.inputShaperMaximum ==
            OperatorLutInputShaperMaximum(algorithm, peak));
        FO4HDR_CHECK(lut.inputOffset == OperatorLutInputOffset(algorithm));
        FO4HDR_CHECK(lut.rgba16.size() ==
            static_cast<std::size_t>(lut.textureEdge) *
                lut.textureEdge * lut.textureEdge * 4U);
    }

    void CheckTexels() const
    {
        bool finiteRawTexels{true};
        bool uniformAlpha{true};
        // Alpha is the black-endpoint switch: zero for a look whose black is lifted.
        const auto alpha = algorithm == ProductionToneMapperAlgorithm::agX &&
            AgxLookLiftsBlack(parameters) ? 0.0 : 1.0;
        for (std::size_t index = 0;
             index < lut.rgba16.size(); index += 4U)
        {
            for (std::size_t channel = 0; channel < 3U; ++channel)
                finiteRawTexels = finiteRawTexels && std::isfinite(
                    HalfToDouble(lut.rgba16[index + channel]));
            uniformAlpha = uniformAlpha &&
                HalfToDouble(lut.rgba16[index + 3U]) == alpha;
        }
        FO4HDR_CHECK(finiteRawTexels);
        FO4HDR_CHECK(uniformAlpha);
    }

    void CheckCorpus() const
    {
        auto corpus = test::BuildOperatorLutCorpus(peak);
        const auto broadCount = corpus.size();
        const auto holdout = test::BuildOperatorLutHoldoutCorpus();
        const auto holdoutCount = holdout.size();
        corpus.insert(corpus.end(), holdout.begin(), holdout.end());
        FO4HDR_CHECK(broadCount != 0U);
        FO4HDR_CHECK(holdoutCount == 32768U);
        CorpusStatistics statistics{peak, lut.edge, test::UsesOperatorLutCeiling(lut)};
        for (std::size_t sampleIndex = 0;
             sampleIndex < corpus.size(); ++sampleIndex)
        {
            const auto scene = corpus[sampleIndex];
            const auto analytic = MapAnalytic(scene);
            const auto sampled = SampleOperatorLut(lut, scene);
            statistics.Record(scene, sampled, analytic, sampleIndex < broadCount);
            statistics.quality.Record(DeltaEItpBt2020Nits(analytic, sampled),
                sampleIndex < broadCount ? OperatorLutQualityRegion::broad :
                    OperatorLutQualityRegion::holdout);
        }
        statistics.Report(algorithm, parameters.agxLook, broadCount, holdoutCount);
        const auto evaluatedQuality = EvaluateOperatorLutQuality(lut);
        const auto independentQuality = statistics.quality.Summary();
        std::fprintf(stdout, "operator LUT CPU full quality algorithm=%u look=%u peak=%.0f "
            "samples=%u max_delta_e_itp=%.9f broad_p99_delta_e_itp=%.9f "
            "holdout_p99_delta_e_itp=%.9f\n", static_cast<unsigned>(algorithm),
            static_cast<unsigned>(parameters.agxLook), peak,
            evaluatedQuality.sampleCount, evaluatedQuality.maximumDeltaEItp,
            evaluatedQuality.broadP99DeltaEItp, evaluatedQuality.holdoutP99DeltaEItp);
        FO4HDR_CHECK(evaluatedQuality.MeetsPracticalLimit(lut));
        FO4HDR_CHECK(test::UsesOperatorLutCeiling(lut) == (algorithm == ProductionToneMapperAlgorithm::aces2));
        FO4HDR_CHECK(evaluatedQuality.sampleCount == 78687U);
        FO4HDR_CHECK(test::Approx(evaluatedQuality.broadP99DeltaEItp,
            independentQuality.broadP99DeltaEItp, 1.0e-8));
        FO4HDR_CHECK(test::Approx(evaluatedQuality.holdoutP99DeltaEItp,
            independentQuality.holdoutP99DeltaEItp, 1.0e-8));
        FO4HDR_CHECK(evaluatedQuality.maximumDeltaEItp >=
            independentQuality.maximumDeltaEItp - 1.0e-8);
    }

    void CheckNeutral() const
    {
        constexpr double maximumInput = 65504.0;
        constexpr std::size_t neutralSampleCount{4096};
        const auto maximumInputEv = std::log2(maximumInput);
        NeutralStatistics statistics;
        for (std::size_t sampleIndex = 0;
             sampleIndex < neutralSampleCount; ++sampleIndex)
        {
            const auto fraction = static_cast<double>(sampleIndex) /
                static_cast<double>(neutralSampleCount - 1U);
            const auto value = std::exp2(
                -24.0 + (maximumInputEv + 24.0) * fraction);
            const auto sceneValue = static_cast<double>(
                static_cast<float>(value));
            const LinearRgb scene{sceneValue, sceneValue, sceneValue};
            const auto reference = MapAnalytic(scene);
            const auto sampled = SampleOperatorLut(lut, scene);
            statistics.Record(reference, sampled, sampleIndex);
        }
        statistics.Report(algorithm, parameters.agxLook, peak);
    }

    void CheckNearBlack() const
    {
        double darkMaximumNits{};
        double darkMaximumPqCodes{};
        double darkTotalPqCodes{};
        const auto darkCorpus = test::BuildNearBlackOperatorCorpus();
        for (const auto scene : darkCorpus)
        {
            const auto reference = MapAnalytic(scene);
            const auto sampled = SampleOperatorLut(lut, scene);
            const std::array expected{reference.red, reference.green, reference.blue};
            const std::array actual{sampled.red, sampled.green, sampled.blue};
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                FO4HDR_CHECK(std::isfinite(actual[channel]) &&
                    actual[channel] >= 0.0 && actual[channel] <= peak);
                darkMaximumNits = std::max(darkMaximumNits,
                    std::abs(actual[channel] - expected[channel]));
                const auto codes = 1023.0 * std::abs(EncodeSt2084Pq(actual[channel]) -
                    EncodeSt2084Pq(expected[channel]));
                darkMaximumPqCodes = std::max(darkMaximumPqCodes, codes);
                darkTotalPqCodes += codes;
            }
        }
        std::fprintf(stdout, "near-black LUT CPU algorithm=%u look=%u peak=%.0f samples=%zu "
            "max_nits=%.9f max_pq_codes=%.9f mean_pq_codes=%.9f\n",
            static_cast<unsigned>(algorithm), static_cast<unsigned>(parameters.agxLook), peak,
            darkCorpus.size(), darkMaximumNits,
            darkMaximumPqCodes, darkTotalPqCodes / (darkCorpus.size() * 3.0));
    }

    void CheckRepeatedBuild() const
    {
        const auto duplicate = BuildOperatorLut(algorithm, peak, parameters);
        FO4HDR_CHECK(duplicate.IsValid());
        FO4HDR_CHECK(duplicate.rgba16 == lut.rgba16);
        std::atomic<std::uint64_t> generation{2};
        FO4HDR_CHECK(!EvaluateOperatorLutQuality(lut, {&generation, 1}).available);
        const auto coefficient = lut.rgba16.front();
        lut.rgba16.front() = 0x7E00U;
        FO4HDR_CHECK(!EvaluateOperatorLutQuality(lut).available);
        lut.rgba16.front() = coefficient;

        // Exercise sanitization independently from the finite corpus. Every
        // operator maps positive infinity to the finite FP16 maximum.
        CheckRgb(SampleOperatorLut(lut, {-1.0, 0.18, 1.0}),
            SampleOperatorLut(lut, {0.0, 0.18, 1.0}), 0.0);
        CheckRgb(SampleOperatorLut(lut, {nan, -infinity, infinity}),
            SampleOperatorLut(lut, {0.0, 0.0, 65504.0}), 0.0);

        // Reuse the coefficient data while checking that invalid metadata
        // is rejected.
        const auto checkInvalidField = [this](auto& field, auto bad) {
            const auto original = field;
            field = bad;
            FO4HDR_CHECK(!lut.IsValid());
            field = original;
        };
        checkInvalidField(lut.edge, 0U);
        checkInvalidField(lut.textureEdge, 0U);
        checkInvalidField(lut.inputOffset, 0.0);
        checkInvalidField(lut.inputShaperMinimum, 0.0);
        checkInvalidField(lut.inputShaperMaximum, 0.0);
        checkInvalidField(lut.displayPeakNits, nan);
        checkInvalidField(lut.algorithm, invalidAlgorithm);
        const auto alpha = lut.rgba16.back();
        lut.rgba16.pop_back();
        FO4HDR_CHECK(!lut.IsValid());
        lut.rgba16.push_back(alpha);
        FO4HDR_CHECK(lut.IsValid());
    }
};

void CheckOperatorLutCase(ProductionToneMapperAlgorithm algorithm, double peak,
    const ToneMapperParameters& parameters = {})
{
    CheckShaperContract(algorithm, peak);
    auto lut = BuildOperatorLut(algorithm, peak, parameters);
    FO4HDR_CHECK(lut.IsValid());
    if (!lut.IsValid()) return;
    const auto aces2 = algorithm == ProductionToneMapperAlgorithm::aces2 ?
        CreateAces2Transform(peak) : Aces2TransformHandle{};
    FO4HDR_CHECK(algorithm != ProductionToneMapperAlgorithm::aces2 || aces2 != nullptr);
    if (algorithm == ProductionToneMapperAlgorithm::aces2 && !aces2) return;
    const LutTestCase checks{algorithm, peak, lut, aces2.get(), parameters};
    checks.CheckMetadata();
    checks.CheckTexels();
    checks.CheckCorpus();
    checks.CheckNeutral();
    checks.CheckNearBlack();
    if (peak == 1000.0) checks.CheckRepeatedBuild();
}

void TestOperatorLutContractAndCorpus()
{
    TestInterpolationFixture();
    TestInvalidOperatorLuts();
    for (const auto algorithm : algorithms)
        for (const auto peak : {400.0, 430.0, 1000.0, 2000.0})
        {
            CheckOperatorLutCase(algorithm, peak);
        }
    // Each AgX look's own table meets the same CPU gates at its own defaults.
    ToneMapperParameters punchy{};
    punchy.agxLook = AgxLook::punchy;
    for (const auto peak : {400.0, 430.0, 1000.0, 2000.0})
        CheckOperatorLutCase(ProductionToneMapperAlgorithm::agX, peak, punchy);
}

// Qualification bakes candidate edges through the production path; edge 0 is
// the measured table itself.
void TestExplicitLatticeEdges()
{
    using enum ProductionToneMapperAlgorithm;
    const auto measured = BuildOperatorLut(agX, 1000.0);
    const auto viaSeam = BuildOperatorLutAtEdge({.algorithm = agX, .displayPeakNits = 1000.0});
    FO4HDR_CHECK(viaSeam.IsValid() && viaSeam.edge == kAgxOperatorLutEdge);
    FO4HDR_CHECK(viaSeam.rgba16 == measured.rgba16);
    const auto candidate = BuildOperatorLutAtEdge(
        {.algorithm = agX, .displayPeakNits = 1000.0, .edge = 40U});
    FO4HDR_CHECK(candidate.IsValid());
    FO4HDR_CHECK(candidate.edge == 40U && candidate.textureEdge == 42U);
    FO4HDR_CHECK(candidate.rgba16.size() == std::size_t{42U} * 42U * 42U * 4U);
    // An SDR table takes its operator's fixed white, whatever the request says.
    const auto sdr = BuildOperatorLutAtEdge({.algorithm = gt7, .target = OperatorLutTarget::sdr,
        .displayPeakNits = 1000.0, .parameters = kDefaultSdrToneMapperParameters, .edge = 33U});
    FO4HDR_CHECK(sdr.IsValid() && sdr.edge == 33U);
    FO4HDR_CHECK(sdr.displayPeakNits == SdrOperatorWhiteNits(gt7));
    for (const auto edge : {kMinimumOperatorLutEdge - 1U, kMaximumOperatorLutEdge + 1U})
        FO4HDR_CHECK(BuildOperatorLutAtEdge(
            {.algorithm = agX, .displayPeakNits = 1000.0, .edge = edge}).rgba16.empty());
}

// Default AgX's tables never depend on another look's settings.
void TestDefaultAgxTablesIgnoreLooks()
{
    using enum ProductionToneMapperAlgorithm;
    auto parameters = kDefaultSdrToneMapperParameters;
    for (auto& look : parameters.agxLooks)
        look = {.middleGrayEv = -0.5, .contrast = 2.3, .hdrPurity = 0.25, .hdrShoulderPower = 1.75,
            .intensity = 0.4};
    FO4HDR_CHECK(BuildOperatorLut(agX, 1000.0, parameters).rgba16 ==
        BuildOperatorLut(agX, 1000.0, kDefaultSdrToneMapperParameters).rgba16);
    FO4HDR_CHECK(BuildSdrOperatorLut(agX, parameters).rgba16 == BuildSdrOperatorLut(agX).rgba16);
}

// A look whose black is lifted marks its table and keeps that black at exact
// black; every other table returns the black endpoint there.
// A lifted-black table, at its look's own edge, samples exact black to the
// look's own black in every channel.
void CheckLiftedBlack(AgxLook look, const ToneMapperParameters& parameters, const OperatorLutData& lut)
{
    const auto black = SampleOperatorLut(lut, {});
    const auto analytic = MapAgxToBt2020Nits({}, 1000.0, parameters);
    const auto error = DeltaEItpBt2020Nits(analytic, black);
    std::fprintf(stdout, "lifted black LUT CPU look=%u edge=%u analytic_nits=%.6f sampled_nits=%.6f "
        "delta_e_itp=%.6f\n", static_cast<unsigned>(look), lut.edge, analytic.green, black.green, error);
    FO4HDR_CHECK(lut.edge == QualifiedOperatorLutEdge(ProductionToneMapperAlgorithm::agX, OperatorLutTarget::hdr10, look));
    FO4HDR_CHECK(std::min({black.red, black.green, black.blue}) > 0.0);
    FO4HDR_CHECK(analytic.green > 1.0e-3);
    FO4HDR_CHECK(error <= 1.0);
}

void TestLiftedBlackLooks()
{
    using enum ProductionToneMapperAlgorithm;
    for (std::size_t index = 0; index < kAgxLookCount; ++index)
    {
        const auto look = static_cast<AgxLook>(index);
        ToneMapperParameters parameters{};
        parameters.agxLook = look;
        // The look's own response, not the flag under test, says whether its black is lifted.
        const auto lifted = MapAgxToBt2020Nits({}, 1000.0, parameters).green > 1.0e-3;
        FO4HDR_CHECK(AgxLookLiftsBlack(parameters) == lifted);
        FO4HDR_CHECK(HalfToDouble(BuildSdrOperatorLut(agX, parameters).rgba16[3]) == (lifted ? 0.0 : 1.0));
        // The endpoint needs no fine lattice; a lifted black is judged at the look's own edge.
        const auto lut = BuildOperatorLutAtEdge({.algorithm = agX, .displayPeakNits = 1000.0,
            .parameters = parameters, .edge = lifted ? 0U : kMinimumOperatorLutEdge});
        FO4HDR_CHECK(lut.IsValid());
        if (!lut.IsValid()) continue;
        FO4HDR_CHECK(HalfToDouble(lut.rgba16[3]) == (lifted ? 0.0 : 1.0));
        if (lifted)
            CheckLiftedBlack(look, parameters, lut);
        else
            CheckRgb(SampleOperatorLut(lut, {}), {}, 0.0);
    }
}

// Each AgX look renders at its own measured edges; other operators ignore the
// look, and a look outside the enumeration has none.
void TestAgxLookEdges()
{
    using enum ProductionToneMapperAlgorithm;
    struct LookEdges
    {
        AgxLook look;
        std::uint32_t hdr, sdr;
    };
    for (const auto [look, hdr, sdr] : {LookEdges{AgxLook::standard, 66U, 45U},
             LookEdges{AgxLook::punchy, 84U, 56U}})
    {
        FO4HDR_CHECK(QualifiedOperatorLutEdge(agX, OperatorLutTarget::hdr10, look) == hdr);
        FO4HDR_CHECK(QualifiedOperatorLutEdge(agX, OperatorLutTarget::sdr, look) == sdr);
    }
    FO4HDR_CHECK(QualifiedOperatorLutEdge(aces2, OperatorLutTarget::hdr10, AgxLook::punchy) ==
        kAces2OperatorLutEdge);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(gt7, OperatorLutTarget::sdr, AgxLook::punchy) ==
        kSdrGt7OperatorLutEdge);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(
        agX, OperatorLutTarget::hdr10, static_cast<AgxLook>(kAgxLookCount)) == 0U);
}

void TestOperatorLutCancellation()
{
    std::atomic<std::uint64_t> generation{7};
    FO4HDR_CHECK(!OperatorLutCancellation{}.IsCancelled());
    const OperatorLutCancellation cancellation{&generation, 7};
    FO4HDR_CHECK(!cancellation.IsCancelled());
    generation.store(8, std::memory_order_release);
    FO4HDR_CHECK(cancellation.IsCancelled());
    const auto discarded = BuildOperatorLut(
        ProductionToneMapperAlgorithm::agX, 1000.0, {}, cancellation);
    FO4HDR_CHECK(!discarded.IsValid());
    FO4HDR_CHECK(discarded.rgba16.empty());
}
}  // namespace

void RunOperatorLutTests()
{
    TestOperatorLutContractAndCorpus();
    TestExplicitLatticeEdges();
    TestDefaultAgxTablesIgnoreLooks();
    TestLiftedBlackLooks();
    TestAgxLookEdges();
    TestOperatorLutCancellation();
}
}  // namespace fo4hdr::tests
