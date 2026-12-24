// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/NeonTubeResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <optional>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr Extent kPicture{320U, 200U};
// The shapes' distance from the camera, and the world's size of one pixel there, in game units.
constexpr double kViewDepth{4.0};
constexpr double kUnitsPerPixel{0.02};
constexpr std::array<double, 3> kNeonRed{2.84, 0.16, 0.10};
constexpr std::array<double, 3> kGreenStandIn{0.0, 8.0, 0.0};

using Point = std::array<double, 2>;
using Color = std::array<double, 3>;
// A shader constant or a pixel.
using Vector = std::array<float, 4>;

// A straight bar in pixels, turned about its middle.
struct Bar
{
    Point middle{160.0, 100.0};
    double length{240.0};
    double width{60.0};
    double degrees{};
    double depth{0.5};

    // How far a point is along the bar and across it, from its middle.
    [[nodiscard]] Point Place(Point at) const
    {
        const double angle = degrees * std::numbers::pi / 180.0;
        const double x = at[0] - middle[0];
        const double y = at[1] - middle[1];
        return {x * std::cos(angle) + y * std::sin(angle), y * std::cos(angle) - x * std::sin(angle)};
    }
};

struct ShapeConstants
{
    Vector picture{static_cast<float>(kPicture[0]), static_cast<float>(kPicture[1]), 0.0F, 0.0F};
    Vector vertexColor{1.0F, 1.0F, 1.0F, 1.0F};
    std::array<Vector, 16> corners{};
};

// The material and geometry constants the game's effect shaders read.
struct MaterialConstants
{
    std::array<Vector, 3> values{};
};
struct GeometryConstants
{
    std::array<Vector, 15> values{};
};
struct FrameConstants
{
    std::array<Vector, 21> values{};
};

// One neon draw: the bars it consists of and what the game's constants say about it.
struct NeonDraw
{
    std::vector<Bar> bars{Bar{}};
    Color color{kNeonRed};
    double alpha{1.0};
    Color property{1.0, 1.0, 1.0};
    double propertyAlpha{1.0};
    double influence{};
    double fog{};
    double alphaTest{};
    double shown{1.0};
    // Colors of the mesh, which take the second program.
    const Vector* vertexColor{};
};

[[nodiscard]] Vector Pack(const Color& color, double w)
{
    return {static_cast<float>(color[0]), static_cast<float>(color[1]), static_cast<float>(color[2]),
        static_cast<float>(w)};
}

// What the game adds to the picture: its own formula, written out again.
[[nodiscard]] Color FlatLight(const NeonDraw& draw)
{
    Color light{};
    for (std::size_t channel = 0; channel < light.size(); ++channel)
    {
        const double vertex = draw.vertexColor ? std::pow((*draw.vertexColor)[channel], 2.2) : 1.0;
        const double color = draw.color[channel] * vertex;
        light[channel] = std::lerp(color, color * draw.property[channel], draw.influence) * (1.0 - draw.fog);
    }
    const double vertex = draw.vertexColor ? std::pow((*draw.vertexColor)[3], 2.2) : 1.0;
    for (auto& channel : light) channel *= draw.alpha * vertex * draw.propertyAlpha;
    return light;
}

// The brightness across a lit glass tube against its mean, for a place from -1 to 1.
[[nodiscard]] double RoundShading(double across)
{
    return 0.27 + 1.24 * std::pow(std::max(1.0 - across * across, 0.0), 1.5);
}

// The game's scene, depth and constants in a hooked context, and a stand-in for its neon shaders.
struct NeonFixture : SharedPresentationContextFixture
{
    NeonTubeResources savedTubes{g_neonTubes};
    Texture scene;
    ComPtr<ID3D11DepthStencilView> depth;
    std::array<ComPtr<ID3D11PixelShader>, 2> gameShaders;
    std::array<ComPtr<ID3D11VertexShader>, 2> vertexShaders;
    ComPtr<ID3D11BlendState> additive;
    ComPtr<ID3D11DepthStencilState> depthState;
    ComPtr<ID3D11SamplerState> sampler;
    Texture noise;
    ComPtr<ID3D11Buffer> frameConstants, sentinelConstants;

    explicit NeonFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        g_scene.temporalSceneReady = g_scene.productionOperatorApplied = false;
        g_neonTubes = {};
        CreateTargets();
        CreatePrograms();
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * kUnitsPerPixel * kPicture[0] / kViewDepth);
        frameConstants = CreateConstantBuffer(*device.device.Get(), frame);
        sentinelConstants = CreateConstantBuffer(*device.device.Get(), FrameConstants{});
    }
    ~NeonFixture()
    {
        ResetShaderRegistry();
        g_neonTubes = savedTubes;
        g_neonTubesActive = false;
    }
    NeonFixture(const NeonFixture&) = delete;
    NeonFixture& operator=(const NeonFixture&) = delete;

    void CreateTargets()
    {
        auto& gpu = *device.device.Get();
        scene = CreateSizedTexture(
            gpu, {kPicture[0], kPicture[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
        const auto depthTexture = CreateSizedTexture(
            gpu, {kPicture[0], kPicture[1], DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL});
        CheckHresult(gpu.CreateDepthStencilView(depthTexture.texture.Get(), nullptr, &depth), "Neon depth view");
        constexpr std::array<float, 4> kHalf{0.0F, 0.0F, 0.0F, 0.5F};
        const D3D11_SUBRESOURCE_DATA data{kHalf.data(), sizeof(kHalf), 0};
        noise = CreateSizedTexture(
            gpu, {1U, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    // The blend and depth states the game draws these effects with.
    void CreatePrograms()
    {
        auto& gpu = *device.device.Get();
        vertexShaders = {CreateVertexShader(gpu, generated::test::kNeonTubeVs),
            CreateVertexShader(gpu, generated::test::kNeonTubeVertexColorVs)};
        for (std::size_t index = 0; index < gameShaders.size(); ++index)
        {
            gameShaders[index] = CreatePixelShader(gpu, generated::test::kNeonTubeStandInPs);
            auto* shader = gameShaders[index].Get();
            CreatedShaderIdentity{.neonTube = index}.Register(S_OK, &shader);
        }
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD,
            D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 7};
        CheckHresult(gpu.CreateBlendState(&blend, &additive), "Neon blend state");
        D3D11_DEPTH_STENCIL_DESC depthTest{};
        depthTest.DepthEnable = TRUE;
        depthTest.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depthTest.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        CheckHresult(gpu.CreateDepthStencilState(&depthTest, &depthState), "Neon depth state");
        sampler = CreateClampPointSampler(gpu);
    }

    void Clear()
    {
        constexpr std::array<float, 4> kBlack{};
        device.context->ClearRenderTargetView(scene.rtv.Get(), kBlack.data());
        device.context->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 1.0F, 0);
    }

    // The end of Present, then a frame whose first draw is an ordinary one.
    void NextFrame()
    {
        CommitNeonTubesAtEndPresent(device.device.Get(), g_activeSettings);
        CompletePresentFrame(true, false);
        g_scene.temporalSceneReady = g_scene.productionOperatorApplied = false;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
        Bind(NeonDraw{});
        device.context->PSSetShader(hudShader.Get(), nullptr, 0);
        device.context->Draw(0, 0);
        Clear();
    }

    void Bind(const NeonDraw& draw)
    {
        auto& gpu = *device.device.Get();
        auto& context = *device.context.Get();
        const std::size_t kind = draw.vertexColor ? 1U : 0U;
        ShapeConstants shapes{};
        shapes.picture[2] = static_cast<float>(draw.fog);
        if (draw.vertexColor) shapes.vertexColor = *draw.vertexColor;
        for (std::size_t bar = 0; bar < draw.bars.size(); ++bar)
            for (std::size_t corner = 0; corner < 4U; ++corner)
                shapes.corners[4U * bar + corner] = Corner(draw.bars[bar], corner);
        const MaterialConstants material{
            {Pack(draw.color, draw.alpha), {}, {static_cast<float>(draw.influence), 0.0F, 0.0F, 0.0F}}};
        GeometryConstants geometry{};
        geometry.values[13] = Pack(draw.property, draw.propertyAlpha);
        geometry.values[14] = {static_cast<float>(draw.alphaTest), static_cast<float>(draw.shown), 0.0F, 0.0F};
        const auto shapeBuffer = CreateConstantBuffer(gpu, shapes);
        const auto materialBuffer = CreateConstantBuffer(gpu, material);
        const auto geometryBuffer = CreateConstantBuffer(gpu, geometry);
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kPicture[0]), static_cast<float>(kPicture[1]),
            0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.VSSetShader(vertexShaders[kind].Get(), nullptr, 0);
        context.VSSetConstantBuffers(2, 1, shapeBuffer.GetAddressOf());
        context.VSSetConstantBuffers(12, 1, frameConstants.GetAddressOf());
        context.PSSetConstantBuffers(1, 1, materialBuffer.GetAddressOf());
        context.PSSetConstantBuffers(2, 1, geometryBuffer.GetAddressOf());
        context.PSSetConstantBuffers(12, 1, sentinelConstants.GetAddressOf());
        context.PSSetConstantBuffers(13, 1, sentinelConstants.GetAddressOf());
        context.PSSetShaderResources(0, 1, noise.srv.GetAddressOf());
        context.PSSetShaderResources(8, 1, noise.srv.GetAddressOf());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        context.OMSetRenderTargets(1, scene.rtv.GetAddressOf(), depth.Get());
        context.OMSetBlendState(additive.Get(), nullptr, 0xFFFFFFFFU);
        context.OMSetDepthStencilState(depthState.Get(), 3);
        context.PSSetShader(gameShaders[kind].Get(), nullptr, 0);
    }

    void Draw(const NeonDraw& draw)
    {
        Bind(draw);
        device.context->Draw(6U * static_cast<UINT>(draw.bars.size()), 0);
        CheckState(draw);
    }

    [[nodiscard]] std::vector<Vector> Read() { return ReadTexturePixels<Vector>(device, scene); }

private:
    [[nodiscard]] static Vector Corner(const Bar& bar, std::size_t corner)
    {
        const double angle = bar.degrees * std::numbers::pi / 180.0;
        const double along = (corner % 2U == 0U ? -0.5 : 0.5) * bar.length;
        const double across = (corner < 2U ? -0.5 : 0.5) * bar.width;
        return {static_cast<float>(bar.middle[0] + along * std::cos(angle) - across * std::sin(angle)),
            static_cast<float>(bar.middle[1] + along * std::sin(angle) + across * std::cos(angle)),
            static_cast<float>(bar.depth), static_cast<float>(kViewDepth)};
    }

    // The game finds everything as it left it.
    void CheckState(const NeonDraw& draw)
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11PixelShader> shader;
        context.PSGetShader(&shader, nullptr, nullptr);
        FO4HDR_WARP_CHECK(shader.Get() == gameShaders[draw.vertexColor ? 1U : 0U].Get());
        for (const UINT slot : {12U, 13U})
        {
            ComPtr<ID3D11Buffer> constants;
            context.PSGetConstantBuffers(slot, 1, &constants);
            FO4HDR_WARP_CHECK(constants.Get() == sentinelConstants.Get());
        }
        ComPtr<ID3D11ShaderResourceView> resource;
        context.PSGetShaderResources(8, 1, &resource);
        FO4HDR_WARP_CHECK(resource.Get() == noise.srv.Get());
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11DepthStencilView> depthView;
        context.OMGetRenderTargets(1, &target, &depthView);
        FO4HDR_WARP_CHECK(target.Get() == scene.rtv.Get() && depthView.Get() == depth.Get());
        ComPtr<ID3D11BlendState> blend;
        UINT mask{};
        context.OMGetBlendState(&blend, nullptr, &mask);
        FO4HDR_WARP_CHECK(blend.Get() == additive.Get() && mask == 0xFFFFFFFFU);
        ComPtr<ID3D11DepthStencilState> state;
        UINT reference{};
        context.OMGetDepthStencilState(&state, &reference);
        FO4HDR_WARP_CHECK(state.Get() == depthState.Get() && reference == 3U);
    }
};

// Turns Neon Roundness on and gives it a mask of the scene's size.
void TurnOn(NeonFixture& fixture, double percent = 100.0)
{
    g_activeSettings.lighting.neonRoundnessPercent = percent;
    fixture.NextFrame();
    fixture.Draw({});
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonTubes.mask != nullptr);
}

// The largest channel's error, or 0 where nothing is expected.
[[nodiscard]] double Difference(const Vector& pixel, const std::optional<Color>& wanted)
{
    double worst{};
    for (std::size_t channel = 0; wanted && channel < wanted->size(); ++channel)
        worst = std::max(worst, std::abs(pixel[channel] - (*wanted)[channel]));
    return worst;
}

template <class Expected>
[[nodiscard]] bool Matches(const std::vector<Vector>& pixels, double tolerance, Expected expected)
{
    double worst{};
    Point where{};
    for (std::size_t index = 0; index < pixels.size(); ++index)
    {
        const Point at{index % kPicture[0] + 0.5, index / kPicture[0] + 0.5};
        const double error = Difference(pixels[index], expected(at));
        if (error > worst) { worst = error; where = at; }
    }
    if (worst > tolerance) std::cerr << "Neon tube differs by " << worst << " at " << where[0] << ", " << where[1] << '\n';
    return worst <= tolerance;
}

[[nodiscard]] Color Scaled(Color color, double scale)
{
    for (auto& channel : color) channel *= scale;
    return color;
}

// The model's light in a round tube, up to half a width from its ends and not at its very sides.
[[nodiscard]] std::optional<Color> RoundLight(const Bar& bar, const Color& light, Point at)
{
    const auto [along, across] = bar.Place(at);
    if (std::abs(along) > 0.5 * (bar.length - bar.width) || std::abs(across) > 0.5 * bar.width - 1.5)
        return std::nullopt;
    return Scaled(light, RoundShading(2.0 * across / bar.width));
}

// Tubes in every direction, with and without vertex colors, against the model up to half a width from their
// ends. Their light over the width is the flat tube's.
void VerifyRoundTubes(Device& device)
{
    NeonFixture fixture(device);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    for (const double percent : {50.0, 100.0})
    {
        TurnOn(fixture, percent);
        for (const double degrees : {0.0, 30.0, 45.0, 90.0, 137.0})
            for (const auto* vertexColor : {static_cast<const Vector*>(nullptr), &kVertexColor})
            {
                const Bar bar{.length = 170.0, .degrees = degrees};
                const NeonDraw draw{.bars = {bar}, .property = {0.9, 0.7, 0.5}, .propertyAlpha = 0.8,
                    .influence = 0.4, .fog = 0.25, .vertexColor = vertexColor};
                fixture.NextFrame();
                fixture.Draw(draw);
                const auto pixels = fixture.Read();
                const auto light = FlatLight(draw);
                double sum{}, count{};
                const auto model = [&](Point at) -> std::optional<Color> {
                    const auto [along, across] = bar.Place(at);
                    if (std::abs(along) > 0.5 * (bar.length - bar.width)) return std::nullopt;
                    if (std::abs(across) > 0.5 * bar.width + 1.0) return Color{};
                    if (std::abs(across) > 0.5 * bar.width - 1.5) return std::nullopt;
                    const auto& pixel = pixels[static_cast<std::size_t>(at[1]) * kPicture[0] +
                        static_cast<std::size_t>(at[0])];
                    sum += pixel[0] / light[0];
                    ++count;
                    const double shading = RoundShading(2.0 * across / bar.width);
                    return Scaled(light, 1.0 + percent / 100.0 * (shading - 1.0));
                };
                FO4HDR_WARP_CHECK(Matches(pixels, 0.05 * light[0], model));
                FO4HDR_WARP_CHECK(std::abs(sum / count - 1.0) < 0.04 * percent / 100.0 + 0.005);
            }
    }
}

// Panels, tubes too thin to show it, white strips and dim lights keep the game's flat color.
void VerifyFlatShapes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const std::array draws{NeonDraw{.bars = {Bar{.length = 300.0, .width = 160.0}}},
        NeonDraw{.bars = {Bar{.width = 2.0}}},
        NeonDraw{.color = {4.0, 4.0, 3.0}, .fog = 0.5},
        NeonDraw{.color = {0.6, 0.01, 0.01}},
        NeonDraw{.color = {4.0, 4.0, 3.0}, .alpha = 0.5, .alphaTest = 0.4, .shown = 0.75}};
    for (const auto& draw : draws)
    {
        fixture.NextFrame();
        fixture.Draw(draw);
        const auto& bar = draw.bars[0];
        const auto light = FlatLight(draw);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-5, [&](Point at) -> std::optional<Color> {
            const auto [along, across] = bar.Place(at);
            const double end = 0.5 * bar.length - std::abs(along), side = 0.5 * bar.width - std::abs(across);
            // A panel's corners, within half a unit, are the one place where it is rounded.
            const double corner = 0.5 / kUnitsPerPixel;
            if (std::max(end, side) < corner && std::min(end, side) > 0.0) return std::nullopt;
            return end > 0.0 && side > 0.0 ? light : Color{};
        }));
    }
    // The alpha test, then a noise of a half against a quarter of the object shown.
    for (const auto& hidden : {NeonDraw{.alpha = 0.3, .alphaTest = 0.4}, NeonDraw{.shown = 0.25}})
    {
        fixture.NextFrame();
        fixture.Draw(hidden);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.0, [](Point) { return std::optional{Color{}}; }));
    }
}

// A lamp as high as it is wide is bright in its middle and deep toward every side and corner alike.
void VerifyLamp(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const Bar bar{.length = 50.0, .width = 50.0};
    fixture.NextFrame();
    fixture.Draw({.bars = {bar}});
    const auto pixels = fixture.Read();
    const auto light = FlatLight({});
    const auto shading = [&](double x, double y) {
        return pixels[static_cast<std::size_t>(bar.middle[1] + y) * kPicture[0] +
            static_cast<std::size_t>(bar.middle[0] + x)][0] / light[0];
    };
    FO4HDR_WARP_CHECK(std::abs(shading(0.0, 0.0) - 1.51) < 0.03);
    for (const double side : {-20.0, 20.0})
    {
        FO4HDR_WARP_CHECK(shading(side, 0.0) < 0.8 && std::abs(shading(side, 0.0) - shading(0.0, side)) < 0.08);
        FO4HDR_WARP_CHECK(shading(side, side) < 0.35 && shading(side, -side) < 0.35);
    }
}

// A tube that leaves the picture is round up to the border.
void VerifyTubeAcrossBorder(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const Bar bar{.middle = {20.0, 100.0}, .degrees = 30.0};
    fixture.NextFrame();
    fixture.Draw({.bars = {bar}});
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(
        Matches(fixture.Read(), 0.1 * light[0], [&](Point at) { return RoundLight(bar, light, at); }));
}

// Two tubes side by side are each round, over many draws, and do not see an earlier frame's.
void VerifyNeighbors(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const std::array bars{Bar{.middle = {160.0, 70.0}}, Bar{.middle = {160.0, 130.0}}};
    for (unsigned frame = 0; frame < 140U; ++frame)
    {
        fixture.NextFrame();
        for (const auto& bar : bars) fixture.Draw({.bars = {bar}});
    }
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.05 * light[0],
        [&](Point at) { return RoundLight(bars[at[1] < 100.0 ? 0U : 1U], light, at); }));
}

// The mask leaves the depth buffer alone, so a draw's far parts still show through its near ones, as the
// game adds them, and what is behind the scene stays hidden.
void VerifyNeonDepth(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const Bar back{.length = 120.0, .depth = 0.6};
    const Bar front{.length = 60.0, .depth = 0.4};
    const NeonDraw layers{.bars = {back, front}, .color = {4.0, 4.0, 3.0}};
    fixture.NextFrame();
    fixture.Draw(layers);
    const auto light = FlatLight(layers);
    const auto inside = [](const Bar& bar, Point at) {
        const auto [along, across] = bar.Place(at);
        return std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
    };
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-4, [&](Point at) {
        return std::optional{Scaled(light, double(inside(back, at)) + double(inside(front, at)))};
    }));
    // A second tube behind the first shows only beside it.
    const Bar behind{.length = 240.0, .depth = 0.8};
    fixture.Draw({.bars = {behind}});
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-4, [&](Point at) -> std::optional<Color> {
        if (inside(behind, at) && !inside(back, at)) return std::nullopt;
        return Scaled(light, double(inside(back, at)) + double(inside(front, at)));
    }));
}

// The game's own shader draws while the setting is off, before the mask exists, in another size's target and
// inside an occlusion query.
void VerifyWhenNeonRuns(Device& device)
{
    NeonFixture fixture(device);
    const auto drewStandIn = [&] {
        const auto pixels = fixture.Read();
        const auto& middle = pixels[100U * kPicture[0] + 160U];
        return Color{middle[0], middle[1], middle[2]} == kGreenStandIn;
    };
    fixture.NextFrame();
    fixture.Draw({});
    FO4HDR_WARP_CHECK(!g_neonTubesActive && drewStandIn());
    g_activeSettings.lighting.neonRoundnessPercent = 100.0;
    fixture.NextFrame();
    fixture.Draw({});
    FO4HDR_WARP_CHECK(g_neonTubesActive && !g_neonTubes.mask && drewStandIn());
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
    fixture.Draw({});
    FO4HDR_WARP_CHECK(!drewStandIn());

    const D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(device.device->CreateQuery(&occlusion, &query), "Neon occlusion query");
    fixture.NextFrame();
    device.context->Begin(query.Get());
    fixture.Draw({});
    device.context->End(query.Get());
    FO4HDR_WARP_CHECK(drewStandIn());

    // The tube's width takes the frame's constants.
    fixture.NextFrame();
    fixture.Bind({});
    ID3D11Buffer* const none = nullptr;
    device.context->VSSetConstantBuffers(12, 1, &none);
    device.context->Draw(6, 0);
    FO4HDR_WARP_CHECK(drewStandIn());

    // A smaller target beside the scene draws the game's shader and does not take its mask away.
    const auto smaller = CreateSizedTexture(*device.device.Get(),
        {64U, 64U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
    fixture.NextFrame();
    fixture.Draw({});
    fixture.Bind({});
    device.context->OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
    device.context->Draw(6, 0);
    const auto draw = g_neonTubes.draw;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}) && g_neonTubes.draw == draw);

    g_neonTubes.size = {64U, 64U};
    fixture.NextFrame();
    fixture.Draw({});
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));

    g_activeSettings.lighting.neonRoundnessPercent = 0.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubesActive && !g_neonTubes.mask);
    fixture.Draw({});
    FO4HDR_WARP_CHECK(drewStandIn());
}

void VerifyNeonInSdr(Device& device)
{
    NeonFixture fixture(device);
    SetSdrModeActive(true);
    // The game's own SDR curve, which needs no operator table.
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    TurnOn(fixture);
    const Bar bar{};
    fixture.NextFrame();
    fixture.Draw({.bars = {bar}});
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(
        Matches(fixture.Read(), 0.05 * light[0], [&](Point at) { return RoundLight(bar, light, at); }));
    SetSdrModeActive(false);
}

} // namespace

void VerifyNeonTubes(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyWhenNeonRuns(native);
    VerifyRoundTubes(native);
    VerifyFlatShapes(native);
    VerifyLamp(native);
    VerifyTubeAcrossBorder(native);
    VerifyNeighbors(native);
    VerifyNeonDepth(native);
    VerifyNeonInSdr(native);
    std::cout << "Neon tubes: round against a separate model, flat shapes, neighbors, depth and the game's state checked\n";
}

} // namespace fo4hdr::tests::gpu
