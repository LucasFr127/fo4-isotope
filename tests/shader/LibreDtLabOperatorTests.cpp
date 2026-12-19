// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "OperatorConstants.hpp"
#include "ShaderTestSuite.hpp"

#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/Dcf.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <string_view>

namespace fo4hdr::tests::gpu {
namespace {

// One dispatch takes 64 inputs; two take the hue circle besides the flim set.
constexpr UINT kBatch{64};
constexpr UINT kInputs{2 * kBatch};

// TestBatchConstants in tests/shader/shaders/OperatorLut.cs.hlsl.
struct BatchConstants
{
    std::uint32_t width;
    std::uint32_t count;
    std::uint32_t mode;
    float shaperAngleGain;
    float shaperBias;
    float displayPeakNits;
    std::array<float, 2> shaperParameters;
    SigmoidShaderConstants sigmoid{};
    FlimShaderConstants flim{};
    DcfShaderConstants dcf{};
    BasecurveShaderConstants basecurve{};
    Gt7ShaderConstants gt7{};
};
static_assert(sizeof(BatchConstants) == 3024);

// The harness's b13 mirror keeps production's lanes.
static_assert(offsetof(ToneMapConstants, dcf) == offsetof(OperatorConstants, dcf));
static_assert(offsetof(ToneMapConstants, basecurve) == offsetof(OperatorConstants, basecurve));

constexpr std::size_t kSwatchInputs{30};
constexpr std::size_t kHueInputs{72};
static_assert(4 + 15 + kSwatchInputs + kHueInputs <= kInputs);

// One of ten saturated swatches at one of three levels, swatch fastest.
[[nodiscard]] Float4 SwatchInput(std::size_t index) noexcept
{
    constexpr std::array<std::array<float, 3>, 10> swatches{{{0.45F, 0.30F, 0.22F}, {1.0F, 0.35F, 0.05F},
        {0.08F, 0.15F, 0.04F}, {0.20F, 0.35F, 0.70F}, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F},
        {1.0F, 1.0F, 0.0F}, {0.0F, 1.0F, 1.0F}, {1.0F, 0.0F, 1.0F}}};
    constexpr std::array scales{0.18F, 1.0F, 4.0F};
    const auto& swatch = swatches[index % swatches.size()];
    const float scale = scales[index / swatches.size()];
    return {swatch[0] * scale, swatch[1] * scale, swatch[2] * scale, 1.0F};
}

// One of 12 hues at one of two saturations and three levels, hue fastest; together they
// cross every spectral-locus sector.
[[nodiscard]] Float4 HueInput(std::size_t index) noexcept
{
    constexpr std::array levels{0.18F, 1.0F, 6.0F};
    constexpr std::array saturations{0.6F, 1.0F};
    const float level = levels[index / 24U];
    const float saturation = saturations[(index / 12U) % 2U];
    const float angle = static_cast<float>(index % 12U) * std::numbers::pi_v<float> / 6.0F;
    std::array<float, 3> rgb{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        rgb[channel] = level * (1.0F - saturation + saturation *
            std::max(0.0F, std::cos(angle - static_cast<float>(channel) * 2.0943951F)));
    return {rgb[0], rgb[1], rgb[2], 1.0F};
}

// The next of a fixed spread of 0.18 * 2^U(-8, 6) per channel.
[[nodiscard]] Float4 SpreadInput(std::uint64_t& state) noexcept
{
    std::array<float, 3> channels{};
    for (auto& channel : channels)
    {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const double u = static_cast<double>(state >> 11U) / 9007199254740992.0;
        channel = static_cast<float>(0.18 * std::exp2(-8.0 + 14.0 * u));
    }
    return {channels[0], channels[1], channels[2], 1.0F};
}

// Neutrals, the swatches, the hue circle, the spread, and NaN, infinite and negative
// channels, which the operator input takes to zero or 65504.
[[nodiscard]] std::array<Float4, kInputs> Inputs() noexcept
{
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    std::array<Float4, kInputs> inputs{{{nan, 0.18F, 0.18F, 1.0F}, {infinity, 0.5F, 0.1F, 1.0F},
        {-1.0F, 0.18F, 4.0F, 1.0F}, {-infinity, nan, infinity, 1.0F}}};
    std::size_t count{4};
    for (const float value : {0.0F, 1e-6F, 1e-4F, 1e-3F, 0.01F, 0.05F, 0.18F, 0.5F, 1.0F, 2.0F, 4.0F, 16.0F,
             256.0F, 1400.0F, 65504.0F})
        inputs[count++] = {value, value, value, 1.0F};
    for (std::size_t index = 0; index < kSwatchInputs; ++index) inputs[count++] = SwatchInput(index);
    for (std::size_t index = 0; index < kHueInputs; ++index) inputs[count++] = HueInput(index);
    std::uint64_t state{0x1ab0dc0ffee0bad5ULL};
    while (count < kInputs) inputs[count++] = SpreadInput(state);
    return inputs;
}

struct OperatorCase
{
    std::string_view label;
    ToneMapperParameters parameters;
    // The bound's shares of each channel and of white. The JzAzBz stage's powers of 134
    // and 6.28 raise float rounding: to 6e-4 and 1e-4 in Cinematic DRT, where the stage
    // runs for Gamut Compression and Highlight Hue/Sat, and to 2e-3 and 2e-4 in Kinematic
    // and Dynamic, where it always runs and upstream's final clip amplifies it near white,
    // twice that with Saturation Boost +100%. Upstream's own float build differs from its
    // double build by up to 2e-3 of white there.
    double relative{1e-4};
    double absolute{1e-5};
};

// Gamut Compression at 100% with the cyan, magenta and yellow thresholds and limits.
void SetGamut(BasecurveParameters& parameters, const std::array<double, 3>& thresholds,
    const std::array<double, 3>& limits) noexcept
{
    parameters.gamutCompressionPercent = kMaximumBasecurveGamutPercent;
    parameters.cyanThresholdPercent = thresholds[0];
    parameters.magentaThresholdPercent = thresholds[1];
    parameters.yellowThresholdPercent = thresholds[2];
    parameters.cyanLimitPercent = limits[0];
    parameters.magentaLimitPercent = limits[1];
    parameters.yellowLimitPercent = limits[2];
}

// The base curve's own curve through these points, in percent.
void SetCurve(BasecurveParameters& parameters, std::initializer_list<BasecurvePoint> points) noexcept
{
    parameters.curvePoints = {};
    parameters.curvePointCount = 0;
    for (const auto& point : points) parameters.curvePoints[parameters.curvePointCount++] = point;
}

// A steep curve: its power past 1, about 22, overflows float above 58 without the curve's
// 65504 ceiling.
constexpr std::initializer_list<BasecurvePoint> kSteepCurve{{0.0, 0.0}, {90.0, 10.0}, {100.0, 100.0}};

// Kinematic's or Dynamic's look, the base curve settings' ends, upstream's final clip
// without Preserve Color, and three curves, one through five points under a look and one
// steep enough to reach its ceiling.
[[nodiscard]] std::array<OperatorCase, 13> FitCases() noexcept
{
    std::array<OperatorCase, 13> cases{{{"defaults", {}}, {"look blue sky", {}}, {"shadows lifted", {}},
        {"shadows deepened", {}}, {"hue/sat high", {}}, {"hue/sat low", {}}, {"roll-off", {}},
        {"gamut per channel", {}}, {"gamut ends", {}}, {"upstream clip", {}}, {"curve raised", {}},
        {"curve s with look", {}}, {"curve steep", {}}}};
    auto workflow = [&cases](std::size_t index) -> BasecurveParameters& { return cases[index].parameters.baseCurve; };
    SetCurve(workflow(10), {{0.0, 0.0}, {50.0, 60.0}, {100.0, 100.0}});
    SetCurve(workflow(11), {{0.0, 0.0}, {5.0, 3.0}, {15.0, 20.0}, {50.0, 70.0}, {100.0, 100.0}});
    workflow(11).look = BasecurveLook::naturalLook;
    SetCurve(workflow(12), kSteepCurve);
    workflow(9).preserveColor = false;
    workflow(9).highlightGainPercent = kMaximumBasecurveHighlightGainPercent;
    workflow(1).look = BasecurveLook::blueSky;
    workflow(1).lookIntensityPercent = 60.0;
    workflow(1).saturationBoostPercent = -kMaximumBasecurveSaturationBoostPercent;
    workflow(2).shadowCorrectionPercent = kMaximumBasecurveShadowCorrectionPercent;
    workflow(2).saturationBalancePercent = kMaximumBasecurveSaturationBalancePercent;
    workflow(2).highlightGainPercent = -kMaximumBasecurveHighlightGainPercent;
    workflow(3).shadowCorrectionPercent = -kMaximumBasecurveShadowCorrectionPercent;
    workflow(3).saturationBalancePercent = -kMaximumBasecurveSaturationBalancePercent;
    workflow(3).highlightGainPercent = kMaximumBasecurveHighlightGainPercent;
    workflow(4).highlightHueSatPercent = kMaximumBasecurveHighlightHueSatPercent;
    workflow(5).highlightHueSatPercent = -kMaximumBasecurveHighlightHueSatPercent;
    workflow(6).highlightRollOffPercent = kMaximumBasecurveHighlightRollOffPercent;
    workflow(6).saturationBoostPercent = kMaximumBasecurveSaturationBoostPercent;
    SetGamut(workflow(7), {40.0, 30.0, 50.0}, {60.0, 80.0, 40.0});
    SetGamut(workflow(8), {100.0, 100.0, 100.0}, {});
    for (auto& test : cases)
    {
        test.relative = 2e-3;
        test.absolute = 2e-4;
    }
    // Saturation Boost +100% doubles the chroma the JzAzBz stage's powers turn back into
    // RGB, so saturated colors near the final clip round to about 4e-3 of a channel.
    cases[6].relative = 4e-3;
    cases[6].absolute = 4e-4;
    // Highlight Gain +75% and Saturation Balance -75% push the bright yellow swatch far outside
    // BT.709, where Ottosson's projection turns that rounding into up to 1e-3 of white in its
    // smallest channel, in Kinematic as in Dynamic; upstream's own float build differs from
    // its double build by up to 2e-3 of white there.
    cases[3].absolute = 2e-3;
    // The S curve under Natural Look does the same to the pure green hue inputs, about 2e-4 of
    // white in their red channel in Kinematic's SDR, which twice that bounds.
    cases[11].absolute = 4e-4;
    return cases;
}

// Cinematic DRT's looks, its settings' ends, a manual headroom past the display's, and three
// curves, one lifting shadows, one clipping at 1 and one steep enough to reach its ceiling.
[[nodiscard]] std::array<OperatorCase, 13> CinematicCases() noexcept
{
    std::array<OperatorCase, 13> cases{{{"defaults", {}}, {"look soft", {}}, {"contrast high", {}},
        {"contrast low", {}}, {"gain ends", {}}, {"hue/sat high", {}}, {"hue/sat low", {}}, {"roll-off", {}},
        {"headroom 4 EV", {}}, {"gamut per channel", {}}, {"curve shadows", {}}, {"curve clipped", {}},
        {"curve steep", {}}}};
    auto workflow = [&cases](std::size_t index) -> BasecurveParameters& { return cases[index].parameters.baseCurve; };
    SetCurve(workflow(10), {{0.0, 0.0}, {1.0, 2.0}, {5.0, 6.0}, {20.0, 20.0}, {100.0, 100.0}});
    SetCurve(workflow(11), {{0.0, 0.0}, {50.0, 95.0}, {100.0, 100.0}});
    SetCurve(workflow(12), kSteepCurve);
    workflow(1).look = BasecurveLook::soft;
    workflow(1).lookIntensityPercent = 60.0;
    workflow(2).contrastPercent = kMaximumBasecurveContrastPercent;
    workflow(2).saturationBoostPercent = -kMaximumBasecurveSaturationBoostPercent;
    workflow(3).contrastPercent = -kMaximumBasecurveContrastPercent;
    workflow(3).highlightGainPercent = kMaximumBasecurveHighlightGainPercent;
    workflow(4).highlightGainPercent = -kMaximumBasecurveHighlightGainPercent;
    workflow(4).saturationBalancePercent = -kMaximumBasecurveSaturationBalancePercent;
    workflow(5).highlightHueSatPercent = kMaximumBasecurveHighlightHueSatPercent;
    workflow(6).highlightHueSatPercent = -kMaximumBasecurveHighlightHueSatPercent;
    SetGamut(workflow(9), {40.0, 30.0, 50.0}, {60.0, 80.0, 40.0});
    for (const std::size_t index : {5U, 6U, 9U})
    {
        cases[index].relative = 6e-4;
        cases[index].absolute = 1e-4;
    }
    workflow(6).saturationBalancePercent = kMaximumBasecurveSaturationBalancePercent;
    workflow(7).highlightRollOffPercent = kMaximumBasecurveHighlightRollOffPercent;
    workflow(7).saturationBoostPercent = kMaximumBasecurveSaturationBoostPercent;
    workflow(8).hdrHeadroomAuto = false;
    workflow(8).hdrHeadroomEv = kMaximumBasecurveHdrHeadroomEv;
    return cases;
}

// 3DCF's looks, monochrome included, its settings' ends, and upstream's ending without
// Preserve Color.
[[nodiscard]] std::array<OperatorCase, 11> DcfCases() noexcept
{
    std::array<OperatorCase, 11> cases{{{"defaults", {}}, {"look vibrant", {}}, {"monochrome", {}},
        {"contrast ends", {}}, {"curve peak", {}}, {"curve shape", {}}, {"rotation", {}}, {"color", {}},
        {"gamut", {}}, {"roll-off", {}}, {"upstream ending", {}}}};
    auto dcf = [&cases](std::size_t index) -> DcfParameters& { return cases[index].parameters.dcf; };
    dcf(1).look = DcfLook::vibrant;
    dcf(1).lookIntensityPercent = 70.0;
    dcf(2).look = DcfLook::monochrome;
    dcf(3).contrastPercent = kMaximumDcfContrastPercent;
    dcf(3).gammaPercent = -kMaximumDcfSignedPercent;
    dcf(4).curvePeakPercent = kMinimumDcfCurvePeakPercent;
    dcf(4).contrastPercent = -kMaximumDcfContrastPercent;
    dcf(5).toePowerPercent = kMaximumDcfCurvePowerPercent;
    dcf(5).shoulderPowerPercent = kMinimumDcfCurvePowerPercent;
    dcf(5).contrastPivotPercent = kMaximumDcfContrastPivotPercent;
    dcf(5).gammaPercent = kMaximumDcfSignedPercent;
    dcf(6).highlightHueRotationPercent = kMaximumDcfSignedPercent;
    dcf(6).curvePeakPercent = kMaximumDcfCurvePeakPercent;
    dcf(7).chromaticBoostPercent = 100.0;
    dcf(7).vibrancePercent = kMaximumDcfVibrancePercent;
    dcf(8).gamutKneePercent = 0.0;
    dcf(8).gamutSteepnessPercent = 100.0;
    dcf(8).vibrancePercent = -kMaximumDcfVibrancePercent;
    dcf(9).highlightRollOffPercent = 100.0;
    dcf(9).desaturationThresholdPercent = 0.0;
    dcf(10).preserveColor = false;
    dcf(10).chromaticBoostPercent = 100.0;
    dcf(10).vibrancePercent = kMaximumDcfVibrancePercent;
    return cases;
}

struct SampleCheck
{
    std::string_view label;
    double peak;
    std::size_t index;
    double relative;
    double absolute;
};

// The shader's float path agrees with the double CPU reference within a share of each
// channel and of white, 1e-4 and 1e-5 unless the case says more: Oklab's cube roots and the
// gamut stages' angles turn float rounding into that much. Returns the largest error as a
// share of that bound.
double CheckSample(const Float4& actual, const LinearRgb& expected, const SampleCheck& sample)
{
    const double white = sample.peak == 0.0 ? 1.0 : sample.peak;
    const std::array expectedChannels{expected.red, expected.green, expected.blue};
    const std::array<double, 3> actualChannels{actual.red, actual.green, actual.blue};
    double worst{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double error = std::abs(actualChannels[channel] - expectedChannels[channel]);
        const double bound = sample.relative * std::abs(expectedChannels[channel]) + sample.absolute * white;
        const bool acceptable = std::isfinite(actualChannels[channel]) && error <= bound;
        if (!acceptable)
            std::cerr << sample.label << " peak=" << sample.peak << " sample=" << sample.index << " channel=" << channel
                      << " actual=" << actualChannels[channel] << " expected=" << expectedChannels[channel] << '\n';
        FO4HDR_WARP_CHECK(acceptable);
        worst = std::max(worst, error / bound);
    }
    return worst;
}

// The CPU reference with the shader's output steps: absolute BT.2020 nits within [0, peak],
// or relative BT.709 at the 100-nit SDR white, fitted as the operator's SDR output is.
[[nodiscard]] LinearRgb Contain(ProductionToneMapperAlgorithm algorithm, const LinearRgb& nits, double peak) noexcept
{
    if (peak != 0.0)
        return {std::clamp(nits.red, 0.0, peak), std::clamp(nits.green, 0.0, peak), std::clamp(nits.blue, 0.0, peak)};
    const auto bt709 = ConvertBt2020ToBt709(nits);
    const LinearRgb relative{bt709.red / 100.0, bt709.green / 100.0, bt709.blue / 100.0};
    if (algorithm == ProductionToneMapperAlgorithm::dcf)
        return {std::clamp(relative.red, 0.0, 1.0), std::clamp(relative.green, 0.0, 1.0),
            std::clamp(relative.blue, 0.0, 1.0)};
    return ContainSdrOperatorOutput(algorithm, relative);
}

// The containment a workflow's output takes: without Preserve Color, Kinematic and Dynamic
// end as Cinematic DRT does.
[[nodiscard]] ProductionToneMapperAlgorithm Containment(
    ProductionToneMapperAlgorithm algorithm, const OperatorCase& test) noexcept
{
    return test.parameters.baseCurve.preserveColor ? algorithm : ProductionToneMapperAlgorithm::cinematicDrt;
}

class OperatorFixture
{
public:
    explicit OperatorFixture(Device& device) :
        device_(device), inputs_(Inputs()),
        input_{CreateInput(*device.device.Get(), inputs_.data()), CreateInput(*device.device.Get(), inputs_.data() + kBatch)},
        output_(CreateSizedTexture(
            *device.device.Get(), {kBatch, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_UNORDERED_ACCESS})),
        hdrShader_(CreateShader(*device.device.Get(), generated::test::kOperatorLutCs)),
        sdrShader_(CreateShader(*device.device.Get(), generated::test::kSdrOperatorLutCs))
    {}

    // Kinematic (mode 8), Dynamic (mode 9) or Cinematic DRT (mode 10) for one case in SDR
    // (peak 0) or at an HDR peak.
    double CheckBasecurve(ProductionToneMapperAlgorithm algorithm, const OperatorCase& test, double peak)
    {
        using enum ProductionToneMapperAlgorithm;
        const std::uint32_t mode = algorithm == kinematic ? 8U : (algorithm == dynamic ? 9U : 10U);
        const bool sdr = peak == 0.0;
        const auto transform = sdr ? CreateSdrBasecurveTransform(algorithm, test.parameters) :
            CreateBasecurveTransform(algorithm, peak, test.parameters);
        const auto constants = sdr ? ComputeSdrBasecurveShaderConstants(algorithm, test.parameters) :
            ComputeBasecurveShaderConstants(algorithm, peak, test.parameters);
        const bool prepared = transform != nullptr && constants.has_value();
        FO4HDR_WARP_CHECK(prepared);
        if (!prepared) return 0.0;
        BatchConstants batch{kBatch, kBatch, mode, 0.0F, 0.0F, sdr ? 1.0F : static_cast<float>(peak), {}};
        batch.basecurve = *constants;
        return Compare(batch, {test.label, peak, 0U, test.relative, test.absolute}, [&](const LinearRgb& scene) {
            return Contain(Containment(algorithm, test), EvaluateBasecurveNits(*transform, scene), peak);
        });
    }

    // 3DCF (mode 11) for one case in SDR (peak 0) or at an HDR peak.
    double CheckDcf(const OperatorCase& test, double peak)
    {
        const bool sdr = peak == 0.0;
        const auto transform = sdr ? CreateSdrDcfTransform(test.parameters) : CreateDcfTransform(peak, test.parameters);
        const auto constants =
            sdr ? ComputeSdrDcfShaderConstants(test.parameters) : ComputeDcfShaderConstants(peak, test.parameters);
        const bool prepared = transform != nullptr && constants.has_value();
        FO4HDR_WARP_CHECK(prepared);
        if (!prepared) return 0.0;
        BatchConstants batch{kBatch, kBatch, 11U, 0.0F, 0.0F, sdr ? 1.0F : static_cast<float>(peak), {}};
        batch.dcf = *constants;
        return Compare(batch, {test.label, peak, 0U, test.relative, test.absolute}, [&](const LinearRgb& scene) {
            return Contain(ProductionToneMapperAlgorithm::dcf, EvaluateDcfNits(*transform, scene), peak);
        });
    }

private:
    template <class Reference>
    double Compare(const BatchConstants& batch, SampleCheck sample, const Reference& reference)
    {
        double worst{};
        for (std::size_t half = 0; half < input_.size(); ++half)
        {
            const auto actual = Run(batch, sample.peak == 0.0 ? sdrShader_.Get() : hdrShader_.Get(), input_[half]);
            for (std::size_t offset = 0; offset < kBatch; ++offset)
            {
                sample.index = half * kBatch + offset;
                const auto& input = inputs_[sample.index];
                worst = std::max(
                    worst, CheckSample(actual[offset], reference({input.red, input.green, input.blue}), sample));
            }
        }
        return worst;
    }

    [[nodiscard]] static Texture CreateInput(ID3D11Device& d3d, const Float4* inputs)
    {
        D3D11_SUBRESOURCE_DATA data{inputs, static_cast<UINT>(kBatch * sizeof(Float4)), 0};
        return CreateSizedTexture(d3d, {kBatch, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    [[nodiscard]] std::array<Float4, kBatch> Run(
        const BatchConstants& batch, ID3D11ComputeShader* shader, const Texture& input)
    {
        const auto buffer = CreateConstantBuffer(*device_.device.Get(), batch);
        std::array<ID3D11ShaderResourceView*, 1> resources{input.srv.Get()};
        Dispatch(*device_.context.Get(), {shader, buffer.Get(), resources.data(), 1, output_.uav.Get()});
        device_.context->CopyResource(output_.staging.Get(), output_.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(device_.context->Map(output_.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
            "Map libre-dt-lab operator output");
        std::array<Float4, kBatch> values{};
        std::memcpy(values.data(), mapped.pData, sizeof(values));
        device_.context->Unmap(output_.staging.Get(), 0);
        return values;
    }

    Device& device_;
    std::array<Float4, kInputs> inputs_;
    std::array<Texture, 2> input_;
    Texture output_;
    ComPtr<ID3D11ComputeShader> hdrShader_;
    ComPtr<ID3D11ComputeShader> sdrShader_;
};

constexpr std::array kPeaks{0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};

// Every case of one operator in SDR and at each peak, with the largest error reported.
template <std::size_t Count>
void VerifyCases(Device& device, ProductionToneMapperAlgorithm algorithm, const std::array<OperatorCase, Count>& cases,
    std::string_view name)
{
    OperatorFixture fixture(device);
    double worst{};
    std::size_t samples{};
    for (const auto& test : cases)
        for (const double peak : kPeaks)
        {
            const double error = algorithm == ProductionToneMapperAlgorithm::dcf ?
                fixture.CheckDcf(test, peak) : fixture.CheckBasecurve(algorithm, test, peak);
            worst = std::max(worst, error);
            samples += kInputs;
        }
    std::cout << name << " operator: " << samples << " samples, largest error " << worst << " of the bound\n";
}

// The CPU reference for every input at one peak, SDR at 0.
[[nodiscard]] std::array<LinearRgb, kInputs> References(
    ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& parameters, double peak)
{
    std::array<LinearRgb, kInputs> outputs{};
    const auto inputs = Inputs();
    const auto scene = [&inputs](std::size_t index) {
        return LinearRgb{inputs[index].red, inputs[index].green, inputs[index].blue};
    };
    if (algorithm == ProductionToneMapperAlgorithm::dcf)
    {
        const auto dcf = peak == 0.0 ? CreateSdrDcfTransform(parameters) : CreateDcfTransform(peak, parameters);
        for (std::size_t index = 0; dcf != nullptr && index < kInputs; ++index)
            outputs[index] = EvaluateDcfNits(*dcf, scene(index));
        return outputs;
    }
    const auto basecurve = peak == 0.0 ? CreateSdrBasecurveTransform(algorithm, parameters) :
        CreateBasecurveTransform(algorithm, peak, parameters);
    for (std::size_t index = 0; basecurve != nullptr && index < kInputs; ++index)
        outputs[index] = EvaluateBasecurveNits(*basecurve, scene(index));
    return outputs;
}

// How many inputs Preserve Color moves by more than 1e-3 of white at one peak: a case with it
// off reaches upstream's ending only through these.
[[nodiscard]] std::size_t EndingChanges(ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& off,
    double peak)
{
    auto on = off;
    on.baseCurve.preserveColor = true;
    on.dcf.preserveColor = true;
    const auto a = References(algorithm, off, peak);
    const auto b = References(algorithm, on, peak);
    const double white = peak == 0.0 ? 100.0 : peak;
    std::size_t changed{};
    for (std::size_t index = 0; index < kInputs; ++index)
    {
        const double difference = std::max({std::abs(a[index].red - b[index].red),
            std::abs(a[index].green - b[index].green), std::abs(a[index].blue - b[index].blue)});
        if (difference > 1e-3 * white) ++changed;
    }
    return changed;
}

// The case with Preserve Color off clips: in SDR and at every peak some of its inputs leave
// the range, 61 to 80 in SDR and 2 at 2000 nits, so the shader's comparison covers upstream's
// ending there.
void CheckOffCaseClips(ProductionToneMapperAlgorithm algorithm, const OperatorCase& test, std::string_view name)
{
    for (const double peak : kPeaks)
    {
        const std::size_t changed = EndingChanges(algorithm, test.parameters, peak);
        std::cout << name << " " << test.label << " peak=" << peak << ": " << changed << " inputs reach the ending\n";
        FO4HDR_WARP_CHECK(changed > 0U);
    }
}

}  // namespace

void VerifyLibreDtLabOperators(Device& device)
{
    using enum ProductionToneMapperAlgorithm;
    VerifyCases(device, kinematic, FitCases(), "Kinematic");
    VerifyCases(device, dynamic, FitCases(), "Dynamic");
    VerifyCases(device, cinematicDrt, CinematicCases(), "Cinematic DRT");
    VerifyCases(device, dcf, DcfCases(), "3DCF");
    CheckOffCaseClips(kinematic, FitCases()[9], "Kinematic");
    CheckOffCaseClips(dynamic, FitCases()[9], "Dynamic");
    CheckOffCaseClips(dcf, DcfCases()[10], "3DCF");
}

}  // namespace fo4hdr::tests::gpu
