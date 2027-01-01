// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderPixels.hpp"
#include "reference/ToneCurveReference.hpp"
#include "OperatorConstants.hpp"
#include "ToneCurveLanes.hpp"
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
#include <ranges>
#include <vector>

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

// Gamut Expansion's: a gray, black and a color under its gate, which stay, an orange a third
// of the way up the gate, BT.709's red, cyan and blue edges, and a red bright enough to reach the peak.
constexpr std::array<Float4, kWidth> kGamutColors{{
    {0.18F, 0.18F, 0.18F, 1.0F},
    {0.0F, 0.0F, 0.0F, 1.0F},
    {1.0F, 0.6F, 0.31F, 1.0F},
    {0.6F, 0.35F, 0.12F, 1.0F},
    {0.5F, 0.0F, 0.0F, 1.0F},
    {0.0F, 0.5F, 0.5F, 1.0F},
    {0.0F, 0.0F, 2.0F, 1.0F},
    {40.0F, 0.4F, 0.1F, 1.0F},
}};

// A dark green from 86% to 100% saturated, which GT7 and others take past BT.709's edge.
constexpr std::array<Float4, kWidth> kGreenSteps{{
    {0.014F, 0.1F, 0.014F, 1.0F},
    {0.012F, 0.1F, 0.012F, 1.0F},
    {0.01F, 0.1F, 0.01F, 1.0F},
    {0.008F, 0.1F, 0.008F, 1.0F},
    {0.006F, 0.1F, 0.006F, 1.0F},
    {0.004F, 0.1F, 0.004F, 1.0F},
    {0.002F, 0.1F, 0.002F, 1.0F},
    {0.0F, 0.1F, 0.0F, 1.0F},
}};

// BT.709's edge between its corners, where neighboring hues share Gamut Expansion's turn: two
// oranges, yellow, a yellow green, two greens toward cyan, an azure and a rose.
constexpr std::array<Float4, kWidth> kEdgeHues{{
    {0.5F, 0.05F, 0.0F, 1.0F},
    {0.5F, 0.15F, 0.0F, 1.0F},
    {0.5F, 0.5F, 0.0F, 1.0F},
    {0.25F, 0.5F, 0.0F, 1.0F},
    {0.0F, 0.5F, 0.1F, 1.0F},
    {0.0F, 0.5F, 0.3F, 1.0F},
    {0.0F, 0.25F, 0.5F, 1.0F},
    {0.5F, 0.0F, 0.25F, 1.0F},
}};

// A red whose BT.2020 blue would be negative with ACES 2.0 but for the clip, then lights that GT7
// or ACES 2.0 takes to the peak, where they dim and, all but the violet, turn as well.
constexpr std::array<Float4, kWidth> kBrightLights{{
    {5.6F, 0.05F, 0.0F, 1.0F},
    {8.0F, 0.0F, 0.0F, 1.0F},
    {8.0F, 0.0F, 0.8F, 1.0F},
    {11.0F, 0.5F, 0.1F, 1.0F},
    {16.0F, 1.0F, 0.0F, 1.0F},
    {0.0F, 4.0F, 8.0F, 1.0F},
    {6.0F, 0.0F, 8.0F, 1.0F},
    {8.0F, 0.0F, 4.0F, 1.0F},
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
    CheckHresult(context.Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map color processing output");
    const auto* values = static_cast<const Float4*>(mapped.pData);
    Row row{};
    for (std::size_t index = 0; index < kWidth; ++index)
        row[index] = {values[index].red * double{kWhite}, values[index].green * double{kWhite},
            values[index].blue * double{kWhite}};
    context.Unmap(output.staging.Get(), 0);
    return row;
}

// HDR b13 for one operator, at the test peak unless another is given: no grade, neutral controls, Color Processing off.
OperatorConstants SiteConstants(ProductionToneMapperAlgorithm algorithm, float peak = kPeak)
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::array modes{aces2, agX, gt7, openDrt, spektrafilm, sigmoid, flim};
    OperatorConstants constants{};
    constants.mode = static_cast<std::uint32_t>(std::ranges::find(modes, algorithm) - modes.begin()) + 1U;
    constants.displayPeakNits = peak;
    constants.neutralImageControls = kAllImageControls;
    constants.sceneReferenceWhiteNits = kWhite;
    constants.uiTransportWhiteNits = kWhite;
    constants.vanillaColorGradingStrength = 0.0F;
    const auto shaper = OperatorLutShaperParameters(algorithm, peak);
    constants.operatorShaperAngleGain = shaper[0];
    constants.operatorShaperBias = shaper[1];
    constants.operatorShaperParameters = {shaper[2], shaper[3]};
    HdrSettings values{};
    values.productionAlgorithm = algorithm;
    values.displayPeakNits = peak;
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

// The colors Color Processing maps: a positive largest channel and luminance.
[[nodiscard]] bool Usable(const Rgb& color) { return Maximum(color) > 0.0 && Luminance(color) > 0.0; }

[[nodiscard]] bool Near(double actual, double expected, double relative)
{
    return std::isfinite(actual) && std::abs(actual - expected) <= 1.0e-3 + relative * std::abs(expected);
}

// The operator's response to gray at each color's level, read from the same program.
Row GrayResponse(const GradeSite& site, const OperatorConstants& plain, ColorProcessingMethod method)
{
    std::array<Float4, kWidth> grays{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto color = Bt2020(kColors[index]);
        const auto level = static_cast<float>(method == ColorProcessingMethod::maxRgb ? Maximum(color) : Luminance(color));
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

// Lottes' path from a channel's ratio toward white: direct at a Cross Saturation of 1,
// otherwise through ratio^(1 / Cross Saturation).
[[nodiscard]] double PathToWhite(double ratio, double white, double crossSaturation)
{
    if (crossSaturation <= 1.0) return ratio + (1.0 - ratio) * white;
    const auto wrapped = std::pow(ratio, 1.0 / crossSaturation);
    return std::pow(std::clamp(wrapped + (1.0 - wrapped) * white, 0.0, 1.0), crossSaturation);
}

// MaxRGB keeps one color's ratio to its largest channel on the gray response at that
// channel, fading toward white by Lottes' crosstalk on the mapped maximum.
void CheckMaxRgbPixel(const PixelCheck& pixel, const Rgb& result, const Rgb& gray, const ColorProcessingSettings& test)
{
    const auto mapped = std::clamp(Maximum(gray) / kPeak, 0.0, 1.0);
    const auto white =
        test.pathToWhitePercent <= 0.0 ? 0.0 : std::pow(mapped, PathToWhiteExponent(test.pathToWhitePercent));
    const auto ratio = Ratio(Bt2020(kColors[pixel.index]));
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto expected = PathToWhite(std::min(ratio[channel], 1.0), white, test.crossSaturation) * gray[channel];
        const bool matches = Near(result[channel], expected, 2.0e-4);
        if (!matches) std::cerr << pixel.name << " MaxRGB: pixel=" << pixel.index << " channel=" << channel
                                << " actual=" << result[channel] << " expected=" << expected << '\n';
        FO4HDR_WARP_CHECK(matches);
    }
}

void CheckMaxRgb(const Row& result, const Row& gray, const ColorProcessingSettings& test, const char* name)
{
    for (std::size_t index = 0; index < kWidth; ++index)
        if (Usable(Bt2020(kColors[index]))) CheckMaxRgbPixel({name, index}, result[index], gray[index], test);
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

void VerifyColorProcessingMethods(const GradeSite& site, ProductionToneMapperAlgorithm algorithm, const char* name)
{
    const auto plain = SiteConstants(algorithm);
    const auto own = Draw(site, kColors, plain);
    // A selected method at zero Amount, which the lanes never send, still leaves the operator alone.
    auto zero = plain;
    zero.colorProcessingMethod = 1U;
    zero.colorProcessingAmount = 0.0F;
    FO4HDR_WARP_CHECK(Draw(site, kColors, zero) == own);
    using enum ColorProcessingMethod;
    // Path to White 25%, 0% and 100% on the direct path, the defaults, and 0% on the indirect one.
    for (const auto& test : {ColorProcessingSettings{.method = maxRgb, .pathToWhitePercent = 25.0, .crossSaturation = 1.0},
             ColorProcessingSettings{.method = maxRgb, .pathToWhitePercent = 0.0, .crossSaturation = 1.0},
             ColorProcessingSettings{.method = maxRgb, .pathToWhitePercent = 100.0, .crossSaturation = 1.0},
             ColorProcessingSettings{maxRgb}, ColorProcessingSettings{.method = maxRgb, .pathToWhitePercent = 0.0},
             ColorProcessingSettings{evils}, ColorProcessingSettings{lpm}})
    {
        auto constants = plain;
        SetColorProcessingLanes(test, constants);
        const auto result = Draw(site, kColors, constants);
        const auto gray = GrayResponse(site, plain, test.method);
        if (test.method == maxRgb) CheckMaxRgb(result, gray, test, name);
        else CheckLuminanceMethods(result, gray, name);
        CheckBounds(result, own, gray);
        // Half the Amount lands halfway between the operator's own color and the method's.
        auto half = test;
        half.*ColorProcessingAmountField(test.method) = 50.0;
        SetColorProcessingLanes(half, constants);
        const auto blended = Draw(site, kColors, constants);
        for (std::size_t index = 0; index < kWidth; ++index)
            for (std::size_t channel = 0; channel < 3; ++channel)
                FO4HDR_WARP_CHECK(Near(blended[index][channel],
                    0.5 * (own[index][channel] + result[index][channel]), 2.0e-4));
    }
}

// The program's result with one Color Processing setting.
Row DrawWith(const GradeSite& site, const std::array<Float4, kWidth>& colors, const OperatorConstants& plain,
    const ColorProcessingSettings& colorProcessing)
{
    auto constants = plain;
    SetColorProcessingLanes(colorProcessing, constants);
    return Draw(site, colors, constants);
}

// A red one stop apart across the row, so every operator over-exposes some of it short of
// the peak, where LPM gives white whatever the crosstalk: its default crosstalk keeps green
// above blue, and swapping green's and blue's turns some of the reds toward magenta. Only
// the crosstalk's ratios matter, and equal ones walk straight to white as EVILS does.
void VerifyLpmCrosstalk(const GradeSite& site, ProductionToneMapperAlgorithm algorithm)
{
    using enum ColorProcessingMethod;
    const auto plain = SiteConstants(algorithm);
    std::array<Float4, kWidth> reds{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto scale = std::ldexp(0.5F, static_cast<int>(index));
        reds[index] = {scale, 0.05F * scale, 0.0125F * scale, 1.0F};
    }
    const auto yellow = DrawWith(site, reds, plain, {lpm});
    FO4HDR_WARP_CHECK(std::ranges::all_of(yellow, [](const Rgb& color) { return color[1] >= color[2]; }));
    const auto magenta = DrawWith(site, reds, plain,
        {.method = lpm, .crosstalkRed = 1.0, .crosstalkGreen = 1.0 / 32.0, .crosstalkBlue = 0.5});
    FO4HDR_WARP_CHECK(std::ranges::any_of(magenta, [](const Rgb& color) { return color[2] > 1.05 * color[1]; }));
    const auto equal = DrawWith(site, kColors, plain,
        {.method = lpm, .crosstalkRed = 0.5, .crosstalkGreen = 0.5, .crosstalkBlue = 0.5});
    const auto straight = DrawWith(site, kColors, plain, {evils});
    for (std::size_t index = 0; index < kWidth; ++index)
        for (std::size_t channel = 0; channel < 3; ++channel)
            FO4HDR_WARP_CHECK(Near(equal[index][channel], straight[index][channel], 2.0e-4));
}

[[nodiscard]] Rgb Bt709(const Rgb& nits)
{
    const auto narrow = ConvertBt2020ToBt709({nits[0], nits[1], nits[2]});
    return {narrow.red, narrow.green, narrow.blue};
}

// Through BT.709, by the published BT.709 to P3-D65 matrix rather than the shader's own.
[[nodiscard]] Rgb DisplayP3(const Rgb& nits)
{
    const auto narrow = Bt709(nits);
    return {0.822461968714362 * narrow[0] + 0.177538031285638 * narrow[1],
        0.033194198850962 * narrow[0] + 0.966805801149038 * narrow[1],
        0.017082630721120 * narrow[0] + 0.072397440663963 * narrow[1] + 0.910519928614917 * narrow[2]};
}

[[nodiscard]] double Minimum(const Rgb& color) { return std::min({color[0], color[1], color[2]}); }

// How many times a color's distance from the gray of its luminance the edge of the gamut
// whose channels these are lies from that gray; below 1 the color is outside it.
[[nodiscard]] double EdgeDistance(double luminance, const Rgb& channels)
{
    return luminance / (luminance - Minimum(channels));
}

// The smoothstep from 70% to 100% saturation of a scene color.
[[nodiscard]] double GamutGate(const Float4& scene)
{
    const Rgb color{scene.red, scene.green, scene.blue};
    if (Maximum(color) <= 0.0) return 0.0;
    const auto step = std::clamp((1.0 - Minimum(color) / Maximum(color) - 0.7) / 0.3, 0.0, 1.0);
    return step * step * (3.0 - 2.0 * step);
}

[[nodiscard]] double Bt709Luminance(const Rgb& color)
{
    return color[0] * 0.2126 + color[1] * 0.7152 + color[2] * 0.0722;
}

// The standard's chrominance plane: a linear BT.709 color's blue and red differences.
[[nodiscard]] std::array<double, 2> Chrominance(const Rgb& color)
{
    const auto luminance = Bt709Luminance(color);
    return {(color[2] - luminance) / 1.8556, (color[0] - luminance) / 1.5748};
}

// What turns a color of a BT.709 primary's hue, at the chroma and luminance of P3's own primary,
// onto that primary, for each unit by which its channel leads the other two.
[[nodiscard]] Rgb CornerTurn(std::size_t corner, const Rgb& p3Primary)
{
    Rgb primary{};
    primary[corner] = 1.0;
    const auto narrow = Chrominance(primary);
    const auto wide = Chrominance(p3Primary);
    const auto size = std::hypot(wide[0], wide[1]) / std::hypot(narrow[0], narrow[1]);
    const auto luminance = Bt709Luminance(p3Primary);
    const auto blue = luminance + 1.8556 * size * narrow[0];
    const auto red = luminance + 1.5748 * size * narrow[1];
    const Rgb start{red, (luminance - 0.2126 * red - 0.0722 * blue) / 0.7152, blue};
    const auto lead = start[corner] - std::max(start[(corner + 1) % 3], start[(corner + 2) % 3]);
    return {(p3Primary[0] - start[0]) / lead, (p3Primary[1] - start[1]) / lead, (p3Primary[2] - start[2]) / lead};
}

// A color with a share of the standard's whole turn, which red's lead gives, or green's, or red's
// lag toward cyan.
[[nodiscard]] Rgb TurnedColor(const Rgb& nits, double share)
{
    static const auto redTurn = CornerTurn(0, {1.2249401762805598, -0.0420569547096881, -0.0196375545903344});
    static const auto greenTurn = CornerTurn(1, {-0.2249401762805597, 1.0420569547096881, -0.0786360455506319});
    const auto color = Bt709(nits);
    const auto redLead = std::max(color[0] - std::max(color[1], color[2]), 0.0) -
        std::max(std::min(color[1], color[2]) - color[0], 0.0);
    const auto greenLead = std::max(color[1] - std::max(color[0], color[2]), 0.0);
    const auto shift = [&](std::size_t channel) {
        return redLead * redTurn[channel] + greenLead * greenTurn[channel];
    };
    const auto wide = ConvertBt709ToBt2020({shift(0), shift(1), shift(2)});
    return {nits[0] + share * wide.red, nits[1] + share * wide.green, nits[2] + share * wide.blue};
}

// The operator's own color stretched from its gray by the root of the summed inverse squares
// of the way from BT.709's edge to P3's and of the color's own way to the edge that the turn
// brings onto P3's. The turn grows from 7/8 of P3's edge to that one, and fades for colors past
// BT.709's edge until P3's. Then the color dims to the peak.
[[nodiscard]] Rgb ExpandedColor(const Float4& scene, const Rgb& own, double amount)
{
    const auto weight = amount * GamutGate(scene);
    const auto luminance = Luminance(own);
    if (weight <= 0.0 || luminance <= 0.0) return own;
    const auto edge = EdgeDistance(luminance, DisplayP3(own));
    const auto bt709Edge = EdgeDistance(luminance, Bt709(own));
    const auto wider = weight * (edge / bt709Edge - 1.0);
    if (edge <= 1.0 || wider <= 0.0) return own;
    const auto fade = std::min((1.0 - 1.0 / edge) / (1.0 / bt709Edge - 1.0 / edge), 1.0);
    const auto turned = TurnedColor(own, weight * fade);
    const auto room = EdgeDistance(luminance, DisplayP3(turned)) - 1.0;
    const auto stretch = 1.0 + 1.0 / std::sqrt(1.0 / (wider * wider) + 1.0 / (room * room));
    const auto turn = std::clamp((stretch / edge - 0.875) / ((1.0 + room) / edge - 0.875), 0.0, 1.0);
    Rgb expanded{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        expanded[channel] =
            std::max(luminance + (std::lerp(own[channel], turned[channel], turn) - luminance) * stretch, 0.0);
    const auto dim = std::min(1.0, std::max(double{kPeak}, Maximum(own)) / Maximum(expanded));
    for (auto& channel : expanded) channel *= dim;
    return expanded;
}

// One draw with Gamut Expansion, beside the operator's own colors.
struct ExpandedRow
{
    const char* name;
    const std::array<Float4, kWidth>& scene;
    const Row& own;
    const Row& result;
    double amount;
};

void CheckExpandedPixel(const ExpandedRow& row, std::size_t index)
{
    const auto& own = row.own[index];
    const auto& result = row.result[index];
    const auto expected = ExpandedColor(row.scene[index], own, row.amount);
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const bool matches = Near(result[channel], expected[channel], 2.0e-4);
        if (!matches) std::cerr << row.name << " Gamut Expansion: pixel=" << index << " channel=" << channel
                                << " actual=" << result[channel] << " expected=" << expected[channel] << '\n';
        FO4HDR_WARP_CHECK(matches);
    }
    const auto ceiling = std::max(double{kPeak}, Maximum(own));
    FO4HDR_WARP_CHECK(Maximum(result) <= ceiling * (1.0 + 1.0e-6));
    // Clipping the slightly negative BT.2020 blue of P3's red adds 3.1e-4 at most.
    if (Maximum(result) < 0.999 * ceiling) FO4HDR_WARP_CHECK(Near(Luminance(result), Luminance(own), 4.0e-4));
    if (Minimum(DisplayP3(own)) >= 0.0)
        FO4HDR_WARP_CHECK(Minimum(DisplayP3(result)) >= -2.0e-4 * Maximum(result) - 1.0e-3);
}

// Gamut Expansion acts on whatever Color Processing returns: a gray, black and a dull color
// keep every bit, and the others match its model, holding luminance under the peak and P3-D65,
// while some color leaves BT.709.
void VerifyGamutExpansion(const GradeSite& site, ProductionToneMapperAlgorithm algorithm, const char* name)
{
    for (const auto method : {ColorProcessingMethod::toneMapper, ColorProcessingMethod::maxRgb})
    {
        auto constants = SiteConstants(algorithm);
        SetColorProcessingLanes({.method = method}, constants);
        const auto own = Draw(site, kGamutColors, constants);
        for (const auto amount : {0.5F, 1.0F})
        {
            constants.gamutExpansion = amount;
            const auto result = Draw(site, kGamutColors, constants);
            FO4HDR_WARP_CHECK(std::ranges::equal(result | std::views::take(3), own | std::views::take(3)));
            for (std::size_t index = 0; index < kWidth; ++index)
                CheckExpandedPixel({name, kGamutColors, own, result, amount}, index);
            FO4HDR_WARP_CHECK(std::ranges::any_of(
                result, [](const Rgb& color) { return Minimum(Bt709(color)) < -0.01 * Maximum(color); }));
        }
    }
}

// The hues between BT.709's corners and lights at the peak match the model at 100%.
void VerifyGamutExpansionHues(const GradeSite& site, ProductionToneMapperAlgorithm algorithm, const char* name)
{
    for (const auto* scene : {&kEdgeHues, &kBrightLights})
    {
        auto constants = SiteConstants(algorithm);
        const auto own = Draw(site, *scene, constants);
        constants.gamutExpansion = 1.0F;
        const auto result = Draw(site, *scene, constants);
        for (std::size_t index = 0; index < kWidth; ++index)
            CheckExpandedPixel({name, *scene, own, result, 1.0}, index);
    }
}

// Neighboring greens near BT.709's edge, which turn the most, match the model and stay distinct
// at 100%: no step keeps less than a quarter of its size in Delta E ITP, where a hard limit at
// P3's edge leaves almost none.
void VerifyGamutExpansionSteps(const GradeSite& site, ProductionToneMapperAlgorithm algorithm, const char* name)
{
    auto constants = SiteConstants(algorithm);
    const auto own = Draw(site, kGreenSteps, constants);
    constants.gamutExpansion = 1.0F;
    const auto result = Draw(site, kGreenSteps, constants);
    for (std::size_t index = 0; index < kWidth; ++index)
        CheckExpandedPixel({name, kGreenSteps, own, result, 1.0}, index);
    const auto step = [](const Row& row, std::size_t index) {
        const auto color = [&row](std::size_t pixel) {
            return LinearRgb{std::max(row[pixel][0], 0.0), std::max(row[pixel][1], 0.0), std::max(row[pixel][2], 0.0)};
        };
        return DeltaEItpBt2020Nits(color(index), color(index + 1));
    };
    for (std::size_t index = 0; index + 1 < kWidth; ++index)
    {
        const bool distinct = step(result, index) >= 0.25 * step(own, index);
        if (!distinct) std::cerr << name << " Gamut Expansion step " << index << ": " << step(own, index) << " to "
                                 << step(result, index) << '\n';
        FO4HDR_WARP_CHECK(distinct);
    }
}

struct CurveCase
{
    const char* name;
    ToneCurveSettings settings;
    float fadeToBlack{};
};

// The model's curves on the operator's nits for a display with this peak.
[[nodiscard]] Rgb CurvedNits(const Rgb& own, const CurveCase& test, double peak)
{
    const auto narrow = Bt709(own);
    const auto scale = ToneCurveScale::UpTo(peak);
    auto curved = CurvedColor({narrow[0] / kWhite, narrow[1] / kWhite, narrow[2] / kWhite}, test.settings, scale);
    const auto black = CurvedColor({}, test.settings, scale);
    for (std::size_t channel = 0; channel < 3; ++channel) curved[channel] -= test.fadeToBlack * black[channel];
    const auto wide = ConvertBt709ToBt2020({curved[0], curved[1], curved[2]});
    Rgb result{std::max(wide.red, 0.0) * kWhite, std::max(wide.green, 0.0) * kWhite, std::max(wide.blue, 0.0) * kWhite};
    const double dim = std::min(1.0, peak / std::max(Maximum(result), 1.0e-6));
    for (auto& channel : result) channel *= dim;
    return result;
}

// Main curves alone and with the channels', lifted black, partial and whole fades, and a dusk between two full sets.
[[nodiscard]] std::vector<CurveCase> CurveCases()
{
    const auto contrast = CurveOf({{0.0, 0.0}, {25.0, 18.0}, {75.0, 80.0}, {100.0, 98.0}, {200.0, 170.0}});
    const auto lifted = CurveOf({{0.0, 12.0}, {60.0, 60.0}, {200.0, 190.0}});
    const auto raised = CurveOf({{0.0, 0.0}, {40.0, 55.0}, {200.0, 200.0}});
    const auto full = CurveOf({{0.0, 3.0}, {10.0, 8.0}, {30.0, 34.0}, {55.0, 50.0}, {80.0, 84.0}, {100.0, 100.0},
        {150.0, 140.0}, {200.0, 185.0}});
    const auto night = CurveOf({{0.0, 6.0}, {5.0, 9.0}, {20.0, 15.0}, {45.0, 40.0}, {70.0, 60.0}, {95.0, 90.0},
        {130.0, 120.0}, {200.0, 170.0}});
    return {{"main", {.curves = {contrast}}},
        {"main without saturation", {.curves = {contrast}, .saturationPercent = 0.0}},
        {"lifted", {.curves = {lifted}, .saturationPercent = 35.0}},
        {"red and blue", {.curves = {ToneCurve{}, raised, ToneCurve{}, lifted}}},
        {"all", {.curves = {contrast, lifted, raised, contrast}, .saturationPercent = 60.0}, 0.25F},
        {"faded out", {.curves = {lifted, raised, contrast, lifted}}, 1.0F},
        {"dusk", {.curves = {full, ToneCurve{}, ToneCurve{}, night}, .nightCurves = {night, lifted, ToneCurve{}, full},
            .nightShare = 0.375}, 0.25F}};
}

void CheckCurvedPixel(const CurveCase& test, const Rgb& result, const Rgb& expected)
{
    const bool matches = std::ranges::equal(
        result, expected, [](double actual, double wanted) { return Near(actual, wanted, 5.0e-4); });
    if (!matches) std::cerr << "Tone Curve, " << test.name << ": actual=" << result[0] << ' ' << result[1] << ' '
                            << result[2] << " expected=" << expected[0] << ' ' << expected[1] << ' ' << expected[2]
                            << '\n';
    FO4HDR_WARP_CHECK(matches);
}

// The curves match their model after what the pass makes without them, and no color passes the peak. Straight ones leave
// every bit, and so does Curve Saturation alone.
void CheckCurveCases(const GradeSite& site, const std::array<Float4, kWidth>& scene, OperatorConstants constants)
{
    const double peak = constants.displayPeakNits;
    const auto own = Draw(site, scene, constants);
    constants.toneCurve = ComputeToneCurveShaderConstants({.saturationPercent = 0.0}, peak);
    FO4HDR_WARP_CHECK(Draw(site, scene, constants) == own);
    for (const auto& test : CurveCases())
    {
        constants.toneCurve = ComputeToneCurveShaderConstants(test.settings, peak);
        constants.toneCurve.fadeToBlack = test.fadeToBlack;
        const auto result = Draw(site, scene, constants);
        for (std::size_t index = 0; index < kWidth; ++index)
        {
            CheckCurvedPixel(test, result[index], CurvedNits(own[index], test, peak));
            FO4HDR_WARP_CHECK(Maximum(result[index]) <= peak * (1.0 + 1.0e-6));
        }
    }
}

// The scene's black, which some operators leave just above none, ends a fade as dark as it began.
void CheckFadedBlack(const GradeSite& site, OperatorConstants constants)
{
    const auto own = Draw(site, kColors, constants);
    constants.toneCurve = ComputeToneCurveShaderConstants(
        {.curves = {CurveOf({{0.0, 12.0}, {60.0, 60.0}, {200.0, 190.0}})}}, constants.displayPeakNits);
    FO4HDR_WARP_CHECK(Maximum(Draw(site, kColors, constants)[6]) > 1.0);
    constants.toneCurve.fadeToBlack = 1.0F;
    FO4HDR_WARP_CHECK(Maximum(Draw(site, kColors, constants)[6]) < 3.0 * Maximum(own[6]) + 1.0e-3);
}

void VerifyToneCurve(const GradeSite& site, ProductionToneMapperAlgorithm algorithm)
{
    const auto plain = SiteConstants(algorithm);
    auto processed = plain;
    SetColorProcessingLanes({.method = ColorProcessingMethod::maxRgb}, processed);
    for (const auto* scene : {&kColors, &kBrightLights})
        for (const auto& constants : {plain, processed}) CheckCurveCases(site, *scene, constants);
    CheckFadedBlack(site, plain);
}

// On other displays the curves match their model too, and a point at 200% says where the peak itself goes.
void VerifyToneCurvePeaks(const GradeSite& site)
{
    constexpr std::array<Float4, kWidth> brightest{{{1.0e4F, 1.0e4F, 1.0e4F, 1.0F}}};
    for (const float peak : {400.0F, 2000.0F})
    {
        auto constants = SiteConstants(ProductionToneMapperAlgorithm::gt7, peak);
        CheckCurveCases(site, kColors, constants);
        FO4HDR_WARP_CHECK(Near(Maximum(Draw(site, brightest, constants)[0]), peak, 1.0e-3));
        const ToneCurveSettings settings{.curves = {CurveOf({{0.0, 0.0}, {100.0, 100.0}, {200.0, 150.0}})}};
        constants.toneCurve = ComputeToneCurveShaderConstants(settings, peak);
        const double wanted = kWhite * ToneCurveLight(ToneCurveScale::UpTo(peak).Level(150.0));
        const double shown = Maximum(Draw(site, brightest, constants)[0]);
        std::cout << "Tone Curve at " << peak << " nits: 200% to 150% shows " << shown << " nits, expected " << wanted << '\n';
        FO4HDR_WARP_CHECK(Near(shown, wanted, 2.0e-3));
    }
}

// Gamut Expansion comes last, so it keeps the luminance that the curve gives a color.
void VerifyToneCurveBeforeGamutExpansion(const GradeSite& site, ProductionToneMapperAlgorithm algorithm)
{
    auto constants = SiteConstants(algorithm);
    constants.toneCurve =
        ComputeToneCurveShaderConstants({.curves = {CurveOf({{0.0, 0.0}, {60.0, 40.0}, {200.0, 150.0}})}}, kPeak);
    const auto own = Draw(site, kGamutColors, constants);
    constants.gamutExpansion = 1.0F;
    const auto result = Draw(site, kGamutColors, constants);
    for (std::size_t index = 0; index < kWidth; ++index)
        CheckExpandedPixel({"Tone Curve and", kGamutColors, own, result, 1.0}, index);
}

}  // namespace

void VerifyColorProcessingSites(Device& device)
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
        const GradeSite lutSite{device, vertexShader.Get(), lut.Get(), pointSampler.Get(), lutSampler.Get(),
            table.srv.Get()};
        const GradeSite affineSite{device, vertexShader.Get(), affine.Get(), pointSampler.Get(), lutSampler.Get(),
            table.srv.Get()};
        VerifyLpmCrosstalk(lutSite, algorithm);
        if (algorithm == gt7) VerifyToneCurvePeaks(lutSite);
        for (const auto& site : {lutSite, affineSite})
        {
            VerifyColorProcessingMethods(site, algorithm, name);
            VerifyGamutExpansion(site, algorithm, name);
            VerifyGamutExpansionHues(site, algorithm, name);
            VerifyGamutExpansionSteps(site, algorithm, name);
            VerifyToneCurve(site, algorithm);
            VerifyToneCurveBeforeGamutExpansion(site, algorithm);
        }
    }
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
