// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderPixels.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>

namespace fo4hdr::tests::gpu {
namespace {

using Row = std::array<Float4, kWidth>;

// cb2 as the game fills it: c0.y range and c0.z start, c1.x the blend's own strength and
// c1.w the far-plane mask, c2.yzw the depth to distance terms, c3.zw the blur's UV scale.
struct DepthOfFieldConstants
{
    std::array<std::array<float, 4>, 4> registers{};
};
static_assert(sizeof(DepthOfFieldConstants) == 64);

// Distance 1 / (1 - depth) from 1 to 5 ramps the blend over this row; depth 1 is the far plane.
constexpr std::array<float, kWidth> kDepths{0.0F, 0.25F, 0.5F, 0.6F, 0.75F, 0.8F, 0.9F, 1.0F};
constexpr Float4 kSharp{1.0F, 0.5F, 0.25F, 1.0F};
constexpr Float4 kBlur{0.05F, 2.0F, 8.0F, 1.0F};

struct Case
{
    float strength;
    bool farMask;
    float change;
};

[[nodiscard]] DepthOfFieldConstants Constants(const Case& test)
{
    DepthOfFieldConstants constants;
    constants.registers[0] = {0.0F, 4.0F, 1.0F, 0.0F};
    constants.registers[1] = {test.strength, 0.0F, 0.0F, test.farMask ? 1.0F : 0.0F};
    constants.registers[2] = {0.0F, 0.0F, 1.0F, 1.0F};
    constants.registers[3] = {0.0F, 0.0F, 1.0F, 1.0F};
    return constants;
}

// The replacement's blend for one depth: the game's own, scaled by the strength, stopping
// at the blurred image or at the game's blend where that passes it.
[[nodiscard]] double Weight(const Case& test, float depth)
{
    const auto inverseDepth = 1.0 - depth;
    const auto distance = 1.0 / inverseDepth;
    auto amount = test.strength * std::clamp((distance - 1.0) / 4.0, 0.0, 1.0);
    if (test.farMask && !(inverseDepth > 9.99999975e-06)) amount = 0.0;
    return std::min(amount * (1.0 + test.change), std::max(amount, 1.0));
}

[[nodiscard]] Row Draw(Device& device, const Case& test)
{
    auto& gpu = *device.device.Get();
    Row sharp{}, blur{}, depth{};
    sharp.fill(kSharp);
    blur.fill(kBlur);
    for (std::size_t index = 0; index < kWidth; ++index) depth[index] = {kDepths[index], 0.0F, 0.0F, 1.0F};
    const auto texture = [&gpu](const Row& pixels) {
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), static_cast<UINT>(sizeof(pixels)), 0};
        return CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data);
    };
    auto render = texture(sharp), blurred = texture(blur), depths = texture(depth);
    auto output = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const auto shader = CreatePixelShader(gpu, generated::kGameDepthOfField);
    const auto vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    const auto sampler = CreateClampPointSampler(gpu);
    const auto cb2 = CreateConstantBuffer(gpu, Constants(test));
    ToneMapConstants settings{};
    settings.distanceBlurChange = test.change;
    const auto b13 = CreateConstantBuffer(gpu, settings);
    ID3D11ShaderResourceView* resources[]{render.srv.Get(), blurred.srv.Get(), depths.srv.Get()};
    ID3D11SamplerState* samplers[]{sampler.Get(), sampler.Get(), sampler.Get()};
    ID3D11RenderTargetView* targets[]{output.rtv.Get()};
    DrawFullscreen(*device.context.Get(),
        {vertexShader.Get(), shader.Get(), cb2.Get(), b13.Get(), resources, 3, samplers, 3, targets, 1});
    device.context->CopyResource(output.staging.Get(), output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map game depth of field output");
    Row result{};
    std::memcpy(result.data(), mapped.pData, sizeof(result));
    device.context->Unmap(output.staging.Get(), 0);
    return result;
}

[[nodiscard]] std::array<float, 3> Rgb(const Float4& pixel) { return {pixel.red, pixel.green, pixel.blue}; }

// Each pixel matches the blend of the sharp and blurred samples by its weight and, where
// the game's own blend stays between the two images, stays between them too.
void CheckCase(Device& device, const Case& test, const char* name)
{
    const auto row = Draw(device, test);
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto weight = Weight(test, kDepths[index]);
        const auto actual = Rgb(row[index]), sharp = Rgb(kSharp), blur = Rgb(kBlur);
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto expected = sharp[channel] + (blur[channel] - sharp[channel]) * weight;
            const bool matches = std::abs(actual[channel] - expected) <= 1.0e-5 + 1.0e-5 * std::abs(expected);
            const auto [low, high] = std::minmax(sharp[channel], blur[channel]);
            const bool inside = test.strength > 1.0F || (actual[channel] >= low && actual[channel] <= high);
            if (!matches || !inside) std::cerr << name << ": pixel=" << index << " channel=" << channel
                                               << " actual=" << actual[channel] << " expected=" << expected << '\n';
            FO4HDR_WARP_CHECK(matches && inside);
        }
    }
}

}  // namespace

// The game depth of field replacement: at 100% the game's own blend, at 0% the sharp
// image, and at 200% twice the blend, which stops at the blurred image unless the game's
// own blend passes it; the far plane stays sharp under its mask.
void VerifyGameDepthOfField(Device& device)
{
    CheckCase(device, {1.0F, false, 0.0F}, "100%");
    CheckCase(device, {1.0F, false, -1.0F}, "0%");
    CheckCase(device, {1.0F, false, 1.0F}, "200%");
    CheckCase(device, {0.4F, false, 0.5F}, "150% of a weak blend");
    CheckCase(device, {1.5F, false, 1.0F}, "200% of a blend past the blur");
    CheckCase(device, {1.0F, true, 0.0F}, "100% with the far-plane mask");
    CheckCase(device, {1.0F, true, 1.0F}, "200% with the far-plane mask");
    // 0% returns the sharp image exactly.
    const auto none = Draw(device, {1.0F, false, -1.0F});
    FO4HDR_WARP_CHECK(std::ranges::all_of(none, [](const Float4& pixel) {
        return pixel.red == kSharp.red && pixel.green == kSharp.green && pixel.blue == kSharp.blue;
    }));
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
