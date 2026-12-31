// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Draws like the game's neon in a hooked context, for the tests of what they get and of what reads them.
#pragma once

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/NeonTubeResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <vector>

namespace fo4hdr::tests::gpu {

inline constexpr Extent kPicture{320U, 200U};
// The shapes' distance from the camera, and the world's size of one pixel there, in game units.
inline constexpr double kViewDepth{400.0};
inline constexpr double kUnitsPerPixel{0.02};
// A step in which NeonTubeConstants.hlsli's NeonNearness stores a distance from the camera, as a share of it.
inline constexpr double kDepthStep{13.0 * std::numbers::ln2 / 65536.0};
// The widest tube in game units where the game layer names none.
inline constexpr double kWidest{2.6};
inline constexpr std::array<double, 3> kNeonRed{2.84, 0.16, 0.10};
inline constexpr std::array<double, 3> kGreenStandIn{0.0, 8.0, 0.0};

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
    // How much its depth grows across it.
    double slant{};
    // The side of a mesh that faces away from the view, which the game does not draw.
    bool turnedAway{};
    // From the camera, in game units.
    double distance{kViewDepth};

    // A little farther or nearer, as its depth says, at a place from one side, -0.5, to the other.
    [[nodiscard]] double ViewDepth(double across = 0.0) const
    {
        return distance + 0.1 * kViewDepth * (depth + across * slant - 0.5);
    }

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
    // Its size, the fog and how much of the colors fades.
    Vector picture{};
    Vector vertexColor{1.0F, 1.0F, 1.0F, 1.0F};
    std::array<Vector, 32> corners{};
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
    std::array<Vector, 24> values{};
};
// Where they lie in the buffer that is bound.
inline constexpr UINT kFrameFirst{16}, kFrameCount{32};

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
inline constexpr std::array<double, 4> kPaint{0.7, 0.8, 0.9, 0.9};

[[nodiscard]] inline Vector Pack(const Color& color, double w)
{
    return {static_cast<float>(color[0]), static_cast<float>(color[1]), static_cast<float>(color[2]),
        static_cast<float>(w)};
}

// What the game adds to the picture: its own formula, written out again.
[[nodiscard]] inline Color FlatLight(const NeonDraw& draw)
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

[[nodiscard]] inline Color Scaled(Color color, double scale)
{
    for (auto& channel : color) channel *= scale;
    return color;
}

// The brightness across a lit glass tube against its mean, for a place from -1 to 1.
[[nodiscard]] inline double RoundShading(double across)
{
    return 0.27 + 1.24 * std::pow(std::max(1.0 - across * across, 0.0), 1.5);
}

// The game's scene, depth and constants in a hooked context, and a stand-in for its neon shaders.
struct NeonFixture : SharedPresentationContextFixture
{
    // Whether the game layer tells that the tubes are far away, so that each pixel looks for its edge itself.
    static inline bool farAway{};
    NeonTubeResources savedTubes{g_neonTubes};
    // The size of the target that the tubes are drawn to, and of the picture in its corner, which dynamic resolution
    // makes smaller.
    Extent drawn, view;
    Texture scene;
    ComPtr<ID3D11DepthStencilView> depth;
    std::array<ComPtr<ID3D11PixelShader>, 4> gameShaders;
    std::array<ComPtr<ID3D11VertexShader>, 2> vertexShaders;
    ComPtr<ID3D11BlendState> additive;
    ComPtr<ID3D11DepthStencilState> depthState;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11SamplerState> sampler;
    Texture noise;
    ComPtr<ID3D11Buffer> frameConstants, sentinelConstants;
    // Another mod's, bound beside the scene, and its slot.
    ComPtr<ID3D11UnorderedAccessView> neighbor;
    UINT neighborSlot{2};

    explicit NeonFixture(Device& source, Extent size = kPicture) :
        SharedPresentationContextFixture(source), drawn(size), view(size)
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
        SetPixel(kUnitsPerPixel);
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

    // The game binds a part of a larger buffer.
    void SetFrame(const FrameConstants& frame)
    {
        std::array<Vector, kFrameFirst + kFrameCount> values{};
        values.fill({1.0e9F, 1.0e9F, 1.0e9F, 1.0e9F});
        std::ranges::copy(frame.values, values.begin() + kFrameFirst);
        frameConstants = CreateConstantBuffer(*device.device.Get(), values);
    }

    // How large a pixel is in game units, so far from the camera.
    void SetPixel(double units, double distance = kViewDepth)
    {
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * units * drawn[0] / distance);
        SetFrame(frame);
    }

    void CreateTargets()
    {
        auto& gpu = *device.device.Get();
        scene = CreateSizedTexture(gpu, {drawn[0], drawn[1], DXGI_FORMAT_R32G32B32A32_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
        const auto depthTexture = CreateSizedTexture(
            gpu, {drawn[0], drawn[1], DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL});
        CheckHresult(gpu.CreateDepthStencilView(depthTexture.texture.Get(), nullptr, &depth), "Neon depth view");
        constexpr std::array<float, 4> kHalf{0.0F, 0.0F, 0.0F, 0.5F};
        const D3D11_SUBRESOURCE_DATA data{kHalf.data(), sizeof(kHalf), 0};
        noise = CreateSizedTexture(
            gpu, {1U, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
        const auto written = CreateSizedTexture(gpu, {1U, 1U, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_UNORDERED_ACCESS});
        CheckHresult(gpu.CreateUnorderedAccessView(written.texture.Get(), nullptr, &neighbor), "Neighbor's view");
    }

    // The states the game draws these effects with.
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
        SetRasterizer({D3D11_FILL_SOLID, D3D11_CULL_BACK, TRUE, 0, -100.0F, 0.0F, TRUE, FALSE, FALSE, FALSE});
        sampler = CreateClampPointSampler(gpu);
    }

    void SetRasterizer(const D3D11_RASTERIZER_DESC& description)
    {
        CheckHresult(device.device->CreateRasterizerState(&description, rasterizer.ReleaseAndGetAddressOf()),
            "Neon rasterizer state");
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
        const std::array size{static_cast<float>(view[0]), static_cast<float>(view[1])};
        ShapeConstants shapes{
            .picture = {size[0], size[1], static_cast<float>(draw.fog), static_cast<float>(draw.fade)}};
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
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, size[0], size[1], 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.RSSetState(rasterizer.Get());
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.VSSetShader(vertexShaders[draw.vertexColor ? 1U : 0U].Get(), nullptr, 0);
        context.VSSetConstantBuffers(2, 1, shapeBuffer.GetAddressOf());
        g_rendererDevice.activeContext1->VSSetConstantBuffers1(
            12, 1, frameConstants.GetAddressOf(), &kFrameFirst, &kFrameCount);
        context.PSSetConstantBuffers(1, 1, materialBuffer.GetAddressOf());
        context.PSSetConstantBuffers(2, 1, geometryBuffer.GetAddressOf());
        context.PSSetConstantBuffers(12, 1, sentinelConstants.GetAddressOf());
        context.PSSetConstantBuffers(13, 1, sentinelConstants.GetAddressOf());
        context.PSSetShaderResources(0, 1, (draw.painting ? *draw.painting : noise).srv.GetAddressOf());
        const std::array views{noise.srv.Get(), noise.srv.Get()};
        context.PSSetShaderResources(8, 2, views.data());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        context.OMSetRenderTargetsAndUnorderedAccessViews(
            1, scene.rtv.GetAddressOf(), depth.Get(), neighborSlot, 1, neighbor.GetAddressOf(), nullptr);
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
        // Thirty pixels for the widest tube.
        const double viewWidth = farAway ? std::max(draw.named, kWidest) * view[0] / 30.0 : 0.0;
        if (draw.named > 0.0 || farAway)
            SetEffectDraw({static_cast<float>(viewWidth), static_cast<float>(draw.named)});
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

    // What the depth program stored, or the one that looks for four pixels at once.
    [[nodiscard]] std::vector<std::uint32_t> ReadDepths(const NeonImage& image = g_neonTubes.depth)
    {
        const UINT part = &image == &g_neonTubes.quarter ? 2U : 1U;
        auto copy = CreateSizedTexture(*device.device.Get(),
            {kPicture[0] / part, kPicture[1] / part, DXGI_FORMAT_R32_UINT, D3D11_BIND_RENDER_TARGET});
        ComPtr<ID3D11Resource> depths;
        image.view->GetResource(&depths);
        CheckHresult(depths.As(&copy.texture), "Neon depths");
        return ReadTexturePixels<std::uint32_t>(device, copy);
    }

private:
    // What faces the view turns to the left, and what faces away to the right.
    [[nodiscard]] static Vector Corner(const Bar& bar, std::size_t number)
    {
        constexpr std::array<std::size_t, 4> kLeft{0, 2, 1, 3};
        const std::size_t corner = bar.turnedAway ? number : kLeft[number];
        const double angle = bar.degrees * std::numbers::pi / 180.0;
        const double along = (corner % 2U == 0U ? -0.5 : 0.5) * bar.length;
        const double side = corner < 2U ? -0.5 : 0.5;
        const double across = side * bar.width;
        return {static_cast<float>(bar.middle[0] + along * std::cos(angle) - across * std::sin(angle)),
            static_cast<float>(bar.middle[1] + along * std::sin(angle) + across * std::cos(angle)),
            static_cast<float>(bar.depth + side * bar.slant), static_cast<float>(bar.ViewDepth(side))};
    }

protected:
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
        for (const UINT slot : {8U, 9U})
        {
            ComPtr<ID3D11ShaderResourceView> resource;
            context.PSGetShaderResources(slot, 1, &resource);
            FO4HDR_WARP_CHECK(resource.Get() == noise.srv.Get());
        }
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11DepthStencilView> depthView;
        ComPtr<ID3D11UnorderedAccessView> view;
        context.OMGetRenderTargetsAndUnorderedAccessViews(1, &target, &depthView, neighborSlot, 1, &view);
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
        ComPtr<ID3D11RasterizerState> sides;
        context.RSGetState(&sides);
        FO4HDR_WARP_CHECK(sides.Get() == rasterizer.Get());
        D3D11_VIEWPORT viewport{};
        UINT count = 1;
        context.RSGetViewports(&count, &viewport);
        const std::array size{static_cast<float>(this->view[0]), static_cast<float>(this->view[1])};
        FO4HDR_WARP_CHECK((std::array{viewport.Width, viewport.Height} == size));
    }
};

// Turns Neon Roundness on and gives it images of the scene's size.
inline void TurnOn(NeonFixture& fixture, double percent = 100.0)
{
    g_activeSettings.lighting.neonRoundnessPercent = percent;
    fixture.NextFrame();
    fixture.Draw({});
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonTubes.spans.view != nullptr);
}

// Ends the program if the graphics card does not get done with its work, which nothing else could wait for.
inline void RequireDone(Device& device)
{
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC description{D3D11_QUERY_EVENT, 0};
    CheckHresult(device.device->CreateQuery(&description, &done), "Query for the end of the work");
    device.context->End(done.Get());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (device.context->GetData(done.Get(), nullptr, 0, 0) == S_FALSE)
    {
        if (std::chrono::steady_clock::now() > deadline)
        {
            std::cerr << "A neon draw never ends\n";
            std::_Exit(EXIT_FAILURE);
        }
        Sleep(1);
    }
}

// The largest channel's error, which has no limit for what is no number, or 0 where nothing is expected.
[[nodiscard]] inline double Difference(const Vector& pixel, const std::optional<Color>& wanted)
{
    double worst{};
    for (std::size_t channel = 0; wanted && channel < wanted->size(); ++channel)
    {
        const double error = std::abs(pixel[channel] - (*wanted)[channel]);
        worst = std::max(worst, std::isfinite(error) ? error : std::numeric_limits<double>::infinity());
    }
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
    std::cerr << "Neon tube differs by " << worst << " at " << where[0] << ", " << where[1] << " and too much in "
              << off << " pixels of " << lit << '\n';
    return false;
}

// Whether two pictures are the same to a twentieth of the flat light, but for this share of the lit pixels.
[[nodiscard]] inline bool LooksLike(
    const std::vector<Vector>& pixels, const std::vector<Vector>& other, double strays = 0.0)
{
    return Matches(pixels, 0.05 * kNeonRed[0], [&](Point at) {
        const auto& pixel = other[static_cast<std::size_t>(at[1]) * kPicture[0] + static_cast<std::size_t>(at[0])];
        return std::optional{Color{pixel[0], pixel[1], pixel[2]}};
    }, strays);
}

} // namespace fo4hdr::tests::gpu
