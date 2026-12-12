// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderPixels.hpp"
#include "OperatorConstants.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>

namespace fo4hdr::tests::gpu {
namespace {

using Rgb = std::array<double, 3>;
using Row = std::array<Rgb, kWidth>;

constexpr float kPeak = 1000.0F;
constexpr float kWhite = 203.0F;
constexpr Rgb kBt2020Luminance{0.2627, 0.6780, 0.0593};

// A gray, saturated and very bright colors, a dark one, black and a negative channel.
constexpr std::array<Float4, kWidth> kColors{{
    {0.18F, 0.18F, 0.18F, 1.0F},
    {8.0F, 0.4F, 0.1F, 1.0F},
    {0.05F, 1.2F, 0.08F, 1.0F},
    {0.02F, 0.05F, 3.0F, 1.0F},
    {40.0F, 30.0F, 2.0F, 1.0F},
    {0.004F, 0.002F, 0.001F, 1.0F},
    {0.0F, 0.0F, 0.0F, 1.0F},
    {-0.05F, 2.0F, 0.3F, 1.0F},
}};

struct GradeSite
{
    Device& device;
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* shader;
    ID3D11SamplerState* pointSampler;
    ID3D11SamplerState* lutSampler;
    ID3D11ShaderResourceView* operatorLut;
};

// The grade program over eight scene colors at 0% grade, in nits.
Row Draw(const GradeSite& site, const std::array<Float4, kWidth>& colors, const OperatorConstants& constants)
{
    auto& gpu = *site.device.device.Get();
    const D3D11_SUBRESOURCE_DATA data{colors.data(), static_cast<UINT>(sizeof(colors)), 0};
    auto scene = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data);
    auto output = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    LutConstants lut{};
    lut.values[1] = {1.0F, 0.0F, 0.0F, 0.0F};
    const auto lutConstants = CreateConstantBuffer(gpu, lut);
    const auto b13 = CreateConstantBuffer(gpu, constants);
    std::array<ID3D11ShaderResourceView*, 8> resources{scene.srv.Get()};
    resources[7] = site.operatorLut;
    std::array<ID3D11SamplerState*, 8> samplers{};
    samplers.fill(site.lutSampler);
    samplers[0] = site.pointSampler;
    ID3D11RenderTargetView* view = output.rtv.Get();
    auto& context = *site.device.context.Get();
    DrawFullscreen(context, {site.vertexShader, site.shader, lutConstants.Get(), b13.Get(), resources.data(), 8,
        samplers.data(), 8, &view, 1});
    context.CopyResource(output.staging.Get(), output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map color handling output");
    const auto* values = static_cast<const Float4*>(mapped.pData);
    Row row{};
    for (std::size_t index = 0; index < kWidth; ++index)
        row[index] = {values[index].red * double{kWhite}, values[index].green * double{kWhite},
            values[index].blue * double{kWhite}};
    context.Unmap(output.staging.Get(), 0);
    return row;
}

// HDR b13 for one operator at the test peak: no grade, neutral controls, Color Handling off.
OperatorConstants SiteConstants(ProductionToneMapperAlgorithm algorithm)
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::array modes{aces2, agX, gt7, openDrt, spektrafilm, sigmoid, flim};
    OperatorConstants constants{};
    constants.mode = static_cast<std::uint32_t>(std::ranges::find(modes, algorithm) - modes.begin()) + 1U;
    constants.displayPeakNits = kPeak;
    constants.sceneReferenceWhiteNits = kWhite;
    constants.uiTransportWhiteNits = kWhite;
    constants.vanillaColorGradingStrength = 0.0F;
    const auto shaper = OperatorLutShaperParameters(algorithm, kPeak);
    constants.operatorShaperAngleGain = shaper[0];
    constants.operatorShaperBias = shaper[1];
    constants.operatorShaperParameters = {shaper[2], shaper[3]};
    HdrSettings values{};
    values.productionAlgorithm = algorithm;
    values.displayPeakNits = kPeak;
    FO4HDR_WARP_CHECK(ApplyOperatorLanes(values, false, constants));
    return constants;
}

// The program clamps each scene channel to [0, 65504] before the operator.
[[nodiscard]] Rgb Bt2020(const Float4& color)
{
    const auto clean = [](float value) { return std::clamp(static_cast<double>(value), 0.0, 65504.0); };
    const auto wide = ConvertBt709ToBt2020({clean(color.red), clean(color.green), clean(color.blue)});
    return {wide.red, wide.green, wide.blue};
}

[[nodiscard]] double Luminance(const Rgb& color)
{
    return color[0] * kBt2020Luminance[0] + color[1] * kBt2020Luminance[1] + color[2] * kBt2020Luminance[2];
}

[[nodiscard]] double Maximum(const Rgb& color) { return std::max({color[0], color[1], color[2]}); }

// The colors Color Handling maps: a positive largest channel and luminance.
[[nodiscard]] bool Usable(const Rgb& color) { return Maximum(color) > 0.0 && Luminance(color) > 0.0; }

[[nodiscard]] bool Near(double actual, double expected, double relative)
{
    return std::isfinite(actual) && std::abs(actual - expected) <= 1.0e-3 + relative * std::abs(expected);
}

struct MethodCase
{
    ColorHandlingMethod method;
    float amount;
    float pathToWhitePercent;
};

// The operator's response to gray at each color's level, read from the same program.
Row GrayResponse(const GradeSite& site, const OperatorConstants& plain, ColorHandlingMethod method)
{
    std::array<Float4, kWidth> grays{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto color = Bt2020(kColors[index]);
        const auto level = static_cast<float>(method == ColorHandlingMethod::maxRgb ? Maximum(color) : Luminance(color));
        grays[index] = {level, level, level, 1.0F};
    }
    return Draw(site, grays, plain);
}

// The color's ratio to its largest channel, bounded at zero.
[[nodiscard]] Rgb Ratio(const Rgb& color)
{
    const auto maximum = Maximum(color);
    return {std::max(color[0] / maximum, 0.0), std::max(color[1] / maximum, 0.0), std::max(color[2] / maximum, 0.0)};
}

struct PixelCheck
{
    const char* name;
    std::size_t index;
};

// MaxRGB keeps one color's ratio to its largest channel on the gray response at that
// channel, fading toward white by Lottes' crosstalk on the mapped maximum.
void CheckMaxRgbPixel(const PixelCheck& pixel, const Rgb& result, const Rgb& gray, double white)
{
    const auto ratio = Ratio(Bt2020(kColors[pixel.index]));
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto bounded = std::min(ratio[channel], 1.0);
        const auto expected = (bounded + (1.0 - bounded) * white) * gray[channel];
        const bool matches = Near(result[channel], expected, 2.0e-4);
        if (!matches) std::cerr << pixel.name << " MaxRGB: pixel=" << pixel.index << " channel=" << channel
                                << " actual=" << result[channel] << " expected=" << expected << '\n';
        FO4HDR_WARP_CHECK(matches);
    }
}

void CheckMaxRgb(const Row& result, const Row& gray, const MethodCase& test, const char* name)
{
    const auto crosstalk = PathToWhiteExponent(test.pathToWhitePercent);
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        if (!Usable(Bt2020(kColors[index]))) continue;
        const auto mapped = std::clamp(Maximum(gray[index]) / kPeak, 0.0, 1.0);
        const auto white = test.pathToWhitePercent <= 0.0F ? 0.0 : std::pow(mapped, crosstalk);
        CheckMaxRgbPixel({name, index}, result[index], gray[index], white);
    }
}

// EVILS and LPM land one color on the luminance of the gray response at its luminance,
// and a color dim enough for its full chromaticity keeps it.
void CheckLuminancePixel(const PixelCheck& pixel, const Rgb& result, const Rgb& gray)
{
    const auto target = std::min(Luminance(gray), double{kPeak});
    const bool onTarget = Near(Luminance(result), target, 2.0e-3);
    if (!onTarget) std::cerr << pixel.name << ": pixel=" << pixel.index << " luminance=" << Luminance(result)
                             << " target=" << target << '\n';
    FO4HDR_WARP_CHECK(onTarget);
    const auto ratio = Ratio(Bt2020(kColors[pixel.index]));
    if (target / kPeak > Luminance(ratio)) return;
    for (std::size_t channel = 0; channel < 3; ++channel)
        FO4HDR_WARP_CHECK(Near(result[channel], ratio[channel] * target / Luminance(ratio), 2.0e-3));
}

void CheckLuminanceMethods(const Row& result, const Row& gray, const char* name)
{
    for (std::size_t index = 0; index < kWidth; ++index)
        if (Usable(Bt2020(kColors[index]))) CheckLuminancePixel({name, index}, result[index], gray[index]);
}

// No channel passes the peak, or the gray response's own tint of it.
void CheckBounds(const Row& result, const Row& own, const Row& gray)
{
    for (std::size_t index = 0; index < kWidth; ++index)
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto luminance = Luminance(gray[index]);
            const auto tint = luminance > 0.0 ? std::max(1.0, Maximum(gray[index]) / luminance) : 1.0;
            FO4HDR_WARP_CHECK(std::isfinite(result[index][channel]) && result[index][channel] >= -1.0e-3);
            FO4HDR_WARP_CHECK(result[index][channel] <= double{kPeak} * tint * 1.001);
            // Black, which no method maps, and gray, whose response the methods keep, match the operator.
            if (index == 0 || index == 6)
                FO4HDR_WARP_CHECK(Near(result[index][channel], own[index][channel], 2.0e-4));
        }
}

void VerifyColorHandlingMethods(const GradeSite& site, ProductionToneMapperAlgorithm algorithm, const char* name)
{
    const auto plain = SiteConstants(algorithm);
    const auto own = Draw(site, kColors, plain);
    // A selected method at zero Amount, which the lanes never send, still leaves the operator alone.
    auto zero = plain;
    zero.colorHandlingMethod = 1U;
    zero.colorHandlingAmount = 0.0F;
    FO4HDR_WARP_CHECK(Draw(site, kColors, zero) == own);
    for (const auto& test : {MethodCase{ColorHandlingMethod::maxRgb, 100.0F, 25.0F},
             MethodCase{ColorHandlingMethod::maxRgb, 100.0F, 0.0F}, MethodCase{ColorHandlingMethod::maxRgb, 100.0F, 100.0F},
             MethodCase{ColorHandlingMethod::evils, 100.0F, 25.0F}, MethodCase{ColorHandlingMethod::lpm, 100.0F, 25.0F}})
    {
        auto constants = plain;
        SetColorHandlingLanes({test.method, test.amount, test.pathToWhitePercent}, constants);
        const auto result = Draw(site, kColors, constants);
        const auto gray = GrayResponse(site, plain, test.method);
        if (test.method == ColorHandlingMethod::maxRgb) CheckMaxRgb(result, gray, test, name);
        else CheckLuminanceMethods(result, gray, name);
        CheckBounds(result, own, gray);
        // Half the Amount lands halfway between the operator's own color and the method's.
        SetColorHandlingLanes({test.method, 50.0, test.pathToWhitePercent}, constants);
        const auto half = Draw(site, kColors, constants);
        for (std::size_t index = 0; index < kWidth; ++index)
            for (std::size_t channel = 0; channel < 3; ++channel)
                FO4HDR_WARP_CHECK(Near(half[index][channel],
                    0.5 * (own[index][channel] + result[index][channel]), 2.0e-4));
    }
    // LPM's crosstalk turns an over-exposed red toward yellow before it brightens blue.
    auto lpm = plain;
    SetColorHandlingLanes({ColorHandlingMethod::lpm, 100.0, 25.0}, lpm);
    const auto brightRed = Draw(site, kColors, lpm)[1];
    FO4HDR_WARP_CHECK(brightRed[1] > brightRed[2]);
}

}  // namespace

void VerifyColorHandlingSites(Device& device)
{
    auto& gpu = *device.device.Get();
    const auto vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    const auto pointSampler = CreateClampPointSampler(gpu);
    const auto lutSampler = CreateClampLinearSampler(gpu);
    const auto lut = CreatePixelShader(gpu, generated::kCreativeGradeLut);
    const auto affine = CreatePixelShader(gpu, generated::kAffineGrade);
    using enum ProductionToneMapperAlgorithm;
    for (const auto algorithm : {gt7, aces2, sigmoid, flim})
    {
        const auto table = CreateOperatorLut(gpu, algorithm, kPeak);
        constexpr std::array names{"ACES2", "AgX", "GT7", "", "OpenDRT", "spektrafilm", "Sigmoid", "flim"};
        const auto* name = names[static_cast<std::size_t>(algorithm)];
        VerifyColorHandlingMethods({device, vertexShader.Get(), lut.Get(), pointSampler.Get(), lutSampler.Get(),
            table.srv.Get()}, algorithm, name);
        VerifyColorHandlingMethods({device, vertexShader.Get(), affine.Get(), pointSampler.Get(), lutSampler.Get(),
            table.srv.Get()}, algorithm, name);
    }
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
