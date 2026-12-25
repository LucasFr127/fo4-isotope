// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Light = std::array<double, 4>;
using Pass = RenoDxShaderPass;

struct Picture
{
    Extent size{};
    std::vector<Light> texels;

    [[nodiscard]] const Light& Texel(double x, double y) const
    {
        const auto column = static_cast<std::size_t>(std::clamp(x, 0.0, size[0] - 1.0));
        const auto row = static_cast<std::size_t>(std::clamp(y, 0.0, size[1] - 1.0));
        return texels[row * size[0] + column];
    }
    [[nodiscard]] Light& At(UINT x, UINT y) { return texels[std::size_t{y} * size[0] + x]; }
};

// A mean that weighs light by 1 / (1.4 + its brightest channel), and alpha by its share alone.
struct Mean
{
    Light sum{};
    double total{};

    void Add(const Light& light, double share)
    {
        const double weight = share / (1.4 + std::max({light[0], light[1], light[2], 0.0}));
        for (std::size_t channel = 0; channel < 3; ++channel) sum[channel] += weight * light[channel];
        sum[3] += share * light[3];
        total += weight;
    }
    [[nodiscard]] Light Result() const { return {sum[0] / total, sum[1] / total, sum[2] / total, sum[3]}; }
};

template <class Value>
[[nodiscard]] Picture MakePicture(Extent size, Value value)
{
    Picture picture{size, {}};
    for (UINT y = 0; y < size[1]; ++y)
        for (UINT x = 0; x < size[0]; ++x) picture.texels.push_back(value(x, y));
    return picture;
}

// Registers of cb2 as the game fills them.
using Registers = std::array<std::array<float, 4>, 17>;

// Four samples between texels, each a diagonal texel from the middle of the four by four.
constexpr std::array<std::array<double, 2>, 4> kCorners{{{-1.0, -1.0}, {1.0, -1.0}, {-1.0, 1.0}, {1.0, 1.0}}};
constexpr float kAlpha{0.25F};

[[nodiscard]] Registers DownsampleRegisters(Extent source, double share)
{
    Registers registers{};
    registers[4] = {static_cast<float>(share), static_cast<float>(share), 0.0F, 0.0F};
    registers[7] = {1.0F / source[0], 1.0F / source[1], kAlpha, 0.0F};
    for (std::size_t index = 0; index < kCorners.size(); ++index)
        registers[8 + index] = {
            static_cast<float>(kCorners[index][0]), static_cast<float>(kCorners[index][1]), 0.25F, 0.0F};
    return registers;
}

// What a sample of the game reads between texels, each texel weighed by itself. One that is no number is dark.
void AddSample(Mean& mean, const Picture& source, std::array<double, 2> place)
{
    const double left = std::floor(place[0]), top = std::floor(place[1]);
    for (const double down : {0.0, 1.0})
        for (const double right : {0.0, 1.0})
        {
            auto light = source.Texel(left + right, top + down);
            std::ranges::replace_if(light, [](double channel) { return !std::isfinite(channel); }, 0.0);
            const double across = std::abs(1.0 - right - (place[0] - left));
            mean.Add(light, 0.25 * across * std::abs(1.0 - down - (place[1] - top)));
        }
}

[[nodiscard]] Picture DownsampleModel(const Picture& source, Extent size, double share)
{
    return MakePicture(size, [&](UINT x, UINT y) {
        Mean mean;
        for (const auto& corner : kCorners)
            AddSample(mean, source, {((x + 0.5) / size[0] * source.size[0] + corner[0]) * share - 0.5,
                ((y + 0.5) / size[1] * source.size[1] + corner[1]) * share - 0.5});
        auto light = mean.Result();
        light[3] = kAlpha;
        return light;
    });
}

// The game's blur of this radius in texels: a Gaussian of half that width, cut there.
[[nodiscard]] std::vector<double> GaussianWeights(int radius)
{
    std::vector<double> weights;
    for (int step = -radius; step <= radius; ++step)
        weights.push_back(std::exp(-2.0 * step * step / (radius * radius)));
    const double sum = std::accumulate(weights.begin(), weights.end(), 0.0);
    for (auto& weight : weights) weight /= sum;
    return weights;
}

[[nodiscard]] Registers BlurRegisters(Extent size, int radius, bool rows)
{
    Registers registers{};
    const auto weights = GaussianWeights(radius);
    for (int step = -radius; step <= radius; ++step)
    {
        const auto index = static_cast<std::size_t>(step + radius);
        const auto offset = static_cast<float>(step) / size[rows ? 0U : 1U];
        registers[2 + index] = {rows ? offset : 0.0F, rows ? 0.0F : offset, static_cast<float>(weights[index]), 0.0F};
    }
    return registers;
}

[[nodiscard]] Picture BlurModel(const Picture& source, int radius, bool rows)
{
    const auto weights = GaussianWeights(radius);
    return MakePicture(source.size, [&](UINT x, UINT y) {
        Mean mean;
        for (int step = -radius; step <= radius; ++step)
            mean.Add(source.Texel(rows ? double(x) + step : x, rows ? y : double(y) + step),
                weights[static_cast<std::size_t>(step + radius)]);
        return mean.Result();
    });
}

// One averaging step: its program, what it makes and the game's constants for it.
struct Step
{
    std::span<const std::byte> bytecode;
    Extent size;
    Registers registers;
};

[[nodiscard]] Picture Run(Device& device, const Picture& source, const Step& step)
{
    const auto& [bytecode, size, registers] = step;
    auto& gpu = *device.device.Get();
    std::vector<Float4> texels;
    for (const auto& light : source.texels)
        texels.push_back({static_cast<float>(light[0]), static_cast<float>(light[1]), static_cast<float>(light[2]),
            static_cast<float>(light[3])});
    const D3D11_SUBRESOURCE_DATA data{texels.data(), source.size[0] * static_cast<UINT>(sizeof(Float4)), 0};
    const auto input = CreateSizedTexture(
        gpu, {source.size[0], source.size[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    auto output =
        CreateSizedTexture(gpu, {size[0], size[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
    ComPtr<ID3D11PixelShader> shader;
    CheckHresult(gpu.CreatePixelShader(bytecode.data(), bytecode.size(), nullptr, &shader), "Create scene blur program");
    const auto vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    const auto constants = CreateConstantBuffer(gpu, registers);
    const auto sampler = CreateClampLinearSampler(gpu);
    auto& context = *device.context.Get();
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(size[0]), static_cast<float>(size[1]), 0.0F, 1.0F};
    context.RSSetViewports(1, &viewport);
    context.OMSetRenderTargets(1, output.rtv.GetAddressOf(), nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(vertexShader.Get(), nullptr, 0);
    context.PSSetShader(shader.Get(), nullptr, 0);
    context.PSSetConstantBuffers(2, 1, constants.GetAddressOf());
    context.PSSetShaderResources(0, 1, input.srv.GetAddressOf());
    context.PSSetSamplers(0, 1, sampler.GetAddressOf());
    context.Draw(3, 0);
    context.ClearState();
    Picture result{size, {}};
    for (const auto& pixel : ReadTexturePixels<std::array<float, 4>>(device, output))
        result.texels.push_back({pixel[0], pixel[1], pixel[2], pixel[3]});
    return result;
}

[[nodiscard]] bool Matches(const Picture& actual, const Picture& expected, std::string_view name)
{
    double worst{};
    for (std::size_t index = 0; index < expected.texels.size(); ++index)
        for (std::size_t channel = 0; channel < 4; ++channel)
        {
            const double wanted = expected.texels[index][channel];
            const double error = std::abs(actual.texels[index][channel] - wanted) / (0.01 + std::abs(wanted));
            // An error that is no number counts too.
            if (!(error <= worst)) worst = error;
        }
    if (worst < 2.0e-3) return true;
    std::cerr << name << " differs from its model by " << worst << '\n';
    return false;
}

struct Average
{
    Pass pass;
    std::span<const std::byte> bytecode;
    ComPtr<ID3D11PixelShader> ReplacementShaderSet::*program;
    // In texels, or 0 for the quarter-size one.
    int radius;
};
const std::array kAverages{
    Average{Pass::sceneDownsample, generated::kSceneDownsample, &ReplacementShaderSet::sceneDownsample, 0},
    Average{Pass::sceneBlur3, generated::kSceneBlur3, &ReplacementShaderSet::sceneBlur3, 1},
    Average{Pass::sceneBlur5, generated::kSceneBlur5, &ReplacementShaderSet::sceneBlur5, 2},
    Average{Pass::sceneBlur7, generated::kSceneBlur7, &ReplacementShaderSet::sceneBlur7, 3},
    Average{Pass::sceneBlur9, generated::kSceneBlur9, &ReplacementShaderSet::sceneBlur9, 4},
    Average{Pass::sceneBlur11, generated::kSceneBlur11, &ReplacementShaderSet::sceneBlur11, 5},
    Average{Pass::sceneBlur13, generated::kSceneBlur13, &ReplacementShaderSet::sceneBlur13, 6},
    Average{Pass::sceneBlur15, generated::kSceneBlur15, &ReplacementShaderSet::sceneBlur15, 7}};

// Scene light from dark to far above white, with texels that are no number, infinite or below zero.
void VerifyAverages(Device& device)
{
    std::mt19937 random(7);
    std::uniform_real_distribution<double> stops(-8.0, 10.0);
    auto scene = MakePicture({64U, 48U}, [&](UINT, UINT) {
        const double light = std::exp2(stops(random));
        return Light{light, 0.5 * light, 0.1 * light, 0.5};
    });
    scene.At(9, 9) = {std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0, 1.0};
    scene.At(20, 9) = {1.0, std::numeric_limits<double>::infinity(), 1.0, 1.0};
    scene.At(33, 17) = {-3.0, -2.0, -4.0, 1.0};
    // A quarter, one that does not divide evenly, and a picture that covers three quarters of its texture.
    for (const auto& [size, share] : {std::pair{Extent{16U, 12U}, 1.0}, std::pair{Extent{15U, 11U}, 1.0},
             std::pair{Extent{12U, 9U}, 0.75}})
        FO4HDR_WARP_CHECK(Matches(
            Run(device, scene, {generated::kSceneDownsample, size, DownsampleRegisters(scene.size, share)}),
            DownsampleModel(scene, size, share), "Scene downsample"));
    const auto quarter = DownsampleModel(scene, {16U, 12U}, 1.0);
    for (const auto& blur : std::span{kAverages}.subspan<1>())
        for (const bool rows : {false, true})
            FO4HDR_WARP_CHECK(Matches(
                Run(device, quarter, {blur.bytecode, quarter.size, BlurRegisters(quarter.size, blur.radius, rows)}),
                BlurModel(quarter, blur.radius, rows), "Scene blur"));
    // An even picture stays as bright as it is.
    const auto even = MakePicture({64U, 48U}, [](UINT, UINT) { return Light{40.0, 20.0, 4.0, 1.0}; });
    const auto still =
        Run(device, even, {generated::kSceneDownsample, {16U, 12U}, DownsampleRegisters(even.size, 1.0)});
    FO4HDR_WARP_CHECK(std::ranges::all_of(still.texels, [](const Light& light) {
        return std::abs(light[0] - 40.0) < 1.0e-3 && std::abs(light[2] - 4.0) < 1.0e-3;
    }));
}

// The light a glint adds to the blurred picture, in the scale the averages use, and its brightest texel.
struct Spot
{
    double light{};
    double peak{};
};

[[nodiscard]] Spot BlurredGlint(Device& device, UINT size, UINT x, UINT y)
{
    constexpr double kGround{0.05};
    auto scene = MakePicture({96U, 96U}, [](UINT, UINT) { return Light{kGround, kGround, kGround, 1.0}; });
    for (UINT down = 0; down < size; ++down)
        for (UINT right = 0; right < size; ++right) scene.At(44U + x + right, 44U + y + down) = {1000.0, 1000.0, 1000.0, 1.0};
    auto picture = Run(device, scene, {generated::kSceneDownsample, {24U, 24U}, DownsampleRegisters(scene.size, 1.0)});
    for (const bool rows : {false, true})
        picture = Run(device, picture, {generated::kSceneBlur5, picture.size, BlurRegisters(picture.size, 2, rows)});
    const auto scale = [](double light) { return light / (1.0 + light / 1.4); };
    Spot spot;
    for (const auto& light : picture.texels)
    {
        spot.light += scale(light[0]) - scale(kGround);
        spot.peak = std::max(spot.peak, light[0]);
    }
    return spot;
}

// A glint 1000 times as bright as white adds a dim spot, as in the game, whose curve ends at white. The spot keeps its light
// wherever the glint falls in the quarter grid, so it does not blink as the glint moves.
void VerifyGlints(Device& device)
{
    FO4HDR_WARP_CHECK(BlurredGlint(device, 1U, 0U, 0U).peak < 0.08);
    for (const UINT size : {1U, 4U, 6U})
    {
        const double light = BlurredGlint(device, size, 0U, 0U).light;
        for (const auto& [x, y] : {std::pair{1U, 0U}, std::pair{2U, 3U}, std::pair{3U, 1U}})
            FO4HDR_WARP_CHECK(std::abs(BlurredGlint(device, size, x, y).light / light - 1.0) < 0.01);
    }
}

// Binds stand-ins for the game's shaders in a hooked context whose HDR replacements are ready.
struct SceneBlurFixture : SharedPresentationContextFixture
{
    explicit SceneBlurFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        for (const auto& average : kAverages)
            CheckHresult(device.device->CreatePixelShader(average.bytecode.data(), average.bytecode.size(), nullptr,
                (g_replacements.*average.program).ReleaseAndGetAddressOf()), "Create average program");
        NextFrame();
    }
    ~SceneBlurFixture() { ResetShaderRegistry(); }
    SceneBlurFixture(const SceneBlurFixture&) = delete;
    SceneBlurFixture& operator=(const SceneBlurFixture&) = delete;

    static void NextFrame() { g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), ++g_frame); }

    // Whether the average's own program takes the place of the game's shader, which otherwise is no pass at all.
    [[nodiscard]] bool Replaces(const Average& average)
    {
        ResetShaderRegistry();
        auto* shader = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(average.pass)}.Register(S_OK, &shader);
        device.context->PSSetShader(shader, nullptr, 0);
        ComPtr<ID3D11PixelShader> bound;
        device.context->PSGetShader(&bound, nullptr, nullptr);
        const bool replaced = bound.Get() == (g_replacements.*average.program).Get();
        FO4HDR_WARP_CHECK(replaced || bound.Get() == shader);
        FO4HDR_WARP_CHECK(record->currentPassKnown == replaced && record->currentReplacementActive == replaced);
        return replaced;
    }
};

void VerifyWhereAveragesRun(Device& device)
{
    SceneBlurFixture fixture(device);
    const auto all = [&](bool replaced) {
        return std::ranges::all_of(
            kAverages, [&](const Average& average) { return fixture.Replaces(average) == replaced; });
    };
    // Bloom and the light meter come before the tone map, the menus' blurs after the LUT.
    FO4HDR_WARP_CHECK(all(false));
    g_heartbeat.Observe(Pass::toneMapNewA);
    FO4HDR_WARP_CHECK(all(true));
    g_heartbeat.Observe(Pass::lut);
    FO4HDR_WARP_CHECK(all(false));
    SceneBlurFixture::NextFrame();
    FO4HDR_WARP_CHECK(all(false));
    // One that the UI draws inside power armor's scope does not end it.
    g_armor.armorEncodedActive = true;
    (void)fixture.Replaces(kAverages.front());
    FO4HDR_WARP_CHECK(std::exchange(g_armor.armorEncodedActive, false));
}

}  // namespace

void VerifySceneBlur(Device& device)
{
    VerifyAverages(device);
    VerifyGlints(device);
    auto native = CreateNativeContextDevice(device);
    VerifyWhereAveragesRun(native);
    CheckDebugMessages(device);
    std::cout << "Scene blur: every average against its model, glints steady, and only between tone map and LUT\n";
}

}  // namespace fo4hdr::tests::gpu
