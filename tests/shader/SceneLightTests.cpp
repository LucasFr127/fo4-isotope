// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string_view>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// Scene light from black to the brightest a clear sky reaches, one gray pixel each.
constexpr std::array<float, 8> kLevels{0.0F, 0.02F, 0.18F, 0.5F, 1.0F, 2.0F, 4.0F, 8.0F};
constexpr UINT kPixels = static_cast<UINT>(kLevels.size());

struct ToneMap
{
    std::string_view name;
    ComPtr<ID3D11PixelShader> shader;
    // New A and New B read the scene at t0 and bloom at t1.
    bool newLayout{};
};

struct Fade
{
    std::array<float, 3> color{};
    float amount{};
};

// What a draw may change from the game's own.
struct DrawState
{
    Fade fade{};
    ToneMapConstants settings{0U, 1000.0F, 203.0F, 203.0F, 1.0F, 203.0F};
    // The material tag of every pixel, as the game's fourth G-buffer target stores it.
    float tag{1.0F};
};
constexpr float kPipBoyScreen = 4.0F / 255.0F;

// Draws a row of pixels through a tone map at exposure 1, without bloom or a scene filter.
class SceneRow
{
public:
    explicit SceneRow(Device& device) : gpu_(*device.device.Get()), context_(*device.context.Get())
    {
        std::array<Float4, kPixels> pixels{};
        std::ranges::transform(kLevels, pixels.begin(), [](float level) { return Float4{level, level, level, 1.0F}; });
        scene_ = Row(pixels);
        constexpr Float4 kMeasured{0.18F - 0.001F, 0.0F, 0.0F, 1.0F};
        exposure_ = Single(kMeasured);
        bloom_ = Single({});
    }

    [[nodiscard]] std::vector<Float4> Draw(const ToneMap& program, const DrawState& state)
    {
        const auto& fade = state.fade;
        ImageSpaceConstantsWithFinalAffine game{};
        game.values[1] = {1.0F, 1.0F, 0.18F, 0.02F};
        game.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        game.values[4] = {1.0F, 1.0F, 1.0F, 1.0F};
        game.values[5] = {fade.color[0], fade.color[1], fade.color[2], fade.amount};
        const auto imageSpace = CreateConstantBuffer(gpu_, game);
        const auto toneMap = CreateConstantBuffer(gpu_, state.settings);
        const auto tag = Single({0.0F, 0.0F, 0.0F, state.tag});
        std::array<ID3D11ShaderResourceView*, 4> resources{
            bloom_.srv.Get(), scene_.srv.Get(), exposure_.srv.Get(), tag.srv.Get()};
        if (program.newLayout) std::swap(resources[0], resources[1]);
        const std::array samplers{sampler_.Get(), sampler_.Get(), sampler_.Get(), sampler_.Get()};
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kPixels), 1.0F, 0.0F, 1.0F};
        context_.IASetInputLayout(nullptr);
        context_.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_.RSSetViewports(1, &viewport);
        context_.VSSetShader(vertex_.Get(), nullptr, 0);
        context_.PSSetShader(program.shader.Get(), nullptr, 0);
        context_.PSSetConstantBuffers(2, 1, imageSpace.GetAddressOf());
        context_.PSSetConstantBuffers(13, 1, toneMap.GetAddressOf());
        context_.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
        context_.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        context_.OMSetRenderTargets(1, output_.rtv.GetAddressOf(), nullptr);
        context_.Draw(3, 0);
        context_.ClearState();
        return ReadTexels<Float4>(context_, output_.texture.Get(), {kPixels, 1U});
    }

private:
    [[nodiscard]] Texture Row(const std::array<Float4, kPixels>& pixels)
    {
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), sizeof(pixels), 0};
        return CreateSizedTexture(gpu_, {kPixels, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    [[nodiscard]] Texture Single(const Float4& pixel)
    {
        const D3D11_SUBRESOURCE_DATA data{&pixel, sizeof(pixel), 0};
        return CreateSizedTexture(gpu_, {1U, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    ID3D11Device& gpu_;
    ID3D11DeviceContext& context_;
    Texture scene_, exposure_, bloom_;
    Texture output_{CreateSizedTexture(gpu_,
        {kPixels, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET})};
    ComPtr<ID3D11VertexShader> vertex_{CreateVertexShader(gpu_, generated::test::kFullscreenVs)};
    ComPtr<ID3D11SamplerState> sampler_{CreateClampPointSampler(gpu_)};
};

[[nodiscard]] std::array<ToneMap, 8> EveryToneMap(ID3D11Device& gpu)
{
    return {{{"ToneMapA", CreatePixelShader(gpu, generated::kToneMapA)},
        {"ToneMapB", CreatePixelShader(gpu, generated::kToneMapB)},
        {"ToneMapNewA", CreatePixelShader(gpu, generated::kToneMapNewA), true},
        {"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB), true},
        {"ToneMapASdr", CreatePixelShader(gpu, generated::kToneMapASdr)},
        {"ToneMapBSdr", CreatePixelShader(gpu, generated::kToneMapBSdr)},
        {"ToneMapNewASdr", CreatePixelShader(gpu, generated::kToneMapNewASdr), true},
        {"ToneMapNewBSdr", CreatePixelShader(gpu, generated::kToneMapNewBSdr), true}}};
}

[[nodiscard]] std::array<ToneMap, 2> FadePrograms(ID3D11Device& gpu)
{
    return {{{"ToneMapB", CreatePixelShader(gpu, generated::kToneMapB)},
        {"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB), true}}};
}

// The game's curve at the toe most ImageSpaces share, 1 at a scene light of 5.6.
[[nodiscard]] double GameCurve(double x)
{
    constexpr double kToe = 0.02;
    const auto curve = [](double value) {
        const double square = 0.6 * value * value;
        return (square + 0.1 * value + 0.2 * kToe) / (square + value + 0.06) - kToe / 0.3;
    };
    return curve(x) / curve(5.6);
}

struct FadeCase
{
    Fade fade;
    // How far, in stops, the change may be from the change the game's own picture makes.
    double tolerance;
};

void CheckFade(SceneRow& row, const ToneMap& program, const FadeCase& test)
{
    const auto pixels = row.Draw(program, {.fade = test.fade});
    // Black has no change to compare in stops.
    for (std::size_t index = 1; index < kLevels.size(); ++index)
    {
        const double level = kLevels[index];
        const double shown = GameCurve(level);
        const double faded = shown + test.fade.amount * (test.fade.color[0] - shown);
        const double error = std::abs(std::log2(pixels[index].red / level) - std::log2(faded / shown));
        if (!(error <= test.tolerance))
            std::cerr << program.name << " fade " << test.fade.amount << " at " << level << ": off by " << error
                      << " stops\n";
        FO4HDR_WARP_CHECK(error <= test.tolerance);
    }
}

// A flash changes every level as it does in the game's picture, where white is as bright as the
// screen gets, so a bright sky never darkens. A fade to black only dims.
void VerifyFadeFollowsTheGame(Device& device)
{
    constexpr std::array<float, 3> kWhite{1.0F, 1.0F, 1.0F};
    constexpr std::array kCases{FadeCase{{kWhite, 0.10F}, 0.02}, FadeCase{{kWhite, 0.39F}, 0.08},
        FadeCase{{kWhite, 0.47F}, 0.14}, FadeCase{{{}, 0.5F}, 1.0e-4}, FadeCase{{{}, 0.9F}, 1.0e-4}};
    SceneRow row(device);
    for (const auto& program : FadePrograms(*device.device.Get()))
        for (const auto& test : kCases) CheckFade(row, program, test);
}

// A whole fade is one even color, a colored one keeps its color, black light takes part, and
// without a fade the scene stays as it is.
void VerifyFadeEnds(Device& device)
{
    constexpr std::array<float, 3> kTeleport{0.26F, 0.65F, 0.70F};
    SceneRow row(device);
    for (const auto& program : FadePrograms(*device.device.Get()))
    {
        const auto whole = row.Draw(program, {.fade = {kTeleport, 1.0F}});
        const auto none = row.Draw(program, {.fade = {kTeleport, 0.0F}});
        const auto part = row.Draw(program, {.fade = {kTeleport, 0.5F}});
        for (std::size_t index = 0; index < kLevels.size(); ++index)
        {
            const std::array channels{whole[index].red, whole[index].green, whole[index].blue};
            for (std::size_t channel = 0; channel < channels.size(); ++channel)
                FO4HDR_WARP_CHECK(std::abs(channels[channel] - kTeleport[channel]) <= 1.0e-5F);
            FO4HDR_WARP_CHECK(std::abs(none[index].red - kLevels[index]) <= 1.0e-5F * std::max(kLevels[index], 1.0F));
            FO4HDR_WARP_CHECK(std::isfinite(part[index].red) && part[index].blue > part[index].red);
        }
        FO4HDR_WARP_CHECK(part[0].green > 0.5F * kTeleport[1]);
    }
}

// Pip-Boy Brightness scales the pixels tagged as its screen, which take nothing else the tone
// map does, and no other pixel.
void VerifyPipBoyBrightness(Device& device)
{
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        const auto world = row.Draw(program, {});
        for (const float change : {-0.75F, 0.0F, 1.5F, 3.0F})
        {
            DrawState state;
            state.settings.pipBoyBrightnessChange = change;
            const auto others = row.Draw(program, state);
            state.tag = kPipBoyScreen;
            const auto screen = row.Draw(program, state);
            for (std::size_t index = 0; index < kLevels.size(); ++index)
            {
                FO4HDR_WARP_CHECK(screen[index].red == kLevels[index] * (1.0F + change));
                FO4HDR_WARP_CHECK(others[index].red == world[index].red);
            }
        }
    }
}

}  // namespace

void VerifySceneLight(Device& device)
{
    VerifyFadeFollowsTheGame(device);
    VerifyFadeEnds(device);
    VerifyPipBoyBrightness(device);
    std::cout << "Scene light: the image-space fade and Pip-Boy Brightness checked\n";
}

}  // namespace fo4hdr::tests::gpu
