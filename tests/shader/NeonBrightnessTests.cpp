// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonDrawFixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The game's other neon sign, and a pale one between the two.
constexpr Color kBlue{0.14, 3.24, 4.08};
constexpr Color kPale{1.6, 1.6, 1.6};
// How wide the strokes of a sign may be, which stands for its name.
constexpr double kSign{3.6};
constexpr Vector kFull{1.0F, 1.0F, 1.0F, 1.0F};

[[nodiscard]] double Luminance(const Color& color)
{
    return 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2];
}

// What neon whose color is this bright in full is multiplied by: the setting, up to the light of the blue sign.
[[nodiscard]] double Gain(const Color& full, double percent)
{
    return std::min(percent / 100.0, std::max(2.64 / Luminance(full), 1.0));
}

void SetBrightness(NeonFixture& fixture, double percent)
{
    g_activeSettings.lighting.neonBrightnessPercent = percent;
    fixture.NextFrame();
}

[[nodiscard]] std::vector<Vector> Drawn(NeonFixture& fixture, NeonDraw draw)
{
    draw.named = kSign;
    fixture.Clear();
    fixture.Draw(draw);
    return fixture.Read();
}

// Whether one picture is another one times this, black where that is.
[[nodiscard]] bool IsTimes(const std::vector<Vector>& pixels, const std::vector<Vector>& other, double gain)
{
    return Matches(pixels, 2.0e-4 * kNeonRed[0], [&](Point at) {
        const auto& pixel = other[static_cast<std::size_t>(at[1]) * kPicture[0] + static_cast<std::size_t>(at[0])];
        return std::optional{Scaled({pixel[0], pixel[1], pixel[2]}, gain)};
    });
}

// Whether a bar has this light and nothing else any.
[[nodiscard]] bool IsBar(const std::vector<Vector>& pixels, const Color& light)
{
    return Matches(pixels, 1.0e-4 * std::max(light[2], 1.0), [&](Point at) {
        const auto [along, across] = Bar{}.Place(at);
        const bool inside = std::abs(along) < 0.5 * Bar{}.length && std::abs(across) < 0.5 * Bar{}.width;
        return std::optional{inside ? light : Color{}};
    });
}

// Red neon gets as much brighter as the setting says, the blue one never, and one between them only up to it. Below
// 100% all get darker. It takes a name, but no images of our own.
void VerifyColors(Device& device)
{
    NeonFixture fixture(device);
    for (const double percent : {0.0, 50.0, 150.0, 200.0, 400.0})
    {
        SetBrightness(fixture, percent);
        for (const auto& color : {kNeonRed, kBlue, kPale})
        {
            const NeonDraw draw{.color = color, .fog = 0.25};
            FO4HDR_WARP_CHECK(IsBar(Drawn(fixture, draw), Scaled(FlatLight(draw), Gain(color, percent))));
        }
        fixture.NextFrame();
        fixture.Draw({});
        FO4HDR_WARP_CHECK(fixture.DrewStandIn() && !g_neonTubes.spans.view);
    }
}

// All of a tube gets the same, also where its texture or its vertex colors are dim, so that it keeps what they show.
void VerifyWholeTubes(Device& device)
{
    NeonFixture fixture(device);
    SetBrightness(fixture, 400.0);
    const Color painted{kPale[0] * kPaint[0] / kPaint[2], kPale[1] * kPaint[1] / kPaint[2], kPale[2]};
    for (const double paint : {1.0, 0.3})
    {
        const auto painting = fixture.Paint({}, paint);
        const NeonDraw draw{.color = kPale, .painting = &painting, .paint = paint};
        const auto pixels = Drawn(fixture, draw);
        const auto light = Scaled(FlatLight(draw), Gain(painted, 400.0));
        const auto& middle = pixels[100U * kPicture[0] + 160U];
        FO4HDR_WARP_CHECK(Difference(middle, light) < 1.0e-4);
    }
    const auto faded = Drawn(fixture, {.color = kPale, .vertexColor = &kFull, .fade = 1.0});
    FO4HDR_WARP_CHECK(Matches(faded, 1.0e-3, [&](Point at) -> std::optional<Color> {
        const auto [along, across] = Bar{}.Place(at);
        const bool inside = std::abs(along) < 0.5 * Bar{}.length && std::abs(across) < 0.5 * Bar{}.width;
        const double left = std::pow(1.0 - at[0] / kPicture[0], 2.2);
        return Scaled(kPale, inside ? left * Gain(kPale, 400.0) : 0.0);
    }));
}

// Round tubes keep their shape, whichever of the programs draws them. Before the images exist they are flat, but as
// bright already.
void VerifyRoundAndBright(Device& device)
{
    NeonFixture fixture(device);
    const auto painting = fixture.Paint({});
    const std::array draws{NeonDraw{}, NeonDraw{.vertexColor = &kFull}, NeonDraw{.painting = &painting},
        NeonDraw{.vertexColor = &kFull, .painting = &painting}};
    g_activeSettings.lighting.neonRoundnessPercent = 100.0;
    SetBrightness(fixture, 200.0);
    FO4HDR_WARP_CHECK(IsBar(Drawn(fixture, {}), Scaled(FlatLight({}), 2.0)));
    TurnOn(fixture);
    for (const auto& draw : draws)
    {
        SetBrightness(fixture, 100.0);
        const auto round = Drawn(fixture, draw);
        SetBrightness(fixture, 200.0);
        FO4HDR_WARP_CHECK(IsTimes(Drawn(fixture, draw), round, 2.0));
        FO4HDR_WARP_CHECK(round[100U * kPicture[0] + 160U][0] > 1.4 * FlatLight(draw)[0]);
    }
}

// From far away, where nothing is rounded any more, and in a target without images it is as bright.
void VerifyAnywhere(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    SetBrightness(fixture, 200.0);
    const auto before = g_neonTubes.draw;
    SetEffectDraw({static_cast<float>(kSign * kPicture[0]), static_cast<float>(kSign)});
    fixture.Draw({});
    FO4HDR_WARP_CHECK(IsBar(fixture.Read(), Scaled(FlatLight({}), 2.0)) && g_neonTubes.draw == before);
    auto smaller = CreateSizedTexture(*device.device.Get(),
        {64U, 64U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
    fixture.Bind({.bars = {Bar{.middle = {32.0, 32.0}, .length = 60.0}}});
    device.context->OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
    SetEffectDraw({.widestTube = static_cast<float>(kSign)});
    device.context->Draw(6, 0);
    const auto pixels = ReadTexturePixels<Vector>(device, smaller);
    FO4HDR_WARP_CHECK(Difference(pixels[32U * 64U + 32U], Scaled(FlatLight({}), 2.0)) < 1.0e-4);
}

// Light Effects Brightness changes the blue neon as well, and neither setting takes back what the other does.
void VerifyWithLightEffects(Device& device)
{
    NeonFixture fixture(device);
    for (const double effects : {0.5, 2.0})
    {
        g_activeSettings.lighting.lightEffectsPercent = 100.0 * effects;
        SetBrightness(fixture, 200.0);
        for (const auto& [color, gain] : {std::pair{kNeonRed, 2.0}, std::pair{kBlue, 1.0}})
        {
            const NeonDraw draw{.color = Scaled(color, effects)};
            FO4HDR_WARP_CHECK(IsBar(Drawn(fixture, draw), Scaled(FlatLight(draw), gain)));
        }
    }
}

// Another mod's version of a neon shader, which no manifest names.
template <std::size_t Size>
[[nodiscard]] ComPtr<ID3D11PixelShader> CreateForeign(ID3D11Device& gpu, const std::array<std::byte, Size>& bytecode)
{
    auto shader = CreatePixelShader(gpu, bytecode);
    CreatedShaderIdentity identity;
    identity.Observe(bytecode.data(), bytecode.size(), false);
    auto* created = shader.Get();
    identity.Register(S_OK, &created);
    FO4HDR_WARP_CHECK(!FindNeonTubeShader(created));
    return shader;
}

// Where the game asks for neon, it is drawn as the game's is, if its inputs are the same. Anywhere else it stays.
void VerifyForeignShaders(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    SetBrightness(fixture, 200.0);
    auto& gpu = *device.device.Get();
    const auto plain = CreateForeign(gpu, generated::test::kNeonTubeForeignPs);
    const auto colored = CreateForeign(gpu, generated::test::kNeonTubeForeignVertexColorPs);
    const auto painting = fixture.Paint({});
    const std::array draws{NeonDraw{}, NeonDraw{.vertexColor = &kFull}, NeonDraw{.painting = &painting},
        NeonDraw{.vertexColor = &kFull, .painting = &painting}};
    const auto drawn = [&](std::size_t index, std::optional<std::size_t> asked, double named = kSign) {
        fixture.NextFrame();
        SetEffectDraw({.widestTube = static_cast<float>(named), .neonShader = asked});
        fixture.Draw(draws[index]);
        return fixture.Read();
    };
    std::array<std::vector<Vector>, 4> own;
    for (std::size_t index = 0; index < draws.size(); ++index) own[index] = drawn(index, std::nullopt);
    fixture.gameShaders = {plain, colored, plain, colored};
    for (std::size_t index = 0; index < draws.size(); ++index)
    {
        FO4HDR_WARP_CHECK(drawn(index, index) == own[index] && !fixture.DrewStandIn());
        // A mesh in two draws, of which the game's word comes before the first. Only a name tells textured neon.
        fixture.Clear();
        device.context->Draw(6, 0);
        FO4HDR_WARP_CHECK(fixture.DrewStandIn() == (index >= kTexturedNeonShader));
        (void)drawn(index, std::nullopt);
        FO4HDR_WARP_CHECK(fixture.DrewStandIn());
        // The one with vertex colors needs an input that the other does not have, and the fog in another place.
        (void)drawn(index, index ^ 1U);
        FO4HDR_WARP_CHECK(fixture.DrewStandIn());
    }
    // A texture alone does not make neon.
    (void)drawn(2, 2U, 0.0);
    FO4HDR_WARP_CHECK(fixture.DrewStandIn());
}

// At 100% nothing of it exists. The night's setting has the programs made by day. Without roundness the images go.
void VerifyResources(Device& device)
{
    NeonFixture fixture(device);
    SetBrightness(fixture, 100.0);
    FO4HDR_WARP_CHECK(!g_neonTubes.ready && !g_neonTubesActive);
    g_outdoorSettings[1].lighting.neonBrightnessPercent = 200.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonTubes.ready && !g_neonTubesActive);
    g_outdoorSettings = {};
    SetBrightness(fixture, 200.0);
    FO4HDR_WARP_CHECK(g_neonTubesActive && ReadGameLightGains().neonTubes);
    TurnOn(fixture);
    g_activeSettings.lighting.neonRoundnessPercent = 0.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubes.spans.view && !g_neonTubes.depth.view && g_neonTubes.size == ImageExtent{});
    FO4HDR_WARP_CHECK(IsBar(Drawn(fixture, {}), Scaled(FlatLight({}), 2.0)));
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubes.spans.view);
}

} // namespace

void VerifyNeonBrightness(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyColors(native);
    VerifyWholeTubes(native);
    VerifyRoundAndBright(native);
    VerifyAnywhere(native);
    VerifyWithLightEffects(native);
    VerifyForeignShaders(native);
    VerifyResources(native);
    std::cout << "Neon brightness: colors against the game's formula, whole tubes, at any distance, without images\n";
}

} // namespace fo4hdr::tests::gpu
