// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/SceneLightResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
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

using Color = std::array<float, 3>;

// A pixel of the scene and what the game's composites made its surface from.
struct LitPixel
{
    Color scene{};
    Color albedo{};
    // What the paint gets, three times what the game's texture holds.
    Color light{};
    Color highlights{};
    Color emitted{};
    float depth{0.5F};
};
using LitRow = std::array<LitPixel, kPixels>;

// The surfaces the renderer binds with a draw.
struct SurfaceBinding
{
    LitRow pixels;
    // The scene's usual light in stops.
    float usualLight{};
    // Surface texels per pixel each way; the texels no pixel should read hold garbage.
    UINT scale{1};
    // Whether the renderer found the surfaces and measured their light.
    bool found{true};
};

// What a draw may change from the game's own.
struct DrawState
{
    Fade fade{};
    ToneMapConstants settings{0U, 1000.0F, 203.0F, 203.0F, 1.0F, 203.0F};
    // The material tag of every pixel, as the game's fourth G-buffer target stores it.
    float tag{1.0F};
    std::optional<SurfaceBinding> surfaces;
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
        std::array<Texture, kSceneSurfaceCount + 1> surfaces;
        ComPtr<ID3D11ShaderResourceView> light;
        if (state.surfaces) light = CreateSurfaces(*state.surfaces, surfaces);
        const auto& scene = state.surfaces ? surfaces.back() : scene_;
        std::array<ID3D11ShaderResourceView*, kSceneLightSlot + kToneMapStageSlots> resources{
            bloom_.srv.Get(), scene.srv.Get(), exposure_.srv.Get(), tag.srv.Get()};
        if (program.newLayout) std::swap(resources[0], resources[1]);
        if (light)
        {
            resources[kSceneLightSlot] = light.Get();
            resources[kSceneLightSlot + 1U] = surfaces[static_cast<std::size_t>(SceneSurface::depth)].srv.Get();
            for (std::size_t slot = 0; slot < 4U; ++slot) resources[12U + slot] = surfaces[slot].srv.Get();
        }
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
    [[nodiscard]] Texture Row(std::span<const Float4> pixels, UINT height = 1)
    {
        const auto width = static_cast<UINT>(pixels.size()) / height;
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), width * static_cast<UINT>(sizeof(Float4)), 0};
        return CreateSizedTexture(gpu_, {width, height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    // One value of each pixel at the texel its center falls in.
    template <class Get>
    [[nodiscard]] Texture Surface(const SurfaceBinding& binding, UINT scale, Get get)
    {
        std::vector<Float4> texels(std::size_t{kPixels} * scale * scale, Float4{50.0F, 50.0F, 50.0F, 50.0F});
        for (UINT x = 0; x < kPixels; ++x)
        {
            const Color value = get(binding.pixels[x]);
            texels[std::size_t{scale / 2U} * kPixels * scale + x * scale + scale / 2U] = {value[0], value[1], value[2], 1.0F};
        }
        return Row(texels, scale);
    }

    // The surfaces in SceneSurface's order, then the scene; returns the measured light, null when
    // the renderer found none.
    [[nodiscard]] ComPtr<ID3D11ShaderResourceView> CreateSurfaces(
        const SurfaceBinding& binding, std::array<Texture, kSceneSurfaceCount + 1>& textures)
    {
        const auto scale = binding.scale;
        textures = {Surface(binding, scale, [](const LitPixel& pixel) { return pixel.albedo; }),
            Surface(binding, scale, [](const LitPixel& pixel) {
                return Color{pixel.light[0] / 3.0F, pixel.light[1] / 3.0F, pixel.light[2] / 3.0F};
            }),
            Surface(binding, scale, [](const LitPixel& pixel) { return pixel.highlights; }),
            Surface(binding, scale, [](const LitPixel& pixel) { return pixel.emitted; }),
            Surface(binding, scale, [](const LitPixel& pixel) { return Color{pixel.depth, pixel.depth, pixel.depth}; }),
            Surface(binding, 1U, [](const LitPixel& pixel) { return pixel.scene; })};
        const auto texelsPerPixel = static_cast<float>(scale);
        return binding.found ? CreateMeasuredLight({binding.usualLight, texelsPerPixel, texelsPerPixel, 1.0F}) : nullptr;
    }

    [[nodiscard]] ComPtr<ID3D11ShaderResourceView> CreateMeasuredLight(const Float4& value)
    {
        constexpr UINT kStride = sizeof(Float4);
        const D3D11_BUFFER_DESC description{kStride, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0,
            D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, kStride};
        const D3D11_SUBRESOURCE_DATA data{&value, 0, 0};
        ComPtr<ID3D11Buffer> buffer;
        ComPtr<ID3D11ShaderResourceView> view;
        CheckHresult(gpu_.CreateBuffer(&description, &data, &buffer), "Create the measured light");
        CheckHresult(gpu_.CreateShaderResourceView(buffer.Get(), nullptr, &view), "View the measured light");
        return view;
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

// Lamp Brightness, Highlight Strength and Light Contrast as fractions from the default.
struct LightControls
{
    float lamps{};
    float highlights{};
    float contrast{};
};

[[nodiscard]] DrawState Controlled(const LitRow& pixels, const LightControls& controls)
{
    DrawState state;
    state.settings.surfaceControls = 1U;
    state.settings.lampBrightnessChange = controls.lamps;
    state.settings.highlightStrengthChange = controls.highlights;
    state.settings.lightContrast = controls.contrast;
    state.surfaces = SurfaceBinding{.pixels = pixels, .usualLight = std::log2(0.4F)};
    return state;
}

[[nodiscard]] double Largest(const std::array<double, 3>& color)
{
    return *std::ranges::max_element(color);
}

// The scene a pixel should show: what each control changes in its surface, by the share of the
// surface that shows through what the game drew over it.
[[nodiscard]] Color ControlledScene(const LitPixel& pixel, const LightControls& controls, double usualLight)
{
    std::array<double, 3> surface{};
    std::array<double, 3> change{};
    const double light = 0.2126 * pixel.light[0] + 0.7152 * pixel.light[1] + 0.0722 * pixel.light[2];
    const double level =
        std::clamp(std::pow(std::max(light, 1.0e-4) / std::exp2(usualLight), double{controls.contrast}), 0.25, 4.0);
    const double emits = pixel.depth < 1.0F ? 1.0 : 0.0;
    for (std::size_t channel = 0; channel < surface.size(); ++channel)
    {
        const double paint = double{pixel.albedo[channel]} * pixel.light[channel];
        const double emitted = emits * pixel.emitted[channel];
        surface[channel] = paint + pixel.highlights[channel] + emitted;
        change[channel] = controls.lamps * emitted + (level - 1.0) * paint +
            (level * (1.0 + controls.highlights) - 1.0) * pixel.highlights[channel];
    }
    const double shown = Largest({pixel.scene[0], pixel.scene[1], pixel.scene[2]});
    const double share = std::clamp(shown / std::max(Largest(surface), 1.0e-6), 0.0, 1.0);
    Color result{};
    for (std::size_t channel = 0; channel < result.size(); ++channel)
        result[channel] = static_cast<float>(pixel.scene[channel] + share * change[channel]);
    return result;
}

// A wall in even light, a lamp in the dark, metal, a spot brighter than the contrast's reach, a
// dark corner under it, the sky with a lamp of an earlier frame still in the texture, a wall half
// hidden in fog, and a lamp behind smoke darker than itself.
constexpr LitRow kLitRow{{
    {.scene = {0.25F, 0.2F, 0.1F}, .albedo = {0.5F, 0.4F, 0.2F}, .light = {0.5F, 0.5F, 0.5F}},
    {.scene = {1.01F, 0.81F, 0.31F}, .albedo = {0.1F, 0.1F, 0.1F}, .light = {0.1F, 0.1F, 0.1F},
        .emitted = {1.0F, 0.8F, 0.3F}},
    {.scene = {2.04F, 1.74F, 1.44F}, .albedo = {0.05F, 0.05F, 0.05F}, .light = {0.8F, 0.8F, 0.8F},
        .highlights = {2.0F, 1.7F, 1.4F}},
    {.scene = {4.0F, 3.0F, 2.0F}, .albedo = {0.5F, 0.375F, 0.25F}, .light = {8.0F, 8.0F, 8.0F}},
    {.scene = {0.002F, 0.002F, 0.004F}, .albedo = {0.4F, 0.4F, 0.4F}, .light = {0.005F, 0.005F, 0.01F}},
    {.scene = {3.0F, 3.5F, 5.0F}, .albedo = {0.9F, 0.9F, 0.9F}, .emitted = {1.0F, 0.1F, 0.1F}, .depth = 1.0F},
    {.scene = {0.7F, 0.72F, 0.75F}, .albedo = {0.8F, 0.8F, 0.8F}, .light = {0.5F, 0.5F, 0.5F}},
    {.scene = {0.3F, 0.1F, 0.1F}, .albedo = {0.1F, 0.1F, 0.1F}, .emitted = {1.0F, 0.2F, 0.2F}},
}};

[[nodiscard]] bool SamePixels(const std::vector<Float4>& first, const std::vector<Float4>& second)
{
    return std::ranges::equal(first, second, [](const Float4& a, const Float4& b) {
        return a.red == b.red && a.green == b.green && a.blue == b.blue;
    });
}

// The largest difference between two rows as a share of the second.
[[nodiscard]] double Difference(const std::vector<Float4>& actual, const std::vector<Float4>& expected)
{
    double worst{};
    const auto add = [&worst](float value, float reference) {
        worst = std::max(worst, std::abs(double{value} - reference) / std::max(std::abs(double{reference}), 1.0e-3));
    };
    for (std::size_t index = 0; index < actual.size(); ++index)
    {
        add(actual[index].red, expected[index].red);
        add(actual[index].green, expected[index].green);
        add(actual[index].blue, expected[index].blue);
    }
    return worst;
}

// Each control changes the picture as if the light itself had changed, in every tone map.
void CheckLightControls(SceneRow& row, const ToneMap& program, const LightControls& controls, UINT scale)
{
    auto state = Controlled(kLitRow, controls);
    state.surfaces->scale = scale;
    auto expected = kLitRow;
    for (auto& pixel : expected) pixel.scene = ControlledScene(pixel, controls, state.surfaces->usualLight);
    const auto error = Difference(row.Draw(program, state), row.Draw(program, {.surfaces = SurfaceBinding{expected}}));
    if (!(error <= 2.0e-4))
        std::cerr << program.name << " lamps " << controls.lamps << " highlights " << controls.highlights << " contrast "
                  << controls.contrast << ": off by " << error << '\n';
    FO4HDR_WARP_CHECK(error <= 2.0e-4);
}

void VerifyLightControls(Device& device)
{
    constexpr std::array kControls{LightControls{.lamps = 3.0F}, LightControls{.lamps = -1.0F},
        LightControls{.highlights = 2.0F}, LightControls{.highlights = -1.0F}, LightControls{.contrast = 1.0F},
        LightControls{.contrast = 0.35F}, LightControls{.contrast = -0.5F},
        LightControls{.lamps = 1.5F, .highlights = 0.5F, .contrast = 0.5F}};
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        for (const auto& controls : kControls) CheckLightControls(row, program, controls, 1U);
        CheckLightControls(row, program, kControls.back(), 3U);
    }
}

// Without surfaces, on water, and at every control's default the picture stays bit for bit the
// game's, and the sky keeps its color whatever the emitted light still holds there.
void VerifyLightControlsLeaveTheRest(Device& device)
{
    constexpr LightControls kStrong{.lamps = 3.0F, .highlights = 3.0F, .contrast = 1.0F};
    constexpr std::size_t kSky = 5;
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        const auto game = row.Draw(program, {.surfaces = SurfaceBinding{kLitRow}});
        FO4HDR_WARP_CHECK(SamePixels(row.Draw(program, Controlled(kLitRow, {})), game));
        auto missing = Controlled(kLitRow, kStrong);
        missing.surfaces->found = false;
        FO4HDR_WARP_CHECK(SamePixels(row.Draw(program, missing), game));
        const auto strong = row.Draw(program, Controlled(kLitRow, kStrong));
        FO4HDR_WARP_CHECK(strong[kSky].red == game[kSky].red && strong[kSky].blue == game[kSky].blue);
        for (const float water : {2.0F / 255.0F, 3.0F / 255.0F})
        {
            auto state = Controlled(kLitRow, kStrong);
            state.tag = water;
            FO4HDR_WARP_CHECK(SamePixels(row.Draw(program, state), game));
        }
    }
}

// A light that overflowed its format changes nothing beside its own pixel's channels, and never
// turns into NaN while only another control is used.
void VerifyOverflowedLight(Device& device)
{
    auto pixels = kLitRow;
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    pixels[2].highlights = {kInfinity, 1.7F, 1.4F};
    pixels[3].light = {kInfinity, 8.0F, 8.0F};
    SceneRow row(device);
    const auto programs = EveryToneMap(*device.device.Get());
    const auto shown = row.Draw(programs[0], Controlled(pixels, {.lamps = 1.0F}));
    for (const auto& pixel : shown)
        FO4HDR_WARP_CHECK(std::isfinite(pixel.red) && std::isfinite(pixel.green) && std::isfinite(pixel.blue));
}

// The measuring pass on a texture, one run after another.
class LightMeter
{
public:
    explicit LightMeter(Device& device) : device_(device), shader_(CreateShader(*device.device.Get(), generated::kSceneLightMeasureCs))
    {
        constexpr UINT kStride = sizeof(Float4);
        const D3D11_BUFFER_DESC description{kStride, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0,
            D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, kStride};
        constexpr Float4 kNone{};
        const D3D11_SUBRESOURCE_DATA data{&kNone, 0, 0};
        auto& gpu = *device.device.Get();
        CheckHresult(gpu.CreateBuffer(&description, &data, &light_), "Create the light meter");
        CheckHresult(gpu.CreateUnorderedAccessView(light_.Get(), nullptr, &output_), "View the light meter");
        auto staging = description;
        staging.Usage = D3D11_USAGE_STAGING;
        staging.BindFlags = 0;
        staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CheckHresult(gpu.CreateBuffer(&staging, nullptr, &staging_), "Create the light meter's readback");
    }

    [[nodiscard]] Float4 Measure(const Texture& diffuse, const SceneLightConstants& constants)
    {
        auto& context = *device_.context.Get();
        const auto buffer = CreateConstantBuffer(*device_.device.Get(), constants);
        context.CSSetShader(shader_.Get(), nullptr, 0);
        context.CSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        context.CSSetShaderResources(0, 1, diffuse.srv.GetAddressOf());
        context.CSSetUnorderedAccessViews(0, 1, output_.GetAddressOf(), nullptr);
        context.Dispatch(1, 1, 1);
        context.ClearState();
        context.CopyResource(staging_.Get(), light_.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(context.Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read the light meter");
        const auto value = *static_cast<const Float4*>(mapped.pData);
        context.Unmap(staging_.Get(), 0);
        return value;
    }

private:
    Device& device_;
    ComPtr<ID3D11ComputeShader> shader_;
    ComPtr<ID3D11Buffer> light_, staging_;
    ComPtr<ID3D11UnorderedAccessView> output_;
};

// The area whose every texel the pass reads once, in a larger texture as under dynamic resolution.
constexpr UINT kMeteredSide = 96, kMeterWidth = 110, kMeterHeight = 101;

template <class Get>
[[nodiscard]] Texture LightImage(Device& device, Get level)
{
    std::vector<Float4> texels(std::size_t{kMeterWidth} * kMeterHeight, Float4{900.0F, 900.0F, 900.0F, 1.0F});
    for (UINT y = 0; y < kMeteredSide; ++y)
        for (UINT x = 0; x < kMeteredSide; ++x)
        {
            const float value = level(x, y) / 3.0F;
            texels[std::size_t{y} * kMeterWidth + x] = {value, value, value, 1.0F};
        }
    const D3D11_SUBRESOURCE_DATA data{texels.data(), kMeterWidth * static_cast<UINT>(sizeof(Float4)), 0};
    return CreateSizedTexture(*device.device.Get(),
        {kMeterWidth, kMeterHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
}

// Light over eight stops with unlit rows and a few columns of broken values.
[[nodiscard]] float MixedLight(UINT x, UINT y)
{
    if (y > 60U) return 0.002F;
    constexpr std::array kBroken{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), -1.0F};
    if (x < kBroken.size()) return kBroken[x];
    return 0.01F * std::exp2(static_cast<float>(x) * 0.08F + static_cast<float>(y) * 0.01F);
}

// The mean in stops over its lit texels.
[[nodiscard]] double MeanMixedLight()
{
    double sum{};
    double count{};
    for (UINT index = 0; index < kMeteredSide * kMeteredSide; ++index)
    {
        const double level = MixedLight(index % kMeteredSide, index / kMeteredSide);
        const bool lit = std::isfinite(level) && level > 0.003;
        sum += lit ? std::log2(level) : 0.0;
        count += lit ? 1.0 : 0.0;
    }
    return sum / count;
}

// The usual light is the mean in stops over lit surfaces: unlit ones, broken values and the texture
// outside the drawn area do not count. It follows a change by its share of time, and stays where
// nothing is lit.
void VerifySceneLightMeasure(Device& device)
{
    const SceneLightConstants fresh{.region = {kMeteredSide, kMeteredSide}, .scale = {0.5F, 0.75F}};
    const auto picture = LightImage(device, MixedLight);
    LightMeter meter(device);
    const auto first = meter.Measure(picture, fresh);
    FO4HDR_WARP_CHECK(std::abs(first.red - MeanMixedLight()) <= 1.0e-3);
    FO4HDR_WARP_CHECK(first.green == 0.5F && first.blue == 0.75F && first.alpha == 1.0F);

    auto quarter = fresh;
    quarter.blend = 0.25F;
    const auto brighter = LightImage(device, [](UINT, UINT) { return 4.0F; });
    const auto second = meter.Measure(brighter, quarter);
    FO4HDR_WARP_CHECK(std::abs(second.red - (0.75 * first.red + 0.25 * 2.0)) <= 1.0e-3);

    const auto dark = LightImage(device, [](UINT x, UINT y) { return y == 0U && x < 40U ? 1.0F : 0.0F; });
    FO4HDR_WARP_CHECK(std::abs(meter.Measure(dark, quarter).red - second.red) <= 1.0e-6F);
    LightMeter unlit(device);
    FO4HDR_WARP_CHECK(std::abs(unlit.Measure(dark, fresh).red - std::log2(0.18F)) <= 1.0e-5F);
}

}  // namespace

void VerifySceneLight(Device& device)
{
    VerifyFadeFollowsTheGame(device);
    VerifyFadeEnds(device);
    VerifyPipBoyBrightness(device);
    VerifyLightControls(device);
    VerifyLightControlsLeaveTheRest(device);
    VerifyOverflowedLight(device);
    VerifySceneLightMeasure(device);
    VerifySceneLightContext(device);
    std::cout << "Scene light: the image-space fade, Pip-Boy Brightness, the light controls, their measured light and hooked draws checked\n";
}

}  // namespace fo4hdr::tests::gpu
