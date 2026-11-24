// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShippingPixelShaderTests.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ImageControlReference.hpp"
#include "reference/ShaderReference.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string_view>

namespace fo4hdr::tests::gpu {
namespace {

// Contrast Midpoint's pivot, then the Shadow, Highlight and overall Contrast slopes.
struct ContrastCase
{
    std::string_view label;
    float pivot;
    float shadowSlope;
    float highlightSlope;
    float contrastSlope;
};

// The slider ends: -50 is slope 0.71, 100 is 2, and the midpoint spans -3 to +3 EV.
constexpr std::array kContrastCases{
    ContrastCase{"range only", 0.18F, 0.70710678F, 2.0F, 1.0F},
    ContrastCase{"range reversed", 0.18F, 2.0F, 0.70710678F, 1.0F},
    ContrastCase{"midpoint and contrast", 0.36F, 1.5F, 0.85F, 1.5F},
    ContrastCase{"low midpoint and contrast", 0.0225F, 0.70710678F, 0.70710678F, 0.5F},
    ContrastCase{"high midpoint and contrast", 1.44F, 2.0F, 2.0F, 2.0F},
    ContrastCase{"midpoint with Contrast only", 0.72F, 1.0F, 1.0F, 1.5F},
    // Shadow Contrast 100 under Contrast -100 undoes itself, so the darks must keep falling.
    ContrastCase{"steep shadows under low contrast", 1.44F, 2.0F, 1.0F, 0.5F}};

constexpr std::array<Float4, kWidth> kContrastCorpus{{
    {0, 0, 0, 1}, {0.0001F, 0.0002F, 0.00005F, 1}, {0.01F, 0.012F, 0.008F, 1},
    {0.18F, 0.18F, 0.18F, 1}, {0.5F, 0.25F, 0.1F, 1}, {4, 1, 0.25F, 1},
    {64, 16, 4, 1}, {65504, 0, 0, 1}}};

[[nodiscard]] double SmoothStep(double edge0, double edge1, double value)
{
    const double t = std::clamp((value - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Independent double model: Shadow and Highlight Contrast, then Contrast on the result.
[[nodiscard]] double ContrastedLuminance(double luminance, const ContrastCase& test)
{
    const double pivot = test.pivot;
    double ranged = luminance;
    // Contrast's floor stays below whatever the range step can reach.
    double floorRatio = 1.0e-6;
    if (test.shadowSlope != 1.0F || test.highlightSlope != 1.0F)
    {
        const double stops = std::log2(std::max(luminance / pivot, 1.0e-6));
        const double shadow = 1.0 - SmoothStep(-3.0, -1.0, stops);
        const double highlight = SmoothStep(1.0, 3.0, stops);
        ranged = shadow * pivot * std::exp2(stops * test.shadowSlope) +
            highlight * pivot * std::exp2(stops * test.highlightSlope) +
            (1.0 - shadow - highlight) * luminance;
        floorRatio = 1.0e-12;
    }
    return pivot * std::exp2(std::log2(std::max(ranged / pivot, floorRatio)) * test.contrastSlope);
}

// One scale for every channel, then the per-channel FP16 containment.
[[nodiscard]] NativeGradeRgb ExpectedContrast(const NativeGradeRgb& source, const ContrastCase& test)
{
    const double luminance = ImageControlLuminance(source);
    if (!(luminance > 0.0)) return source;
    const double scale = ContrastedLuminance(luminance, test) / luminance;
    NativeGradeRgb result{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        result[channel] = std::min(source[channel] * scale, 65504.0);
    return result;
}

struct ContrastTarget
{
    Device& device;
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* shader;
    ID3D11SamplerState* sampler;
    Texture& output;
};

struct ContrastRow
{
    std::array<NativeGradeRgb, kWidth> source{};
    std::array<NativeGradeRgb, kWidth> actual{};
};

// The HDR grade pass at 0% grade and without an operator applies only the image controls.
[[nodiscard]] ContrastRow RenderContrastRow(const ContrastTarget& target,
    const std::array<Float4, kWidth>& pixels, const ContrastCase& test)
{
    auto& gpu = *target.device.device.Get();
    const auto fp16 = MakeFp16Pixels(pixels);
    D3D11_SUBRESOURCE_DATA data{fp16.data(), static_cast<UINT>(sizeof(fp16)), 0};
    auto scene = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data);
    ToneMapConstants settings{0, 1000, 203, 203, 1, 203, 0, 1};
    settings.vanillaGradeStrength = 0.0F;
    settings.contrastSlope = test.contrastSlope;
    settings.contrastPivot = test.pivot;
    settings.shadowContrastSlope = test.shadowSlope;
    settings.highlightContrastSlope = test.highlightSlope;
    const auto constants = CreateConstantBuffer(gpu, settings);
    const auto lutConstants = CreateConstantBuffer(gpu, LutConstants{});
    std::array<ID3D11ShaderResourceView*, 8> resources{scene.srv.Get()};
    std::array<ID3D11SamplerState*, 8> samplers{target.sampler};
    ID3D11RenderTargetView* output = target.output.rtv.Get();
    DrawFullscreen(*target.device.context.Get(), {target.vertexShader, target.shader,
        lutConstants.Get(), constants.Get(), resources.data(), 8, samplers.data(), 8, &output, 1});
    auto& context = *target.device.context.Get();
    context.CopyResource(target.output.staging.Get(), target.output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(target.output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map range contrast output");
    const auto* values = static_cast<const Float4*>(mapped.pData);
    ContrastRow row{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        row.source[i] = {Binary16ToFloat(fp16[i][0]), Binary16ToFloat(fp16[i][1]),
            Binary16ToFloat(fp16[i][2])};
        row.actual[i] = {values[i].red, values[i].green, values[i].blue};
    }
    context.Unmap(target.output.staging.Get(), 0);
    return row;
}

void CheckContrastRow(const ContrastRow& row, const ContrastCase& test)
{
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto expected = ExpectedContrast(row.source[i], test);
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const double actual = row.actual[i][channel];
            // FP32 log2/exp2 run twice; their error is relative to the value.
            const bool parity =
                std::abs(actual - expected[channel]) <= 1.0e-9 + 2.0e-5 * expected[channel];
            if (!parity)
                std::cerr << "Range contrast " << test.label << ": pixel=" << i << " channel="
                          << channel << " expected=" << expected[channel] << " actual=" << actual
                          << '\n';
            FO4HDR_WARP_CHECK(parity);
            FO4HDR_WARP_CHECK(std::isfinite(actual) && actual >= 0.0 && actual <= 65504.0);
        }
    }
}

// Gray a quarter stop apart, starting first quarter stops from the pivot.
[[nodiscard]] std::array<Float4, kWidth> GraySweepRow(const ContrastCase& test, int first)
{
    std::array<Float4, kWidth> pixels{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto quarterStops = static_cast<double>(first + static_cast<int>(i));
        const auto gray = static_cast<float>(test.pivot * std::exp2(quarterStops / 4.0));
        pixels[i] = {gray, gray, gray, 1.0F};
    }
    return pixels;
}

// Contrast's 1e-6 floor and the FP16 cap flatten the ends at the steepest settings,
// where FP32 rounding may dip by an ulp.
void CheckNeverFalls(const ContrastRow& row, const ContrastCase& test, double& highest)
{
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const double value = row.actual[i][1];
        const bool rising = value >= highest * (1.0 - 1.0e-6);
        if (!rising)
            std::cerr << "Range contrast " << test.label << " falls: input=" << row.source[i][1]
                      << " output=" << value << " highest=" << highest << '\n';
        FO4HDR_WARP_CHECK(rising);
        highest = std::max(highest, value);
    }
}

// Gray from 12 stops below to 12 stops above the pivot must match the model and
// never fall.
void CheckContrastSweep(const ContrastTarget& target, const ContrastCase& test)
{
    double highest = 0.0;
    for (int first = -48; first <= 48; first += static_cast<int>(kWidth))
    {
        const auto row = RenderContrastRow(target, GraySweepRow(test, first), test);
        CheckContrastRow(row, test);
        CheckNeverFalls(row, test, highest);
    }
}

}  // namespace

void VerifyRangeContrast(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler)
{
    auto& gpu = *device.device.Get();
    const auto shader = CreatePixelShader(gpu, fo4hdr::generated::kCreativeGradeLut);
    auto output = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const ContrastTarget target{device, vertexShader, shader.Get(), sceneSampler, output};
    for (const auto& test : kContrastCases)
    {
        CheckContrastRow(RenderContrastRow(target, kContrastCorpus, test), test);
        CheckContrastSweep(target, test);
    }
    // Contrast Midpoint alone leaves the controls neutral, so the bypass returns the scene.
    const auto alone =
        RenderContrastRow(target, kContrastCorpus, {"midpoint alone", 0.72F, 1.0F, 1.0F, 1.0F});
    for (std::size_t i = 0; i < kWidth; ++i)
        FO4HDR_WARP_CHECK(alone.actual[i] == alone.source[i]);
}

}  // namespace fo4hdr::tests::gpu
