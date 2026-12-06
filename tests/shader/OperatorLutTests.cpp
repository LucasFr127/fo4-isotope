// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ShaderTestSuite.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "OperatorLutCaseRunner.hpp"

#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "OperatorLutLattice.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace
{

using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
using Clock = std::chrono::steady_clock;
using Pixel = OperatorLutPixel;
constexpr UINT kWidth = kOperatorLutBatchWidth;

double Milliseconds(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

const char *Name(Algorithm algorithm)
{
    switch (algorithm) {
    case Algorithm::aces2:
        return "ACES2";
    case Algorithm::agX:
        return "AgX";
    case Algorithm::gt7:
        return "GT7";
    case Algorithm::openDrt:
        return "OpenDRT";
    case Algorithm::spektrafilm:
        return "spektrafilm";
    case Algorithm::sigmoid:
        return "Sigmoid";
    }
    return "unknown";
}

bool IsAces2Family(Algorithm algorithm)
{
    return algorithm == Algorithm::aces2;
}

// OpenDRT's, spektrafilm's and sigmoid's HDR responses are their tables' own
// references.
bool HasOwnHdrReference(Algorithm algorithm)
{
    constexpr std::array own{Algorithm::openDrt, Algorithm::spektrafilm, Algorithm::sigmoid};
    return std::ranges::find(own, algorithm) != own.end();
}

struct OperatorCorpus
{
    std::vector<fo4hdr::LinearRgb> corpus;
    std::size_t broadEnd{}, holdoutBegin{}, holdoutEnd{}, darkBegin{}, darkEnd{}, neutralBegin{}, neutralEnd{};
    UINT height{};
    std::vector<Pixel> pixels;

    void AppendNeutral()
    {
        constexpr std::size_t neutralSampleCount{4096};
        neutralBegin = corpus.size();
        const auto maximumInputEv = std::log2(fo4hdr::kOperatorLutSceneMaximum);
        for (std::size_t sampleIndex = 0; sampleIndex < neutralSampleCount; ++sampleIndex) {
            const auto fraction = static_cast<double>(sampleIndex) / static_cast<double>(neutralSampleCount - 1U);
            const auto value =
                static_cast<double>(static_cast<float>(std::exp2(-24.0 + (maximumInputEv + 24.0) * fraction)));
            corpus.push_back({value, value, value});
        }
        neutralEnd = corpus.size();
    }

    void AppendHostile()
    {
        constexpr auto nan = std::numeric_limits<float>::quiet_NaN();
        constexpr auto infinity = std::numeric_limits<float>::infinity();
        for (const fo4hdr::LinearRgb input :
             {fo4hdr::LinearRgb{nan, -infinity, infinity}, fo4hdr::LinearRgb{-1.0, 0.18, 1.0},
              fo4hdr::LinearRgb{infinity, 0.0, 0.0}, fo4hdr::LinearRgb{0.0, infinity, 0.0},
              fo4hdr::LinearRgb{0.0, 0.0, infinity}})
            corpus.push_back(input);
    }

    void PreparePixels()
    {
        if (corpus.empty() || corpus.size() > kWidth * D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
            throw std::runtime_error("Operator corpus cannot fit the test texture");
        }
        height = static_cast<UINT>((corpus.size() + kWidth - 1) / kWidth);
        pixels.resize(static_cast<std::size_t>(kWidth) * height);
        for (std::size_t index = 0; index < corpus.size(); ++index) {
            pixels[index] = {static_cast<float>(corpus[index].red), static_cast<float>(corpus[index].green),
                             static_cast<float>(corpus[index].blue), 1.0F};
        }
    }

    explicit OperatorCorpus(double peak)
    {
        corpus = fo4hdr::test::BuildOperatorLutCorpus(peak);
        broadEnd = corpus.size();
        const auto holdout = fo4hdr::test::BuildOperatorLutHoldoutCorpus();
        holdoutBegin = corpus.size();
        corpus.insert(corpus.end(), holdout.begin(), holdout.end());
        holdoutEnd = corpus.size();
        if (broadEnd == 0U || holdout.size() != 32768U)
            throw std::runtime_error("Operator LUT validation corpus is incomplete");
        const auto darkCorpus = fo4hdr::test::BuildNearBlackOperatorCorpus();
        darkBegin = corpus.size();
        corpus.insert(corpus.end(), darkCorpus.begin(), darkCorpus.end());
        darkEnd = corpus.size();
        AppendNeutral();
        AppendHostile();
        PreparePixels();
    }
};

struct OperatorTimings
{
    Clock::time_point bakeStart, bakeEnd, uploadStart, uploadEnd;
    double gpuMilliseconds;
    bool benchmark;
};

struct OperatorSample
{
    std::size_t index;
    const Pixel &actual;
    fo4hdr::LinearRgb scene, expected;
    std::array<double, 3> expectedChannels, sampledChannels;
};

struct OperatorVerdict
{
    double broadMeanError, holdoutMeanError;
    fo4hdr::test::OperatorLutQuality total, approximation, sampler;
    bool defaultParameters;
    bool passed;
    bool tintPassed;
};

struct OperatorMeasurements
{
    const OperatorCorpus &dataset;
    Algorithm algorithm;
    double peak;
    const fo4hdr::ToneMapperParameters &parameters;
    const fo4hdr::Aces2TransformHandle &aces;
    const fo4hdr::OperatorLutData &lut;
    // SDR cases measure in the 203-nit metric space; their peak is that white.
    const fo4hdr::test::OperatorLutReference *sdrReference{};
    // An HDR case without a retained transform here measures against its table's reference.
    const fo4hdr::test::OperatorLutReference *hdrReference{};
    // An HDR AgX or GT7 case's transform, retained for its peak and parameters.
    const fo4hdr::AgxTransform *agxTransform{};
    const fo4hdr::Gt7Transform *gt7Transform{};
    double maximumError{};
    double maximumApproximationError{};
    double broadErrorSum{};
    double holdoutErrorSum{};
    double maximumSamplerError{};
    double darkApproximationCodes{};
    double darkSamplerCodes{};
    double darkOutputCodes{};
    // Gray statistics count the table's display codes, as the CPU bounds do.
    std::array<double, 3> previousNeutralCodes{};
    std::array<double, 3> runningNeutralMaximumCodes{};
    std::array<double, 3> runningNeutralExpectedMaximumCodes{};
    std::array<double, 3> runningNeutralMaximumInputs{};
    std::array<fo4hdr::LinearRgb, 3> runningNeutralMaximumOutputs{};
    std::array<fo4hdr::LinearRgb, 3> runningNeutralMaximumReferences{};
    double maximumNeutralTintCodes{};
    double maximumNeutralAdjacentDecreaseCodes{};
    double maximumNeutralDrawdownCodes{};
    std::size_t worstNeutralDrawdownChannel{};
    double worstNeutralDrawdownMaximumInput{};
    double worstNeutralDrawdownCurrentInput{};
    fo4hdr::LinearRgb worstNeutralDrawdownMaximumOutput{};
    fo4hdr::LinearRgb worstNeutralDrawdownCurrentOutput{};
    fo4hdr::LinearRgb worstNeutralDrawdownMaximumReference{};
    fo4hdr::LinearRgb worstNeutralDrawdownCurrentReference{};
    std::size_t worstIndex{};
    std::size_t worstChannel{};
    double worstActual{};
    double worstExpected{};
    bool contained = true;
    fo4hdr::test::OperatorLutQualityMeasurements totalQuality, approximationQuality, samplerQuality;

    void MeasureDark(const OperatorSample &sample, std::size_t channel)
    {
        const auto &[index, actual, scene, expected, expectedChannels, sampledChannels] = sample;
        const auto darkBegin = dataset.darkBegin, darkEnd = dataset.darkEnd;
        if (index >= darkBegin && index < darkEnd) {
            const auto actualPq = fo4hdr::EncodeSt2084Pq(actual[channel]);
            const auto sampledPq = fo4hdr::EncodeSt2084Pq(sampledChannels[channel]);
            const auto expectedPq = fo4hdr::EncodeSt2084Pq(expectedChannels[channel]);
            darkApproximationCodes = std::max(darkApproximationCodes, 1023.0 * std::abs(sampledPq - expectedPq));
            darkSamplerCodes = std::max(darkSamplerCodes, 1023.0 * std::abs(actualPq - sampledPq));
            darkOutputCodes = std::max(darkOutputCodes, 1023.0 * std::abs(actualPq - expectedPq));
        }
    }

    void AccumulateRegionError(std::size_t index, double error)
    {
        const auto broadEnd = dataset.broadEnd, holdoutBegin = dataset.holdoutBegin, holdoutEnd = dataset.holdoutEnd;
        if (index < broadEnd)
            broadErrorSum += error;
        else if (index >= holdoutBegin && index < holdoutEnd)
            holdoutErrorSum += error;
    }

    void MeasureChannel(const OperatorSample &sample, std::size_t channel)
    {
        const auto &[index, actual, scene, expected, expectedChannels, sampledChannels] = sample;

        contained = contained && std::isfinite(actual[channel]) && actual[channel] >= 0.0F && actual[channel] <= peak;
        const auto error = std::abs(actual[channel] - expectedChannels[channel]);
        const auto approximationError = std::abs(sampledChannels[channel] - expectedChannels[channel]);
        MeasureDark(sample, channel);
        AccumulateRegionError(index, error);
        maximumApproximationError = std::max(maximumApproximationError, approximationError);
        maximumSamplerError = std::max(maximumSamplerError, std::abs(actual[channel] - sampledChannels[channel]));
        if (error > maximumError) {
            maximumError = error;
            worstIndex = index;
            worstChannel = channel;
            worstActual = actual[channel];
            worstExpected = expectedChannels[channel];
        }
    }

    void MeasureTint(const std::array<double, 3> &expectedCodes, const std::array<double, 3> &actualCodes)
    {
        for (std::size_t first = 0; first < 3U; ++first) {
            for (std::size_t second = first + 1U; second < 3U; ++second) {
                const auto sourceDifference = expectedCodes[first] - expectedCodes[second];
                const auto sampledDifference = actualCodes[first] - actualCodes[second];
                maximumNeutralTintCodes =
                    std::max(maximumNeutralTintCodes, std::abs(sampledDifference - sourceDifference));
            }
        }
    }

    // A gray sample's response and GPU output in display codes; SDR codes come
    // from the contained relative output, not from its metric nits.
    std::array<std::array<double, 3>, 2> NeutralCodes(const OperatorSample &sample, const Pixel &raw) const
    {
        const auto response = sdrReference != nullptr ? sdrReference->Map(sample.scene) : sample.expected;
        return {fo4hdr::test::OperatorLutDisplayCodes(lut, response),
                fo4hdr::test::OperatorLutDisplayCodes(lut, {raw[0], raw[1], raw[2]})};
    }

    void MeasureNeutral(const OperatorSample &sample, const Pixel &raw)
    {
        const auto &[index, actual, scene, expected, expectedChannels, sampledChannels] = sample;
        const auto neutralBegin = dataset.neutralBegin;
        const auto [expectedCodes, actualCodes] = NeutralCodes(sample, raw);
        for (std::size_t channel = 0; channel < 3U; ++channel) {
            if (index != neutralBegin)
                maximumNeutralAdjacentDecreaseCodes = std::max(
                    maximumNeutralAdjacentDecreaseCodes, previousNeutralCodes[channel] - actualCodes[channel]);
            previousNeutralCodes[channel] = actualCodes[channel];
            if (index == neutralBegin || actualCodes[channel] > runningNeutralMaximumCodes[channel]) {
                runningNeutralMaximumCodes[channel] = actualCodes[channel];
                runningNeutralMaximumInputs[channel] = scene.red;
                runningNeutralMaximumOutputs[channel] = {actual[0], actual[1], actual[2]};
                runningNeutralMaximumReferences[channel] = expected;
            }
            // Codes are never negative, so the zeroed maximum starts the response's run.
            runningNeutralExpectedMaximumCodes[channel] =
                std::max(runningNeutralExpectedMaximumCodes[channel], expectedCodes[channel]);
            // The table's fall below its running maximum beyond the response's own.
            const auto drawdown = (runningNeutralMaximumCodes[channel] - actualCodes[channel]) -
                                  (runningNeutralExpectedMaximumCodes[channel] - expectedCodes[channel]);
            if (drawdown > maximumNeutralDrawdownCodes) {
                maximumNeutralDrawdownCodes = drawdown;
                worstNeutralDrawdownChannel = channel;
                worstNeutralDrawdownMaximumInput = runningNeutralMaximumInputs[channel];
                worstNeutralDrawdownCurrentInput = scene.red;
                worstNeutralDrawdownMaximumOutput = runningNeutralMaximumOutputs[channel];
                worstNeutralDrawdownCurrentOutput = {actual[0], actual[1], actual[2]};
                worstNeutralDrawdownMaximumReference = runningNeutralMaximumReferences[channel];
                worstNeutralDrawdownCurrentReference = expected;
            }
        }
        MeasureTint(expectedCodes, actualCodes);
    }

    const char *Label() const
    {
        return sdrReference != nullptr ? "SDR operator LUT " : "Direct operator LUT ";
    }

    fo4hdr::LinearRgb Metric(const fo4hdr::LinearRgb &value) const
    {
        return fo4hdr::test::OperatorLutMetricNits(lut, value);
    }

    // SDR output must already lie in [0, 1] BT.709 before the metric mapping.
    Pixel MeasuredPixel(const Pixel &raw)
    {
        if (sdrReference == nullptr)
            return raw;
        for (std::size_t channel = 0; channel < 3; ++channel)
            contained = contained && std::isfinite(raw[channel]) && raw[channel] >= 0.0F && raw[channel] <= 1.0F;
        const auto metric = Metric({raw[0], raw[1], raw[2]});
        return {static_cast<float>(metric.red), static_cast<float>(metric.green), static_cast<float>(metric.blue),
                raw[3]};
    }

    // The retained transform gives each color what a transform built for it would.
    fo4hdr::LinearRgb MapAgxOrGt7(const fo4hdr::LinearRgb &scene) const
    {
        if (algorithm == Algorithm::agX)
            return agxTransform != nullptr ? fo4hdr::MapAgxToBt2020Nits(*agxTransform, scene)
                                           : fo4hdr::MapAgxToBt2020Nits(scene, peak, parameters);
        return gt7Transform != nullptr
                   ? fo4hdr::ContainBt2020Nits(fo4hdr::EvaluateGt7LutNits(*gt7Transform, scene), peak)
                   : fo4hdr::MapGt7ToBt2020Nits(scene, peak, parameters);
    }

    fo4hdr::LinearRgb Reference(const fo4hdr::LinearRgb &scene) const
    {
        if (sdrReference != nullptr)
            return Metric(sdrReference->Map(scene));
        if (hdrReference != nullptr)
            return hdrReference->Map(scene);
        return algorithm == Algorithm::aces2
                   ? fo4hdr::MapAdaptedAces2ToBt2020Nits(*aces, scene, parameters.acesLookIntensity,
                                                         parameters.acesShadowLift)
                   : MapAgxOrGt7(scene);
    }

    // The GPU output holds one pixel per corpus color.
    void Measure(std::span<const Pixel> output)
    {
        const auto &[corpus, broadEnd, holdoutBegin, holdoutEnd, darkBegin, darkEnd, neutralBegin, neutralEnd, height,
                     pixels] = dataset;
        for (std::size_t index = 0; index < corpus.size(); ++index) {
            const auto actual = MeasuredPixel(output[index]);
            // Match the float32 input actually seen by HLSL, not a different
            // double-precision color or a rounded FP16 intermediate.
            const fo4hdr::LinearRgb scene{pixels[index][0], pixels[index][1], pixels[index][2]};
            const auto expected = Reference(scene);
            const std::array expectedChannels{expected.red, expected.green, expected.blue};
            // Compare exact uploaded texels separately from approximation of the
            // analytical operator; neither creative grading nor UI can mask it.
            const auto sampled = Metric(fo4hdr::test::SampleOperatorLut(lut, scene));
            const std::array sampledChannels{sampled.red, sampled.green, sampled.blue};
            const auto region = index < broadEnd ? fo4hdr::test::OperatorLutQualityRegion::broad :
                (index < holdoutEnd ? fo4hdr::test::OperatorLutQualityRegion::holdout :
                    fo4hdr::test::OperatorLutQualityRegion::other);
            const fo4hdr::LinearRgb gpu{actual[0], actual[1], actual[2]};
            totalQuality.Record(fo4hdr::DeltaEItpBt2020Nits(expected, gpu), region);
            approximationQuality.Record(fo4hdr::DeltaEItpBt2020Nits(expected, sampled), region);
            samplerQuality.Record(fo4hdr::DeltaEItpBt2020Nits(sampled, gpu), region);
            contained = contained && actual[3] == 1.0F;
            const OperatorSample sample{index, actual, scene, expected, expectedChannels, sampledChannels};
            for (std::size_t channel = 0; channel < 3; ++channel)
                MeasureChannel(sample, channel);
            if (index >= neutralBegin && index < neutralEnd)
                MeasureNeutral(sample, output[index]);
        }
    }

    // Over the table's CPU tint limit, allow a quarter code for the sampler's
    // finite subtexel interpolation precision, independently of LUT error.
    static constexpr double samplerTintAllowanceCodes{0.25};
    // Hardware filtering adds subtexel rounding to reconstruction jitter. The
    // separate cumulative budget, beyond the response's own ripple, covers
    // error at both interval endpoints.
    static constexpr double adjacentJitterBoundCodes{0.75};
    static constexpr double neutralRippleBoundCodes{2.0};

    double NeutralTintBoundCodes() const
    {
        return fo4hdr::test::OperatorLutNeutralTintCodes(lut) + samplerTintAllowanceCodes;
    }

    bool TintPassed() const { return maximumNeutralTintCodes <= NeutralTintBoundCodes(); }

    bool NeutralPassed() const
    {
        return TintPassed() && maximumNeutralAdjacentDecreaseCodes <= adjacentJitterBoundCodes &&
               maximumNeutralDrawdownCodes <= neutralRippleBoundCodes;
    }

    // Each target's own default profile qualifies size, for each AgX and OpenDRT
    // look its own, and for each spektrafilm film and print spektrafilm's own
    // settings, both scanner corrections off.
    bool MeasuresDefaults() const
    {
        auto defaultParameters = fo4hdr::test::OperatorLutQualificationDefaults(
            sdrReference != nullptr ? fo4hdr::OperatorLutTarget::sdr : fo4hdr::OperatorLutTarget::hdr10);
        defaultParameters.agxLook = parameters.agxLook;
        defaultParameters.openDrtLook = parameters.openDrtLook;
        defaultParameters.spektrafilm.film = parameters.spektrafilm.film;
        defaultParameters.spektrafilm.print = parameters.spektrafilm.print;
        return fo4hdr::ActiveToneMapperParameters(algorithm, parameters) ==
               fo4hdr::ActiveToneMapperParameters(algorithm, defaultParameters);
    }

    // Qualify CPU approximation and GPU total independently; sampling is
    // diagnostic.
    bool MeetsDefaultGates(const fo4hdr::test::OperatorLutQuality &total,
                           const fo4hdr::test::OperatorLutQuality &approximation) const
    {
        return total.MeetsPracticalLimit(lut) && approximation.MeetsPracticalLimit(lut) && NeutralPassed();
    }

    OperatorVerdict Evaluate()
    {
        const auto broadEnd = dataset.broadEnd, holdoutBegin = dataset.holdoutBegin, holdoutEnd = dataset.holdoutEnd;
        const auto broadMeanError = broadErrorSum / (static_cast<double>(broadEnd) * 3.0);
        const auto holdoutMeanError = holdoutErrorSum / (static_cast<double>(holdoutEnd - holdoutBegin) * 3.0);
        const auto total = totalQuality.Summary();
        const auto approximation = approximationQuality.Summary();
        const auto sampler = samplerQuality.Summary();
        const bool defaults = MeasuresDefaults();
        // Full control ranges remain usable beyond the default-only quality envelope.
        const bool sized = !defaults || MeetsDefaultGates(total, approximation);
        const bool passed = contained && total.available && approximation.available && sampler.available && sized;
        return {broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed, TintPassed()};
    }

    void ReportFailure(const OperatorVerdict &verdict) const
    {
        const auto &[broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed, tint] =
            verdict;
        const auto &pixels = dataset.pixels;
        const char *label = Label();

        const auto &worst = pixels[worstIndex];
        std::cerr << __FILE__ << ':' << __LINE__ << ": FAIL: " << label << Name(algorithm) << " peak=" << peak
                  << " worst_input=(" << worst[0] << ',' << worst[1] << ',' << worst[2] << ')'
                  << " channel=" << worstChannel << " actual=" << worstActual << " expected=" << worstExpected
                  << " gpu_total_max_delta_e_itp=" << total.maximumDeltaEItp << '/'
                  << fo4hdr::test::OperatorLutMaximumDeltaEItp(lut.edge)
                  << " broad_p99_delta_e_itp=" << total.broadP99DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutPercentileDeltaEItp
                  << " holdout_p99_delta_e_itp=" << total.holdoutP99DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutPercentileDeltaEItp
                  << " broad_p999_delta_e_itp=" << total.broadP999DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutTailPercentileDeltaEItp
                  << " holdout_p999_delta_e_itp=" << total.holdoutP999DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutTailPercentileDeltaEItp
                  << " sampler_max_delta_e_itp=" << sampler.maximumDeltaEItp
                  << " dark_max_pq_codes=" << darkOutputCodes
                  << " neutral_tint_codes=" << maximumNeutralTintCodes << '/' << NeutralTintBoundCodes()
                  << " neutral_adjacent_jitter_codes=" << maximumNeutralAdjacentDecreaseCodes << '/'
                  << adjacentJitterBoundCodes
                  << " neutral_running_max_drawdown_codes=" << maximumNeutralDrawdownCodes << '/'
                  << neutralRippleBoundCodes << " broad_mean_nits=" << broadMeanError
                  << " holdout_mean_nits=" << holdoutMeanError << '\n';
    }

    int Report(const OperatorVerdict &verdict, const OperatorTimings &timing) const
    {
        const auto &[corpus, broadEnd, holdoutBegin, holdoutEnd, darkBegin, darkEnd, neutralBegin, neutralEnd, height,
                     pixels] = dataset;
        const auto &[bakeStart, bakeEnd, uploadStart, uploadEnd, gpuMilliseconds, benchmark] = timing;
        const auto &[broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed, tint] =
            verdict;
        const char *label = Label();
        // The AgX values are the selected look's; a look other than Standard is named by index.
        const auto agx = fo4hdr::SelectedAgxParameters(parameters);
        std::cout << label << Name(algorithm) << " peak=" << peak;
        if (algorithm == Algorithm::aces2)
            std::cout << " shadow_lift=" << parameters.acesShadowLift;
        if (algorithm == Algorithm::openDrt) {
            // The selected look's values; a look other than Standard is named by index.
            const auto openDrt = fo4hdr::SelectedOpenDrtParameters(parameters);
            std::cout << " opendrt=" << openDrt.middleGrayNits << ',' << openDrt.contrast << ','
                      << openDrt.shadowToe << ',' << openDrt.hdrPurity;
            if (parameters.openDrtLook != fo4hdr::OpenDrtLook::standard)
                std::cout << " opendrt_look=" << static_cast<int>(parameters.openDrtLook)
                          << " look_intensity=" << openDrt.lookIntensity;
        }
        if (parameters.agxLook != fo4hdr::AgxLook::standard)
            std::cout << " agx_look=" << static_cast<int>(parameters.agxLook) << " look_intensity=" << agx.lookIntensity
                      << " shadow_lift=" << agx.shadowLift;
        std::cout << " parameters=" << parameters.acesLookIntensity << ',' << agx.middleGrayEv << ',' << agx.contrast
                  << ',' << agx.hdrPurity << ',' << agx.hdrShoulderPower << ',' << parameters.gt7ToeStrength << ','
                  << parameters.gt7ShoulderStart << ',' << parameters.gt7ColorBlend
                  << " colors=" << corpus.size() << " gpu_total_max_nits=" << maximumError
                  << " cpu_lut_max_nits=" << maximumApproximationError << " broad_mean_nits=" << broadMeanError
                  << " holdout_mean_nits=" << holdoutMeanError
                  << " gpu_total_max_delta_e_itp=" << total.maximumDeltaEItp
                  << " broad_p99_delta_e_itp=" << total.broadP99DeltaEItp
                  << " holdout_p99_delta_e_itp=" << total.holdoutP99DeltaEItp
                  << " broad_p999_delta_e_itp=" << total.broadP999DeltaEItp
                  << " holdout_p999_delta_e_itp=" << total.holdoutP999DeltaEItp
                  << " cpu_lut_max_delta_e_itp=" << approximation.maximumDeltaEItp
                  << " gpu_sampler_max_delta_e_itp=" << sampler.maximumDeltaEItp
                  << " quality_warning=" << !total.MeetsPracticalLimit(lut)
                  << " contained=" << contained << " default_qualification=" << defaults
                  << " gpu_vs_cpu_sampler_max_nits=" << maximumSamplerError
                  << " dark_cpu_approximation_max_pq_codes=" << darkApproximationCodes
                  << " dark_gpu_sampler_max_pq_codes=" << darkSamplerCodes
                  << " dark_gpu_total_max_pq_codes=" << darkOutputCodes
                  << " neutral_tint_max_codes=" << maximumNeutralTintCodes << '/' << NeutralTintBoundCodes()
                  << " neutral_adjacent_jitter_max_codes=" << maximumNeutralAdjacentDecreaseCodes << '/'
                  << adjacentJitterBoundCodes
                  << " neutral_running_max_drawdown_codes=" << maximumNeutralDrawdownCodes << '/'
                  << neutralRippleBoundCodes << " neutral_drawdown_channel=" << worstNeutralDrawdownChannel
                  << " neutral_drawdown_input=" << worstNeutralDrawdownMaximumInput << "->"
                  << worstNeutralDrawdownCurrentInput << " neutral_drawdown_rgb=("
                  << worstNeutralDrawdownMaximumOutput.red << ',' << worstNeutralDrawdownMaximumOutput.green << ','
                  << worstNeutralDrawdownMaximumOutput.blue << ")->(" << worstNeutralDrawdownCurrentOutput.red << ','
                  << worstNeutralDrawdownCurrentOutput.green << ',' << worstNeutralDrawdownCurrentOutput.blue << ')'
                  << " neutral_drawdown_reference=(" << worstNeutralDrawdownMaximumReference.red << ','
                  << worstNeutralDrawdownMaximumReference.green << ',' << worstNeutralDrawdownMaximumReference.blue
                  << ")->(" << worstNeutralDrawdownCurrentReference.red << ','
                  << worstNeutralDrawdownCurrentReference.green << ',' << worstNeutralDrawdownCurrentReference.blue
                  << ')' << " bake_cpu_ms=" << Milliseconds(bakeStart, bakeEnd)
                  << " upload_api_cpu_ms=" << Milliseconds(uploadStart, uploadEnd);
        if (benchmark) {
            std::cout << " isolated_gpu_batch_ms=" << gpuMilliseconds << " (not gameplay cost)";
        }
        std::cout << '\n';
        if (!passed)
            ReportFailure(verdict);
        return passed ? 0 : 1;
    }
};

void CheckQualityVerdict(bool condition, const char* failure)
{
    if (!condition) throw std::runtime_error(failure);
}

// A sweep case qualifies when it is safe and meets the gates every table keeps:
// the defaults with all their neutral bounds, every other tick with the tint
// bound alone.
bool QualifiesSweepCase(const OperatorVerdict &verdict, const fo4hdr::OperatorLutData &lut)
{
    return verdict.passed && verdict.total.MeetsPracticalLimit(lut) &&
           verdict.approximation.MeetsPracticalLimit(lut) && (verdict.defaultParameters || verdict.tintPassed);
}

void CheckQualityVerdictPolicy()
{
    const OperatorCorpus dataset(1000.0);
    fo4hdr::ToneMapperParameters parameters{};
    const fo4hdr::Aces2TransformHandle aces;
    fo4hdr::OperatorLutData lut;
    lut.algorithm = Algorithm::gt7;
    OperatorMeasurements measurements{dataset, Algorithm::gt7, 1000.0, parameters, aces, lut};
    for (const auto region : {fo4hdr::test::OperatorLutQualityRegion::broad,
             fo4hdr::test::OperatorLutQualityRegion::holdout}) {
        measurements.totalQuality.Record(0.0, region);
        measurements.approximationQuality.Record(0.5, region);
        measurements.samplerQuality.Record(0.5, region);
    }
    measurements.totalQuality.Record(fo4hdr::test::kOperatorLutLimitDeltaEItp - 0.01,
        fo4hdr::test::OperatorLutQualityRegion::other);
    CheckQualityVerdict(measurements.Evaluate().passed, "Defaults within the limit must qualify");
    parameters.gt7ColorBlend = fo4hdr::kMaximumGt7ColorBlend;
    CheckQualityVerdict(QualifiesSweepCase(measurements.Evaluate(), lut),
        "A configured tick within the limit must qualify");
    parameters = {};
    measurements.totalQuality.Record(fo4hdr::test::kOperatorLutLimitDeltaEItp + 0.01,
        fo4hdr::test::OperatorLutQualityRegion::other);
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Default GPU total must qualify independently of component errors");
    parameters.gt7ColorBlend = fo4hdr::kMaximumGt7ColorBlend;
    const auto configured = measurements.Evaluate();
    CheckQualityVerdict(configured.passed && !configured.total.MeetsPracticalLimit(lut),
        "Valid configured quality overruns must remain warning-only");
    CheckQualityVerdict(!QualifiesSweepCase(configured, lut), "A configured tick over the limit must not qualify");
    measurements.maximumNeutralTintCodes = fo4hdr::test::kOperatorLutNeutralTintCodes + 0.5;
    measurements.totalQuality = {};
    for (const auto region : {fo4hdr::test::OperatorLutQualityRegion::broad,
             fo4hdr::test::OperatorLutQualityRegion::holdout})
        measurements.totalQuality.Record(0.0, region);
    CheckQualityVerdict(!QualifiesSweepCase(measurements.Evaluate(), lut),
        "A configured tick whose gray tints past the bound must not qualify");
    measurements.totalQuality.Record(std::numeric_limits<double>::infinity(),
        fo4hdr::test::OperatorLutQualityRegion::other);
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Invalid configured quality must fail closed");
    parameters = {};
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Invalid default quality must fail closed");
}

// An SDR case's peak is its operator's fixed SDR white; edge 0 is the measured edge.
struct OperatorCase
{
    Algorithm algorithm;
    double peak;
    bool benchmark;
    fo4hdr::ToneMapperParameters parameters{};
    fo4hdr::OperatorLutTarget target{fo4hdr::OperatorLutTarget::hdr10};
    std::uint32_t edge{};
};

// The analytical responses a case is measured against: the retained ACES2, AgX
// or GT7 transform for HDR cases, or the table's own reference for SDR cases and
// OpenDRT's and spektrafilm's HDR cases.
struct CaseOracle
{
    bool sdr;
    fo4hdr::Aces2TransformHandle aces;
    std::optional<fo4hdr::AgxTransform> agx;
    fo4hdr::Gt7TransformHandle gt7;
    fo4hdr::test::OperatorLutReference tableReference;

    CaseOracle(const OperatorCase &test, const fo4hdr::OperatorLutData &lut)
        : sdr(test.target == fo4hdr::OperatorLutTarget::sdr),
          aces(!sdr && IsAces2Family(test.algorithm) ? fo4hdr::CreateAces2Transform(test.peak)
                                                     : fo4hdr::Aces2TransformHandle{}),
          agx(!sdr && test.algorithm == Algorithm::agX ? fo4hdr::CreateAgxTransform(test.peak, test.parameters)
                                                       : std::nullopt),
          gt7(!sdr && test.algorithm == Algorithm::gt7 ? fo4hdr::CreateGt7Transform(test.peak, test.parameters)
                                                       : fo4hdr::Gt7TransformHandle{}),
          tableReference(lut)
    {
    }

    bool Ready(Algorithm algorithm) const
    {
        if (sdr || HasOwnHdrReference(algorithm))
            return tableReference.IsValid();
        return !IsAces2Family(algorithm) || aces != nullptr;
    }

    double MeasurementPeak(double peak) const
    {
        return sdr ? fo4hdr::kSceneReferenceWhiteNits : peak;
    }

    const fo4hdr::test::OperatorLutReference *SdrReference() const
    {
        return sdr ? &tableReference : nullptr;
    }

    const fo4hdr::test::OperatorLutReference *HdrReference(Algorithm algorithm) const
    {
        return !sdr && HasOwnHdrReference(algorithm) ? &tableReference : nullptr;
    }

    const fo4hdr::AgxTransform *Agx() const
    {
        return agx.has_value() ? &*agx : nullptr;
    }
};

// One case in flight. Its oracle refers to its table and its measurements to
// both, so the work stays in place until released.
struct CaseWork
{
    const OperatorCorpus *dataset{};
    fo4hdr::OperatorLutData lut;
    Clock::time_point bakeStart, bakeEnd;
    std::unique_ptr<const CaseOracle> oracle;
    OperatorLutReadback readback;
    std::unique_ptr<OperatorMeasurements> measurements;
    OperatorVerdict verdict{};

    void Release()
    {
        measurements.reset();
        oracle.reset();
        readback = {};
        lut = {};
    }
};

// One run of cases through the pipeline: each peak's corpus is built once, and
// neighbouring cases share their bakes where they can.
class CaseRun
{
public:
    CaseRun(const OperatorLutSampler &sampler, std::span<const OperatorCase> cases)
        : sampler_(sampler), cases_(cases), bakes_(LatticeRequests(cases)), works_(cases.size())
    {
        for (const auto &test : cases)
            if (!corpora_.contains(test.peak))
                corpora_.emplace(test.peak, std::make_unique<const OperatorCorpus>(test.peak));
    }

    void Prepare(std::size_t index)
    {
        const auto &test = cases_[index];
        auto &work = works_[index];
        work.dataset = corpora_.at(test.peak).get();
        work.bakeStart = Clock::now();
        work.lut = bakes_.Bake(index);
        work.bakeEnd = Clock::now();
        if (!work.lut.IsValid())
            throw std::runtime_error("Operator LUT generation failed");
        work.oracle = std::make_unique<const CaseOracle>(test, work.lut);
        if (!work.oracle->Ready(test.algorithm))
            throw std::runtime_error("Cannot create retained operator oracle");
    }

    void Sample(std::size_t index)
    {
        const auto &test = cases_[index];
        auto &work = works_[index];
        work.readback =
            sampler_.Sample({work.lut, test.peak, work.dataset->pixels, work.dataset->corpus.size(), test.benchmark});
    }

    void Finish(std::size_t index)
    {
        const auto &[algorithm, peak, benchmark, parameters, target, edge] = cases_[index];
        auto &work = works_[index];
        const auto &oracle = *work.oracle;
        work.measurements.reset(new OperatorMeasurements{*work.dataset, algorithm, oracle.MeasurementPeak(peak),
                                                         parameters, oracle.aces, work.lut, oracle.SdrReference(),
                                                         oracle.HdrReference(algorithm), oracle.Agx(),
                                                         oracle.gt7.get()});
        work.measurements->Measure(work.readback.output);
        work.verdict = work.measurements->Evaluate();
    }

    // Prints the case's line, hands its work and failures to the consumer and
    // releases the work.
    template <class Consume> void Report(std::size_t index, Consume &&consume)
    {
        auto &work = works_[index];
        const auto &readback = work.readback;
        const auto failures = work.measurements->Report(
            work.verdict, {work.bakeStart, work.bakeEnd, readback.uploadStart, readback.uploadEnd,
                           readback.gpuMilliseconds, cases_[index].benchmark});
        consume(index, work, failures);
        work.Release();
    }

private:
    static std::vector<fo4hdr::OperatorLutLatticeRequest> LatticeRequests(std::span<const OperatorCase> cases)
    {
        std::vector<fo4hdr::OperatorLutLatticeRequest> requests;
        for (const auto &test : cases)
            requests.push_back({test.algorithm, test.target, test.peak, test.parameters, test.edge});
        return requests;
    }

    const OperatorLutSampler &sampler_;
    std::span<const OperatorCase> cases_;
    OperatorLutBakes bakes_;
    std::map<double, std::unique_ptr<const OperatorCorpus>> corpora_;
    std::vector<CaseWork> works_;
};

// Measures the cases and prints their lines in case order, handing each case's
// index, work and failures to the consumer.
template <class Consume>
void RunCases(const OperatorLutSampler &sampler, std::span<const OperatorCase> cases, bool benchmark, Consume &&consume)
{
    CaseRun run(sampler, cases);
    RunOperatorLutPipeline(run, cases.size(), OperatorLutPipelineBatch(benchmark),
                           [&](std::size_t index) { run.Report(index, consume); });
}

fo4hdr::ToneMapperParameters AgxCornerParameters(unsigned corner)
{
    fo4hdr::ToneMapperParameters parameters{};
    parameters.agxMiddleGrayEv = corner & 1U ? fo4hdr::kMaximumAgxMiddleGrayEv : fo4hdr::kMinimumAgxMiddleGrayEv;
    parameters.agxContrast = corner & 2U ? fo4hdr::kMaximumAgxContrast : fo4hdr::kMinimumAgxContrast;
    parameters.agxHdrPurity = corner & 4U ? fo4hdr::kMaximumAgxHdrPurity : fo4hdr::kMinimumAgxHdrPurity;
    parameters.agxHdrShoulderPower =
        corner & 8U ? fo4hdr::kMaximumAgxHdrShoulderPower : fo4hdr::kMinimumAgxHdrShoulderPower;
    return parameters;
}

fo4hdr::ToneMapperParameters Gt7CornerParameters(unsigned corner)
{
    fo4hdr::ToneMapperParameters parameters{};
    parameters.gt7ToeStrength = corner & 1U ? fo4hdr::kMaximumGt7ToeStrength : fo4hdr::kMinimumGt7ToeStrength;
    parameters.gt7ShoulderStart = corner & 2U ? fo4hdr::kMaximumGt7ShoulderStart : fo4hdr::kMinimumGt7ShoulderStart;
    parameters.gt7ColorBlend = corner & 4U ? fo4hdr::kMaximumGt7ColorBlend : fo4hdr::kMinimumGt7ColorBlend;
    return parameters;
}

// The first eight corners keep Purity at its minimum, which SDR ignores.
fo4hdr::ToneMapperParameters OpenDrtCornerParameters(unsigned corner)
{
    fo4hdr::ToneMapperParameters parameters{};
    parameters.openDrtMiddleGrayNits =
        corner & 1U ? fo4hdr::kMaximumOpenDrtMiddleGrayNits : fo4hdr::kMinimumOpenDrtMiddleGrayNits;
    parameters.openDrtContrast = corner & 2U ? fo4hdr::kMaximumOpenDrtContrast : fo4hdr::kMinimumOpenDrtContrast;
    parameters.openDrtShadowToe = corner & 4U ? fo4hdr::kMaximumOpenDrtShadowToe : fo4hdr::kMinimumOpenDrtShadowToe;
    parameters.openDrtHdrPurity = corner & 8U ? fo4hdr::kMaximumOpenDrtHdrPurity : fo4hdr::kMinimumOpenDrtHdrPurity;
    return parameters;
}

// A corner of one AgX look's own settings, which share the standard look's ranges,
// and of its shadow lift.
fo4hdr::ToneMapperParameters AgxLookCornerParameters(fo4hdr::AgxLook look, unsigned corner)
{
    fo4hdr::ToneMapperParameters parameters{};
    parameters.agxLook = look;
    auto &own = parameters.agxLooks[fo4hdr::AgxLookSlot(look)];
    own = fo4hdr::StandardAgxParameters(AgxCornerParameters(corner));
    own.shadowLift = corner & 16U ? fo4hdr::kMaximumAgxShadowLift : fo4hdr::kMinimumAgxShadowLift;
    return parameters;
}

// Each AgX look's defaults qualify its own tables at the maintained peaks and at
// SDR white; its corners check safety at the highest peak and in SDR.
void AppendAgxLookCases(std::vector<OperatorCase> &cases, bool benchmark)
{
    for (const auto look : {fo4hdr::AgxLook::punchy}) {
        fo4hdr::ToneMapperParameters defaults{};
        defaults.agxLook = look;
        for (const auto peak : {400.0, 430.0, 1000.0, 2000.0})
            cases.push_back({Algorithm::agX, peak, benchmark, defaults});
        auto sdrDefaults = fo4hdr::kDefaultSdrToneMapperParameters;
        sdrDefaults.agxLook = look;
        const auto sdrWhite = fo4hdr::SdrOperatorWhiteNits(Algorithm::agX);
        cases.push_back({Algorithm::agX, sdrWhite, benchmark, sdrDefaults, fo4hdr::OperatorLutTarget::sdr});
        for (unsigned corner = 0; corner < 32; ++corner) {
            auto parameters = AgxLookCornerParameters(look, corner);
            cases.push_back({Algorithm::agX, 2000.0, false, parameters});
            if ((corner & 8U) != 0U)
                continue;
            auto &own = parameters.agxLooks[fo4hdr::AgxLookSlot(look)];
            own.middleGrayEv = std::min(own.middleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv);
            cases.push_back({Algorithm::agX, sdrWhite, false, parameters, fo4hdr::OperatorLutTarget::sdr});
        }
    }
}

// OpenDRT's corners check safety and report quality at the highest peak, as
// AgX looks' do; its unit tests cover them on the CPU at the lowest peak too.
void AppendOpenDrtCorners(std::vector<OperatorCase> &cases)
{
    for (unsigned corner = 0; corner < 16; ++corner)
        cases.push_back({Algorithm::openDrt, 2000.0, false, OpenDrtCornerParameters(corner)});
}

// Each other OpenDRT look's defaults qualify its own tables at the maintained
// peaks and at SDR white. Its corners' safety stays with the unit tests on the
// CPU and with the qualification sweeps on the GPU.
void AppendOpenDrtLookCases(std::vector<OperatorCase> &cases, bool benchmark)
{
    for (std::size_t index = 1; index < fo4hdr::kOpenDrtLookCount; ++index) {
        fo4hdr::ToneMapperParameters defaults{};
        defaults.openDrtLook = static_cast<fo4hdr::OpenDrtLook>(index);
        for (const auto peak : {400.0, 430.0, 1000.0, 2000.0})
            cases.push_back({Algorithm::openDrt, peak, benchmark, defaults});
        auto sdrDefaults = fo4hdr::kDefaultSdrToneMapperParameters;
        sdrDefaults.openDrtLook = defaults.openDrtLook;
        cases.push_back({Algorithm::openDrt, fo4hdr::SdrOperatorWhiteNits(Algorithm::openDrt), benchmark, sdrDefaults,
                         fo4hdr::OperatorLutTarget::sdr});
    }
}

// sigmoid's RGB Ratio, whose tables take the size cap,
// checks safety and reports quality at the highest peak and in SDR.
void AppendSigmoidCases(std::vector<OperatorCase> &cases)
{
    fo4hdr::ToneMapperParameters rgbRatio{};
    rgbRatio.sigmoid.colorProcessing = fo4hdr::SigmoidColorProcessing::rgbRatio;
    cases.push_back({Algorithm::sigmoid, 2000.0, false, rgbRatio});
    cases.push_back({Algorithm::sigmoid, fo4hdr::SdrOperatorWhiteNits(Algorithm::sigmoid), false, rgbRatio,
                     fo4hdr::OperatorLutTarget::sdr});
}

// SDR corners check safety and report quality; defaults alone qualify size.
// SDR AgX Middle Gray tops out at zero, and Shoulder Power has no SDR effect.
// SDR GT7's shoulder may start lower, where its toe ends. OpenDRT's Purity has
// no SDR effect either.
void AppendSdrCorners(std::vector<OperatorCase> &cases)
{
    const auto sdrCase = [](Algorithm algorithm, const fo4hdr::ToneMapperParameters &parameters) {
        return OperatorCase{algorithm, fo4hdr::SdrOperatorWhiteNits(algorithm), false, parameters,
                            fo4hdr::OperatorLutTarget::sdr};
    };
    for (const double strength : {0.0, 0.5})
        for (const double lift : {fo4hdr::kMinimumAcesShadowLift, fo4hdr::kMaximumAcesShadowLift})
            cases.push_back(sdrCase(Algorithm::aces2, {.acesLookIntensity = strength, .acesShadowLift = lift}));
    for (unsigned corner = 0; corner < 8; ++corner) {
        auto agx = AgxCornerParameters(corner);
        agx.agxMiddleGrayEv = std::min(agx.agxMiddleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv);
        cases.push_back(sdrCase(Algorithm::agX, agx));
        auto gt7 = Gt7CornerParameters(corner);
        if ((corner & 2U) == 0U)
            gt7.gt7ShoulderStart = fo4hdr::kMinimumSdrGt7ShoulderStart;
        cases.push_back(sdrCase(Algorithm::gt7, gt7));
        cases.push_back(sdrCase(Algorithm::openDrt, OpenDrtCornerParameters(corner)));
    }
}

// ACES2's, AgX's and GT7's configured corners at the lowest and highest peaks.
void AppendHdrCorners(std::vector<OperatorCase> &cases)
{
    for (const auto peak : {400.0, 2000.0}) {
        for (const double strength : {0.0, 0.25, 0.5, 0.75}) {
            for (const double lift : {fo4hdr::kMinimumAcesShadowLift, fo4hdr::kMaximumAcesShadowLift})
                cases.push_back({Algorithm::aces2, peak, false, {.acesLookIntensity = strength, .acesShadowLift = lift}});
        }
        for (unsigned corner = 0; corner < 16; ++corner)
            cases.push_back({Algorithm::agX, peak, false, AgxCornerParameters(corner)});
        for (unsigned corner = 0; corner < 8; ++corner)
            cases.push_back({Algorithm::gt7, peak, false, Gt7CornerParameters(corner)});
    }
}

} // namespace

std::vector<OperatorLutCaseOutcome> MeasureOperatorLutCases(ID3D11Device &device, ID3D11DeviceContext &context,
                                                            std::span<const OperatorLutCaseRequest> requests)
{
    const OperatorLutSampler sampler(device, context);
    std::vector<OperatorCase> cases;
    for (const auto &request : requests)
        cases.push_back({request.algorithm, request.peak, false, request.parameters, request.target, request.edge});
    std::vector<OperatorLutCaseOutcome> outcomes(cases.size());
    RunCases(sampler, cases, false, [&](std::size_t index, const CaseWork &work, int failures) {
        const auto &verdict = work.verdict;
        outcomes[index] = {failures, QualifiesSweepCase(verdict, work.lut), verdict.approximation.maximumDeltaEItp,
                           verdict.total.maximumDeltaEItp};
    });
    return outcomes;
}

const char *OperatorLutName(Algorithm algorithm)
{
    return Name(algorithm);
}

int VerifyOperatorLutSampling(ID3D11Device &device, ID3D11DeviceContext &context, bool benchmark)
{
    CheckQualityVerdictPolicy();
    std::vector<OperatorCase> cases;
    const auto hdrDefaults = fo4hdr::test::OperatorLutQualificationDefaults(fo4hdr::OperatorLutTarget::hdr10);
    const auto sdrDefaults = fo4hdr::test::OperatorLutQualificationDefaults(fo4hdr::OperatorLutTarget::sdr);
    for (const auto algorithm : {Algorithm::aces2, Algorithm::agX, Algorithm::gt7,
                                 Algorithm::openDrt, Algorithm::spektrafilm, Algorithm::sigmoid}) {
        for (const auto peak : {400.0, 430.0, 1000.0, 2000.0})
            cases.push_back({algorithm, peak, benchmark, hdrDefaults});
        // Each SDR configuration qualifies its defaults at its fixed white.
        cases.push_back({algorithm, fo4hdr::SdrOperatorWhiteNits(algorithm), benchmark, sdrDefaults,
                         fo4hdr::OperatorLutTarget::sdr});
    }
    AppendSdrCorners(cases);
    AppendAgxLookCases(cases, benchmark);
    AppendOpenDrtLookCases(cases, benchmark);
    AppendSigmoidCases(cases);
    // Configured corners check safety and report quality; defaults alone qualify size.
    AppendHdrCorners(cases);
    AppendOpenDrtCorners(cases);
    const OperatorLutSampler sampler(device, context);
    int failures{};
    RunCases(sampler, cases, benchmark,
             [&](std::size_t, const CaseWork &, int caseFailures) { failures += caseFailures; });
    return failures;
}
