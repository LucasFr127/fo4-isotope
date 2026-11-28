// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ShaderTestSuite.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include <d3d11.h>
#include <wrl/client.h>

#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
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
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace
{

using Microsoft::WRL::ComPtr;
using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
using Clock = std::chrono::steady_clock;
using Pixel = std::array<float, 4>;
constexpr UINT kWidth = 256;

void Require(HRESULT result, const char *operation,
             const std::source_location location = std::source_location::current())
{
    if (FAILED(result)) {
        throw std::runtime_error(std::string(location.file_name()) + ':' + std::to_string(location.line()) + ": " +
                                 operation + " failed: " + std::to_string(result));
    }
}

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
    }
    return "unknown";
}

bool IsAces2Family(Algorithm algorithm)
{
    return algorithm == Algorithm::aces2;
}

// OpenDRT's and spektrafilm's HDR responses are their tables' own references.
bool HasOwnHdrReference(Algorithm algorithm)
{
    return algorithm == Algorithm::openDrt || algorithm == Algorithm::spektrafilm;
}

UINT ProductionMode(Algorithm algorithm)
{
    switch (algorithm) {
    case Algorithm::aces2:
        return 1U;
    case Algorithm::agX:
        return 2U;
    case Algorithm::gt7:
        return 3U;
    case Algorithm::openDrt:
        return 4U;
    case Algorithm::spektrafilm:
        return 5U;
    }
    return 0U;
}

struct BatchConstants
{
    UINT width;
    UINT count;
    UINT mode;
    float shaperAngleGain;
    float shaperBias;
    float displayPeakNits;
    std::array<float, 2> shaperParameters{};
};
static_assert(sizeof(BatchConstants) == 32);

struct BatchTextureSpec
{
    UINT height, bindFlags;
    const Pixel *initialData = nullptr;
    bool staging = false;
};

ComPtr<ID3D11Texture2D> CreateBatchTexture(ID3D11Device &device, const BatchTextureSpec &spec)
{
    const auto &[height, bindFlags, initialData, staging] = spec;
    D3D11_TEXTURE2D_DESC descriptor{};
    descriptor.Width = kWidth;
    descriptor.Height = height;
    descriptor.MipLevels = 1;
    descriptor.ArraySize = 1;
    descriptor.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    descriptor.SampleDesc.Count = 1;
    descriptor.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
    descriptor.BindFlags = bindFlags;
    descriptor.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = initialData;
    data.SysMemPitch = kWidth * sizeof(Pixel);
    ComPtr<ID3D11Texture2D> texture;
    Require(device.CreateTexture2D(&descriptor, initialData != nullptr ? &data : nullptr, &texture),
            "Create float32 operator test batch");
    return texture;
}

template <class T> T ReadQuery(ID3D11DeviceContext &context, ID3D11Query &query)
{
    T value{};
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    for (;;) {
        const auto result = context.GetData(&query, &value, static_cast<UINT>(sizeof(value)), 0);
        if (result == S_OK)
            return value;
        Require(result, "Read operator GPU timer");
        if (Clock::now() >= deadline) {
            throw std::runtime_error("Operator GPU timer exceeded five seconds");
        }
        std::this_thread::yield();
    }
}

// Measures the isolated compute wrapper and input/output traffic; excludes
// the creative-grade pixel shader and gameplay rendering.
double MeasureDispatchMilliseconds(ID3D11Device &device, ID3D11DeviceContext &context, UINT height)
{
    ComPtr<ID3D11Query> disjoint;
    ComPtr<ID3D11Query> start;
    ComPtr<ID3D11Query> end;
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    Require(device.CreateQuery(&query, &disjoint), "Create disjoint query");
    query.Query = D3D11_QUERY_TIMESTAMP;
    Require(device.CreateQuery(&query, &start), "Create start timestamp");
    Require(device.CreateQuery(&query, &end), "Create end timestamp");
    for (UINT warmup = 0; warmup < 4; ++warmup) {
        context.Dispatch(kWidth / 64, height, 1);
    }
    constexpr UINT repetitions = 128;
    context.Begin(disjoint.Get());
    context.End(start.Get());
    for (UINT iteration = 0; iteration < repetitions; ++iteration) {
        context.Dispatch(kWidth / 64, height, 1);
    }
    context.End(end.Get());
    context.End(disjoint.Get());
    context.Flush();
    const auto frequency = ReadQuery<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(context, *disjoint.Get());
    if (frequency.Disjoint || frequency.Frequency == 0) {
        throw std::runtime_error("Operator GPU timing was disjoint; rerun required");
    }
    const auto first = ReadQuery<UINT64>(context, *start.Get());
    const auto last = ReadQuery<UINT64>(context, *end.Get());
    return static_cast<double>(last - first) * 1000.0 / static_cast<double>(frequency.Frequency) / repetitions;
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
    double maximumError{};
    double maximumApproximationError{};
    double broadErrorSum{};
    double holdoutErrorSum{};
    double maximumSamplerError{};
    double darkApproximationCodes{};
    double darkSamplerCodes{};
    double darkOutputCodes{};
    std::array<double, 3> previousNeutralPqCodes{};
    std::array<double, 3> runningNeutralMaximumPqCodes{};
    std::array<double, 3> runningNeutralMaximumInputs{};
    std::array<fo4hdr::LinearRgb, 3> runningNeutralMaximumOutputs{};
    std::array<fo4hdr::LinearRgb, 3> runningNeutralMaximumReferences{};
    double maximumNeutralTintPqCodes{};
    double maximumNeutralAdjacentDecreasePqCodes{};
    double maximumNeutralDrawdownPqCodes{};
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

    void MeasureTint(const std::array<double, 3> &expectedPqCodes, const std::array<double, 3> &actualPqCodes)
    {
        for (std::size_t first = 0; first < 3U; ++first) {
            for (std::size_t second = first + 1U; second < 3U; ++second) {
                const auto sourceDifference = expectedPqCodes[first] - expectedPqCodes[second];
                const auto sampledDifference = actualPqCodes[first] - actualPqCodes[second];
                maximumNeutralTintPqCodes =
                    std::max(maximumNeutralTintPqCodes, std::abs(sampledDifference - sourceDifference));
            }
        }
    }

    void MeasureNeutral(const OperatorSample &sample)
    {
        const auto &[index, actual, scene, expected, expectedChannels, sampledChannels] = sample;
        const auto neutralBegin = dataset.neutralBegin;

        std::array<double, 3> expectedPqCodes{};
        std::array<double, 3> actualPqCodes{};
        for (std::size_t channel = 0; channel < 3U; ++channel) {
            expectedPqCodes[channel] = 1023.0 * fo4hdr::EncodeSt2084Pq(expectedChannels[channel]);
            actualPqCodes[channel] = 1023.0 * fo4hdr::EncodeSt2084Pq(actual[channel]);
            if (index != neutralBegin)
                maximumNeutralAdjacentDecreasePqCodes = std::max(
                    maximumNeutralAdjacentDecreasePqCodes, previousNeutralPqCodes[channel] - actualPqCodes[channel]);
            previousNeutralPqCodes[channel] = actualPqCodes[channel];
            if (index == neutralBegin || actualPqCodes[channel] > runningNeutralMaximumPqCodes[channel]) {
                runningNeutralMaximumPqCodes[channel] = actualPqCodes[channel];
                runningNeutralMaximumInputs[channel] = scene.red;
                runningNeutralMaximumOutputs[channel] = {actual[0], actual[1], actual[2]};
                runningNeutralMaximumReferences[channel] = expected;
            }
            const auto drawdown = runningNeutralMaximumPqCodes[channel] - actualPqCodes[channel];
            if (drawdown > maximumNeutralDrawdownPqCodes) {
                maximumNeutralDrawdownPqCodes = drawdown;
                worstNeutralDrawdownChannel = channel;
                worstNeutralDrawdownMaximumInput = runningNeutralMaximumInputs[channel];
                worstNeutralDrawdownCurrentInput = scene.red;
                worstNeutralDrawdownMaximumOutput = runningNeutralMaximumOutputs[channel];
                worstNeutralDrawdownCurrentOutput = {actual[0], actual[1], actual[2]};
                worstNeutralDrawdownMaximumReference = runningNeutralMaximumReferences[channel];
                worstNeutralDrawdownCurrentReference = expected;
            }
        }
        MeasureTint(expectedPqCodes, actualPqCodes);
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

    fo4hdr::LinearRgb Reference(const fo4hdr::LinearRgb &scene) const
    {
        if (sdrReference != nullptr)
            return Metric(sdrReference->Map(scene));
        if (hdrReference != nullptr)
            return hdrReference->Map(scene);
        return algorithm == Algorithm::aces2
                   ? fo4hdr::MapAdaptedAces2ToBt2020Nits(*aces, scene, parameters.acesLookIntensity,
                                                         parameters.acesShadowLift)
                   : (algorithm == Algorithm::agX ? fo4hdr::MapAgxToBt2020Nits(scene, peak, parameters)
                                                  : fo4hdr::MapGt7ToBt2020Nits(scene, peak, parameters));
    }

    void Measure(const D3D11_MAPPED_SUBRESOURCE &mapped)
    {
        const auto &[corpus, broadEnd, holdoutBegin, holdoutEnd, darkBegin, darkEnd, neutralBegin, neutralEnd, height,
                     pixels] = dataset;
        for (std::size_t index = 0; index < corpus.size(); ++index) {
            const auto *row = static_cast<const std::byte *>(mapped.pData) + (index / kWidth) * mapped.RowPitch;
            const auto actual = MeasuredPixel(reinterpret_cast<const Pixel *>(row)[index % kWidth]);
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
                MeasureNeutral(sample);
        }
    }

    // The CPU lattice limit is 1.25; allow a quarter code for the sampler's
    // finite subtexel interpolation precision, independently of LUT error.
    static constexpr double neutralTintBoundPqCodes{1.5};
    // Hardware filtering adds subtexel rounding to reconstruction jitter. The
    // separate cumulative budget covers error at both interval endpoints.
    static constexpr double adjacentJitterBoundPqCodes{0.75};
    static constexpr double neutralRippleBoundPqCodes{2.0};

    // A table offered although its gray tints above the
    // bound keeps its own recorded tint instead.
    double NeutralTintBound() const
    {
        return std::max(neutralTintBoundPqCodes, fo4hdr::test::OperatorLutRecordedNeutralTintPqCodes(lut));
    }

    bool NeutralPassed() const
    {
        return maximumNeutralTintPqCodes <= NeutralTintBound() &&
               maximumNeutralAdjacentDecreasePqCodes <= adjacentJitterBoundPqCodes &&
               maximumNeutralDrawdownPqCodes <= neutralRippleBoundPqCodes;
    }

    // Each target's own default profile qualifies size, for each AgX and OpenDRT
    // look its own.
    bool MeasuresDefaults() const
    {
        auto defaultParameters =
            sdrReference != nullptr ? fo4hdr::kDefaultSdrToneMapperParameters : fo4hdr::ToneMapperParameters{};
        defaultParameters.agxLook = parameters.agxLook;
        defaultParameters.openDrtLook = parameters.openDrtLook;
        return fo4hdr::ActiveToneMapperParameters(algorithm, parameters) ==
               fo4hdr::ActiveToneMapperParameters(algorithm, defaultParameters);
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
        // Qualify CPU approximation and GPU total independently; sampling is diagnostic.
        // Full control ranges remain usable beyond the default-only quality envelope.
        const bool passed = contained && total.available && approximation.available &&
            sampler.available &&
            (!defaults || (total.MeetsPracticalLimit(lut) &&
                approximation.MeetsPracticalLimit(lut) && NeutralPassed()));
        return {broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed};
    }

    void ReportFailure(const OperatorVerdict &verdict) const
    {
        const auto &[broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed] = verdict;
        const auto &pixels = dataset.pixels;
        const char *label = Label();

        const auto &worst = pixels[worstIndex];
        std::cerr << __FILE__ << ':' << __LINE__ << ": FAIL: " << label << Name(algorithm) << " peak=" << peak
                  << " worst_input=(" << worst[0] << ',' << worst[1] << ',' << worst[2] << ')'
                  << " channel=" << worstChannel << " actual=" << worstActual << " expected=" << worstExpected
                  << " gpu_total_max_delta_e_itp=" << total.maximumDeltaEItp << '/'
                  << fo4hdr::test::OperatorLutMaximumDeltaEItp(lut)
                  << " broad_p99_delta_e_itp=" << total.broadP99DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutPercentileDeltaEItp
                  << " holdout_p99_delta_e_itp=" << total.holdoutP99DeltaEItp << '/'
                  << fo4hdr::test::kOperatorLutPercentileDeltaEItp
                  << " sampler_max_delta_e_itp=" << sampler.maximumDeltaEItp
                  << " dark_max_pq_codes=" << darkOutputCodes
                  << " neutral_tint_pq_codes=" << maximumNeutralTintPqCodes << '/' << NeutralTintBound()
                  << " neutral_adjacent_jitter_pq_codes=" << maximumNeutralAdjacentDecreasePqCodes << '/'
                  << adjacentJitterBoundPqCodes
                  << " neutral_running_max_drawdown_pq_codes=" << maximumNeutralDrawdownPqCodes << '/'
                  << neutralRippleBoundPqCodes << " broad_mean_nits=" << broadMeanError
                  << " holdout_mean_nits=" << holdoutMeanError << '\n';
    }

    int Report(const OperatorTimings &timing)
    {
        const auto &[corpus, broadEnd, holdoutBegin, holdoutEnd, darkBegin, darkEnd, neutralBegin, neutralEnd, height,
                     pixels] = dataset;
        const auto &[bakeStart, bakeEnd, uploadStart, uploadEnd, gpuMilliseconds, benchmark] = timing;
        const auto verdict = Evaluate();
        const auto &[broadMeanError, holdoutMeanError, total, approximation, sampler, defaults, passed] = verdict;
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
                  << " cpu_lut_max_delta_e_itp=" << approximation.maximumDeltaEItp
                  << " gpu_sampler_max_delta_e_itp=" << sampler.maximumDeltaEItp
                  << " quality_warning=" << !total.MeetsPracticalLimit(lut)
                  << " contained=" << contained << " default_qualification=" << defaults
                  << " gpu_vs_cpu_sampler_max_nits=" << maximumSamplerError
                  << " dark_cpu_approximation_max_pq_codes=" << darkApproximationCodes
                  << " dark_gpu_sampler_max_pq_codes=" << darkSamplerCodes
                  << " dark_gpu_total_max_pq_codes=" << darkOutputCodes
                  << " neutral_tint_max_pq_codes=" << maximumNeutralTintPqCodes << '/' << NeutralTintBound()
                  << " neutral_adjacent_jitter_max_pq_codes=" << maximumNeutralAdjacentDecreasePqCodes << '/'
                  << adjacentJitterBoundPqCodes
                  << " neutral_running_max_drawdown_pq_codes=" << maximumNeutralDrawdownPqCodes << '/'
                  << neutralRippleBoundPqCodes << " neutral_drawdown_channel=" << worstNeutralDrawdownChannel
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

// A sweep case qualifies when it is safe and meets its size gates: the defaults
// their table's own maximum, and every other tick the ceiling.
bool QualifiesSweepCase(const OperatorVerdict &verdict, const fo4hdr::OperatorLutData &lut)
{
    const auto meets = [&](const fo4hdr::test::OperatorLutQuality &quality) {
        return verdict.defaultParameters ? quality.MeetsPracticalLimit(lut) : quality.MeetsPracticalLimit(lut.edge, true);
    };
    return verdict.passed && meets(verdict.total) && meets(verdict.approximation);
}

void CheckQualityVerdictPolicy()
{
    const OperatorCorpus dataset(1000.0);
    fo4hdr::ToneMapperParameters parameters{};
    const fo4hdr::Aces2TransformHandle aces;
    // A table off the ceiling list, so its defaults face the limit of 3.
    fo4hdr::OperatorLutData lut;
    lut.algorithm = Algorithm::gt7;
    OperatorMeasurements measurements{dataset, Algorithm::gt7, 1000.0, parameters, aces, lut};
    for (const auto region : {fo4hdr::test::OperatorLutQualityRegion::broad,
             fo4hdr::test::OperatorLutQualityRegion::holdout}) {
        measurements.totalQuality.Record(0.0, region);
        measurements.approximationQuality.Record(0.5, region);
        measurements.samplerQuality.Record(0.5, region);
    }
    measurements.totalQuality.Record(3.01,
        fo4hdr::test::OperatorLutQualityRegion::other);
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Default GPU total must qualify independently of component errors");
    parameters.gt7ColorBlend = fo4hdr::kMaximumGt7ColorBlend;
    const auto configured = measurements.Evaluate();
    CheckQualityVerdict(configured.passed && !configured.total.MeetsPracticalLimit(lut),
        "Valid configured quality overruns must remain warning-only");
    CheckQualityVerdict(QualifiesSweepCase(configured, lut), "A configured tick under the ceiling must qualify");
    measurements.totalQuality.Record(5.01, fo4hdr::test::OperatorLutQualityRegion::other);
    const auto overCeiling = measurements.Evaluate();
    CheckQualityVerdict(overCeiling.passed && !QualifiesSweepCase(overCeiling, lut),
        "A configured tick over the ceiling must not qualify");
    measurements.totalQuality.Record(std::numeric_limits<double>::infinity(),
        fo4hdr::test::OperatorLutQualityRegion::other);
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Invalid configured quality must fail closed");
    parameters = {};
    CheckQualityVerdict(!measurements.Evaluate().passed,
        "Invalid default quality must fail closed");
}

struct OperatorExecution
{
    ID3D11Device &device;
    ID3D11DeviceContext &context;
    ID3D11ComputeShader &shader;
    ID3D11SamplerState &sampler;
    ID3D11ComputeShader &sdrShader;
};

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

fo4hdr::OperatorLutData BuildCaseLut(const OperatorCase &test)
{
    return fo4hdr::BuildOperatorLutAtEdge({test.algorithm, test.target, test.peak, test.parameters, test.edge});
}

struct UploadedOperatorLut
{
    ComPtr<ID3D11Texture3D> lutTexture;
    ComPtr<ID3D11ShaderResourceView> lutView;

    UploadedOperatorLut(ID3D11Device &device, const fo4hdr::OperatorLutData &lut)
    {
        D3D11_TEXTURE3D_DESC lutDescriptor{};
        lutDescriptor.Width = lut.textureEdge;
        lutDescriptor.Height = lut.textureEdge;
        lutDescriptor.Depth = lut.textureEdge;
        lutDescriptor.MipLevels = 1;
        lutDescriptor.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        lutDescriptor.Usage = D3D11_USAGE_IMMUTABLE;
        lutDescriptor.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA lutData{};
        lutData.pSysMem = lut.rgba16.data();
        lutData.SysMemPitch = lut.textureEdge * 4 * sizeof(std::uint16_t);
        lutData.SysMemSlicePitch = lutData.SysMemPitch * lut.textureEdge;
        Require(device.CreateTexture3D(&lutDescriptor, &lutData, &lutTexture), "Upload production operator LUT");
        Require(device.CreateShaderResourceView(lutTexture.Get(), nullptr, &lutView),
                "Create production operator view");
    }
};

struct OperatorBatch
{
    ComPtr<ID3D11Texture2D> input, output, staging;
    ComPtr<ID3D11ShaderResourceView> inputView;
    ComPtr<ID3D11UnorderedAccessView> outputView;

    OperatorBatch(ID3D11Device &device, const OperatorCorpus &dataset)
    {
        const auto height = dataset.height;
        const auto &pixels = dataset.pixels;
        input = CreateBatchTexture(device, {height, D3D11_BIND_SHADER_RESOURCE, pixels.data()});
        output = CreateBatchTexture(device, {height, D3D11_BIND_UNORDERED_ACCESS});
        staging = CreateBatchTexture(device, {height, 0, nullptr, true});
        Require(device.CreateShaderResourceView(input.Get(), nullptr, &inputView), "Create operator test input view");
        Require(device.CreateUnorderedAccessView(output.Get(), nullptr, &outputView),
                "Create operator test output view");
    }
};

// The analytical responses a case is measured against: the retained ACES2
// transform for HDR cases, or the table's own reference for SDR cases and
// OpenDRT's and spektrafilm's HDR cases.
struct CaseOracle
{
    bool sdr;
    fo4hdr::Aces2TransformHandle aces;
    fo4hdr::test::OperatorLutReference tableReference;

    CaseOracle(const OperatorCase &test, const fo4hdr::OperatorLutData &lut)
        : sdr(test.target == fo4hdr::OperatorLutTarget::sdr),
          aces(!sdr && IsAces2Family(test.algorithm) ? fo4hdr::CreateAces2Transform(test.peak)
                                                     : fo4hdr::Aces2TransformHandle{}),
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
};

ID3D11ComputeShader &CaseShader(const OperatorExecution &execution, const OperatorCase &test)
{
    return test.target == fo4hdr::OperatorLutTarget::sdr ? execution.sdrShader : execution.shader;
}

// Measures one case and hands its measurements and timings to the consumer.
template <class Consume> int MeasureCase(const OperatorExecution &execution, const OperatorCase &test, Consume &&consume)
{
    const auto &[device, context, hdrShader, sampler, sdrShader] = execution;
    const auto &[algorithm, peak, benchmark, parameters, target, edge] = test;
    auto &shader = CaseShader(execution, test);
    const OperatorCorpus dataset(peak);
    const auto &[corpus, broadEnd, holdoutBegin, holdoutEnd, darkBegin, darkEnd, neutralBegin, neutralEnd, height,
                 pixels] = dataset;
    const OperatorBatch batch(device, dataset);
    const auto &[input, output, staging, inputView, outputView] = batch;

    const auto bakeStart = Clock::now();
    const auto lut = BuildCaseLut(test);
    const auto bakeEnd = Clock::now();
    if (!lut.IsValid())
        throw std::runtime_error("Operator LUT generation failed");
    const auto uploadStart = Clock::now();
    const UploadedOperatorLut uploaded(device, lut);
    const auto &[lutTexture, lutView] = uploaded;
    const auto uploadEnd = Clock::now();

    const auto mode = ProductionMode(algorithm);
    const auto shaper = fo4hdr::OperatorLutShaperParameters(algorithm, peak);
    const BatchConstants constants{kWidth,
                                   static_cast<UINT>(corpus.size()),
                                   mode,
                                   shaper[0],
                                   shaper[1],
                                   static_cast<float>(peak),
                                   {shaper[2], shaper[3]}};
    D3D11_BUFFER_DESC bufferDescriptor{};
    bufferDescriptor.ByteWidth = sizeof(constants);
    bufferDescriptor.Usage = D3D11_USAGE_IMMUTABLE;
    bufferDescriptor.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA bufferData{&constants, 0, 0};
    ComPtr<ID3D11Buffer> buffer;
    Require(device.CreateBuffer(&bufferDescriptor, &bufferData, &buffer), "Create operator test constants");

    ID3D11ShaderResourceView *inputPointer = inputView.Get();
    ID3D11ShaderResourceView *lutPointer = lutView.Get();
    ID3D11UnorderedAccessView *outputPointer = outputView.Get();
    ID3D11Buffer *bufferPointer = buffer.Get();
    ID3D11SamplerState *samplerPointer = &sampler;
    context.CSSetShader(&shader, nullptr, 0);
    context.CSSetShaderResources(0, 1, &inputPointer);
    context.CSSetShaderResources(7, 1, &lutPointer);
    context.CSSetSamplers(7, 1, &samplerPointer);
    context.CSSetConstantBuffers(0, 1, &bufferPointer);
    context.CSSetUnorderedAccessViews(0, 1, &outputPointer, nullptr);
    context.Dispatch(kWidth / 64, height, 1);
    const auto gpuMilliseconds = benchmark ? MeasureDispatchMilliseconds(device, context, height) : 0.0;
    // This runner exclusively owns the device/context, not a borrowed game
    // context. Unbind before copying and before the other tests run.
    context.ClearState();
    context.CopyResource(staging.Get(), output.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    Require(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read direct production LUT sampling");

    const CaseOracle oracle(test, lut);
    if (!oracle.Ready(algorithm)) {
        context.Unmap(staging.Get(), 0);
        throw std::runtime_error("Cannot create retained operator oracle");
    }
    OperatorMeasurements measurements{dataset,    algorithm, oracle.MeasurementPeak(peak), parameters,
                                      oracle.aces, lut,       oracle.SdrReference(), oracle.HdrReference(algorithm)};
    measurements.Measure(mapped);
    context.Unmap(staging.Get(), 0);
    return consume(measurements, OperatorTimings{bakeStart, bakeEnd, uploadStart, uploadEnd, gpuMilliseconds, benchmark});
}

int VerifyCase(const OperatorExecution &execution, const OperatorCase &test)
{
    return MeasureCase(execution, test, [](OperatorMeasurements &measurements, const OperatorTimings &timing) {
        return measurements.Report(timing);
    });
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
int VerifyAgxLookSampling(const OperatorExecution &execution, bool benchmark)
{
    int failures{};
    for (const auto look : {fo4hdr::AgxLook::punchy}) {
        fo4hdr::ToneMapperParameters defaults{};
        defaults.agxLook = look;
        for (const auto peak : {300.0, 430.0, 1000.0, 4000.0})
            failures += VerifyCase(execution, {Algorithm::agX, peak, benchmark, defaults});
        auto sdrDefaults = fo4hdr::kDefaultSdrToneMapperParameters;
        sdrDefaults.agxLook = look;
        const auto sdrWhite = fo4hdr::SdrOperatorWhiteNits(Algorithm::agX);
        failures += VerifyCase(execution, {Algorithm::agX, sdrWhite, benchmark, sdrDefaults, fo4hdr::OperatorLutTarget::sdr});
        for (unsigned corner = 0; corner < 32; ++corner) {
            auto parameters = AgxLookCornerParameters(look, corner);
            failures += VerifyCase(execution, {Algorithm::agX, 4000.0, false, parameters});
            if ((corner & 8U) != 0U)
                continue;
            auto &own = parameters.agxLooks[fo4hdr::AgxLookSlot(look)];
            own.middleGrayEv = std::min(own.middleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv);
            failures += VerifyCase(execution, {Algorithm::agX, sdrWhite, false, parameters, fo4hdr::OperatorLutTarget::sdr});
        }
    }
    return failures;
}

// OpenDRT's corners check safety and report quality at the highest peak, as
// AgX looks' do; its unit tests cover them on the CPU at the lowest peak too.
int VerifyOpenDrtCorners(const OperatorExecution &execution)
{
    int failures{};
    for (unsigned corner = 0; corner < 16; ++corner)
        failures += VerifyCase(execution, {Algorithm::openDrt, 4000.0, false, OpenDrtCornerParameters(corner)});
    return failures;
}

// Each other OpenDRT look's defaults qualify its own tables at the maintained
// peaks and at SDR white. Its corners' safety stays with the unit tests on the
// CPU and with the qualification sweeps on the GPU.
int VerifyOpenDrtLookSampling(const OperatorExecution &execution, bool benchmark)
{
    int failures{};
    for (std::size_t index = 1; index < fo4hdr::kOpenDrtLookCount; ++index) {
        fo4hdr::ToneMapperParameters defaults{};
        defaults.openDrtLook = static_cast<fo4hdr::OpenDrtLook>(index);
        for (const auto peak : {300.0, 430.0, 1000.0, 4000.0})
            failures += VerifyCase(execution, {Algorithm::openDrt, peak, benchmark, defaults});
        auto sdrDefaults = fo4hdr::kDefaultSdrToneMapperParameters;
        sdrDefaults.openDrtLook = defaults.openDrtLook;
        failures += VerifyCase(execution, {Algorithm::openDrt, fo4hdr::SdrOperatorWhiteNits(Algorithm::openDrt),
                                           benchmark, sdrDefaults, fo4hdr::OperatorLutTarget::sdr});
    }
    return failures;
}

// SDR corners check safety and report quality; defaults alone qualify size.
// SDR AgX Middle Gray tops out at zero, and Shoulder Power has no SDR effect.
// SDR GT7's shoulder may start lower, where its toe ends. OpenDRT's Purity has
// no SDR effect either.
int VerifySdrCorners(const OperatorExecution &execution)
{
    const auto sdrCase = [](Algorithm algorithm, const fo4hdr::ToneMapperParameters &parameters) {
        return OperatorCase{algorithm, fo4hdr::SdrOperatorWhiteNits(algorithm), false, parameters,
                            fo4hdr::OperatorLutTarget::sdr};
    };
    int failures{};
    for (const double strength : {0.0, 0.5})
        for (const double lift : {fo4hdr::kMinimumAcesShadowLift, fo4hdr::kMaximumAcesShadowLift})
            failures += VerifyCase(execution,
                                   sdrCase(Algorithm::aces2, {.acesLookIntensity = strength, .acesShadowLift = lift}));
    for (unsigned corner = 0; corner < 8; ++corner) {
        auto agx = AgxCornerParameters(corner);
        agx.agxMiddleGrayEv = std::min(agx.agxMiddleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv);
        failures += VerifyCase(execution, sdrCase(Algorithm::agX, agx));
        auto gt7 = Gt7CornerParameters(corner);
        if ((corner & 2U) == 0U)
            gt7.gt7ShoulderStart = fo4hdr::kMinimumSdrGt7ShoulderStart;
        failures += VerifyCase(execution, sdrCase(Algorithm::gt7, gt7));
        failures += VerifyCase(execution, sdrCase(Algorithm::openDrt, OpenDrtCornerParameters(corner)));
    }
    return failures;
}

// The production-style sampler and the HDR and SDR sampling shaders.
struct OperatorShaders
{
    ComPtr<ID3D11ComputeShader> shader, sdrShader;
    ComPtr<ID3D11SamplerState> sampler;

    explicit OperatorShaders(ID3D11Device &device)
    {
        const auto &bytecode = fo4hdr::generated::test::kOperatorLutCs;
        Require(device.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader),
                "Create build-time operator LUT test shader");
        D3D11_SAMPLER_DESC descriptor{};
        descriptor.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        descriptor.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        descriptor.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        descriptor.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        descriptor.MaxLOD = D3D11_FLOAT32_MAX;
        Require(device.CreateSamplerState(&descriptor, &sampler), "Create production-style LUT sampler");
        const auto &sdrBytecode = fo4hdr::generated::test::kSdrOperatorLutCs;
        Require(device.CreateComputeShader(sdrBytecode.data(), sdrBytecode.size(), nullptr, &sdrShader),
                "Create build-time SDR operator LUT test shader");
    }

    OperatorExecution Execution(ID3D11Device &device, ID3D11DeviceContext &context) const
    {
        return {device, context, *shader.Get(), *sampler.Get(), *sdrShader.Get()};
    }
};

} // namespace

OperatorLutCaseOutcome MeasureOperatorLutCase(ID3D11Device &device, ID3D11DeviceContext &context,
                                              const OperatorLutCaseRequest &request)
{
    const OperatorShaders shaders(device);
    const auto execution = shaders.Execution(device, context);
    const OperatorCase test{request.algorithm, request.peak, false, request.parameters, request.target, request.edge};
    OperatorLutCaseOutcome outcome{};
    outcome.failures =
        MeasureCase(execution, test, [&](OperatorMeasurements &measurements, const OperatorTimings &timing) {
            const auto verdict = measurements.Evaluate();
            outcome.qualifies = QualifiesSweepCase(verdict, measurements.lut);
            outcome.cpuMaximumDeltaEItp = verdict.approximation.maximumDeltaEItp;
            outcome.gpuMaximumDeltaEItp = verdict.total.maximumDeltaEItp;
            return measurements.Report(timing);
        });
    return outcome;
}

const char *OperatorLutName(Algorithm algorithm)
{
    return Name(algorithm);
}

int VerifyOperatorLutSampling(ID3D11Device &device, ID3D11DeviceContext &context, bool benchmark)
{
    CheckQualityVerdictPolicy();
    const OperatorShaders shaders(device);
    const auto execution = shaders.Execution(device, context);
    int failures{};
    for (const auto algorithm : {Algorithm::aces2, Algorithm::agX, Algorithm::gt7,
                                 Algorithm::openDrt, Algorithm::spektrafilm}) {
        for (const auto peak : {300.0, 430.0, 1000.0, 4000.0}) {
            failures += VerifyCase(execution, {algorithm, peak, benchmark});
        }
        // Each SDR configuration qualifies its defaults at its fixed white.
        failures += VerifyCase(execution, {algorithm, fo4hdr::SdrOperatorWhiteNits(algorithm), benchmark,
                                           fo4hdr::kDefaultSdrToneMapperParameters, fo4hdr::OperatorLutTarget::sdr});
    }
    failures += VerifySdrCorners(execution);
    failures += VerifyAgxLookSampling(execution, benchmark);
    failures += VerifyOpenDrtLookSampling(execution, benchmark);
    // Configured corners check safety and report quality; defaults alone qualify size.
    for (const auto peak : {300.0, 4000.0}) {
        for (const double strength : {0.0, 0.25, 0.5, 0.75}) {
            for (const double lift : {fo4hdr::kMinimumAcesShadowLift, fo4hdr::kMaximumAcesShadowLift}) {
                fo4hdr::ToneMapperParameters parameters{};
                parameters.acesLookIntensity = strength;
                parameters.acesShadowLift = lift;
                failures += VerifyCase(execution, {Algorithm::aces2, peak, false, parameters});
            }
        }
        for (unsigned corner = 0; corner < 16; ++corner) {
            const auto parameters = AgxCornerParameters(corner);
            failures += VerifyCase(execution, {Algorithm::agX, peak, false, parameters});
        }
        for (unsigned corner = 0; corner < 8; ++corner) {
            const auto parameters = Gt7CornerParameters(corner);
            failures += VerifyCase(execution, {Algorithm::gt7, peak, false, parameters});
        }
    }
    return failures + VerifyOpenDrtCorners(execution);
}
