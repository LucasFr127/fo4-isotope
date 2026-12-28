// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/NeonTubeResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr Extent kPicture{320U, 200U};
// The shapes' distance from the camera, and the world's size of one pixel there, in game units.
constexpr double kViewDepth{4.0};
constexpr double kUnitsPerPixel{0.02};
// The widest tube in game units where the game layer names none.
constexpr double kWidest{2.6};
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
    // Colors of the mesh, which take the second program, and how much of them is gone at the picture's right
    // border.
    const Vector* vertexColor{};
    double fade{};
    // Its texture, as large as the picture, which takes the last two programs, and how bright its tubes are.
    const Texture* painting{};
    double paint{1.0};
    // How wide its tubes may be, if the game layer knows it by name.
    double named{};

    [[nodiscard]] std::size_t Kind() const { return (painting ? 2U : 0U) + (vertexColor ? 1U : 0U); }
};

// What a texture shows of a tube.
constexpr std::array<double, 4> kPaint{0.7, 0.8, 0.9, 0.9};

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
        const double color = draw.color[channel] * vertex * (draw.painting ? draw.paint * kPaint[channel] : 1.0);
        light[channel] = std::lerp(color, color * draw.property[channel], draw.influence) * (1.0 - draw.fog);
    }
    const double vertex = draw.vertexColor ? std::pow((*draw.vertexColor)[3], 2.2) : 1.0;
    const double opacity = draw.alpha * vertex * draw.propertyAlpha * (draw.painting ? kPaint[3] : 1.0);
    for (auto& channel : light) channel *= opacity;
    return light;
}

[[nodiscard]] Color Scaled(Color color, double scale)
{
    for (auto& channel : color) channel *= scale;
    return color;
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
    std::array<ComPtr<ID3D11PixelShader>, 4> gameShaders;
    std::array<ComPtr<ID3D11VertexShader>, 2> vertexShaders;
    ComPtr<ID3D11BlendState> additive;
    ComPtr<ID3D11DepthStencilState> depthState;
    ComPtr<ID3D11SamplerState> sampler;
    Texture noise;
    ComPtr<ID3D11Buffer> frameConstants, sentinelConstants;
    // Another mod's, bound beside the scene.
    ComPtr<ID3D11UnorderedAccessView> neighbor;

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
        const auto written = CreateSizedTexture(gpu, {1U, 1U, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_UNORDERED_ACCESS});
        CheckHresult(gpu.CreateUnorderedAccessView(written.texture.Get(), nullptr, &neighbor), "Neighbor's view");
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
        ShapeConstants shapes{};
        shapes.picture[2] = static_cast<float>(draw.fog);
        shapes.picture[3] = static_cast<float>(draw.fade);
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
        context.VSSetShader(vertexShaders[draw.vertexColor ? 1U : 0U].Get(), nullptr, 0);
        context.VSSetConstantBuffers(2, 1, shapeBuffer.GetAddressOf());
        context.VSSetConstantBuffers(12, 1, frameConstants.GetAddressOf());
        context.PSSetConstantBuffers(1, 1, materialBuffer.GetAddressOf());
        context.PSSetConstantBuffers(2, 1, geometryBuffer.GetAddressOf());
        context.PSSetConstantBuffers(12, 1, sentinelConstants.GetAddressOf());
        context.PSSetConstantBuffers(13, 1, sentinelConstants.GetAddressOf());
        context.PSSetShaderResources(0, 1, (draw.painting ? *draw.painting : noise).srv.GetAddressOf());
        context.PSSetShaderResources(8, 1, noise.srv.GetAddressOf());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        context.OMSetRenderTargetsAndUnorderedAccessViews(
            1, scene.rtv.GetAddressOf(), depth.Get(), 1, 1, neighbor.GetAddressOf(), nullptr);
        context.OMSetBlendState(additive.Get(), nullptr, 0xFFFFFFFFU);
        context.OMSetDepthStencilState(depthState.Get(), 3);
        context.PSSetShader(gameShaders[draw.Kind()].Get(), nullptr, 0);
    }

    // A bar, one texel for each pixel. Beside it are traces just too dark for a tube, but beside a dim bar only
    // black, because they would be nearly as bright.
    [[nodiscard]] Texture Paint(const Bar& bar, double paint = 1.0)
    {
        const float trace = paint < 1.0 ? 0.0F : 0.007F;
        std::vector<Vector> texels(std::size_t{kPicture[0]} * kPicture[1], {trace, trace, trace, 0.9F});
        for (std::size_t index = 0; index < texels.size(); ++index)
        {
            const auto [along, across] = bar.Place({index % kPicture[0] + 0.5, index / kPicture[0] + 0.5});
            if (std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width)
                texels[index] = Pack(Scaled({kPaint[0], kPaint[1], kPaint[2]}, paint), kPaint[3]);
        }
        const D3D11_SUBRESOURCE_DATA data{texels.data(), kPicture[0] * static_cast<UINT>(sizeof(Vector)), 0};
        return CreateSizedTexture(*device.device.Get(),
            {kPicture[0], kPicture[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    void Draw(const NeonDraw& draw)
    {
        Bind(draw);
        if (draw.named > 0.0) SetEffectDraw({.widestTube = static_cast<float>(draw.named)});
        device.context->Draw(6U * static_cast<UINT>(draw.bars.size()), 0);
        CheckState(draw);
    }

    [[nodiscard]] std::vector<Vector> Read() { return ReadTexturePixels<Vector>(device, scene); }

    // Whether the game's own shader drew the picture's middle.
    [[nodiscard]] bool DrewStandIn()
    {
        const auto middle = Read()[100U * kPicture[0] + 160U];
        return Color{middle[0], middle[1], middle[2]} == kGreenStandIn;
    }

    // What the depth program stored.
    [[nodiscard]] std::vector<std::uint32_t> ReadDepths()
    {
        auto copy = CreateSizedTexture(*device.device.Get(),
            {kPicture[0], kPicture[1], DXGI_FORMAT_R32_UINT, D3D11_BIND_RENDER_TARGET});
        ComPtr<ID3D11Resource> depths;
        g_neonTubes.depth.view->GetResource(&depths);
        CheckHresult(depths.As(&copy.texture), "Neon depths");
        return ReadTexturePixels<std::uint32_t>(device, copy);
    }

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
        FO4HDR_WARP_CHECK(shader.Get() == gameShaders[draw.Kind()].Get());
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
        ComPtr<ID3D11UnorderedAccessView> view;
        context.OMGetRenderTargetsAndUnorderedAccessViews(1, &target, &depthView, 1, 1, &view);
        FO4HDR_WARP_CHECK(target.Get() == scene.rtv.Get() && depthView.Get() == depth.Get());
        FO4HDR_WARP_CHECK(view.Get() == neighbor.Get());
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
    FO4HDR_WARP_CHECK(g_neonTubes.mask.view != nullptr);
}

// The largest channel's error, or 0 where nothing is expected.
[[nodiscard]] double Difference(const Vector& pixel, const std::optional<Color>& wanted)
{
    double worst{};
    for (std::size_t channel = 0; wanted && channel < wanted->size(); ++channel)
        worst = std::max(worst, std::abs(pixel[channel] - (*wanted)[channel]));
    return worst;
}

// Whether the pixels are as expected, but for this share of the lit ones: beside a slanted edge single pixels
// take the staircase for the tube's side.
template <class Expected>
[[nodiscard]] bool Matches(
    const std::vector<Vector>& pixels, double tolerance, Expected expected, double strays = 0.0)
{
    double worst{}, off{}, lit{};
    Point where{};
    for (std::size_t index = 0; index < pixels.size(); ++index)
    {
        const Point at{index % kPicture[0] + 0.5, index / kPicture[0] + 0.5};
        const auto wanted = expected(at);
        const double error = Difference(pixels[index], wanted);
        lit += wanted && (*wanted)[0] > 0.0;
        off += error > tolerance;
        if (error > worst) { worst = error; where = at; }
    }
    if (off <= strays * lit) return true;
    std::cerr << "Neon tube differs by " << worst << " at " << where[0] << ", " << where[1] << " and too much in " << off
              << " pixels of " << lit << '\n';
    return false;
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
                FO4HDR_WARP_CHECK(Matches(pixels, 0.05 * light[0], model, 0.005));
                FO4HDR_WARP_CHECK(std::abs(sum / count - 1.0) < 0.04 * percent / 100.0 + 0.005);
            }
    }
}

// Neon with a texture against the model, and without a name, which counts for one draw, the game's own.
void CheckTexturedTube(NeonFixture& fixture, NeonDraw draw, const Bar& bar)
{
    fixture.NextFrame();
    fixture.Draw(draw);
    const auto light = FlatLight(draw);
    // Half a pixel is a larger share of a thin tube.
    const double tolerance = 3.0 / bar.width * light[0];
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), tolerance, [&](Point at) -> std::optional<Color> {
        const auto [along, across] = bar.Place(at);
        const bool beside = std::abs(across) > 0.5 * bar.width + 1.0 || std::abs(along) > 0.5 * bar.length + 1.0;
        return beside ? Color{} : RoundLight(bar, light, at);
    }, 0.005));
    draw.named = 0.0;
    fixture.NextFrame();
    fixture.Draw(draw);
    FO4HDR_WARP_CHECK(fixture.DrewStandIn());
}

// Tubes that only a texture shows, and a mesh's own with one, are as round as others, white and dim ones too. In a thin
// one the search for the middle starts beside it, on the same mesh.
void VerifyTexturedTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    const Bar sheet{.length = 2.0 * kPicture[0], .width = 2.0 * kPicture[1]};
    const auto plain = fixture.Paint(sheet);
    NeonDraw draw{.color = {2.4, 2.4, 2.4}, .property = {0.9, 0.7, 0.5}, .propertyAlpha = 0.8, .influence = 0.4,
        .fog = 0.25, .alphaTest = 0.5, .shown = 0.95, .named = kWidest};
    for (const double width : {60.0, 24.0})
    {
        const Bar bar{.length = 170.0, .width = width, .degrees = 30.0};
        const auto tube = fixture.Paint(bar);
        for (const auto* vertexColor : {static_cast<const Vector*>(nullptr), &kVertexColor})
        {
            draw.vertexColor = vertexColor;
            draw.bars = {sheet};
            draw.painting = &tube;
            CheckTexturedTube(fixture, draw, bar);
            draw.bars = {bar};
            draw.painting = &plain;
            CheckTexturedTube(fixture, draw, bar);
        }
    }
    // As dark as the darkest spots on the tubes of Fiddler's Green.
    draw.paint = 0.017;
    draw.bars = {sheet};
    const Bar bar{.length = 170.0, .degrees = 30.0};
    const auto dim = fixture.Paint(bar, draw.paint);
    draw.painting = &dim;
    CheckTexturedTube(fixture, draw, bar);
}

// The alpha test and the fade-in go by the texture's opacity.
void VerifyTextureOpacity(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto tube = fixture.Paint(Bar{});
    for (const auto& [alphaTest, shown] : {std::pair{0.95, 1.0}, std::pair{0.0, 0.85}})
    {
        fixture.NextFrame();
        fixture.Draw({.alphaTest = alphaTest, .shown = shown, .painting = &tube, .named = kWidest});
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.0, [](Point) { return std::optional{Color{}}; }));
    }
}

// Where the game layer knows the neon by name, wider tubes than usual are round, and the usual ones do not run into
// each other across a gap of 0.16 units, which the search for the edge would miss with longer steps.
void VerifyWideNamedTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    const Bar wide{.length = 300.0, .width = 160.0};
    const Bar upper{.middle = {160.0, 66.0}}, lower{.middle = {160.0, 134.0}};
    for (const auto& bars : {std::vector{wide}, std::vector{upper, lower}})
    {
        const NeonDraw draw{.bars = bars, .vertexColor = &kVertexColor, .named = 6.0};
        fixture.NextFrame();
        fixture.Draw(draw);
        const auto light = FlatLight(draw);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.05 * light[0],
            [&](Point at) { return RoundLight(at[1] < 100.0 ? bars.front() : bars.back(), light, at); }));
    }
}

// How far the stored ways to the nearest edge turn from the true one on average, in degrees, on one side of a
// bar: beside an edge, its staircase of pixels turns single ones either way.
[[nodiscard]] double MeanTurn(const std::vector<std::uint32_t>& depths, const Bar& bar, double side)
{
    const double wanted = (bar.degrees + side * 90.0) * std::numbers::pi / 180.0;
    double sum{}, count{};
    for (std::size_t index = 0; index < depths.size(); ++index)
    {
        const auto [along, across] = bar.Place({index % kPicture[0] + 0.5, index / kPicture[0] + 0.5});
        // Neither on the edge itself nor near the middle line, where both edges are as near.
        const double out = side * across;
        const bool between = std::min(out - 3.0, 0.5 * bar.width - 2.0 - out) >= 0.0;
        if (!between || std::abs(along) > 0.5 * (bar.length - bar.width)) continue;
        sum += std::remainder((depths[index] >> 16U & 255U) * std::numbers::pi / 128.0 - wanted,
            2.0 * std::numbers::pi);
        ++count;
    }
    return sum / count * 180.0 / std::numbers::pi;
}

// Edges that face every way round, also just short of a full turn.
void VerifyEdgeDirections(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    for (double degrees = 5.0; degrees < 180.0; degrees += 15.0)
    {
        const Bar bar{.length = 170.0, .degrees = degrees};
        fixture.NextFrame();
        fixture.Draw({.bars = {bar}});
        const auto depths = fixture.ReadDepths();
        for (const double side : {-1.0, 1.0})
        {
            const double turn = MeanTurn(depths, bar, side);
            if (std::abs(turn) >= 3.0)
                std::cerr << "Edges at " << degrees + side * 90.0 << " degrees are stored " << turn << " off\n";
            FO4HDR_WARP_CHECK(std::abs(turn) < 3.0);
        }
    }
}

// A lamp whose vertex colors fade to black along it, or across it: as round as its light is bright, without
// a step where it gets dim.
void VerifyFadingTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kFull{1.0F, 1.0F, 1.0F, 1.0F};
    for (const auto& bar : {Bar{}, Bar{.middle = {130.0, 100.0}, .length = 170.0, .degrees = 90.0}})
    {
        fixture.NextFrame();
        fixture.Draw({.bars = {bar}, .vertexColor = &kFull, .fade = 1.0});
        const auto model = [&](Point at) {
            const auto light = Scaled(kNeonRed, std::pow(1.0 - at[0] / kPicture[0], 2.2));
            const double shine = std::clamp(light[0] / 0.45 - 1.0, 0.0, 1.0);
            auto shaded = RoundLight(bar, light, at);
            for (std::size_t channel = 0; shaded && channel < light.size(); ++channel)
                (*shaded)[channel] = std::lerp(light[channel], (*shaded)[channel], shine);
            return shaded;
        };
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.03 * kNeonRed[0], model, 0.005));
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
        NeonDraw{.color = {0.4, 0.01, 0.01}},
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
            // Only near a panel's corners, within half the widest tube, may it be rounded.
            const double corner = 1.3 / kUnitsPerPixel;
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
        FO4HDR_WARP_CHECK(shading(side, side) < 0.8 && shading(side, -side) < 0.8);
    }
}

// The shape that bars make together, with each pixel's depth in it measured exactly.
class Shape
{
public:
    explicit Shape(const std::vector<Bar>& bars)
    {
        ForEachPixel([&](int x, int y) { inside_[Index(x, y)] = Covered(bars, {x + 0.5, y + 0.5}); });
        ForEachPixel([&](int x, int y) { steps_[Index(x, y)] = ColumnSteps(x, y); });
        ForEachPixel([&](int x, int y) { depths_[Index(x, y)] = Measure(x, y); });
    }

    // Pixels to the edge, 0 outside.
    [[nodiscard]] double Depth(int x, int y) const { return depths_[Index(x, y)]; }

    // The shading the record asks for: a pixel's own depth against that of every place, each less 0.35 of the
    // way there.
    [[nodiscard]] double Shading(int x, int y) const
    {
        constexpr double kPath = 0.35;
        const double own = Depth(x, y);
        double best = own;
        ForEachPixel([&](int column, int row) {
            const double depth = Depth(column, row);
            if (depth > best) best = std::max(best, depth - kPath * std::hypot(row - y, column - x));
        });
        return RoundShading((best - own) / (best - kPath * own));
    }

private:
    static constexpr int kColumns = kPicture[0], kRows = kPicture[1];
    static constexpr std::size_t kPixels = std::size_t{kPicture[0]} * kPicture[1];
    // Farther than the edge of any shape here.
    static constexpr int kFar = 70;

    template <class Visit>
    static void ForEachPixel(Visit visit)
    {
        for (int index = 0; index < kColumns * kRows; ++index) visit(index % kColumns, index / kColumns);
    }

    [[nodiscard]] static std::size_t Index(int x, int y) { return static_cast<std::size_t>(y * kColumns + x); }

    [[nodiscard]] static bool Covered(const std::vector<Bar>& bars, Point at)
    {
        return std::ranges::any_of(bars, [&](const Bar& bar) {
            const auto [along, across] = bar.Place(at);
            return std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
        });
    }

    // Up or down to the nearest pixel outside.
    [[nodiscard]] int ColumnSteps(int x, int y) const
    {
        const int limit = std::min({y, kRows - 1 - y, kFar});
        for (int steps = 0; steps < limit; ++steps)
            if (!inside_[Index(x, y - steps)] || !inside_[Index(x, y + steps)]) return steps;
        return limit;
    }

    // The nearest of all columns' own nearest, to the edge between the two pixels.
    [[nodiscard]] double Measure(int x, int y) const
    {
        if (!inside_[Index(x, y)]) return 0.0;
        int nearest = kFar * kFar;
        for (int column = std::max(x - kFar, 0); column < std::min(x + kFar, kColumns); ++column)
        {
            const int steps = steps_[Index(column, y)];
            nearest = std::min(nearest, (column - x) * (column - x) + steps * steps);
        }
        return std::sqrt(nearest) - 0.5;
    }

    std::vector<bool> inside_ = std::vector<bool>(kPixels);
    std::vector<int> steps_ = std::vector<int>(kPixels);
    std::vector<double> depths_ = std::vector<double>(kPixels);
};

// The light of a drawn shape against a flat one's.
struct DrawnShape
{
    std::vector<Vector> pixels;
    double light{};

    [[nodiscard]] double Shading(int x, int y) const
    {
        return pixels[static_cast<std::size_t>(y) * kPicture[0] + static_cast<std::size_t>(x)][0] / light;
    }
};

// How far a shape is from the model on average, and the share of its pixels that are far off: beside a
// staircase of an edge single ones may be. Every third pixel both ways counts.
[[nodiscard]] std::array<double, 2> ShapeErrors(const DrawnShape& drawn, const Shape& shape)
{
    double sum{}, off{}, count{};
    for (int y = 1; y < static_cast<int>(kPicture[1]); y += 3)
        for (int x = 1; x < static_cast<int>(kPicture[0]); x += 3)
        {
            if (shape.Depth(x, y) < 1.5) continue;
            const double error = std::abs(drawn.Shading(x, y) - shape.Shading(x, y));
            sum += error;
            off += error > 0.35;
            ++count;
        }
    return {sum / count, off / count};
}

// The darkest place on the bars' middle lines, but for their ends.
[[nodiscard]] double DarkestMiddle(const DrawnShape& drawn, const std::vector<Bar>& bars)
{
    double darkest{2.0};
    for (const auto& bar : bars)
    {
        const double angle = bar.degrees * std::numbers::pi / 180.0;
        for (double along = bar.width - 0.5 * bar.length; along < 0.5 * bar.length - bar.width; along += 2.0)
            darkest = std::min(darkest, drawn.Shading(static_cast<int>(bar.middle[0] + along * std::cos(angle)),
                static_cast<int>(bar.middle[1] + along * std::sin(angle))));
    }
    return darkest;
}

// Where tubes meet, as in the letters T, V and E and in a crossing, the light follows the shape they make
// together, and each tube's middle stays bright through the joint.
void VerifyJoints(Device& device)
{
    constexpr double kFront = 0.4;
    const std::array letters{
        std::vector{Bar{.middle = {160.0, 45.0}, .length = 200.0, .width = 40.0, .depth = kFront},
            Bar{.middle = {160.0, 110.0}, .length = 130.0, .width = 40.0, .degrees = 90.0}},
        std::vector{Bar{.middle = {130.0, 100.0}, .length = 170.0, .width = 36.0, .degrees = 70.0, .depth = kFront},
            Bar{.middle = {186.0, 100.0}, .length = 170.0, .width = 36.0, .degrees = 110.0}},
        std::vector{Bar{.middle = {120.0, 100.0}, .length = 180.0, .width = 50.0, .degrees = 90.0, .depth = kFront},
            Bar{.middle = {170.0, 100.0}, .length = 100.0, .width = 26.0}},
        std::vector{Bar{.length = 190.0, .width = 40.0, .degrees = 25.0, .depth = kFront},
            Bar{.length = 180.0, .width = 30.0, .degrees = 100.0}}};
    NeonFixture fixture(device);
    TurnOn(fixture);
    for (const auto& bars : letters)
    {
        fixture.NextFrame();
        fixture.Draw({.bars = bars});
        const DrawnShape drawn{fixture.Read(), FlatLight({})[0]};
        const auto [mean, farOff] = ShapeErrors(drawn, Shape(bars));
        const double darkest = DarkestMiddle(drawn, bars);
        const bool follows = mean <= 0.05 && farOff <= 0.02 && darkest >= 1.2;
        if (!follows)
            std::cerr << "A joint is off by " << mean << " on average, " << farOff
                      << " of its pixels far off, its darkest middle " << darkest << '\n';
        FO4HDR_WARP_CHECK(follows);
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

// The night's setting has the programs made by day, when no draw takes them yet.
void VerifyNeonReadyForNight(Device& device)
{
    NeonFixture fixture(device);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubes.ready);
    g_outdoorSettings[1].lighting.neonRoundnessPercent = 100.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonTubes.ready && !g_neonTubesActive);
    g_outdoorSettings = {};
}

// The game's own shader draws while the setting is off, before the mask exists, in another size's target and
// inside an occlusion query.
void VerifyWhenNeonRuns(Device& device)
{
    NeonFixture fixture(device);
    const auto drewStandIn = [&] { return fixture.DrewStandIn(); };
    fixture.NextFrame();
    fixture.Draw({});
    FO4HDR_WARP_CHECK(!g_neonTubesActive && drewStandIn());
    g_activeSettings.lighting.neonRoundnessPercent = 100.0;
    fixture.NextFrame();
    // The programs do not wait for a tube.
    const auto* const program = g_neonTubes.programs[0].Get();
    FO4HDR_WARP_CHECK(program != nullptr);
    fixture.Draw({});
    FO4HDR_WARP_CHECK(g_neonTubesActive && !g_neonTubes.mask.view && drewStandIn());
    FO4HDR_WARP_CHECK(ReadGameLightGains().neonTubes);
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

    // Nor by itself, until it has been the only one for a while. A larger one gets its images at once. The
    // programs outlast both changes.
    for (std::uint32_t frame = 1; frame <= kNeonIdleFrames; ++frame)
    {
        FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
        fixture.Bind({});
        device.context->OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
        device.context->Draw(6, 0);
        fixture.NextFrame();
    }
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{64U, 64U}));
    fixture.Draw({});
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
    FO4HDR_WARP_CHECK(g_neonTubes.programs[0].Get() == program);

    g_activeSettings.lighting.neonRoundnessPercent = 0.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubesActive && !g_neonTubes.mask.view);
    fixture.Draw({});
    FO4HDR_WARP_CHECK(drewStandIn());
}

// One of the widest tube's widths in pixels at which rounding cannot show.
constexpr double kFar{2.49};

// From where the widest tube is at most 2.5 pixels wide, the game's shader draws alone. What the game layer says of the
// distance counts for one draw.
void VerifyFarTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto rounds = [&](std::optional<double> widestPixels, float named = 0.0F) {
        fixture.NextFrame();
        const double widest = named > 0.0F ? named : kWidest;
        if (widestPixels) SetEffectDraw({static_cast<float>(widest * kPicture[0] / *widestPixels), named});
        const auto before = g_neonTubes.draw;
        fixture.Draw({});
        return g_neonTubes.draw != before;
    };
    FO4HDR_WARP_CHECK(rounds(std::nullopt) && rounds(2.51) && !rounds(kFar) && !rounds(0.1) && rounds(std::nullopt));
    FO4HDR_WARP_CHECK(rounds(2.51, 6.0F) && !rounds(kFar, 6.0F));
}

// Our shader would draw every width flat there, too.
void VerifyFarTubesAreFlat(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    FrameConstants frame{};
    frame.values[20][0] = static_cast<float>(0.5 * kWidest / kFar * kPicture[0] / kViewDepth);
    fixture.frameConstants = CreateConstantBuffer(*device.device.Get(), frame);
    for (const double width : {1.0, 2.0, 3.0, 4.0, 12.0})
    {
        // No pixel's center lies on an edge.
        const Bar bar{.middle = {160.2, 100.3}, .width = width};
        fixture.NextFrame();
        const auto before = g_neonTubes.draw;
        fixture.Draw({.bars = {bar}});
        const auto light = FlatLight({});
        FO4HDR_WARP_CHECK(g_neonTubes.draw != before);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-5, [&](Point at) -> std::optional<Color> {
            const auto [along, across] = bar.Place(at);
            const bool inside = std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
            return Scaled(light, inside ? 1.0 : 0.0);
        }));
    }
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
    VerifyNeonReadyForNight(native);
    VerifyWhenNeonRuns(native);
    VerifyRoundTubes(native);
    VerifyTexturedTubes(native);
    VerifyTextureOpacity(native);
    VerifyWideNamedTubes(native);
    VerifyEdgeDirections(native);
    VerifyFadingTubes(native);
    VerifyFlatShapes(native);
    VerifyLamp(native);
    VerifyJoints(native);
    VerifyTubeAcrossBorder(native);
    VerifyNeighbors(native);
    VerifyNeonDepth(native);
    VerifyFarTubes(native);
    VerifyFarTubesAreFlat(native);
    VerifyNeonInSdr(native);
    std::cout << "Neon tubes: round and joined against separate models, flat shapes, neighbors, depth and the game's state checked\n";
}

} // namespace fo4hdr::tests::gpu
