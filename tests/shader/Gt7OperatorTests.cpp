// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "OperatorConstants.hpp"
#include "ShaderTestSuite.hpp"

#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kInputs{64};

// TestBatchConstants in tests/shader/shaders/OperatorLut.cs.hlsl.
struct Gt7BatchConstants
{
    std::uint32_t width;
    std::uint32_t count;
    std::uint32_t mode;
    float shaperAngleGain;
    float shaperBias;
    float displayPeakNits;
    std::array<float, 2> shaperParameters{};
    SigmoidShaderConstants sigmoid{};
    FlimShaderConstants flim{};
    DcfShaderConstants dcf{};
    BasecurveShaderConstants basecurve{};
    Gt7ShaderConstants gt7{};
};
static_assert(sizeof(Gt7BatchConstants) == 3024);

// The harness's b13 mirror keeps production's GT7 lanes.
static_assert(offsetof(ToneMapConstants, gt7) == offsetof(OperatorConstants, gt7));

// Neutrals across the toe, the linear section and the shoulder, saturated swatches at
// three levels and a fixed spread of 0.18 * 2^U(-8, 6), and NaN, infinite and negative
// channels, which the operator input takes to zero or 65504.
[[nodiscard]] std::array<Float4, kInputs> Inputs() noexcept
{
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    std::array<Float4, kInputs> inputs{{{nan, 0.18F, 0.18F, 1.0F}, {infinity, 0.5F, 0.1F, 1.0F},
        {-1.0F, 0.18F, 4.0F, 1.0F}, {-infinity, nan, infinity, 1.0F}}};
    std::size_t count{4};
    for (const float value : {0.0F, 1e-6F, 1e-4F, 1e-3F, 0.01F, 0.05F, 0.18F, 0.265F, 0.5F,
             1.0F, 2.0F, 4.0F, 16.0F, 256.0F, 65504.0F})
        inputs[count++] = {value, value, value, 1.0F};
    constexpr std::array<std::array<float, 3>, 10> swatches{{{0.45F, 0.30F, 0.22F},
        {1.0F, 0.35F, 0.05F}, {0.08F, 0.15F, 0.04F}, {0.20F, 0.35F, 0.70F}, {1.0F, 0.0F, 0.0F},
        {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 1.0F, 0.0F}, {0.0F, 1.0F, 1.0F},
        {1.0F, 0.0F, 1.0F}}};
    for (const float scale : {0.18F, 1.0F, 8.0F})
        for (const auto& swatch : swatches)
            inputs[count++] = {swatch[0] * scale, swatch[1] * scale, swatch[2] * scale, 1.0F};
    std::uint64_t state{0x9e3779b97f4a7c15ULL};
    while (count < kInputs)
    {
        std::array<float, 3> channels{};
        for (auto& channel : channels)
        {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            const double u = static_cast<double>(state >> 11U) / 9007199254740992.0;
            channel = static_cast<float>(0.18 * std::exp2(-8.0 + 14.0 * u));
        }
        inputs[count++] = {channels[0], channels[1], channels[2], 1.0F};
    }
    return inputs;
}

struct Gt7Case
{
    std::string_view label;
    ToneMapperParameters parameters;
};

// The defaults, the original controls' corners, each of upstream's controls at its
// limits and a crossed fade; SDR also checks Toe End above where its lowest shoulder
// starts.
[[nodiscard]] std::vector<Gt7Case> Cases(bool sdr)
{
    const auto base = sdr ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    const auto with = [&base](std::string_view label, auto&& edit) {
        auto parameters = base;
        edit(parameters);
        return Gt7Case{label, parameters};
    };
    const double shoulderStart = sdr ? kMinimumSdrGt7ShoulderStart : kMinimumGt7ShoulderStart;
    std::vector cases{Gt7Case{"defaults", base},
        with("toe and blend high, shoulder low", [&](ToneMapperParameters& p) {
            p.gt7ToeStrength = kMaximumGt7ToeStrength;
            p.gt7ShoulderStart = shoulderStart;
            p.gt7ColorBlend = kMaximumGt7ColorBlend;
        }),
        with("toe and blend low, shoulder high", [](ToneMapperParameters& p) {
            p.gt7ToeStrength = kMinimumGt7ToeStrength;
            p.gt7ShoulderStart = kMaximumGt7ShoulderStart;
            p.gt7ColorBlend = kMinimumGt7ColorBlend;
        }),
        with("shoulder hardness 0",
            [](ToneMapperParameters& p) { p.gt7ShoulderHardness = kMinimumGt7ShoulderHardness; }),
        with("shoulder hardness high",
            [](ToneMapperParameters& p) { p.gt7ShoulderHardness = kMaximumGt7ShoulderHardness; }),
        with("toe end low", [](ToneMapperParameters& p) { p.gt7ToeEnd = kMinimumGt7ToeEnd; }),
        with("toe end high", [](ToneMapperParameters& p) { p.gt7ToeEnd = kMaximumGt7ToeEnd; }),
        with("widest fade", [](ToneMapperParameters& p) {
            p.gt7FadeStart = kMinimumGt7Fade;
            p.gt7FadeEnd = kMaximumGt7Fade;
        }),
        with("crossed fade", [](ToneMapperParameters& p) {
            p.gt7FadeStart = 1.5;
            p.gt7FadeEnd = 1.2;
        })};
    if (sdr)
        cases.push_back(with("toe end past the shoulder", [](ToneMapperParameters& p) {
            p.gt7ShoulderStart = kMinimumSdrGt7ShoulderStart;
            p.gt7ToeEnd = kMaximumGt7ToeEnd;
        }));
    return cases;
}

// The CPU reference with the shader's containment: absolute BT.2020 nits within
// [0, peak], or GT7's SDR fit of relative BT.709 at its paper white.
[[nodiscard]] LinearRgb Expected(
    const Gt7Transform& transform, const Float4& input, double peak) noexcept
{
    const auto nits = EvaluateGt7Nits(transform, {input.red, input.green, input.blue});
    if (peak != 0.0) return ContainBt2020Nits(nits, peak);
    const auto bt709 = ConvertBt2020ToBt709(nits);
    return ContainSdrOperatorOutput(ProductionToneMapperAlgorithm::gt7,
        {bt709.red / kGt7SdrPaperWhiteNits, bt709.green / kGt7SdrPaperWhiteNits,
            bt709.blue / kGt7SdrPaperWhiteNits});
}

struct SampleCheck
{
    std::string_view label;
    double peak;
    std::size_t index;
};

// The shader's float path agrees with the CPU reference within 2e-3 of each channel
// plus 2e-4 of white: ICtCp's PQ exponent of 78.8 multiplies float rounding, which the
// CPU's official log-difference form and the shader's ratio form of PQ round differently.
// SDR reached 1.4e-3 of a channel and 1.2e-4 of white. Returns the largest error as a share
// of that bound.
double CheckSample(const Float4& actual, const LinearRgb& expected, const SampleCheck& sample)
{
    const double white = sample.peak == 0.0 ? 1.0 : sample.peak;
    const std::array expectedChannels{expected.red, expected.green, expected.blue};
    const std::array<double, 3> actualChannels{actual.red, actual.green, actual.blue};
    double worst{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double error = std::abs(actualChannels[channel] - expectedChannels[channel]);
        const double bound = 2e-3 * std::abs(expectedChannels[channel]) + 2e-4 * white;
        const bool acceptable = std::isfinite(actualChannels[channel]) && error <= bound;
        if (!acceptable)
            std::cerr << "GT7 " << sample.label << " peak=" << sample.peak
                      << " sample=" << sample.index << " channel=" << channel
                      << " actual=" << actualChannels[channel]
                      << " expected=" << expectedChannels[channel] << '\n';
        FO4HDR_WARP_CHECK(acceptable);
        worst = std::max(worst, error / bound);
    }
    return worst;
}

// The inputs, their textures and the HDR and SDR operator compute shaders.
class Gt7Fixture
{
public:
    explicit Gt7Fixture(Device& device) :
        device_(device), inputs_(Inputs()), input_(CreateInput(*device.device.Get(), inputs_)),
        output_(CreateSizedTexture(*device.device.Get(),
            {kInputs, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_UNORDERED_ACCESS})),
        hdrShader_(CreateShader(*device.device.Get(), generated::test::kOperatorLutCs)),
        sdrShader_(CreateShader(*device.device.Get(), generated::test::kSdrOperatorLutCs))
    {}

    // One case in SDR (peak 0) or at an HDR peak; returns its largest error as a
    // share of the bound.
    double Check(const Gt7Case& test, double peak)
    {
        const bool sdr = peak == 0.0;
        const auto transform = sdr ? CreateSdrGt7Transform(test.parameters) :
            CreateGt7Transform(peak, test.parameters);
        const auto constants = sdr ? ComputeSdrGt7ShaderConstants(test.parameters) :
            ComputeGt7ShaderConstants(peak, test.parameters);
        const bool prepared = transform != nullptr && constants.has_value();
        FO4HDR_WARP_CHECK(prepared);
        if (!prepared) return 0.0;
        Gt7BatchConstants batch{
            kInputs, kInputs, 3U, 0.0F, 0.0F, sdr ? 1.0F : static_cast<float>(peak)};
        batch.gt7 = *constants;
        const auto actual = Run(batch, sdr ? sdrShader_.Get() : hdrShader_.Get());
        double worst{};
        for (std::size_t index = 0; index < kInputs; ++index)
            worst = std::max(worst, CheckSample(actual[index],
                Expected(*transform, inputs_[index], peak), {test.label, peak, index}));
        return worst;
    }

private:
    [[nodiscard]] static Texture CreateInput(
        ID3D11Device& d3d, const std::array<Float4, kInputs>& inputs)
    {
        D3D11_SUBRESOURCE_DATA data{inputs.data(), static_cast<UINT>(sizeof(inputs)), 0};
        return CreateSizedTexture(
            d3d, {kInputs, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    [[nodiscard]] std::array<Float4, kInputs> Run(
        const Gt7BatchConstants& batch, ID3D11ComputeShader* shader)
    {
        const auto buffer = CreateConstantBuffer(*device_.device.Get(), batch);
        std::array<ID3D11ShaderResourceView*, 1> resources{input_.srv.Get()};
        Dispatch(*device_.context.Get(),
            {shader, buffer.Get(), resources.data(), 1, output_.uav.Get()});
        device_.context->CopyResource(output_.staging.Get(), output_.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(device_.context->Map(output_.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
            "Map GT7 operator output");
        std::array<Float4, kInputs> values{};
        std::memcpy(values.data(), mapped.pData, sizeof(values));
        device_.context->Unmap(output_.staging.Get(), 0);
        return values;
    }

    Device& device_;
    std::array<Float4, kInputs> inputs_;
    Texture input_;
    Texture output_;
    ComPtr<ID3D11ComputeShader> hdrShader_;
    ComPtr<ID3D11ComputeShader> sdrShader_;
};

}  // namespace

void VerifyGt7Operator(Device& device)
{
    Gt7Fixture fixture(device);
    double worst{};
    std::size_t samples{};
    for (const double peak : {0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits})
        for (const auto& test : Cases(peak == 0.0))
        {
            worst = std::max(worst, fixture.Check(test, peak));
            samples += kInputs;
        }
    std::cout << "GT7 operator: " << samples << " samples, largest error " << worst
              << " of the bound\n";
}

}  // namespace fo4hdr::tests::gpu
