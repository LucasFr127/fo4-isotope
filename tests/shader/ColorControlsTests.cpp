// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShippingPixelShaderTests.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include "LiveSettings.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ImageControlChain.hpp"
#include "reference/ImageControlReference.hpp"
#include "reference/ShaderReference.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <string_view>
#include <utility>

namespace fo4hdr::tests::gpu {
namespace {

// FP16-exact inputs, so the shader reads the values the reference vectors used.
constexpr std::array<Float4, kWidth> kCdlInputs{{
    {0, 0, 0, 1}, {0.0625F, 0.125F, 0.25F, 1}, {0.25F, 0.25F, 0.25F, 1},
    {0.5F, 0.375F, 0.125F, 1}, {1, 1, 1, 1}, {2, 0.5F, 0.0625F, 1}, {4, 3, 6, 1},
    {0.1875F, 0.75F, 0.03125F, 1}}};

struct CdlCase
{
    std::string_view label;
    Float4 slope, offset, power;
    std::array<NativeGradeRgb, kWidth> expected;
};

// OpenColorIO 2.5.2 CDLTransform, CDL_NO_CLAMP, saturation 1, applied to kCdlInputs.
// The shader then contains negative channels at 0, and above reference white its Power
// continues on its tangent instead; CdlChannel applies both.
const std::array kCdlCases{
    CdlCase{"slope and power", {1.25F, 0.875F, 1.5F, 0}, {0, 0, 0, 0}, {0.8F, 1.25F, 1, 0},
        {{{0, 0, 0}, {0.130086437, 0.0628995597, 0.375}, {0.394348323, 0.149601206, 0.375},
            {0.686600327, 0.248341411, 0.1875}, {1.19544065, 0.846272171, 1.5},
            {2.08138299, 0.355813622, 0.09375}, {3.62389851, 3.34127045, 9},
            {0.313277364, 0.590658784, 0.046875}}}},
    CdlCase{"offset", {1, 1, 1, 0}, {0.015625F, -0.0078125F, 0.03125F, 0}, {1, 1, 1, 0},
        {{{0.015625, -0.0078125, 0.03125}, {0.078125, 0.1171875, 0.28125},
            {0.265625, 0.2421875, 0.28125}, {0.515625, 0.3671875, 0.15625},
            {1.015625, 0.9921875, 1.03125}, {2.015625, 0.4921875, 0.09375},
            {4.015625, 2.9921875, 6.03125}, {0.203125, 0.7421875, 0.0625}}}},
    CdlCase{"all three", {0.5F, 2, 1.125F, 0}, {-0.03125F, 0.0078125F, 0.046875F, 0},
        {2, 0.5F, 0.75F, 0},
        {{{-0.03125, 0.0883883461, 0.100740932}, {0, 0.507752419, 0.433540314},
            {0.0087890625, 0.712609649, 0.433540314}, {0.0478515625, 0.870524287, 0.284938395},
            {0.219726562, 1.41697299, 1.12631786}, {0.938476562, 1.00389862, 0.200290799},
            {3.87597656, 2.4510839, 4.20951414}, {0.00390625, 1.22793019, 0.153279662}}}}};

constexpr std::array<float, kWidth> kPivotGrays{
    0.0078125F, 0.03125F, 0.125F, 0.25F, 0.5F, 1, 4, 16};

struct PivotCase
{
    float contrast;
    float pivotEv;
    std::array<double, kWidth> expected;
};

// OpenColorIO 2.5.2 GradingPrimaryTransform, GRADING_LIN, master contrast and pivot,
// applied to kPivotGrays.
constexpr std::array kPivotCases{
    PivotCase{1.5F, 1.0F, {0.00115088094, 0.00920704752, 0.0736563802, 0.208332241,
        0.589251161, 1.66665781, 13.3332624, 106.6661}},
    PivotCase{0.75F, -2.0F, {0.0121030072, 0.0342324711, 0.0968240574, 0.162838757,
        0.273859769, 0.460577756, 1.30271006, 3.68462133}},
    PivotCase{2.0F, 3.0F, {4.23852616e-05, 0.000678164186, 0.0108506233, 0.043402493,
        0.173609972, 0.694439888, 11.1110382, 177.776611}}};

// FP16-exact colors, one with an empty channel.
constexpr std::array<Float4, kWidth> kChannelContrastInputs{{
    {1, 0.5F, 0, 1}, {0.5F, 0.25F, 0.125F, 1}, {0.0625F, 0.125F, 0.25F, 1}, {2, 1, 0.25F, 1},
    {0.03125F, 0.0234375F, 0.015625F, 1}, {4, 3, 6, 1}, {0.25F, 0.75F, 0.0625F, 1},
    {0.1875F, 0.0078125F, 0.375F, 1}}};

struct ChannelContrastCase
{
    float contrast;
    float pivotEv;
    std::array<NativeGradeRgb, kWidth> expected;
};

// OpenColorIO 2.5.2 GradingPrimaryTransform, GRADING_LIN, master contrast and pivot,
// applied to kChannelContrastInputs: its linear contrast takes each channel.
const std::array kChannelContrastCases{
    ChannelContrastCase{1.5F, 0.5F,
        {{{1.98199904, 0.700742126, 0}, {0.700742126, 0.24774988, 0.0875927657},
            {0.030968735, 0.0875927657, 0.24774988}, {5.60593605, 1.98199904, 0.24774988},
            {0.0109490938, 0.0071116183, 0.00387109118}, {15.8559895, 10.2987318, 29.1291981},
            {0.24774988, 1.28734148, 0.030968735}, {0.160917684, 0.00136863673, 0.455143601}}}},
    ChannelContrastCase{0.75F, -1.0F,
        {{{0.547719538, 0.325677514, 0}, {0.325677514, 0.193648115, 0.115144417},
            {0.0684649423, 0.115144417, 0.193648115}, {0.921155512, 0.547719538, 0.193648115},
            {0.0407096893, 0.0328088477, 0.0242060144}, {1.54918492, 1.24853134, 2.09976625},
            {0.193648115, 0.441423357, 0.0684649423}, {0.156066433, 0.0143930521, 0.262470782}}}}};

[[nodiscard]] ColorRow RenderColorRow(const ColorTarget& target,
    const std::array<Float4, kWidth>& pixels, ID3D11Buffer* constants)
{
    auto& gpu = *target.device.device.Get();
    const auto fp16 = MakeFp16Pixels(pixels);
    D3D11_SUBRESOURCE_DATA data{fp16.data(), static_cast<UINT>(sizeof(fp16)), 0};
    auto scene = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data);
    const auto lutConstants = CreateConstantBuffer(gpu, LutConstants{});
    std::array<ID3D11ShaderResourceView*, 8> resources{scene.srv.Get()};
    std::array<ID3D11SamplerState*, 8> samplers{target.sampler};
    ID3D11RenderTargetView* output = target.output.rtv.Get();
    DrawFullscreen(*target.device.context.Get(), {target.vertexShader, target.shader,
        lutConstants.Get(), constants, resources.data(), 8, samplers.data(), 8, &output, 1});
    auto& context = *target.device.context.Get();
    context.CopyResource(target.output.staging.Get(), target.output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(target.output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map color controls output");
    const auto* values = static_cast<const Float4*>(mapped.pData);
    ColorRow row{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        row.source[i] = {Binary16ToFloat(fp16[i][0]), Binary16ToFloat(fp16[i][1]),
            Binary16ToFloat(fp16[i][2])};
        row.actual[i] = {values[i].red, values[i].green, values[i].blue};
    }
    context.Unmap(target.output.staging.Get(), 0);
    return row;
}

}  // namespace

ToneMapConstants ImageOnlySettings() noexcept
{
    ToneMapConstants settings{0, 1000, 203, 203, 1, 203, 0, 1};
    settings.vanillaGradeStrength = 0.0F;
    return settings;
}

ColorRow RenderColorRow(const ColorTarget& target,
    const std::array<Float4, kWidth>& pixels, const ToneMapConstants& settings)
{
    return RenderColorRow(target, pixels, CreateConstantBuffer(*target.device.device.Get(), settings).Get());
}

void CheckPixelNear(PixelLabel label, const NativeGradeRgb& actual,
    const NativeGradeRgb& expected, double relative)
{
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const bool within = std::abs(actual[channel] - expected[channel]) <=
            1.0e-7 + relative * std::abs(expected[channel]);
        if (!within)
            std::cerr << "Color controls " << label.check << ": pixel=" << label.pixel
                      << " channel=" << channel << " expected=" << expected[channel]
                      << " actual=" << actual[channel] << '\n';
        FO4HDR_WARP_CHECK(within);
        FO4HDR_WARP_CHECK(std::isfinite(actual[channel]) && actual[channel] >= 0.0 &&
            actual[channel] <= 65504.0);
    }
}

namespace {

// One channel of the expectation from its value after Slope and Offset: OpenColorIO's
// result up to reference white, contained at 0; above it, Power's tangent at 1, as
// Natron's Grade continues its gamma.
[[nodiscard]] double CdlChannel(double ocio, double value, double power)
{
    if (power == 1.0 || !(value > 1.0)) return std::max(ocio, 0.0);
    return 1.0 + power * (value - 1.0);
}

void CheckColorBalance(const ColorTarget& target)
{
    for (const auto& test : kCdlCases)
    {
        auto settings = ImageOnlySettings();
        settings.colorBalanceSlope = test.slope;
        settings.colorBalanceOffset = test.offset;
        settings.colorBalancePower = test.power;
        const auto row = RenderColorRow(target, kCdlInputs, settings);
        const std::array slope{test.slope.red, test.slope.green, test.slope.blue};
        const std::array offset{test.offset.red, test.offset.green, test.offset.blue};
        const std::array power{test.power.red, test.power.green, test.power.blue};
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const std::array input{kCdlInputs[i].red, kCdlInputs[i].green, kCdlInputs[i].blue};
            NativeGradeRgb expected{};
            for (std::size_t channel = 0; channel < 3; ++channel)
                expected[channel] = CdlChannel(test.expected[i][channel],
                    input[channel] * slope[channel] + offset[channel], power[channel]);
            CheckPixelNear({test.label, i}, row.actual[i], expected, 2.0e-5);
        }
    }
}

// Contrast around the Contrast Midpoint matches OpenColorIO's linear contrast on gray,
// on luminance and, with Preserve Color off, on each channel.
void CheckContrastPivot(const ColorTarget& target)
{
    std::array<Float4, kWidth> grays{};
    for (std::size_t i = 0; i < kWidth; ++i)
        grays[i] = {kPivotGrays[i], kPivotGrays[i], kPivotGrays[i], 1.0F};
    for (const auto& test : kPivotCases)
        for (const float perChannel : {0.0F, 1.0F})
        {
            auto settings = ImageOnlySettings();
            settings.contrastSlope = test.contrast;
            settings.contrastPivot = 0.18F * std::exp2(test.pivotEv);
            settings.colorBalanceOffset.alpha = perChannel;
            const auto row = RenderColorRow(target, grays, settings);
            for (std::size_t i = 0; i < kWidth; ++i)
            {
                const double expected = test.expected[i];
                CheckPixelNear({"pivot", i}, row.actual[i], {expected, expected, expected}, 3.0e-5);
            }
        }
}

// With Preserve Color off, Contrast on colors matches OpenColorIO's linear contrast on
// each channel, and an empty channel stays empty.
void CheckChannelContrast(const ColorTarget& target)
{
    for (const auto& test : kChannelContrastCases)
    {
        auto settings = ImageOnlySettings();
        settings.contrastSlope = test.contrast;
        settings.contrastPivot = 0.18F * std::exp2(test.pivotEv);
        settings.colorBalanceOffset.alpha = 1.0F;
        const auto row = RenderColorRow(target, kChannelContrastInputs, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
            CheckPixelNear({"channel contrast", i}, row.actual[i], test.expected[i], 3.0e-5);
    }
}

constexpr std::array<Float4, kWidth> kSaturationInputs{{
    {0.5F, 0.25F, 0.125F, 1}, {0.125F, 0.3125F, 0.1875F, 1}, {0.1875F, 0.1875F, 0.5F, 1},
    {1, 0.75F, 0.625F, 1}, {0.0625F, 0.046875F, 0.03125F, 1}, {4, 3, 2, 1},
    {0.25F, 0.25F, 0.25F, 1}, {0.375F, 0.125F, 0.3125F, 1}}};

// Perceptual saturation keeps Oklab lightness and hue and scales Oklab chroma.
void CheckPerceptualSaturation(const ColorTarget& target)
{
    auto settings = ImageOnlySettings();
    settings.saturationMethod = 1U;
    settings.saturation = 0.5F;
    const auto row = RenderColorRow(target, kSaturationInputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto before = OklabFromBt709(row.source[i]);
        const auto after = OklabFromBt709(row.actual[i]);
        FO4HDR_WARP_CHECK(std::abs(after[0] - before[0]) <= 2.0e-5 * before[0] + 1.0e-7);
        const double chroma = std::hypot(before[1], before[2]);
        FO4HDR_WARP_CHECK(std::abs(std::hypot(after[1], after[2]) - 0.5 * chroma) <=
            2.0e-5 + 1.0e-4 * chroma);
        if (chroma > 1.0e-3)
            FO4HDR_WARP_CHECK(std::abs(std::remainder(std::atan2(after[2], after[1]) -
                std::atan2(before[2], before[1]), 2.0 * std::numbers::pi)) <= 1.0e-3);
    }
}

// Color Boost leaves colors with an empty channel alone and lifts dull colors by
// 1 + boost (1 - (max - min) / max).
void CheckColorBoost(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.5F, 0.25F, 0, 1}, {0, 0.25F, 0.5F, 1}, {1, 0, 0, 1}, {0.25F, 0, 0.75F, 1},
        {0.5F, 0.4375F, 0.375F, 1}, {0.25F, 0.21875F, 0.234375F, 1}, {2, 1.75F, 1.5F, 1},
        {0.25F, 0.25F, 0.25F, 1}}};
    auto settings = ImageOnlySettings();
    settings.colorBoost = 1.0F;
    const auto row = RenderColorRow(target, inputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto& source = row.source[i];
        const double largest = *std::ranges::max_element(source);
        const double smallest = *std::ranges::min_element(source);
        const double scale = 1.0 + (1.0 - (largest - smallest) / largest);
        const double luminance = ImageControlLuminance(source);
        NativeGradeRgb expected{};
        for (std::size_t channel = 0; channel < 3; ++channel)
            expected[channel] = luminance + (source[channel] - luminance) * scale;
        CheckPixelNear({"color boost", i}, row.actual[i], expected, 2.0e-5);
    }
}

// Density keeps neutrals, primaries and secondaries and deepens the rest as
// M (RGB / M)^2; Density Range 100 keeps it to the brights and -100 to the darks,
// and values between blend toward everywhere.
void CheckDensity(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.25F, 0.25F, 0.25F, 1}, {0.5F, 0, 0, 1}, {0, 0.375F, 0.375F, 1}, {0.5F, 0.5F, 0, 1},
        {0.5F, 0.25F, 0.125F, 1}, {4, 2, 1, 1}, {0.0125F, 0.01F, 0.0075F, 1},
        {0.25F, 0.4375F, 0.125F, 1}}};
    for (const float range : {0.0F, 1.0F, -1.0F, 0.5F, -0.5F})
    {
        auto settings = ImageOnlySettings();
        settings.densityExponent = 2.0F;
        settings.densityRange = range;
        const auto row = RenderColorRow(target, inputs, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const auto& source = row.source[i];
            const double largest = *std::ranges::max_element(source);
            const double stops = std::log2(ImageControlLuminance(source) / 0.18);
            const double t = std::clamp((stops + 2.0) / 4.0, 0.0, 1.0);
            const double brights = t * t * (3.0 - 2.0 * t);
            const double selected = range > 0.0F ? brights : 1.0 - brights;
            const double exponent = 1.0 + (1.0 + (selected - 1.0) * std::abs(range));
            NativeGradeRgb expected{};
            for (std::size_t channel = 0; channel < 3; ++channel)
                expected[channel] = largest * std::pow(source[channel] / largest, exponent);
            CheckPixelNear({"density", i}, row.actual[i], expected, 2.0e-5);
        }
    }
}

// The Saturation method, Film Saturation, Density Range, the Split Tone pivot, fades and
// Colorize, both Preserve Luminance switches and Preserve Color alone leave every control
// neutral, so the default bypass returns the scene exactly.
void CheckShapingAloneIsExact(const ColorTarget& target)
{
    auto settings = ImageOnlySettings();
    settings.saturationMethod = 1U;
    settings.colorAdaptationRow0.alpha = 1.0F;
    settings.densityRange = -0.5F;
    settings.splitTonePivot = 0.5F;
    settings.splitToneHighlightGain.alpha = 1.0F;
    settings.splitToneMidtoneGain.alpha = 1.0F;
    settings.splitToneFades = {0.0F, 2.0F, 1.5F, 0.125F};
    settings.colorBalanceOffset.alpha = 1.0F;
    settings.colorBalancePower.alpha = 1.0F;
    const auto row = RenderColorRow(target, kCdlInputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
        FO4HDR_WARP_CHECK(row.actual[i] == row.source[i]);
}

// The Oklab chroma Perceptual must reach: the request, or above 100% the largest
// chroma scale toward the input's that keeps every BT.709 channel nonnegative.
[[nodiscard]] double ExpectedPerceptualChroma(const NativeGradeRgb& source, double scale)
{
    const auto lab = OklabFromBt709(source);
    const auto fits = [&](double factor) {
        const auto rgb = Bt709FromOklab({lab[0], lab[1] * factor, lab[2] * factor});
        return *std::ranges::min_element(rgb) >= -1.0e-9;
    };
    double inside = scale;
    if (scale > 1.0 && !fits(scale))
    {
        inside = 1.0;
        double outside = scale;
        for (int step = 0; step < 40; ++step)
        {
            const double middle = 0.5 * (inside + outside);
            (fits(middle) ? inside : outside) = middle;
        }
    }
    return inside * std::hypot(lab[1], lab[2]);
}

struct PerceptualTolerance
{
    double lightness;
    double hue;
    double chroma;
};

// No negative channel, Oklab lightness and hue kept, and the expected chroma.
void CheckPerceptualPixel(const NativeGradeRgb& source, const NativeGradeRgb& actual,
    double scale, PerceptualTolerance tolerance)
{
    const auto before = OklabFromBt709(source);
    const auto after = OklabFromBt709(actual);
    const double expected = ExpectedPerceptualChroma(source, scale);
    FO4HDR_WARP_CHECK(*std::ranges::min_element(actual) >= 0.0);
    FO4HDR_WARP_CHECK(std::abs(after[0] - before[0]) <= tolerance.lightness * before[0] + 1.0e-6);
    FO4HDR_WARP_CHECK(std::abs(std::remainder(std::atan2(after[2], after[1]) -
        std::atan2(before[2], before[1]), 2.0 * std::numbers::pi)) <= tolerance.hue);
    FO4HDR_WARP_CHECK(std::abs(std::hypot(after[1], after[2]) - expected) <=
        tolerance.chroma * expected + 1.0e-6);
}

// One row at 150% and 200%, with the chroma within 0.02% of the exact boundary.
void CheckPerceptualBoundRow(const ColorTarget& target, const std::array<Float4, kWidth>& inputs)
{
    for (const float scale : {1.5F, 2.0F})
    {
        auto settings = ImageOnlySettings();
        settings.saturationMethod = 1U;
        settings.saturation = scale;
        const auto row = RenderColorRow(target, inputs, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
            CheckPerceptualPixel(row.source[i], row.actual[i], scale, {2.0e-5, 1.0e-3, 2.0e-4});
    }
}

// Above 100%, Perceptual reaches the request inside BT.709 and gives up only the
// chroma that would leave it, so the primaries keep theirs and no hue moves. The second
// row runs from blue to purple, where one Halley step of the maximum saturation would
// fall 0.13% short of the boundary, and includes the near-blue colors whose path dips.
void CheckPerceptualBound(const ColorTarget& target)
{
    CheckPerceptualBoundRow(target, {{{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1},
        {0.0625F, 0.0625F, 0.875F, 1}, {0.875F, 0.3125F, 0.0625F, 1}, {4, 0.5F, 0.1875F, 1},
        {0.03125F, 0.375F, 0.3125F, 1}, {0.625F, 0.375F, 0.3125F, 1}}});
    CheckPerceptualBoundRow(target, {{{0.25F, 0, 1, 1}, {0.5F, 0, 1, 1}, {0.75F, 0, 1, 1},
        {1, 0, 1, 1}, {0, 0.25F, 1, 1}, {0.125F, 0.0625F, 1, 1}, {0, 0.0078125F, 1, 1},
        {0, 0.001953125F, 1, 1}}});
}

// Just below 100%, lowering chroma at the blue edge dips red below zero; those
// colors must still lose the requested chroma, with only the dip clamped.
void CheckPerceptualEdgeReduction(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0, 0, 1, 1}, {0, 0.001953125F, 1, 1}, {0, 0.0078125F, 1, 1}, {0.0625F, 0, 1, 1},
        {1, 0, 0, 1}, {0, 1, 0, 1}, {0.5F, 0.25F, 0.125F, 1}, {0.03125F, 0.375F, 0.3125F, 1}}};
    for (const float scale : {0.9F, 0.95F})
    {
        auto settings = ImageOnlySettings();
        settings.saturationMethod = 1U;
        settings.saturation = scale;
        const auto row = RenderColorRow(target, inputs, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
            CheckPerceptualPixel(row.source[i], row.actual[i], scale, {1.0e-3, 5.0e-3, 2.0e-3});
    }
}

// Under Perceptual, Color Boost scales each dull color's Oklab chroma by its factor,
// 1 + boost (1 - (max - min) / max), and keeps lightness and hue.
void CheckPerceptualColorBoost(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.25F, 0.2F, 0.15F, 1}, {0.5F, 0.4375F, 0.5F, 1}, {0.1F, 0.125F, 0.15F, 1},
        {2, 1.75F, 1.5F, 1}, {0.2F, 0.1875F, 0.15625F, 1}, {0.03125F, 0.025F, 0.03F, 1},
        {0.625F, 0.5F, 0.3125F, 1}, {0.375F, 0.4375F, 0.625F, 1}}};
    constexpr double boost = 0.5;
    auto settings = ImageOnlySettings();
    settings.saturationMethod = 1U;
    settings.colorBoost = static_cast<float>(boost);
    const auto row = RenderColorRow(target, inputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto& source = row.source[i];
        const double largest = *std::ranges::max_element(source);
        const double smallest = *std::ranges::min_element(source);
        const double factor = 1.0 + boost * (1.0 - (largest - smallest) / largest);
        CheckPerceptualPixel(source, row.actual[i], factor, {2.0e-5, 1.0e-3, 1.0e-3});
    }
}

// Under Perceptual, Shadow Saturation scales Oklab chroma by its band's share of the
// setting, all of it below 0.18 / 16 and none from 0.18, and keeps lightness and hue.
void CheckPerceptualShadowSaturation(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.0078125F, 0.001953125F, 0.00390625F, 1}, {0.00390625F, 0.005859375F, 0.001953125F, 1},
        {0.03125F, 0.015625F, 0.0078125F, 1}, {0.046875F, 0.03125F, 0.015625F, 1},
        {0.09375F, 0.03125F, 0.0625F, 1}, {0.1875F, 0.09375F, 0.046875F, 1},
        {0.5F, 0.25F, 0.125F, 1}, {0.25F, 0.0625F, 0.125F, 1}}};
    constexpr double shadowSaturation = 0.5;
    auto settings = ImageOnlySettings();
    settings.saturationMethod = 1U;
    settings.colorBalanceSlope.alpha = static_cast<float>(shadowSaturation - 1.0);
    const auto row = RenderColorRow(target, inputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const auto& source = row.source[i];
        const double stops = std::log2(*std::ranges::max_element(source));
        const double t = std::clamp((stops - std::log2(0.18 / 16.0)) / 4.0, 0.0, 1.0);
        const double scale = 1.0 + (shadowSaturation - 1.0) * (1.0 - t * t * (3.0 - 2.0 * t));
        CheckPerceptualPixel(source, row.actual[i], scale, {2.0e-5, 1.0e-3, 1.0e-3});
    }
}

// Film Saturation blends a raise, by either method, from the method's result toward film's,
// M (RGB / M)^scale, which darkens as it deepens and never brightens a color. A reduction, a
// gray and black keep the method's.
void CheckFilmSaturation(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.5F, 0.25F, 0.125F, 1}, {0.125F, 0.3125F, 0.1875F, 1}, {0.25F, 0.25F, 0.25F, 1}, {0, 0, 0, 1},
        {1, 0.5F, 0, 1}, {4, 3, 2, 1}, {0.0078125F, 0.00390625F, 0.005859375F, 1},
        {65504, 32768, 2048, 1}}};
    const auto render = [&](std::uint32_t method, float saturation, float film) {
        auto settings = ImageOnlySettings();
        settings.saturationMethod = method;
        settings.saturation = saturation;
        settings.colorAdaptationRow0.alpha = film;
        return RenderColorRow(target, inputs, settings);
    };
    for (const std::uint32_t method : {0U, 1U})
    {
        const auto plain = render(method, 1.5F, 0.0F);
        const auto half = render(method, 1.5F, 0.5F);
        const auto full = render(method, 1.5F, 1.0F);
        FO4HDR_WARP_CHECK(render(method, 0.5F, 1.0F).actual == render(method, 0.5F, 0.0F).actual);
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const auto& source = full.source[i];
            const double largest = *std::ranges::max_element(source);
            NativeGradeRgb film{}, mixed{};
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                film[channel] = largest > 0.0 ? largest * std::pow(source[channel] / largest, 1.5) : 0.0;
                mixed[channel] = 0.5 * (plain.actual[i][channel] + film[channel]);
            }
            CheckPixelNear({"film saturation", i}, full.actual[i], film, 2.0e-5);
            CheckPixelNear({"half film saturation", i}, half.actual[i], mixed, 2.0e-5);
            FO4HDR_WARP_CHECK(ImageControlLuminance(full.actual[i]) <=
                ImageControlLuminance(source) * (1.0 + 2.0e-5));
        }
    }
}

// Eight quarter-stop steps of one color's luminance, the first at 2^(first/4).
[[nodiscard]] std::array<Float4, kWidth> LuminanceRampRow(const NativeGradeRgb& color, int first)
{
    std::array<Float4, kWidth> pixels{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const double scale = std::exp2(static_cast<double>(first + static_cast<int>(i)) / 4.0) /
            ImageControlLuminance(color);
        pixels[i] = {static_cast<float>(color[0] * scale), static_cast<float>(color[1] * scale),
            static_cast<float>(color[2] * scale), 1.0F};
    }
    return pixels;
}

// A color brightening from luminance 1/32 to about 27 never comes out darker. The range
// takes even pure blue across Highlight Saturation's band, which its blue channel
// spans between luminance 0.07 and 0.29.
void CheckRampNeverFalls(const ColorTarget& target, const ToneMapConstants& settings,
    const NativeGradeRgb& color)
{
    double highest = 0.0;
    for (int first = -20; first < 16; first += static_cast<int>(kWidth))
    {
        const auto row = RenderColorRow(target, LuminanceRampRow(color, first), settings);
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const double luminance = ImageControlLuminance(row.actual[i]);
            const bool rising = luminance >= highest * (1.0 - 1.0e-6);
            if (!rising)
                std::cerr << "Color controls ramp falls: input="
                          << ImageControlLuminance(row.source[i]) << " output=" << luminance
                          << " highest=" << highest << '\n';
            FO4HDR_WARP_CHECK(rising);
            highest = std::max(highest, luminance);
        }
    }
}

// Neon Colors leaves every color at or below diffuse white and every gray exactly alone.
// Brighter lights match the double model within 0.05% of their largest channel and turn toward
// yellow, cyan or magenta. They include a pale green one, which turns less, and two whose every
// channel the roll-off flattens to the same value, one of them at FP16's largest.
void CheckNeonColors(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> untouched{{
        {1, 0, 0, 1}, {1, 0.5F, 0, 1}, {0, 0.25F, 1, 1}, {0.5F, 0.125F, 0.0625F, 1}, {1, 1, 1, 1},
        {4, 4, 4, 1}, {512, 512, 512, 1}, {0, 0, 0, 1}}};
    constexpr std::array<Float4, kWidth> lights{{
        {8, 2.75F, 0.375F, 1}, {0.375F, 3.25F, 8, 1}, {3.5F, 0.625F, 8, 1}, {600, 48, 48, 1},
        {2, 0.25F, 0.125F, 1}, {2.5F, 8, 3.5F, 1}, {0, 0, 32, 1}, {65504, 20000, 6000, 1}}};
    auto settings = ImageOnlySettings();
    settings.colorAdaptationRow1.alpha = 1.0F;
    const auto same = RenderColorRow(target, untouched, settings);
    FO4HDR_WARP_CHECK(same.actual == same.source);
    for (const double strength : {0.5, 1.0})
    {
        ImageControlChain chain{};
        chain.neonColors = strength;
        settings.colorAdaptationRow1.alpha = static_cast<float>(strength);
        const auto row = RenderColorRow(target, lights, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
        {
            const auto expected = ApplyImageControlChain(row.source[i], chain);
            const double largest = *std::ranges::max_element(expected);
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const double error = std::abs(row.actual[i][channel] - expected[channel]);
                if (error > 5.0e-4 * largest)
                    std::cerr << "Neon Colors: pixel=" << i << " channel=" << channel << " expected="
                              << expected[channel] << " actual=" << row.actual[i][channel] << '\n';
                FO4HDR_WARP_CHECK(error <= 5.0e-4 * largest && row.actual[i][channel] >= 0.0);
            }
        }
        // The middle channel's share of the largest grows: orange to yellow, azure to cyan and
        // violet to magenta.
        const auto share = [](const NativeGradeRgb& color, std::size_t middle, std::size_t top) {
            return color[middle] / color[top];
        };
        for (const auto& [pixel, middle, top] :
            {std::array<std::size_t, 3>{0, 1, 0}, {1, 1, 2}, {2, 0, 2}})
            FO4HDR_WARP_CHECK(share(row.actual[pixel], middle, top) > 1.1 * share(row.source[pixel], middle, top));
    }
}

// Neon Colors lets a green light keep its color, the Oklab chroma for its lightness, where a
// turn toward cyan or yellow would cost it up to a third.
void CheckNeonColorsKeepsGreen(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> greens{{{0.25F, 4, 0.5F, 1}, {0.5F, 8, 1, 1}, {2, 16, 1, 1},
        {0.5F, 32, 4, 1}, {4, 32, 0.5F, 1}, {8, 64, 8, 1}, {1, 128, 16, 1}, {512, 8192, 1024, 1}}};
    auto settings = ImageOnlySettings();
    settings.colorAdaptationRow1.alpha = 1.0F;
    const auto row = RenderColorRow(target, greens, settings);
    const auto vividness = [](const NativeGradeRgb& color) {
        const auto lab = OklabFromBt709(color);
        return std::hypot(lab[1], lab[2]) / lab[0];
    };
    for (std::size_t i = 0; i < kWidth; ++i)
        FO4HDR_WARP_CHECK(vividness(row.actual[i]) > 0.95 * vividness(row.source[i]));
}

// A light brightening through Neon Colors' band never comes out darker, blue and the near
// blues included, where one lightness and hue have two chromas on BT.709's edge.
void CheckNeonColorsRises(const ColorTarget& target)
{
    auto settings = ImageOnlySettings();
    settings.colorAdaptationRow1.alpha = 1.0F;
    constexpr std::array<NativeGradeRgb, 8> colors{{{1, 0, 0}, {1, 0.35, 0.05}, {0.05, 0.4, 1},
        {0.05, 1, 0.12}, {0, 0, 1}, {0.0078125, 0, 1}, {0, 0.0078125, 1}, {0.015625, 0.03125, 1}}};
    for (const auto& color : colors) CheckRampNeverFalls(target, settings, color);
}

// White Balance, Color Balance, the contrasts, Density, Saturation, Split Tone and Neon Colors
// together match the double model of the shaders' order on each grade pass.
void CheckCombinedOrder(const ColorTarget& target, std::string_view pass)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.5F, 0.25F, 0.125F, 1}, {0.0625F, 0.125F, 0.25F, 1}, {0.18F, 0.18F, 0.18F, 1},
        {1.5F, 0.75F, 0.375F, 1}, {0.03125F, 0.0234375F, 0.015625F, 1}, {4, 2, 3, 1},
        {0.25F, 0.5F, 0.0625F, 1}, {12, 6, 2, 1}}};
    const auto chain = CombinedImageControlChain();
    auto settings = ImageOnlySettings();
    SetImageControlLanes(settings, chain);
    const auto row = RenderColorRow(target, inputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
        CheckPixelNear({pass, i}, row.actual[i], ApplyImageControlChain(row.source[i], chain), 5.0e-5);
}

// Contrast per channel, alone and after the range contrasts, Shadow Saturation at both
// ends, Density with Preserve Luminance, and the whole chain with both switches and with
// Colorize match the double model, from black to FP16's largest value.
void CheckSwitchedChains(const ColorTarget& target, std::string_view pass)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {0.5F, 0.25F, 0.125F, 1}, {0.0625F, 0.125F, 0.25F, 1}, {0, 0, 0, 1},
        {0.03125F, 0.0234375F, 0.015625F, 1}, {0.0078125F, 0, 0.00390625F, 1}, {4, 2, 3, 1},
        {12, 6, 0, 1}, {30000, 20000, 65504, 1}}};
    ImageControlChain perChannel{};
    perChannel.contrastSlope = 1.5;
    perChannel.contrastPerChannel = true;
    auto rangedPerChannel = perChannel;
    rangedPerChannel.contrastSlope = 0.75;
    rangedPerChannel.shadowContrastSlope = 1.25;
    rangedPerChannel.highlightContrastSlope = 0.875;
    ImageControlChain grayShadows{};
    grayShadows.shadowSaturation = 0.0;
    ImageControlChain vividShadows{};
    vividShadows.shadowSaturation = 2.0;
    ImageControlChain density{};
    density.densityExponent = 2.0;
    density.densityPreserveLuminance = true;
    auto combined = CombinedImageControlChain();
    combined.contrastPerChannel = true;
    combined.densityPreserveLuminance = true;
    auto colorized = CombinedImageControlChain();
    colorized.splitToneColorize = true;
    colorized.splitToneShadowGain = {0.53125, 0.5, 0.4375};
    colorized.splitToneMidtoneGain = {0.28125, 0.25, 0.1875};
    colorized.splitToneHighlightGain = {0.46875, 0.5, 0.5625};
    for (const auto& chain :
        {perChannel, rangedPerChannel, grayShadows, vividShadows, density, combined, colorized})
    {
        auto settings = ImageOnlySettings();
        SetImageControlLanes(settings, chain);
        const auto row = RenderColorRow(target, inputs, settings);
        for (std::size_t i = 0; i < kWidth; ++i)
            CheckPixelNear({pass, i}, row.actual[i],
                ApplyImageControlChain(row.source[i], chain), 5.0e-5);
    }
}

// Highlight Saturation fades bright colors toward gray, and Density darkens a color most
// between gray and the gamut edge, so Density runs before Saturation: under either
// method, a light brightening through the band never comes out darker.
void CheckDensityBeforeSaturation(const ColorTarget& target)
{
    constexpr std::array<NativeGradeRgb, 3> colors{{{0, 0, 1}, {1, 0, 0.0625}, {0.125, 0.375, 1}}};
    for (const std::uint32_t method : {0U, 1U})
        for (const float saturation : {1.0F, 2.0F})
        {
            auto settings = ImageOnlySettings();
            settings.saturationMethod = method;
            settings.saturation = saturation;
            settings.highlightSaturation = 0.0F;
            settings.densityExponent = 2.0F;
            for (const auto& color : colors) CheckRampNeverFalls(target, settings, color);
        }
}

[[nodiscard]] std::array<Float4, kWidth> ScaledPixels(std::array<Float4, kWidth> pixels, float scale)
{
    for (auto& pixel : pixels)
        pixel = {pixel.red * scale, pixel.green * scale, pixel.blue * scale, 1};
    return pixels;
}

// Each channel of a row rendered from scaled inputs within 2e-5 of the scaled
// reference, relative to the scaled input's largest channel.
void CheckScaledRow(const ColorRow& reference, const ColorRow& row, double scale)
{
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const double bound = 2.0e-5 * scale * *std::ranges::max_element(reference.source[i]);
        for (std::size_t channel = 0; channel < 3; ++channel)
            FO4HDR_WARP_CHECK(std::abs(row.actual[i][channel] - scale * reference.actual[i][channel]) <=
                bound);
    }
}

// Per Hue, with a Saturation Mask, scales with Exposure at every EV of its range; the
// Value Mask, which selects by absolute brightness, stays 0. Powers of two keep the
// FP16 inputs exact.
void CheckPerHueHomogeneity(const ColorTarget& target)
{
    PerHueSettings hues{};
    hues.enabled = true;
    hues.hueRangePercent = 30.0;
    hues.saturationMask = 60.0;
    hues.regions[0] = {8.0, 130.0, 30.0};
    hues.regions[3] = {-6.0, 80.0, -20.0};
    hues.regions[5] = {5.0, 120.0, 15.0};
    PerHuePrepared prepared{};
    FO4HDR_WARP_CHECK(PreparePerHue(hues, prepared));
    auto settings = ImageOnlySettings();
    SetPerHueLanes(settings, prepared);
    constexpr std::array<Float4, kWidth> base{{
        {0.5F, 0.25F, 0.125F, 1}, {0.25F, 0.5F, 0.375F, 1}, {0.75F, 0.5F, 0.25F, 1},
        {0.375F, 0.25F, 0.625F, 1}, {0.5F, 0.4375F, 0.375F, 1}, {0.25F, 0.75F, 0.5F, 1},
        {0.625F, 0.25F, 0.5F, 1}, {0.25F, 0.375F, 0.75F, 1}}};
    const auto reference = RenderColorRow(target, base, settings);
    for (double ev = kMinimumSceneExposureEv; ev <= kMaximumSceneExposureEv; ev += 1.0)
    {
        const auto scale = static_cast<float>(std::exp2(ev));
        CheckScaledRow(reference, RenderColorRow(target, ScaledPixels(base, scale), settings), scale);
    }
}

// Every control at a strong setting keeps FP16's largest values finite and contained.
void CheckLargeValues(const ColorTarget& target)
{
    constexpr std::array<Float4, kWidth> inputs{{
        {65504, 65504, 65504, 1}, {65504, 0, 0, 1}, {0, 65504, 32768, 1}, {65504, 1, 0.5F, 1},
        {1024, 512, 256, 1}, {0, 0, 0, 1}, {0.00006103515625F, 0, 0.0001220703125F, 1},
        {30000, 20000, 65504, 1}}};
    auto settings = ImageOnlySettings();
    settings.colorBalanceSlope = {2, 2, 2, 0};
    settings.colorBalancePower = {0.5F, 2, 1, 0};
    settings.saturationMethod = 1U;
    settings.saturation = 2.0F;
    settings.colorAdaptationRow0.alpha = 0.5F;
    settings.colorBoost = 1.0F;
    settings.densityExponent = 2.0F;
    settings.splitToneHighlightGain = {1.5F, 1, 0.5F, 0};
    settings.splitToneMidtoneGain = {0.5F, 1, 1.5F, 0};
    settings.colorAdaptationRow1.alpha = 1.0F;
    const auto row = RenderColorRow(target, inputs, settings);
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        for (const double channel : row.actual[i])
            FO4HDR_WARP_CHECK(std::isfinite(channel) && channel >= 0.0 && channel <= 65504.0);
        // A lit pixel stays lit.
        if (*std::ranges::max_element(row.source[i]) > 0.0)
            FO4HDR_WARP_CHECK(*std::ranges::max_element(row.actual[i]) > 0.0);
    }
}

// Every image control, Bloom, Per Hue and the grade strengths away from their
// defaults and from their b13 lanes' defaults, so a lane the renderer leaves unset
// fails the packing check. Exposure's lane depends on the active mode.
[[nodiscard]] HdrSettings ColorManagementSettings()
{
    HdrSettings values{};
    values.contrast = 20.0;
    values.contrastPreserveColor = false;
    values.highlights = -20.0;
    values.shadows = 30.0;
    values.blacks = 15.0;
    values.saturationPercent = 120.0;
    values.highlightSaturationPercent = 80.0;
    values.shadowSaturationPercent = 60.0;
    values.temperature = 25.0;
    values.tint = -10.0;
    values.bloomStrengthPercent = 50.0;
    values.shadowContrast = 40.0;
    values.highlightContrast = -25.0;
    values.contrastMidpointEv = 1.0;
    values.saturationMethod = SaturationMethod::perceptual;
    values.colorBoostPercent = 35.0;
    values.filmSaturationPercent = 40.0;
    values.neonColorsPercent = 65.0;
    values.densityPercent = 45.0;
    values.densityRange = -60.0;
    values.densityPreserveLuminance = true;
    values.splitTone = {.tints = {{{200.0, 50.0, 1.5, 0.5}, {120.0, 40.0, -0.5, -0.25}, {50.0, 30.0, 2.5, 0.375}}},
        .amountPercent = 80.0, .balance = 20.0, .smoothnessPercent = 70.0, .preserveLuminance = true,
        .colorize = true};
    values.colorBalance = {{{0.01, 1.2, 0.9}, {-0.02, 0.8, 1.1}, {0.015, 1.5, 0.7}}};
    values.vanillaColorGradingLuminancePercent = 60.0;
    values.vanillaColorGradingColorPercent = 80.0;
    values.fallbackGradeLuminancePercent = 30.0;
    values.fallbackGradeColorPercent = 50.0;
    values.perHue.enabled = true;
    values.perHue.hueRangePercent = 70.0;
    values.perHue.saturationMask = 40.0;
    values.perHue.valueMask = -30.0;
    values.perHue.regions[2] = {.hueDegrees = 6.0, .saturationPercent = 120.0, .brightness = 25.0};
    return values;
}

[[nodiscard]] bool SameXyz(const std::array<float, 4>& lane, const std::array<double, 3>& value)
{
    return lane[0] == static_cast<float>(value[0]) && lane[1] == static_cast<float>(value[1]) &&
        lane[2] == static_cast<float>(value[2]);
}

// Each scalar color lane and the value it must hold.
[[nodiscard]] std::array<std::pair<float, double>, 29> ScalarLanes(
    const OperatorConstants& packed, const HdrSettingsMath& math, const PerHuePrepared& perHue)
{
    return {{
        {packed.contrastSlope, math.contrastSlope},
        {packed.colorBalanceOffset[3], math.contrastPerChannel ? 1.0 : 0.0},
        {packed.colorBalanceSlope[3], math.shadowSaturationScale - 1.0},
        {packed.colorBalancePower[3], math.densityPreserveLuminance ? 1.0 : 0.0},
        {packed.highlightsEv, math.highlightsEv},
        {packed.shadowsEv, math.shadowsEv},
        {packed.blacksStrength, math.blacksStrength},
        {packed.saturationScale, math.saturationScale},
        {packed.highlightSaturationScale, math.highlightSaturationScale},
        {packed.bloomStrength, math.bloomMultiplier},
        {packed.contrastPivot, math.contrastPivot},
        {packed.shadowContrastSlope, math.shadowContrastSlope},
        {packed.highlightContrastSlope, math.highlightContrastSlope},
        {packed.gradeLuminanceRemoval, math.gradeLuminanceRemoval},
        {packed.gradeColorRemoval, math.gradeColorRemoval},
        {packed.perHuePlaneA[3], math.fallbackGradeLuminanceRemoval},
        {packed.perHuePlaneB[3], math.fallbackGradeColorRemoval},
        {packed.colorBoost, math.colorBoost},
        {packed.colorAdaptationRow0[3], math.filmSaturation},
        {packed.colorAdaptationRow1[3], math.neonColors},
        {packed.densityExponent, math.densityExponent},
        {packed.densityRange, math.densityRange},
        {packed.splitTonePivot, math.splitTonePivot},
        {packed.splitToneFades[3], math.splitToneFades[3]},
        {packed.splitToneHighlightGain[3], math.splitTonePreserveLuminance ? 1.0 : 0.0},
        {packed.splitToneMidtoneGain[3], math.splitToneColorize ? 1.0 : 0.0},
        {packed.perHuePolarSmoothness, perHue.polarSmoothness},
        {packed.perHueSaturationMask, perHue.saturationMask},
        {packed.perHueValueMask, perHue.valueMask}}};
}

// Each three-value color lane and the values it must hold.
[[nodiscard]] std::array<std::pair<std::array<float, 4>, std::array<double, 3>>, 13> VectorLanes(
    const OperatorConstants& packed, const HdrSettingsMath& math, const PerHuePrepared& perHue)
{
    const auto& adaptation = math.colorAdaptationBt709;
    return {{
        {packed.colorAdaptationRow0, {adaptation[0], adaptation[1], adaptation[2]}},
        {packed.colorAdaptationRow1, {adaptation[3], adaptation[4], adaptation[5]}},
        {packed.colorAdaptationRow2, {adaptation[6], adaptation[7], adaptation[8]}},
        {packed.splitToneShadowGain, math.splitToneShadowGain},
        {packed.splitToneMidtoneGain, math.splitToneMidtoneGain},
        {packed.splitToneHighlightGain, math.splitToneHighlightGain},
        {packed.splitToneFades, {math.splitToneFades[0], math.splitToneFades[1], math.splitToneFades[2]}},
        {packed.splitToneBrightness, math.splitToneBrightness},
        {packed.colorBalanceSlope, math.colorBalanceSlope},
        {packed.colorBalanceOffset, math.colorBalanceOffset},
        {packed.colorBalancePower, math.colorBalancePower},
        {packed.perHuePlaneA, perHue.planeA}, {packed.perHuePlaneB, perHue.planeB}}};
}

// The GPU checks fill b13 through the harness; this one checks that the renderer
// writes each control's derived value into the lane the shaders read.
void CheckRendererPacking()
{
    auto values = ColorManagementSettings();
    const auto math = DeriveHdrSettingsMath(values);
    PerHuePrepared perHue{};
    OperatorConstants packed{};
    FO4HDR_WARP_CHECK(PreparePerHue(values.perHue, perHue) && perHue.effectiveActive);
    FO4HDR_WARP_CHECK(BuildOperatorSettings(values, packed));
    FO4HDR_WARP_CHECK(packed.perHueActive == 1U);
    FO4HDR_WARP_CHECK(packed.saturationMethod == static_cast<std::uint32_t>(math.saturationMethod));
    for (const auto& [lane, value] : ScalarLanes(packed, math, perHue))
        FO4HDR_WARP_CHECK(lane == static_cast<float>(value));
    for (const auto& [lane, value] : VectorLanes(packed, math, perHue))
        FO4HDR_WARP_CHECK(SameXyz(lane, value));
    for (std::size_t region = 0; region < kPerHueRegionCount; ++region)
        FO4HDR_WARP_CHECK(SameXyz(packed.perHueRegions[region], perHue.regions[region]));
    FO4HDR_WARP_CHECK(packed.thinLineThreshold ==
        static_cast<float>(TemporalThinLineThreshold(values.displayPeakNits)));
    // Both Grade values at 0 turn the grade methods off through Grading Strength's lane.
    values.vanillaColorGradingLuminancePercent = 0.0;
    values.vanillaColorGradingColorPercent = 0.0;
    FO4HDR_WARP_CHECK(BuildOperatorSettings(values, packed) &&
        packed.vanillaColorGradingStrength == 0.0F);
    // Preserve Color on, with Density's Preserve Luminance still on, tells their lanes apart.
    values.contrastPreserveColor = true;
    FO4HDR_WARP_CHECK(BuildOperatorSettings(values, packed) &&
        packed.colorBalanceOffset[3] == 0.0F && packed.colorBalancePower[3] == 1.0F);
}

// One lane moved from neutral and the image control it belongs to.
struct ControlChange
{
    std::uint32_t control;
    void (*apply)(OperatorConstants&);
};

constexpr std::array<ControlChange, 21> kControlChanges{{
    {kShadowsControl, [](OperatorConstants& values) { values.shadowsEv = 0.1F; }},
    {kHighlightsControl, [](OperatorConstants& values) { values.highlightsEv = 0.1F; }},
    {kContrastControl, [](OperatorConstants& values) { values.contrastSlope = 1.1F; }},
    {kContrastControl, [](OperatorConstants& values) { values.shadowContrastSlope = 1.1F; }},
    {kContrastControl, [](OperatorConstants& values) { values.highlightContrastSlope = 1.1F; }},
    {kSaturationControl, [](OperatorConstants& values) { values.saturationScale = 1.1F; }},
    {kSaturationControl, [](OperatorConstants& values) { values.highlightSaturationScale = 1.1F; }},
    {kSaturationControl, [](OperatorConstants& values) { values.colorBalanceSlope[3] = 0.1F; }},
    {kSaturationControl, [](OperatorConstants& values) { values.colorBoost = 0.1F; }},
    {kColorAdaptationControl, [](OperatorConstants& values) { values.colorAdaptationRow0[1] = 0.1F; }},
    {kColorAdaptationControl, [](OperatorConstants& values) { values.colorAdaptationRow1[1] = 0.9F; }},
    {kColorAdaptationControl, [](OperatorConstants& values) { values.colorAdaptationRow2[0] = 0.1F; }},
    {kDensityControl, [](OperatorConstants& values) { values.densityExponent = 1.1F; }},
    {kNeonColorsControl, [](OperatorConstants& values) { values.colorAdaptationRow1[3] = 0.5F; }},
    {kSplitToneControl, [](OperatorConstants& values) { values.splitToneShadowGain[2] = 1.1F; }},
    {kSplitToneControl, [](OperatorConstants& values) { values.splitToneMidtoneGain[1] = 1.1F; }},
    {kSplitToneControl, [](OperatorConstants& values) { values.splitToneHighlightGain[0] = 1.1F; }},
    {kSplitToneControl, [](OperatorConstants& values) { values.splitToneBrightness[1] = 0.1F; }},
    {kColorBalanceControl, [](OperatorConstants& values) { values.colorBalanceSlope[1] = 1.1F; }},
    {kColorBalanceControl, [](OperatorConstants& values) { values.colorBalanceOffset[2] = 0.1F; }},
    {kColorBalanceControl, [](OperatorConstants& values) { values.colorBalancePower[0] = 1.1F; }}}};

// Colors from deep shadow to bright highlight, so every control moves at least one.
constexpr std::array<Float4, kWidth> kControlInputs{{
    {0.001953125F, 0.00390625F, 0.0009765625F, 1}, {0.0078125F, 0.0234375F, 0.015625F, 1},
    {0.0625F, 0.25F, 0.125F, 1}, {0.5F, 0.25F, 0.125F, 1}, {1, 0.5F, 0, 1}, {2, 1, 0.25F, 1},
    {4, 3, 6, 1}, {24, 12, 18, 1}}};

// With one control changed, a pixel skips the neutral ones and gets what running them all
// gives, to the rounding their logarithms and scales add. A bit that hid a changed control
// would leave the color as it came.
void CheckSkippedControls(const ColorTarget& target)
{
    for (const auto& [control, apply] : kControlChanges)
    {
        auto changed = std::bit_cast<OperatorConstants>(ImageOnlySettings());
        apply(changed);
        FO4HDR_WARP_CHECK(NeutralImageControls(changed) == (kAllImageControls & ~control));
        const auto settings = std::bit_cast<ToneMapConstants>(changed);
        const auto skipping = RenderColorRow(target, kControlInputs, settings);
        const auto everything = RenderColorRow(target, kControlInputs,
            CreateConstantBuffer<ToneMapConstants>(*target.device.device.Get(), settings).Get());
        FO4HDR_WARP_CHECK(everything.actual != everything.source);
        for (std::size_t pixel = 0; pixel < kWidth; ++pixel)
            CheckPixelNear({"skipped controls", pixel}, skipping.actual[pixel], everything.actual[pixel], 1.0e-5);
    }
}

// White Balance runs first, so a gray it neutralizes stays gray through the controls that scale
// luminance or saturation. After them, it would leave whatever they had added to the cast.
void CheckWhiteBalanceFirst(const ColorTarget& target)
{
    // Grays under a light the matrix below takes to white exactly, in FP16 as well.
    std::array<Float4, kWidth> grays{};
    for (std::size_t i = 0; i < kWidth; ++i)
    {
        const float level = std::exp2(2.0F * static_cast<float>(i) - 8.0F);
        grays[i] = {0.5F * level, level, 2.0F * level, 1.0F};
    }
    auto balanced = std::bit_cast<OperatorConstants>(ImageOnlySettings());
    balanced.colorAdaptationRow0[0] = 2.0F;
    balanced.colorAdaptationRow2[2] = 0.5F;
    // Preserve Color off, so Contrast changes saturation too.
    balanced.colorBalanceOffset[3] = 1.0F;
    // The first two tint a gray themselves, and the last replaces the matrix.
    constexpr auto excluded = kColorBalanceControl | kSplitToneControl | kColorAdaptationControl;
    for (const auto& [control, apply] : kControlChanges)
    {
        if ((control & excluded) != 0U) continue;
        for (const std::uint32_t method : {0U, 1U})
        {
            auto changed = balanced;
            changed.saturationMethod = method;
            apply(changed);
            const auto row = RenderColorRow(target, grays, std::bit_cast<ToneMapConstants>(changed));
            for (std::size_t i = 0; i < kWidth; ++i)
            {
                const double gray = row.actual[i][1];
                CheckPixelNear({"balanced gray", i}, row.actual[i], {gray, gray, gray}, 1.0e-5);
            }
        }
    }
}

// The renderer publishes the neutral controls. Blacks, which a pixel tests itself, and the
// lanes that only shape another control clear no bit.
void CheckNeutralImageControls()
{
    OperatorConstants packed{};
    FO4HDR_WARP_CHECK(
        BuildOperatorSettings(HdrSettings{}, packed) && packed.neutralImageControls == kAllImageControls);
    FO4HDR_WARP_CHECK(
        BuildOperatorSettings(ColorManagementSettings(), packed) && packed.neutralImageControls == 0U);
    OperatorConstants shaping{};
    shaping.blacksStrength = 0.1F;
    shaping.contrastPivot = 0.25F;
    shaping.saturationMethod = 1U;
    shaping.colorAdaptationRow0[3] = 0.5F;
    shaping.densityRange = 0.5F;
    shaping.splitTonePivot = 0.25F;
    shaping.splitToneHighlightGain[3] = 1.0F;
    shaping.splitToneMidtoneGain[3] = 1.0F;
    shaping.splitToneFades = {0.0F, 2.0F, 1.5F, 0.125F};
    shaping.colorBalanceOffset[3] = 1.0F;
    shaping.colorBalancePower[3] = 1.0F;
    FO4HDR_WARP_CHECK(NeutralImageControls(shaping) == kAllImageControls);
}

}  // namespace

void VerifyColorControls(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler)
{
    CheckRendererPacking();
    CheckNeutralImageControls();
    auto& gpu = *device.device.Get();
    const auto shader = CreatePixelShader(gpu, fo4hdr::generated::kCreativeGradeLut);
    auto output = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const ColorTarget target{device, vertexShader, shader.Get(), sceneSampler, output};
    CheckColorBalance(target);
    CheckContrastPivot(target);
    CheckChannelContrast(target);
    CheckPerceptualSaturation(target);
    CheckPerceptualBound(target);
    CheckPerceptualEdgeReduction(target);
    CheckColorBoost(target);
    CheckPerceptualColorBoost(target);
    CheckNeonColors(target);
    CheckNeonColorsKeepsGreen(target);
    CheckNeonColorsRises(target);
    CheckPerceptualShadowSaturation(target);
    CheckFilmSaturation(target);
    CheckDensity(target);
    VerifySplitTone(target);
    CheckShapingAloneIsExact(target);
    CheckLargeValues(target);
    CheckSkippedControls(target);
    CheckWhiteBalanceFirst(target);
    CheckCombinedOrder(target, "combined RGB Ratio");
    CheckSwitchedChains(target, "switched RGB Ratio");
    CheckDensityBeforeSaturation(target);
    CheckPerHueHomogeneity(target);
    // Affine at 0% grade skips its LUT and runs the same controls.
    const auto affine = CreatePixelShader(gpu, fo4hdr::generated::kAffineGrade);
    const ColorTarget affineTarget{device, vertexShader, affine.Get(), sceneSampler, output};
    CheckCombinedOrder(affineTarget, "combined Affine");
    CheckSwitchedChains(affineTarget, "switched Affine");
}

}  // namespace fo4hdr::tests::gpu
