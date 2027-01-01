// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "OperatorConstants.hpp"
#include "ShaderTestSuite.hpp"
#include "ToneMapPrograms.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/SceneLightResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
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
// The row is the top one of a picture this high.
constexpr UINT kPictureRows = 4;

// The surfaces the renderer binds with a draw.
struct SurfaceBinding
{
    LitRow pixels;
    // The scene's usual light in stops.
    float usualLight{};
    // Surface texels per pixel each way, and the depth's where they differ; the texels no pixel should read hold
    // garbage.
    UINT scale{1};
    std::optional<UINT> depthScale;
    // Whether the renderer found the surfaces and measured their light.
    bool found{true};
    // Whether the game drew its fog apart from its composites, and whether that fog had a limit on what bright
    // surfaces resist it by.
    bool fogApart{}, fogLimited{};
    // The share of the light and highlights that the game's lamp pass wrote.
    float tiledShare{};
    // Whether the light textures hold the light times the paint, as on Community Shaders' True PBR surfaces.
    bool lightHoldsPaint{};
    // Auto White Balance's gains.
    Color balance{1.0F, 1.0F, 1.0F};
};

// The game's frame constants up to the last its composites' fog reads.
using FrameConstants = std::array<Float4, 47>;

// What a draw may change from the game's own.
struct DrawState
{
    Fade fade{};
    ToneMapConstants settings{0U, 1000.0F, 203.0F, 203.0F, 1.0F, 203.0F};
    // The material tag of every pixel, as the game's fourth G-buffer target stores it.
    float tag{1.0F};
    std::optional<SurfaceBinding> surfaces;
    // None leaves their slot empty.
    std::optional<FrameConstants> frame;
    // The light that Halation's film layers get back at every pixel, or none for a draw without it.
    std::optional<std::array<float, 2>> halationLight;
};
constexpr float kPipBoyScreen = 4.0F / 255.0F;

// What the measuring pass keeps: the level, Auto White Balance's gains and the light's color, which end in a
// pixel's width and height as shares of the picture, and the depth's scale with the lamp pass's mark.
using MeasuredValues = std::array<Float4, kSceneLightValues>;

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
        std::array<ID3D11ShaderResourceView*, kTiledLightSlot + kTiledLightSlots> resources{
            bloom_.srv.Get(), scene.srv.Get(), exposure_.srv.Get(), tag.srv.Get()};
        if (program.newLayout) std::swap(resources[0], resources[1]);
        if (light)
        {
            resources[kSceneLightSlot] = light.Get();
            resources[kSceneLightSlot + 1U] = surfaces[static_cast<std::size_t>(SceneSurface::depth)].srv.Get();
            for (std::size_t slot = 0; slot < 4U; ++slot) resources[12U + slot] = surfaces[slot].srv.Get();
            for (std::size_t slot = 0; slot < kTiledLightSlots; ++slot)
                resources[kTiledLightSlot + slot] =
                    surfaces[static_cast<std::size_t>(SceneSurface::tiledDiffuse) + slot].srv.Get();
        }
        const auto halation = HalationLight(state.halationLight);
        resources[kHalationSlot] = halation.srv.Get();
        const std::array samplers{sampler_.Get(), sampler_.Get(), sampler_.Get(), sampler_.Get(), sampler_.Get()};
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kPixels), 1.0F, 0.0F, 1.0F};
        context_.IASetInputLayout(nullptr);
        context_.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_.RSSetViewports(1, &viewport);
        context_.VSSetShader(vertex_.Get(), nullptr, 0);
        context_.PSSetShader(program.shader.Get(), nullptr, 0);
        context_.PSSetConstantBuffers(2, 1, imageSpace.GetAddressOf());
        context_.PSSetConstantBuffers(13, 1, toneMap.GetAddressOf());
        const auto frame = state.frame ? CreateConstantBuffer(gpu_, *state.frame) : nullptr;
        context_.PSSetConstantBuffers(12, 1, frame.GetAddressOf());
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

    // At the corners of two guide blocks.
    [[nodiscard]] Texture HalationLight(const std::optional<std::array<float, 2>>& light)
    {
        if (!light) return {};
        const std::array points{*light, *light, *light, *light, *light, *light};
        const D3D11_SUBRESOURCE_DATA data{points.data(), 3U * sizeof(*light), 0};
        return CreateSizedTexture(gpu_, {3U, 2U, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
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
        const auto depthScale = binding.depthScale.value_or(scale);
        const float tiled = binding.tiledShare;
        const auto times = [](const Color& color, float share) {
            return Color{color[0] * share, color[1] * share, color[2] * share};
        };
        const auto light = [times, painted = binding.lightHoldsPaint](float share) {
            return [=](const LitPixel& pixel) {
                auto stored = times(pixel.light, share / 3.0F);
                if (painted) std::ranges::transform(stored, pixel.albedo, stored.begin(), std::multiplies{});
                return stored;
            };
        };
        const auto highlights = [times](float share) {
            return [times, share](const LitPixel& pixel) { return times(pixel.highlights, share); };
        };
        textures = {Surface(binding, scale, [](const LitPixel& pixel) { return pixel.albedo; }),
            Surface(binding, scale, light(1.0F - tiled)), Surface(binding, scale, highlights(1.0F - tiled)),
            Surface(binding, scale, [](const LitPixel& pixel) { return pixel.emitted; }),
            Surface(binding, depthScale,
                [](const LitPixel& pixel) { return Color{pixel.depth, pixel.depth, pixel.depth}; }),
            Surface(binding, scale, light(tiled)), Surface(binding, scale, highlights(tiled)), Texture{},
            Surface(binding, 1U, [](const LitPixel& pixel) { return pixel.scene; })};
        const auto texelsPerPixel = static_cast<float>(scale);
        const float fog = (binding.fogApart ? 2.0F : 1.0F) * (binding.fogLimited ? -1.0F : 1.0F);
        const MeasuredValues values{
            Float4{binding.usualLight, texelsPerPixel, texelsPerPixel, fog},
            Float4{binding.balance[0], binding.balance[1], binding.balance[2], 1.0F / (texelsPerPixel * kPixels)},
            Float4{1.0F, 1.0F, 1.0F, 1.0F / (texelsPerPixel * kPictureRows)},
            Float4{static_cast<float>(depthScale), static_cast<float>(depthScale), tiled > 0.0F ? 1.0F : 0.0F, 0.0F}};
        return binding.found ? CreateMeasuredLight(values) : nullptr;
    }

    [[nodiscard]] ComPtr<ID3D11ShaderResourceView> CreateMeasuredLight(const MeasuredValues& values)
    {
        constexpr UINT kStride = sizeof(Float4);
        const D3D11_BUFFER_DESC description{sizeof(values), D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0,
            D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, kStride};
        const D3D11_SUBRESOURCE_DATA data{values.data(), 0, 0};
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
    state.settings.surfaceControls = kSurfaceLights;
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
        result[channel] = static_cast<float>(std::max(pixel.scene[channel] + share * change[channel], 0.0));
    return result;
}

// A wall in even light, a lamp in the dark, metal, a spot brighter than the contrast's reach, a
// dark corner under it, the sky with a lamp of an earlier frame still in the texture, a wall half
// hidden in fog, and a red lamp behind blue smoke darker than itself.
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
    {.scene = {0.28F, 0.18F, 0.41F}, .albedo = {0.1F, 0.1F, 0.1F}, .emitted = {1.0F, 0.1F, 0.05F}},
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
        // The light of the game's lamp pass counts like the rest.
        auto state = Controlled(kLitRow, kControls.back());
        const auto whole = row.Draw(program, state);
        state.surfaces->tiledShare = 0.75F;
        FO4HDR_WARP_CHECK(Difference(row.Draw(program, state), whole) <= 1.0e-5);
    }
}

// A surface whose light comes with its paint in it takes the change that the same one of the game's takes. Metal, which
// has no paint, keeps its highlights under Light Contrast.
void VerifyLightThatHoldsPaint(Device& device)
{
    constexpr LightControls kControls{.lamps = 1.5F, .highlights = 0.5F, .contrast = 0.5F};
    constexpr Color kGlint{1.0F, 0.8F, 0.6F};
    LitRow metal{};
    for (auto& pixel : metal) pixel = {.scene = kGlint, .light = {0.02F, 0.02F, 0.02F}, .highlights = kGlint};
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        auto state = Controlled(kLitRow, kControls);
        const auto game = row.Draw(program, state);
        for (const float tag : {128.0F, 129.0F, 130.0F, 131.0F})
        {
            state.tag = tag / 255.0F;
            state.surfaces->lightHoldsPaint = true;
            FO4HDR_WARP_CHECK(Difference(row.Draw(program, state), game) <= 2.0e-4);
        }
        auto bare = Controlled(metal, {.contrast = 1.0F});
        bare.tag = 128.0F / 255.0F;
        bare.surfaces->lightHoldsPaint = true;
        FO4HDR_WARP_CHECK(Difference(row.Draw(program, bare), row.Draw(program, {.surfaces = SurfaceBinding{metal}})) <= 1.0e-5);
    }
}

// The film without its anti-halation layer, whose layers give up the most.
void AddStrongestHalation(DrawState& state, const std::array<float, 2>& light)
{
    HdrSettings settings;
    settings.halation = settings.antiHalationLayerRemoved = true;
    const auto film = ComputeHalationShaderConstants(settings).value();
    const auto lane = [](const std::array<float, 4>& value) {
        return Float4{value[0], value[1], value[2], value[3]};
    };
    state.settings.halationRedLayer = lane(film.redLayer);
    state.settings.halationGreenLayer = lane(film.greenLayer);
    state.settings.halationRedReturn = lane(film.redReturn);
    state.settings.halationGreenReturn = lane(film.greenReturn);
    state.halationLight = light;
}

// With Halation, a lamp the light controls dim gives up a share of the light it still shows, so it keeps its
// color: in the dark, the picture is that of a scene lit so. Light from brighter surroundings adds what it adds
// without the controls.
void CheckHalationOfControlledLight(SceneRow& row, const ToneMap& program, const LightControls& controls)
{
    auto dark = Controlled(kLitRow, controls);
    auto lit = kLitRow;
    for (auto& pixel : lit) pixel.scene = ControlledScene(pixel, controls, dark.surfaces->usualLight);
    AddStrongestHalation(dark, {0.0F, 0.0F});
    DrawState expected{.surfaces = SurfaceBinding{lit}};
    AddStrongestHalation(expected, {0.0F, 0.0F});
    const auto error = Difference(row.Draw(program, dark), row.Draw(program, expected));
    if (!(error <= 2.0e-4))
        std::cerr << program.name << " Halation with lamps " << controls.lamps << " highlights " << controls.highlights
                  << " contrast " << controls.contrast << ": off by " << error << '\n';
    FO4HDR_WARP_CHECK(error <= 2.0e-4);
}

// What light that comes back adds to each pixel of a draw.
[[nodiscard]] std::vector<Float4> AddedByHalation(SceneRow& row, const ToneMap& program, DrawState state)
{
    const auto without = row.Draw(program, state);
    AddStrongestHalation(state, {20.0F, 20.0F});
    auto added = row.Draw(program, state);
    for (std::size_t index = 0; index < added.size(); ++index)
        added[index] = {added[index].red - without[index].red, added[index].green - without[index].green,
            added[index].blue - without[index].blue, 1.0F};
    return added;
}

void VerifyHalationOfControlledLight(Device& device)
{
    constexpr std::array kControls{LightControls{}, LightControls{.lamps = -0.75F}, LightControls{.lamps = -1.0F},
        LightControls{.lamps = 1.0F}, LightControls{.highlights = -1.0F}, LightControls{.contrast = -0.5F}};
    SceneRow row(device);
    const auto programs = EveryToneMap(*device.device.Get());
    for (const auto& program : programs)
        for (const auto& controls : kControls) CheckHalationOfControlledLight(row, program, controls);
    // Tone map A writes scene light, so what it adds can be compared.
    const auto plain = AddedByHalation(row, programs[0], {});
    const auto dimmed = AddedByHalation(row, programs[0], Controlled(kLitRow, kControls[1]));
    const auto undimmed = AddedByHalation(row, programs[0], Controlled(kLitRow, kControls[0]));
    FO4HDR_WARP_CHECK(plain[0].red > 1.0F && Difference(dimmed, undimmed) <= 1.0e-3);
}

using Rgb = std::array<double, 3>;

// A weather's distance fog, in game units.
struct DistanceFog
{
    double nearEnd{};
    double farEnd{};
    double exponent{1.0};
    // The most it hides over the first three quarters of its range.
    double most{1.0};
    // How much of it is left up high.
    double highShare{1.0};
};

constexpr double kNearPlane = 15.0, kFarPlane = 300'000.0, kHalfWidth = 0.84, kHalfHeight = 0.47, kCameraHeight = 100.0;
constexpr Rgb kLowFogNear{0.03, 0.05, 0.08}, kHighFogNear{0.02, 0.02, 0.03}, kLowFogFar{0.15, 0.25, 0.4},
    kHighFogFar{0.3, 0.2, 0.1};
// The heights where the high fog begins and is whole, at the fog's near and far end.
constexpr std::array<double, 2> kHighNear{300.0, 1500.0}, kHighFar{500.0, 2500.0};

[[nodiscard]] FrameConstants FogConstants(const DistanceFog& fog)
{
    const auto lane = [](double value) { return static_cast<float>(value); };
    const auto color = [lane](const Rgb& rgb, double last) {
        return Float4{lane(rgb[0]), lane(rgb[1]), lane(rgb[2]), lane(last)};
    };
    FrameConstants frame{};
    // The camera looks ahead, level.
    frame[14] = {0.0F, 1.0F, 0.0F, 0.0F};
    frame[35] = {0.0F, 0.0F, lane(kCameraHeight), 0.0F};
    frame[20] = {lane(kHalfWidth), 0.0F, 0.0F, 0.0F};
    frame[21] = {0.0F, lane(kHalfHeight), 0.0F, 0.0F};
    frame[22] = {0.0F, 0.0F, 0.0F, 1.0F};
    frame[23] = {0.0F, 0.0F, lane(1.0 / kFarPlane - 1.0 / kNearPlane), lane(1.0 / kNearPlane)};
    const double range = fog.farEnd - fog.nearEnd;
    frame[41] = {lane(1.0 / range), 0.0F, lane(fog.nearEnd / range), 0.0F};
    frame[42] = color(kLowFogNear, fog.exponent);
    frame[43] = color(kHighFogNear, fog.most);
    frame[44] = color(kLowFogFar, fog.highShare);
    frame[45] = color(kHighFogFar, 0.0);
    const double nearRise = 1.0 / (kHighNear[1] - kHighNear[0]);
    const double farRise = 1.0 / (kHighFar[1] - kHighFar[0]);
    frame[46] = {lane(nearRise), lane(farRise), lane(kHighNear[0] * nearRise), lane(kHighFar[0] * farRise)};
    return frame;
}

// The game's depth of a surface so far ahead, whose first hundredth is the first person's.
[[nodiscard]] float DepthAt(double ahead)
{
    const double projected = (1.0 / kNearPlane - 1.0 / ahead) / (1.0 / kNearPlane - 1.0 / kFarPlane);
    return static_cast<float>((projected + 0.01) / 1.01);
}

// How far ahead each pixel's surface is.
constexpr std::array<double, kPixels> kAhead{100.0, 700.0, 1500.0, 1800.0, 2200.0, 3000.0, 3500.0, 5500.0};

// The fog at a pixel of the row by the game's formula.
struct PixelFog
{
    Rgb color{};
    double amount{};
    // Below the weather's most, bright surfaces resist it.
    bool resisted{};
};

[[nodiscard]] PixelFog FogAt(const DistanceFog& fog, UINT column)
{
    const auto rise = [](double value, const std::array<double, 2>& ends) {
        return std::clamp((value - ends[0]) / (ends[1] - ends[0]), 0.0, 1.0);
    };
    const double ahead = kAhead[column];
    const double aside = kHalfWidth * ahead * (2.0 * (column + 0.5) / kPixels - 1.0);
    const double up = kHalfHeight * ahead * (1.0 - 1.0 / kPictureRows);
    const double way = rise(std::hypot(aside, up, ahead), {fog.nearEnd, fog.farEnd});
    const double high = std::lerp(rise(kCameraHeight + up, kHighNear), rise(kCameraHeight + up, kHighFar), way);
    const double most = way > 0.75 ? std::lerp(fog.most, 1.0, 4.0 * (way - 0.75)) : fog.most;
    const double whole = std::min(most, std::pow(way, fog.exponent));
    PixelFog result{.amount = whole * std::lerp(1.0, fog.highShare, high) * std::min(way / 0.015, 1.0)};
    result.resisted = result.amount < fog.most;
    for (std::size_t channel = 0; channel < result.color.size(); ++channel)
        result.color[channel] = std::lerp(std::lerp(kLowFogNear[channel], kLowFogFar[channel], whole),
            std::lerp(kHighFogNear[channel], kHighFogFar[channel], whole), high);
    return result;
}

// A surface's light with the light itself changed as the controls ask, and the mean the fog reads of it.
struct Relit
{
    Rgb surface{};
    double mean{};
};

[[nodiscard]] Relit ChangeLight(const LitPixel& pixel, const LightControls& controls, bool fogApart)
{
    const double light = 0.2126 * pixel.light[0] + 0.7152 * pixel.light[1] + 0.0722 * pixel.light[2];
    const double level = std::clamp(std::pow(light / 0.4, double{controls.contrast}), 0.25, 4.0);
    Relit result{};
    for (std::size_t channel = 0; channel < result.surface.size(); ++channel)
    {
        const double highlight = level * (1.0 + controls.highlights) * pixel.highlights[channel];
        const double rest = level * pixel.albedo[channel] * pixel.light[channel] +
            (1.0 + controls.lamps) * pixel.emitted[channel];
        result.surface[channel] = rest + highlight;
        result.mean += (rest + (fogApart ? 0.0 : highlight)) / 3.0;
    }
    return result;
}

// A near wall, one in the shade, a lamp on a dark wall, metal in the sun, a sunlit wall, a dim corner, a far
// lamp and far metal that mirrors the sun.
constexpr LitRow kFoggedRow{{
    {.albedo = {0.5F, 0.4F, 0.2F}, .light = {0.5F, 0.5F, 0.5F}},
    {.albedo = {0.4F, 0.4F, 0.4F}, .light = {0.1F, 0.1F, 0.12F}},
    {.albedo = {0.1F, 0.1F, 0.1F}, .light = {0.2F, 0.2F, 0.2F}, .emitted = {1.0F, 0.8F, 0.3F}},
    {.albedo = {0.05F, 0.05F, 0.05F}, .light = {0.6F, 0.6F, 0.6F}, .highlights = {2.0F, 1.7F, 1.4F}},
    {.albedo = {0.5F, 0.5F, 0.45F}, .light = {1.1F, 1.0F, 0.9F}},
    {.albedo = {0.3F, 0.3F, 0.3F}, .light = {0.05F, 0.05F, 0.05F}},
    {.albedo = {0.1F, 0.1F, 0.1F}, .light = {0.1F, 0.1F, 0.1F}, .emitted = {1.0F, 0.1F, 0.05F}},
    {.albedo = {0.4F, 0.4F, 0.4F}, .light = {0.8F, 0.8F, 0.8F}, .highlights = {6.0F, 4.5F, 2.0F}},
}};

struct FogCase
{
    DistanceFog fog;
    bool fogApart{};
    UINT scale{1};
    // Whether the composites count no surface's mean for more than 2.
    bool limited{};
    // The depth's own scale, where an upscaler redrew it.
    std::optional<UINT> depthScale;
};

// The composites' picture of these surfaces in the fog with their light changed. Past a mean of 1 a surface
// brightens with distance; the controls add nothing to that.
[[nodiscard]] LitRow RowInFog(const FogCase& test, const LightControls& controls)
{
    const auto& fog = test.fog;
    const bool fogApart = test.fogApart;
    const double meanLimit = test.limited ? 2.0 : std::numeric_limits<double>::infinity();
    auto pixels = kFoggedRow;
    for (UINT column = 0; column < kPixels; ++column)
    {
        auto& pixel = pixels[column];
        const auto [surface, whole] = ChangeLight(pixel, controls, fogApart);
        const double mean = std::min(whole, meanLimit);
        const double limit = std::max(std::min(ChangeLight(pixel, {}, fogApart).mean, meanLimit), 1.0);
        const auto shown = FogAt(fog, column);
        for (std::size_t channel = 0; channel < surface.size(); ++channel)
        {
            const double resisting = shown.resisted ? std::min(mean, limit) * (mean - shown.color[channel]) : 0.0;
            pixel.scene[channel] = static_cast<float>(
                std::lerp(surface[channel], shown.color[channel] + resisting, shown.amount));
        }
        pixel.depth = DepthAt(kAhead[column]);
    }
    return pixels;
}

void CheckLightControlsInFog(SceneRow& row, const ToneMap& program, const FogCase& test)
{
    constexpr std::array kControls{LightControls{.lamps = -1.0F}, LightControls{.lamps = 2.0F},
        LightControls{.highlights = -1.0F}, LightControls{.highlights = 2.0F}, LightControls{.contrast = 1.0F},
        LightControls{.contrast = -0.5F}};
    for (const auto& controls : kControls)
    {
        auto state = Controlled(RowInFog(test, {}), controls);
        state.surfaces->scale = test.scale;
        state.surfaces->depthScale = test.depthScale;
        state.surfaces->fogApart = test.fogApart;
        state.surfaces->fogLimited = test.limited;
        state.frame = FogConstants(test.fog);
        const SurfaceBinding changed{RowInFog(test, controls)};
        const auto error = Difference(row.Draw(program, state), row.Draw(program, {.surfaces = changed}));
        if (!(error <= 1.0e-3))
            std::cerr << program.name << " in fog to " << test.fog.farEnd << (test.limited ? " with a limit" : "")
                      << ", lamps " << controls.lamps << " highlights " << controls.highlights << " contrast "
                      << controls.contrast << ": off by " << error << '\n';
        FO4HDR_WARP_CHECK(error <= 1.0e-3);
    }
}

// In the game's distance fog, drawn by its composites or apart from them, the controls change the picture as
// if the light behind the fog had changed. Where the fog hides everything the picture stays bit for bit the
// game's.
void VerifyLightControlsInFog(Device& device)
{
    constexpr DistanceFog kMist{0.0, 6000.0, 0.6, 0.85, 0.5};
    constexpr std::array kCases{FogCase{kMist}, FogCase{kMist, true}, FogCase{kMist, false, 3U},
        FogCase{{400.0, 250'000.0, 0.3, 0.95, 1.0}}, FogCase{{100.0, 2500.0, 1.0, 1.0, 1.0}},
        FogCase{kMist, false, 1U, true}, FogCase{kMist, true, 1U, true}, FogCase{kMist, false, 3U, false, 1U}};
    constexpr LightControls kStrong{.lamps = 3.0F, .highlights = 3.0F, .contrast = 1.0F};
    constexpr DistanceFog kWall{0.0, 50.0};
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        for (const auto& test : kCases) CheckLightControlsInFog(row, program, test);
        auto hidden = Controlled(RowInFog({kWall}, {}), kStrong);
        hidden.frame = FogConstants(kWall);
        const auto game = row.Draw(program, {.surfaces = hidden.surfaces});
        FO4HDR_WARP_CHECK(SamePixels(row.Draw(program, hidden), game));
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
    pixels[6].emitted = {kInfinity, 1.0F, 1.0F};
    SceneRow row(device);
    const auto programs = EveryToneMap(*device.device.Get());
    const auto shown = row.Draw(programs[0], Controlled(pixels, {.lamps = 1.0F}));
    for (const auto& pixel : shown)
        FO4HDR_WARP_CHECK(std::isfinite(pixel.red) && std::isfinite(pixel.green) && std::isfinite(pixel.blue));
}

// The game's mist leaves a pixel here and there that is no number. No setting may show one, or an infinite
// one, as light: at 65504 the game's distance blur would spread it into a white square.
void VerifyBrokenPixelsStayDark(Device& device)
{
    constexpr float kNoNumber = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    auto pixels = kLitRow;
    for (auto& pixel : pixels) pixel.scene = {0.2F, 0.2F, 0.2F};
    pixels[0].scene = {kNoNumber, kNoNumber, kNoNumber};
    pixels[1].scene[1] = kNoNumber;
    pixels[2].scene = {kInfinity, kInfinity, kInfinity};
    pixels[3].scene[0] = kInfinity;
    pixels[4].scene = {-kInfinity, -kInfinity, -kInfinity};
    const auto dark = [](const Float4& pixel) {
        return std::ranges::none_of(
            std::array{pixel.red, pixel.green, pixel.blue}, [](float channel) { return channel > 1.0F; });
    };
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
        for (const std::uint32_t controls : {0U, kSurfaceWhiteBalance, kSurfaceLights, kSurfaceLights | kSurfaceWhiteBalance})
        {
            auto state = Controlled(pixels, {.lamps = 1.0F, .contrast = 0.5F});
            state.settings.surfaceControls = controls;
            state.surfaces->balance = {1.2F, 1.0F, 0.8F};
            const auto shown = row.Draw(program, state);
            for (std::size_t index = 0; index < 5U; ++index)
            {
                if (!dark(shown[index]))
                    std::cerr << program.name << " controls " << controls << ": broken pixel " << index << " shows "
                              << shown[index].green << '\n';
                FO4HDR_WARP_CHECK(dark(shown[index]));
            }
        }
}

// As in SceneSurface.
struct PaintedSurface
{
    Texture albedo, material;
};

// The measuring pass on a texture, one run after another.
class LightMeter
{
public:
    explicit LightMeter(Device& device) : device_(device), shader_(CreateShader(*device.device.Get(), generated::kSceneLightMeasureCs))
    {
        constexpr UINT kStride = sizeof(Float4);
        const D3D11_BUFFER_DESC description{sizeof(MeasuredValues), D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0,
            D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, kStride};
        constexpr MeasuredValues kNone{};
        const D3D11_SUBRESOURCE_DATA data{kNone.data(), 0, 0};
        auto& gpu = *device.device.Get();
        CheckHresult(gpu.CreateBuffer(&description, &data, &light_), "Create the light meter");
        CheckHresult(gpu.CreateUnorderedAccessView(light_.Get(), nullptr, &output_), "View the light meter");
        auto staging = description;
        staging.Usage = D3D11_USAGE_STAGING;
        staging.BindFlags = 0;
        staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CheckHresult(gpu.CreateBuffer(&staging, nullptr, &staging_), "Create the light meter's readback");
    }

    // tiled: the light of the game's lamp pass, in a frame with one.
    [[nodiscard]] MeasuredValues Measure(const Texture& diffuse, const SceneLightConstants& constants,
        const Texture& tiled = {}, const PaintedSurface& painted = {})
    {
        auto& context = *device_.context.Get();
        const auto buffer = CreateConstantBuffer(*device_.device.Get(), constants);
        context.CSSetShader(shader_.Get(), nullptr, 0);
        context.CSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        const std::array inputs{diffuse.srv.Get(), tiled.srv.Get(),
            painted.albedo.srv.Get(), painted.material.srv.Get()};
        context.CSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context.CSSetUnorderedAccessViews(0, 1, output_.GetAddressOf(), nullptr);
        context.Dispatch(1, 1, 1);
        context.ClearState();
        context.CopyResource(staging_.Get(), light_.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(context.Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read the light meter");
        const auto values = *static_cast<const MeasuredValues*>(mapped.pData);
        context.Unmap(staging_.Get(), 0);
        return values;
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
[[nodiscard]] Texture ColoredLightImage(Device& device, Get light)
{
    std::vector<Float4> texels(std::size_t{kMeterWidth} * kMeterHeight, Float4{900.0F, 900.0F, 900.0F, 1.0F});
    for (UINT y = 0; y < kMeteredSide; ++y)
        for (UINT x = 0; x < kMeteredSide; ++x)
        {
            const Color value = light(x, y);
            texels[std::size_t{y} * kMeterWidth + x] = {value[0] / 3.0F, value[1] / 3.0F, value[2] / 3.0F, 1.0F};
        }
    const D3D11_SUBRESOURCE_DATA data{texels.data(), kMeterWidth * static_cast<UINT>(sizeof(Float4)), 0};
    return CreateSizedTexture(*device.device.Get(),
        {kMeterWidth, kMeterHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
}

template <class Get>
[[nodiscard]] Texture LightImage(Device& device, Get level)
{
    return ColoredLightImage(device, [level](UINT x, UINT y) {
        const float value = level(x, y);
        return Color{value, value, value};
    });
}

// A material mask that holds one tag.
[[nodiscard]] Texture Tagged(Device& device, float tag)
{
    const std::vector<Float4> texels(std::size_t{kMeterWidth} * kMeterHeight, Float4{0.0F, 0.0F, 0.0F, tag});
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
    const auto first = meter.Measure(picture, fresh)[0];
    FO4HDR_WARP_CHECK(std::abs(first.red - MeanMixedLight()) <= 1.0e-3);
    FO4HDR_WARP_CHECK(first.green == 0.5F && first.blue == 0.75F && first.alpha == 1.0F);
    LightMeter limited(device);
    auto apart = fresh;
    apart.fog = -2.0F;
    FO4HDR_WARP_CHECK(limited.Measure(picture, apart)[0].alpha == -2.0F);
    // The next measurement still follows this one.
    apart.blend = 0.0F;
    FO4HDR_WARP_CHECK(limited.Measure(LightImage(device, [](UINT, UINT) { return 4.0F; }), apart)[0].red == first.red);

    auto quarter = fresh;
    quarter.blend = 0.25F;
    const auto brighter = LightImage(device, [](UINT, UINT) { return 4.0F; });
    const auto second = meter.Measure(brighter, quarter)[0];
    FO4HDR_WARP_CHECK(std::abs(second.red - (0.75 * first.red + 0.25 * 2.0)) <= 1.0e-3);

    const auto dark = LightImage(device, [](UINT x, UINT y) { return y == 0U && x < 40U ? 1.0F : 0.0F; });
    FO4HDR_WARP_CHECK(std::abs(meter.Measure(dark, quarter)[0].red - second.red) <= 1.0e-6F);
    LightMeter unlit(device);
    FO4HDR_WARP_CHECK(std::abs(unlit.Measure(dark, fresh)[0].red - std::log2(0.18F)) <= 1.0e-5F);
    const auto quarterOf = LightImage(device, [](UINT x, UINT y) { return 0.25F * MixedLight(x, y); });
    const auto restOf = LightImage(device, [](UINT x, UINT y) { return 0.75F * MixedLight(x, y); });
    LightMeter tiled(device);
    FO4HDR_WARP_CHECK(std::abs(tiled.Measure(quarterOf, fresh, restOf)[0].red - MeanMixedLight()) <= 1.0e-3);
    const auto wide = unlit.Measure(dark, {.region = {64U, 32U}});
    FO4HDR_WARP_CHECK(wide[1].alpha == 1.0F / 64.0F && wide[2].alpha == 1.0F / 32.0F);
    auto redrawn = fresh;
    redrawn.depthScale = {0.25F, 2.0F};
    redrawn.lampPass = 1.0F;
    const auto depth = meter.Measure(picture, redrawn)[3];
    FO4HDR_WARP_CHECK(depth.red == 0.25F && depth.green == 2.0F && depth.blue == 1.0F);
}

// A row of paint that holds no blue at all, among two others. The light on it is far brighter than the rest.
[[nodiscard]] bool TooDark(UINT y) { return y % 4U == 1U; }

[[nodiscard]] Color PaintAt(UINT x, UINT y)
{
    if (TooDark(y)) return {0.3F, 0.3F, 0.0F};
    return x % 2U == 0U ? Color{0.05F, 0.1F, 0.4F} : Color{0.5F, 0.3F, 0.15F};
}

[[nodiscard]] Color LightAt(UINT x)
{
    const float level = 0.1F + 0.01F * static_cast<float>(x);
    return {0.9F * level, level, 1.3F * level};
}

// What True PBR stores of that light, as ColoredLightImage takes it.
[[nodiscard]] Color PaintedLightAt(UINT x, UINT y)
{
    Color light = TooDark(y) ? Color{50.0F, 50.0F, 50.0F} : LightAt(x);
    std::ranges::transform(light, PaintAt(x, y), light.begin(), std::multiplies{});
    return light;
}

[[nodiscard]] bool SameLight(const MeasuredValues& found, const MeasuredValues& wanted)
{
    const auto same = [](float value, float reference) { return std::abs(value - reference) <= 1.0e-3F; };
    return std::ranges::equal(std::span{found}.first<3>(), std::span{wanted}.first<3>(),
        [same](const Float4& a, const Float4& b) { return same(a.red, b.red) && same(a.blue, b.blue); });
}

// On surfaces whose light comes with their paint in it, the level and the color are those of the light alone. Paint
// too dark to tell, as on metal, does not count. The game's surfaces never lose theirs.
void VerifyMeasureWithoutPaint(Device& device)
{
    const SceneLightConstants constants{.region = {kMeteredSide, kMeteredSide}, .whiteBalance = 1.0F};
    const auto plain = ColoredLightImage(device, [](UINT x, UINT) { return LightAt(x); });
    const auto held = ColoredLightImage(device, PaintedLightAt);
    const auto albedo = ColoredLightImage(device, [](UINT x, UINT y) {
        const auto [red, green, blue] = PaintAt(x, y);
        return Color{3.0F * red, 3.0F * green, 3.0F * blue};
    });
    const auto measure = [&](const Texture& light, float tag) {
        return LightMeter(device).Measure(light, constants, {}, {albedo, Tagged(device, tag / 255.0F)});
    };
    const auto wanted = LightMeter(device).Measure(plain, constants);
    FO4HDR_WARP_CHECK(SameLight(measure(plain, 0.0F), wanted));
    for (const float tag : {128.0F, 131.0F}) FO4HDR_WARP_CHECK(SameLight(measure(held, tag), wanted));
}

[[nodiscard]] double Luma(const Rgb& color) { return 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2]; }

// Light of one color, and the gains that turn it toward white: each channel gains what white has over the
// light, by the strength in stops and bending toward one stop, and gray in it keeps its luminance.
void CheckWhiteBalanceGains(Device& device, const Color& light, float strength)
{
    LightMeter meter(device);
    const auto image = ColoredLightImage(device, [&light](UINT, UINT) { return light; });
    const auto values = meter.Measure(image, {.region = {kMeteredSide, kMeteredSide}, .whiteBalance = strength});
    const double luma = Luma({light[0], light[1], light[2]});
    const std::array gains{values[1].red, values[1].green, values[1].blue};
    const std::array measured{values[2].red, values[2].green, values[2].blue};
    Rgb expected{};
    Rgb balanced{};
    for (std::size_t channel = 0; channel < expected.size(); ++channel)
    {
        const double color = light[channel] / luma;
        FO4HDR_WARP_CHECK(std::abs(measured[channel] - color) <= 1.0e-3);
        expected[channel] = std::exp2(-std::tanh(strength * std::log2(color)));
        balanced[channel] = color * expected[channel];
    }
    for (std::size_t channel = 0; channel < expected.size(); ++channel)
        FO4HDR_WARP_CHECK(std::abs(std::log2(gains[channel] * Luma(balanced) / expected[channel])) <= 2.0e-3);
}

// Auto White Balance measures the mean color of the light, in which a fire beside the camera counts for
// little more than the room, follows it apart from the level, and leaves white light alone.
void VerifyAutoWhiteBalanceMeasure(Device& device)
{
    for (const auto& light : {Color{0.5F, 0.5F, 0.5F}, Color{0.42F, 0.5F, 0.66F}, Color{0.8F, 0.5F, 0.2F}, Color{0.9F, 0.05F, 0.05F}})
        for (const float strength : {0.0F, 0.5F, 1.0F}) CheckWhiteBalanceGains(device, light, strength);

    const auto room = ColoredLightImage(device, [](UINT, UINT) { return Color{0.2F, 0.2F, 0.2F}; });
    const auto fire = ColoredLightImage(device, [](UINT x, UINT) {
        return x < 5U ? Color{90.0F, 30.0F, 3.0F} : Color{0.2F, 0.2F, 0.2F};
    });
    SceneLightConstants constants{.region = {kMeteredSide, kMeteredSide}, .whiteBalance = 1.0F};
    LightMeter meter(device);
    const auto white = meter.Measure(room, constants);
    FO4HDR_WARP_CHECK(std::abs(white[2].red - 1.0F) <= 1.0e-5F && std::abs(white[1].red - 1.0F) <= 1.0e-4F);
    const auto lit = meter.Measure(fire, constants);
    // Its light counts for eight times the room's at most, which makes red 1.37; unbounded, it would be 2.1.
    FO4HDR_WARP_CHECK(std::abs(lit[2].red - 1.37F) <= 0.02F);
    constants.colorBlend = 0.25F;
    const auto followed = meter.Measure(room, constants);
    FO4HDR_WARP_CHECK(std::abs(followed[2].red - (0.75F * lit[2].red + 0.25F)) <= 1.0e-3F);
}

// The tone maps apply the gains to the whole picture but the Pip-Boy's screen, and none without the light.
void VerifyAutoWhiteBalance(Device& device)
{
    constexpr Color kCooler{0.8F, 0.95F, 1.4F};
    auto balanced = kLitRow;
    for (auto& pixel : balanced)
        std::ranges::transform(pixel.scene, kCooler, pixel.scene.begin(), std::multiplies{});
    SceneRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        const auto game = row.Draw(program, {.surfaces = SurfaceBinding{kLitRow}});
        auto state = Controlled(kLitRow, {});
        state.settings.surfaceControls = kSurfaceWhiteBalance;
        state.surfaces->balance = kCooler;
        const auto expected = row.Draw(program, {.surfaces = SurfaceBinding{balanced}});
        FO4HDR_WARP_CHECK(Difference(row.Draw(program, state), expected) <= 2.0e-4);
        state.surfaces->found = false;
        FO4HDR_WARP_CHECK(SamePixels(row.Draw(program, state), game));
        state.surfaces->found = true;
        state.tag = kPipBoyScreen;
        const auto screen = row.Draw(program, state);
        FO4HDR_WARP_CHECK(screen[0].red == kLitRow[0].scene[0] && screen[0].blue == kLitRow[0].scene[2]);
    }
}

}  // namespace

void VerifySceneLight(Device& device)
{
    VerifyFadeFollowsTheGame(device);
    VerifyFadeEnds(device);
    VerifyPipBoyBrightness(device);
    VerifyLightControls(device);
    VerifyLightThatHoldsPaint(device);
    VerifyHalationOfControlledLight(device);
    VerifyLightControlsInFog(device);
    VerifyLightControlsLeaveTheRest(device);
    VerifyOverflowedLight(device);
    VerifyBrokenPixelsStayDark(device);
    VerifySceneLightMeasure(device);
    VerifyMeasureWithoutPaint(device);
    VerifyAutoWhiteBalanceMeasure(device);
    VerifyAutoWhiteBalance(device);
    VerifySceneLightContext(device);
    std::cout << "Scene light: the image-space fade, Pip-Boy Brightness, the light controls, their measured light and hooked draws checked\n";
}

}  // namespace fo4hdr::tests::gpu
