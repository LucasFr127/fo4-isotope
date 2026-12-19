// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "OperatorConstants.hpp"
#include "ShaderTestSuite.hpp"

#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Flim.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kInputs{64};

// TestBatchConstants in tests/shader/shaders/OperatorLut.cs.hlsl.
struct SigmoidBatchConstants
{
    std::uint32_t width;
    std::uint32_t count;
    std::uint32_t mode;
    float shaperAngleGain;
    float shaperBias;
    float displayPeakNits;
    std::array<float, 2> shaperParameters;
    SigmoidShaderConstants sigmoid;
    FlimShaderConstants flim{};
    DcfShaderConstants dcf{};
    BasecurveShaderConstants basecurve{};
    Gt7ShaderConstants gt7{};
};
static_assert(sizeof(SigmoidBatchConstants) == 3024);

// The harness's b13 mirror keeps production's sigmoid lanes.
static_assert(sizeof(ToneMapConstants) == sizeof(OperatorConstants));
static_assert(offsetof(ToneMapConstants, sigmoidCurve0) == offsetof(OperatorConstants, sigmoidCurve0));
static_assert(offsetof(ToneMapConstants, sigmoidBaseToRendering) == offsetof(OperatorConstants, sigmoidBaseToRendering));
static_assert(offsetof(ToneMapConstants, sigmoidRenderingToBase) == offsetof(OperatorConstants, sigmoidRenderingToBase));

// Neutrals, saturated swatches at three levels and a fixed spread of 0.18 * 2^U(-8, 6),
// as the sigmoid oracle's inputs, and NaN, infinite and negative channels, which the
// operator input takes to zero or 65504.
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
    constexpr std::array<std::array<float, 3>, 10> swatches{{{0.45F, 0.30F, 0.22F}, {1.0F, 0.35F, 0.05F},
        {0.08F, 0.15F, 0.04F}, {0.20F, 0.35F, 0.70F}, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F},
        {1.0F, 1.0F, 0.0F}, {0.0F, 1.0F, 1.0F}, {1.0F, 0.0F, 1.0F}}};
    for (const float scale : {0.18F, 1.0F, 4.0F})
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

struct SigmoidCase
{
    std::string_view label;
    ToneMapperParameters parameters;
};

// The defaults, RGB Ratio, two curve corners, the primaries' corner and every look.
// The steepest highlights' film response passes 2^126 near a channel of 1400.
[[nodiscard]] std::array<SigmoidCase, 9> Cases() noexcept
{
    std::array<SigmoidCase, 9> cases{{{"defaults", {}}, {"rgb ratio", {}}, {"curve corner", {}},
        {"steepest highlights", {}}, {"primaries corner", {}}, {"ACES 100-nit Like", {}}, {"Neutral Gray", {}},
        {"Reinhard", {}}, {"Smooth", {}}}};
    cases[1].parameters.sigmoid.channelMode = SigmoidChannelMode::rgbRatio;
    cases[2].parameters.sigmoid = {.contrast = kMaximumSigmoidContrast, .skew = -kMaximumSigmoidSkew,
        .targetBlack = kMaximumSigmoidTargetBlack};
    cases[3].parameters.sigmoid = {.contrast = kMaximumSigmoidContrast, .skew = kMaximumSigmoidSkew};
    cases[4].parameters.sigmoid = {.preserveHuePercent = 0.0,
        .attenuationPercent = {kMaximumSigmoidAttenuationPercent, 0.0, kMaximumSigmoidAttenuationPercent},
        .rotationDegrees = {kMaximumSigmoidRotationDegrees, -kMaximumSigmoidRotationDegrees,
            kMaximumSigmoidRotationDegrees},
        .recoverPurityPercent = kMaximumSigmoidRecoverPurityPercent};
    constexpr std::array looks{SigmoidLook::aces100NitLike, SigmoidLook::neutralGray, SigmoidLook::reinhard,
        SigmoidLook::smooth};
    for (std::size_t index = 0; index < looks.size(); ++index) cases[5 + index].parameters.sigmoidLook = looks[index];
    return cases;
}

// The CPU reference with the shader's containment: absolute BT.2020 nits within
// [0, peak], or relative BT.709 within [0, 1] at the SDR white.
[[nodiscard]] LinearRgb Expected(const SigmoidTransform& transform, const Float4& input, double peak) noexcept
{
    const auto nits = EvaluateSigmoidNits(transform, {input.red, input.green, input.blue});
    if (peak != 0.0)
        return {std::clamp(nits.red, 0.0, peak), std::clamp(nits.green, 0.0, peak), std::clamp(nits.blue, 0.0, peak)};
    const auto bt709 = ConvertBt2020ToBt709(nits);
    const auto relative = [](double value) { return std::clamp(value / kSigmoidSdrPeakNits, 0.0, 1.0); };
    return {relative(bt709.red), relative(bt709.green), relative(bt709.blue)};
}

struct SampleCheck
{
    std::string_view label;
    double peak;
    std::size_t index;
};

// The shader's float path agrees with the double CPU reference within 2e-5 of each
// channel plus 1e-6 of white. Returns the largest error as a share of that bound.
double CheckSample(const Float4& actual, const LinearRgb& expected, const SampleCheck& sample)
{
    const double white = sample.peak == 0.0 ? 1.0 : sample.peak;
    const std::array expectedChannels{expected.red, expected.green, expected.blue};
    const std::array<double, 3> actualChannels{actual.red, actual.green, actual.blue};
    double worst{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double error = std::abs(actualChannels[channel] - expectedChannels[channel]);
        const double bound = 2e-5 * std::abs(expectedChannels[channel]) + 1e-6 * white;
        const bool acceptable = std::isfinite(actualChannels[channel]) && error <= bound;
        if (!acceptable)
            std::cerr << "sigmoid " << sample.label << " peak=" << sample.peak << " sample=" << sample.index
                      << " channel=" << channel << " actual=" << actualChannels[channel]
                      << " expected=" << expectedChannels[channel] << '\n';
        FO4HDR_WARP_CHECK(acceptable);
        worst = std::max(worst, error / bound);
    }
    return worst;
}

// The inputs, their textures and the HDR and SDR operator compute shaders.
class SigmoidFixture
{
public:
    explicit SigmoidFixture(Device& device) :
        device_(device), inputs_(Inputs()), input_(CreateInput(*device.device.Get(), inputs_)),
        output_(CreateSizedTexture(
            *device.device.Get(), {kInputs, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_UNORDERED_ACCESS})),
        hdrShader_(CreateShader(*device.device.Get(), generated::test::kOperatorLutCs)),
        sdrShader_(CreateShader(*device.device.Get(), generated::test::kSdrOperatorLutCs))
    {}

    // One case in SDR (peak 0) or at an HDR peak; returns its largest error as a
    // share of the bound.
    double Check(const SigmoidCase& test, double peak)
    {
        const bool sdr = peak == 0.0;
        const auto transform = sdr ? CreateSdrSigmoidTransform(test.parameters) :
            CreateSigmoidTransform(peak, test.parameters);
        const auto constants = sdr ? ComputeSdrSigmoidShaderConstants(test.parameters) :
            ComputeSigmoidShaderConstants(peak, test.parameters);
        const bool prepared = transform != nullptr && constants.has_value();
        FO4HDR_WARP_CHECK(prepared);
        if (!prepared) return 0.0;
        const auto actual = Run({kInputs, kInputs, 6U, 0.0F, 0.0F, sdr ? 1.0F : static_cast<float>(peak), {},
            *constants}, sdr ? sdrShader_.Get() : hdrShader_.Get());
        double worst{};
        for (std::size_t index = 0; index < kInputs; ++index)
            worst = std::max(worst, CheckSample(actual[index], Expected(*transform, inputs_[index], peak),
                {test.label, peak, index}));
        return worst;
    }

private:
    [[nodiscard]] static Texture CreateInput(ID3D11Device& d3d, const std::array<Float4, kInputs>& inputs)
    {
        D3D11_SUBRESOURCE_DATA data{inputs.data(), static_cast<UINT>(sizeof(inputs)), 0};
        return CreateSizedTexture(d3d, {kInputs, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    [[nodiscard]] std::array<Float4, kInputs> Run(const SigmoidBatchConstants& batch, ID3D11ComputeShader* shader)
    {
        const auto buffer = CreateConstantBuffer(*device_.device.Get(), batch);
        std::array<ID3D11ShaderResourceView*, 1> resources{input_.srv.Get()};
        Dispatch(*device_.context.Get(), {shader, buffer.Get(), resources.data(), 1, output_.uav.Get()});
        device_.context->CopyResource(output_.staging.Get(), output_.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(device_.context->Map(output_.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
            "Map sigmoid operator output");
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

void VerifySigmoidOperator(Device& device)
{
    SigmoidFixture fixture(device);
    double worst{};
    std::size_t samples{};
    for (const auto& test : Cases())
        for (const double peak : {0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits})
        {
            worst = std::max(worst, fixture.Check(test, peak));
            samples += kInputs;
        }
    std::cout << "Sigmoid operator: " << samples << " samples, largest error " << worst << " of the bound\n";
}

}  // namespace fo4hdr::tests::gpu
