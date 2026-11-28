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

// The slider ends: -100 is slope 0.5, 100 is 2, and the midpoint spans -3 to +3 EV.
constexpr std::array kContrastCases{
    ContrastCase{"range only", 0.18F, 0.5F, 2.0F, 1.0F},
    ContrastCase{"range reversed", 0.18F, 2.0F, 0.5F, 1.0F},
    ContrastCase{"midpoint and contrast", 0.36F, 1.5F, 0.85F, 1.5F},
    ContrastCase{"low midpoint and contrast", 0.0225F, 0.5F, 0.5F, 0.5F},
    // Both lowest slopes under the highest midpoint lift the darks the most.
    ContrastCase{"lowest slopes under a high midpoint", 1.44F, 0.5F, 0.5F, 0.5F},
    ContrastCase{"high midpoint and contrast", 1.44F, 2.0F, 2.0F, 2.0F},
    ContrastCase{"midpoint with Contrast only", 0.72F, 1.0F, 1.0F, 1.5F},
    // Shadow Contrast 100 under Contrast -100 undoes itself, so the darks must keep falling.
    ContrastCase{"steep shadows under low contrast", 1.44F, 2.0F, 1.0F, 0.5F}};

// Shadows and Highlights at their slider ends, where masks in linear luminance folded.
struct ToneCase
{
    std::string_view label;
    float shadowsEv;
    float highlightsEv;
};

constexpr std::array kToneCases{
    ToneCase{"shadows lifted", 2.0F, 0.0F}, ToneCase{"shadows deepened", -2.0F, 0.0F},
    ToneCase{"highlights lowered", 0.0F, -2.0F}, ToneCase{"highlights raised", 0.0F, 2.0F},
    ToneCase{"shadows lifted, highlights lowered", 2.0F, -2.0F}};

// The second pixel holds FP16's two smallest subnormals, below every former floor.
constexpr std::array<Float4, kWidth> kContrastCorpus{{
    {0, 0, 0, 1}, {5.9604645e-8F, 1.1920929e-7F, 0, 1}, {0.01F, 0.012F, 0.008F, 1},
    {0.18F, 0.18F, 0.18F, 1}, {0.5F, 0.25F, 0.1F, 1}, {4, 1, 0.25F, 1},
    {64, 16, 4, 1}, {65504, 0, 0, 1}}};

[[nodiscard]] double SmoothStep(double edge0, double edge1, double value)
{
    const double t = std::clamp((value - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// The range contrasts' slope of output stops per input stop: 1 within a stop of the
// pivot, each range slope beyond 3 stops, smoothstep weights between.
[[nodiscard]] double RangeSlope(double stop, const ContrastCase& test)
{
    return 1.0 + (test.highlightSlope - 1.0) * SmoothStep(1.0, 3.0, stop) +
        (test.shadowSlope - 1.0) * SmoothStep(1.0, 3.0, -stop);
}

// Independent double model of the range contrasts: their slope integrated from the
// pivot by Simpson's rule on each piece between the weights' knots, where the slope
// is cubic and the rule exact. It has no floor, since the shader's sits below every
// FP16 input.
[[nodiscard]] double RangeStops(double stops, const ContrastCase& test)
{
    std::array<double, 6> bounds{0.0, stops};
    std::size_t count = 2;
    for (const double knot : {-3.0, -1.0, 1.0, 3.0})
        if ((knot > 0.0) == (stops > 0.0) && std::abs(knot) < std::abs(stops)) bounds[count++] = knot;
    std::sort(bounds.begin(), bounds.begin() + static_cast<std::ptrdiff_t>(count));
    double area = 0.0;
    for (std::size_t piece = 1; piece < count; ++piece)
    {
        const double from = bounds[piece - 1];
        const double to = bounds[piece];
        area += (to - from) / 6.0 * (RangeSlope(from, test) +
            4.0 * RangeSlope(0.5 * (from + to), test) + RangeSlope(to, test));
    }
    return stops > 0.0 ? area : -area;
}

// The range contrasts, then Contrast on their stops.
[[nodiscard]] double ContrastedLuminance(double luminance, const ContrastCase& test)
{
    const double stops = RangeStops(std::log2(luminance / test.pivot), test);
    return test.pivot * std::exp2(stops * test.contrastSlope);
}

// One scale for every channel, then one more scalar where the largest channel passes FP16.
[[nodiscard]] NativeGradeRgb ExpectedContrast(const NativeGradeRgb& source, const ContrastCase& test)
{
    const double luminance = ImageControlLuminance(source);
    if (!(luminance > 0.0)) return source;
    const double scale = ContrastedLuminance(luminance, test) / luminance;
    NativeGradeRgb result{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        result[channel] = source[channel] * scale;
    const double largest = std::max({result[0], result[1], result[2]});
    if (largest > 65504.0)
        for (auto& channel : result) channel *= 65504.0 / largest;
    return result;
}

// Shadows and then Highlights on a gray, with smoothsteps in stops of luminance.
[[nodiscard]] double TonedGray(double gray, const ToneCase& test)
{
    const double shadow = 1.0 - SmoothStep(std::log2(0.18 / 16.0), std::log2(0.18), std::log2(gray));
    const double shadowed = gray * std::exp2(test.shadowsEv * shadow);
    const double highlight = SmoothStep(0.0, 4.0, std::log2(shadowed));
    return shadowed * std::exp2(test.highlightsEv * highlight);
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
[[nodiscard]] ToneMapConstants ImageOnlySettings() noexcept
{
    ToneMapConstants settings{0, 1000, 203, 203, 1, 203, 0, 1};
    settings.vanillaGradeStrength = 0.0F;
    return settings;
}

[[nodiscard]] ToneMapConstants ContrastSettings(const ContrastCase& test) noexcept
{
    auto settings = ImageOnlySettings();
    settings.contrastSlope = test.contrastSlope;
    settings.contrastPivot = test.pivot;
    settings.shadowContrastSlope = test.shadowSlope;
    settings.highlightContrastSlope = test.highlightSlope;
    return settings;
}

[[nodiscard]] ContrastRow RenderContrastRow(const ContrastTarget& target,
    const std::array<Float4, kWidth>& pixels, const ToneMapConstants& settings)
{
    auto& gpu = *target.device.device.Get();
    const auto fp16 = MakeFp16Pixels(pixels);
    D3D11_SUBRESOURCE_DATA data{fp16.data(), static_cast<UINT>(sizeof(fp16)), 0};
    auto scene = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data);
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

// Within FP32 log2/exp2 error of the expectation, relative to the value, and contained.
void CheckNear(std::string_view label, std::size_t pixel, const NativeGradeRgb& actual,
    const NativeGradeRgb& expected)
{
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const bool parity =
            std::abs(actual[channel] - expected[channel]) <= 1.0e-9 + 2.0e-5 * expected[channel];
        if (!parity)
            std::cerr << "Range contrast " << label << ": pixel=" << pixel << " channel="
                      << channel << " expected=" << expected[channel] << " actual="
                      << actual[channel] << '\n';
        FO4HDR_WARP_CHECK(parity);
        FO4HDR_WARP_CHECK(std::isfinite(actual[channel]) && actual[channel] >= 0.0 &&
            actual[channel] <= 65504.0);
    }
}

void CheckContrastRow(const ContrastRow& row, const ContrastCase& test)
{
    for (std::size_t i = 0; i < kWidth; ++i)
        CheckNear(test.label, i, row.actual[i], ExpectedContrast(row.source[i], test));
}

// Gray a quarter stop apart, starting first quarter stops from the reference.
[[nodiscard]] std::array<Float4, kWidth> GraySweepRow(double reference, int first)
{
    std::array<Float4, kWidth> pixels{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto quarterStops = static_cast<double>(first + static_cast<int>(i));
        const auto gray = static_cast<float>(reference * std::exp2(quarterStops / 4.0));
        pixels[i] = {gray, gray, gray, 1.0F};
    }
    return pixels;
}

// The FP16 cap flattens the top at the steepest settings, where FP32 rounding may
// dip by an ulp.
void CheckNeverFalls(const ContrastRow& row, std::string_view label, double& highest)
{
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const double value = row.actual[i][1];
        const bool rising = value >= highest * (1.0 - 1.0e-6);
        if (!rising)
            std::cerr << "Range contrast " << label << " falls: input=" << row.source[i][1]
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
        const auto row =
            RenderContrastRow(target, GraySweepRow(test.pivot, first), ContrastSettings(test));
        CheckContrastRow(row, test);
        CheckNeverFalls(row, test.label, highest);
    }
}

// Gray from 2^-10 to 2^9.75, across both masks, must match the model and never fall.
void CheckToneSweep(const ContrastTarget& target, const ToneCase& test)
{
    auto settings = ImageOnlySettings();
    settings.shadowsEv = test.shadowsEv;
    settings.highlightsEv = test.highlightsEv;
    double highest = 0.0;
    for (int first = -40; first <= 32; first += static_cast<int>(kWidth))
    {
        const auto row = RenderContrastRow(target, GraySweepRow(1.0, first), settings);
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const double expected = TonedGray(row.source[i][1], test);
            CheckNear(test.label, i, row.actual[i], {expected, expected, expected});
        }
        CheckNeverFalls(row, test.label, highest);
    }
}

// Contrast and Highlight Contrast at 100 take bright orange past FP16; one scalar keeps
// its channel ratios, where clamping each channel would turn it toward white.
void CheckHueAtFp16Limit(const ContrastTarget& target)
{
    std::array<Float4, kWidth> pixels{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const float red = (4.0F + 2.0F * static_cast<float>(i)) / 0.57020003F;
        pixels[i] = {red, 0.5F * red, 0.0F, 1.0F};
    }
    auto settings = ImageOnlySettings();
    settings.contrastSlope = 2.0F;
    settings.highlightContrastSlope = 2.0F;
    const auto row = RenderContrastRow(target, pixels, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto& [red, green, blue] = row.actual[i];
        const double sourceRatio = row.source[i][1] / row.source[i][0];
        FO4HDR_WARP_CHECK(std::abs(green / red - sourceRatio) <= 1.0e-5 * sourceRatio);
        FO4HDR_WARP_CHECK(blue == 0.0 && red <= 65504.0);
    }
    // From luminance 8 up the largest channel lands on the FP16 limit.
    FO4HDR_WARP_CHECK(row.actual[kWidth - 1][0] >= 65504.0 * (1.0 - 1.0e-6));
    FO4HDR_WARP_CHECK(row.actual[0][0] < 65504.0 * (1.0 - 1.0e-6));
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
        CheckContrastRow(RenderContrastRow(target, kContrastCorpus, ContrastSettings(test)), test);
        CheckContrastSweep(target, test);
    }
    for (const auto& test : kToneCases)
        CheckToneSweep(target, test);
    CheckHueAtFp16Limit(target);
    // Contrast Midpoint alone leaves the controls neutral, so the bypass returns the scene.
    const auto alone = RenderContrastRow(target, kContrastCorpus,
        ContrastSettings({"midpoint alone", 0.72F, 1.0F, 1.0F, 1.0F}));
    for (std::size_t i = 0; i < kWidth; ++i)
        FO4HDR_WARP_CHECK(alone.actual[i] == alone.source[i]);
}

}  // namespace fo4hdr::tests::gpu
