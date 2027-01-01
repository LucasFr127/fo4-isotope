// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonDrawFixture.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/NeonLightResources.hpp"
#include "resources/SceneLightResources.hpp"
#include "GameLightGains.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The world's size of one pixel at the tubes, in game units: the usual tube is then 12 pixels wide, as some steps away.
constexpr double kUnits{0.1};
// The game's nearest and farthest depth.
constexpr double kNear{15.0}, kFar{350000.0};
// The game's own neon shader stands in as a bright green.
constexpr double kGreen{8.0};
constexpr Bar kTube{.length = 120.0, .width = 12.0};

// What lies behind the tubes.
struct Wall
{
    // In units behind the tubes, in the picture's left half and in its right one.
    std::array<double, 2> behind{2.0, 2.0};
    Color paint{1.0, 1.0, 1.0};
    // The luminance of the game's light on white paper there, and of what its lamp pass keeps apart from that.
    double daylight{}, lamps{};
    // The material tag of its pixels, which Community Shaders' True PBR takes for light with the paint in it.
    double tag{};
    // Whether the depth has a texel for each pixel of the tone map, however large the game drew.
    bool depthFillsPicture{};
    // What the depth holds in the right half in place of a wall there.
    std::optional<float> depthRight;
};

// The light a round tube of brightness 1 gives white paper, summed up over its picture: each of its places shines the
// same way in every direction, from the tube's middle, which is 0.8 units nearer than its face.
[[nodiscard]] double LightOnWall(const Bar& bar, Point at, double behind, double units = kUnits)
{
    const double away = behind + 0.8;
    double sum{};
    for (double along = 0.5 - 0.5 * bar.length; along < 0.5 * bar.length; ++along)
        for (double across = 0.5 - 0.5 * bar.width; across < 0.5 * bar.width; ++across)
        {
            const double x = units * (bar.middle[0] + along - at[0]), y = units * (bar.middle[1] + across - at[1]);
            sum += away / std::pow(away * away + x * x + y * y, 1.5);
        }
    return 0.25 * sum * units * units;
}

// Neon in front of a wall, then the game's tone map. The base's scene holds the picture it reads.
struct NeonLightFixture : NeonFixture
{
    NeonLightResources savedLight{g_neonLight};
    SceneLightResources savedSurfaces{g_sceneLight};
    std::array<std::uint32_t, 2> savedSize{g_presentation.width, g_presentation.height};
    double savedKept{std::exchange(g_keptNeonLightPercent, 0.0)};
    ComPtr<ID3D11PixelShader> toneMap;
    ComPtr<ID3D11Buffer> toneMapConstants, computeConstants;
    Texture picture;
    // The size of the tone map's target.
    Extent size;

    explicit NeonLightFixture(Device& source, Extent wanted = kPicture) : NeonFixture(source, wanted), size(wanted)
    {
        auto& gpu = *device.device.Get();
        g_neonLight = {};
        g_sceneLight = {};
        SetUnits(kUnits);
        toneMapConstants = CreateConstantBuffer(gpu, FrameConstants{});
        computeConstants = CreateConstantBuffer(gpu, FrameConstants{});
        toneMap = CreatePixelShader(gpu, generated::test::kNeonTubeStandInPs);
        auto* shader = toneMap.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(RenoDxShaderPass::toneMapA)}.Register(S_OK, &shader);
        Resize(size);
    }
    ~NeonLightFixture()
    {
        g_neonLight = savedLight;
        g_sceneLight = savedSurfaces;
        g_presentation.width = savedSize[0];
        g_presentation.height = savedSize[1];
        g_keptNeonLightPercent = savedKept;
    }
    NeonLightFixture(const NeonLightFixture&) = delete;
    NeonLightFixture& operator=(const NeonLightFixture&) = delete;

    // The frame's constants for a world in which one pixel at the tubes is this large.
    void SetUnits(double units)
    {
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * units * view[0] / kViewDepth);
        frame.values[22][3] = 1.0F;
        frame.values[23] = {0.0F, 0.0F, static_cast<float>(1.0 / kFar - 1.0 / kNear), static_cast<float>(1.0 / kNear)};
        SetFrame(frame);
    }

    void Resize(Extent wanted)
    {
        size = wanted;
        g_presentation.width = size[0];
        g_presentation.height = size[1];
        picture = CreateSizedTexture(*device.device.Get(), {size[0], size[1], DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
    }

    void NextFrame()
    {
        NeonFixture::NextFrame();
        CommitNeonLightAtEndPresent(device.device.Get(), g_activeSettings);
    }

    // Neon in one frame has the next one's images made.
    void TurnOn(double percent = 100.0, double roundness = 0.0)
    {
        g_activeSettings.lighting.neonRoundnessPercent = roundness;
        g_activeSettings.lighting.neonSurfaceLightPercent = percent;
        NextFrame();
        Draw({});
        NextFrame();
        FO4HDR_WARP_CHECK(g_neonLight.mixed.srv != nullptr);
    }

    [[nodiscard]] Texture Uniform(const Vector& value)
    {
        const std::vector<Vector> texels(std::size_t{drawn[0]} * drawn[1], value);
        const D3D11_SUBRESOURCE_DATA data{texels.data(), drawn[0] * static_cast<UINT>(sizeof(Vector)), 0};
        return CreateSizedTexture(*device.device.Get(),
            {drawn[0], drawn[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    // As the game stores it: its first hundredth is the first person's.
    [[nodiscard]] Texture Depth(const Wall& wall)
    {
        const auto [width, height] = wall.depthFillsPicture ? size : drawn;
        std::vector<float> texels(std::size_t{width} * height);
        for (std::size_t index = 0; index < texels.size(); ++index)
        {
            const bool right = index % width >= width / 2U;
            const double ahead = Bar{}.ViewDepth() + wall.behind[right ? 1U : 0U];
            const double projected = (1.0 / kNear - 1.0 / ahead) / (1.0 / kNear - 1.0 / kFar);
            texels[index] = static_cast<float>((projected + 0.01) / 1.01);
            if (right && wall.depthRight) texels[index] = *wall.depthRight;
        }
        const D3D11_SUBRESOURCE_DATA data{texels.data(), width * static_cast<UINT>(sizeof(float)), 0};
        return CreateSizedTexture(
            *device.device.Get(), {width, height, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    // What the game's composites leave behind for a tone map.
    void Compose(const Wall& wall)
    {
        auto lit = Color{1.0, 1.0, 1.0};
        if (wall.tag > 127.0) lit = wall.paint;
        const auto stored = [&](double level) { return Uniform(Pack(Scaled(lit, level / 3.0), 0.0)); };
        const auto dark = Uniform({}), light = stored(wall.daylight), lamps = stored(wall.lamps);
        const auto paint = Uniform(Pack(wall.paint, 0.0)), material = Uniform(Pack({}, wall.tag / 255.0));
        g_sceneLight.surfaces = {
            .views = {paint.srv, light.srv, dark.srv, dark.srv, Depth(wall).srv,
                wall.lamps > 0.0 ? lamps.srv : nullptr, {}, material.srv},
            .region = {static_cast<float>(view[0]), static_cast<float>(view[1])}, .frame = g_frame,
            .generation = g_evidence.resourceGeneration.load()};
    }

    void BindToneMap()
    {
        auto& context = *device.context.Get();
        const auto& region = view == drawn ? size : view;
        const D3D11_VIEWPORT viewport{
            0.0F, 0.0F, static_cast<float>(region[0]), static_cast<float>(region[1]), 0.0F, 1.0F};
        const std::array inputs{noise.srv.Get(), scene.srv.Get(), noise.srv.Get(), noise.srv.Get()};
        context.OMSetRenderTargets(1, picture.rtv.GetAddressOf(), nullptr);
        context.RSSetViewports(1, &viewport);
        context.PSSetShader(toneMap.Get(), nullptr, 0);
        for (const UINT slot : {0U, 2U}) context.PSSetConstantBuffers(slot, 1, toneMapConstants.GetAddressOf());
        g_rendererDevice.activeContext1->PSSetConstantBuffers1(
            12, 1, frameConstants.GetAddressOf(), &kFrameFirst, &kFrameCount);
        context.PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        // The game's own state in every slot that compute borrows.
        const std::array views{noise.srv.Get(), noise.srv.Get(), noise.srv.Get(), noise.srv.Get()};
        context.CSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        context.CSSetSamplers(0, 1, sampler.GetAddressOf());
        for (const UINT slot : {0U, 12U}) context.CSSetConstantBuffers(slot, 1, computeConstants.GetAddressOf());
    }

    // A frame's neon in front of a wall, up to where the game has drawn its world.
    void DrawWorld(const NeonDraw& draw, const Wall& wall)
    {
        NextFrame();
        Draw(draw);
        Compose(wall);
        // The game's composites leave the frame's constants there.
        g_rendererDevice.activeContext1->PSSetConstantBuffers1(
            12, 1, frameConstants.GetAddressOf(), &kFrameFirst, &kFrameCount);
    }

    // The game goes on as after its last draw, with the scene and its depth as targets.
    void EndWorld(const NeonDraw& draw)
    {
        // The last of the slots that the light's own draw takes.
        constexpr UINT kLastSlot = 5;
        device.context->PSSetShaderResources(kLastSlot, 1, noise.srv.GetAddressOf());
        LightNeonSurfaces();
        ComPtr<ID3D11ShaderResourceView> last;
        device.context->PSGetShaderResources(kLastSlot, 1, &last);
        FO4HDR_WARP_CHECK(last.Get() == noise.srv.Get());
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        g_rendererDevice.activeContext1->PSGetConstantBuffers1(12, 1, &frame, &first, &count);
        FO4HDR_WARP_CHECK(frame.Get() == frameConstants.Get() && first == kFrameFirst && count == kFrameCount);
        device.context->PSSetConstantBuffers(12, 1, sentinelConstants.GetAddressOf());
        CheckState(draw);
    }

    // A frame's end: its composites, then its tone map, which finds everything as the game bound it.
    void Finish(const Wall& wall)
    {
        Compose(wall);
        BindToneMap();
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
        device.context->Draw(3, 0);
        CheckInputs();
        CheckConstants();
        CheckOutputs();
    }

    // The picture's tubes in front of a wall. The game layer tells which part of the picture they lie in.
    [[nodiscard]] std::vector<Vector> Light(
        const NeonDraw& draw, const Wall& wall, const std::array<float, 4>& area = EffectDraw{}.area)
    {
        NextFrame();
        SetEffectDraw({.widestTube = static_cast<float>(draw.named), .area = area});
        Draw(draw);
        Finish(wall);
        return Read();
    }

private:
    // Our own tone map drew in the place of the game's.
    void CheckInputs()
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11PixelShader> shader;
        ComPtr<ID3D11ComputeShader> compute;
        ComPtr<ID3D11VertexShader> vertex;
        context.PSGetShader(&shader, nullptr, nullptr);
        context.CSGetShader(&compute, nullptr, nullptr);
        context.VSGetShader(&vertex, nullptr, nullptr);
        FO4HDR_WARP_CHECK(shader.Get() == g_replacements.toneMapA.Get() && !compute);
        FO4HDR_WARP_CHECK(vertex.Get() == vertexShaders[0].Get());
        for (UINT slot = 0; slot < 4U; ++slot)
        {
            ComPtr<ID3D11ShaderResourceView> pixelView, computeView;
            context.PSGetShaderResources(slot, 1, &pixelView);
            context.CSGetShaderResources(slot, 1, &computeView);
            FO4HDR_WARP_CHECK(pixelView.Get() == (slot == 1U ? scene : noise).srv.Get());
            FO4HDR_WARP_CHECK(computeView.Get() == noise.srv.Get());
        }
    }

    void CheckConstants()
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11SamplerState> pixelSampler, computeSampler;
        context.PSGetSamplers(0, 1, &pixelSampler);
        context.CSGetSamplers(0, 1, &computeSampler);
        FO4HDR_WARP_CHECK(pixelSampler.Get() == sampler.Get() && computeSampler.Get() == sampler.Get());
        for (const UINT slot : {0U, 12U})
        {
            ComPtr<ID3D11Buffer> pixelConstants, constants;
            context.PSGetConstantBuffers(slot, 1, &pixelConstants);
            context.CSGetConstantBuffers(slot, 1, &constants);
            FO4HDR_WARP_CHECK(pixelConstants.Get() == (slot == 0U ? toneMapConstants : frameConstants).Get());
            FO4HDR_WARP_CHECK(constants.Get() == computeConstants.Get());
        }
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        g_rendererDevice.activeContext1->PSGetConstantBuffers1(12, 1, &frame, &first, &count);
        FO4HDR_WARP_CHECK(first == kFrameFirst && count == kFrameCount);
    }

    void CheckOutputs()
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11UnorderedAccessView> output;
        ComPtr<ID3D11BlendState> blend;
        ComPtr<ID3D11DepthStencilState> state;
        UINT reference{};
        context.OMGetRenderTargets(1, &target, nullptr);
        context.CSGetUnorderedAccessViews(0, 1, &output);
        context.OMGetBlendState(&blend, nullptr, nullptr);
        context.OMGetDepthStencilState(&state, &reference);
        FO4HDR_WARP_CHECK(target.Get() == picture.rtv.Get() && !output && blend.Get() == additive.Get());
        FO4HDR_WARP_CHECK(state.Get() == depthState.Get() && reference == 3U);
    }
};

[[nodiscard]] const Vector& At(const std::vector<Vector>& pixels, Point at)
{
    return pixels[static_cast<std::size_t>(at[1]) * kPicture[0] + static_cast<std::size_t>(at[0])];
}

// Beside the tube, off its end, and right in it.
constexpr std::array<Point, 7> kPlaces{{{160.5, 112.5}, {160.5, 124.5}, {160.5, 140.5}, {110.5, 80.5}, {160.5, 60.5},
    {236.5, 100.5}, {160.5, 100.5}}};
// Beside its middle, a cell of the light away.
constexpr Point kBeside{160.5, 114.5};

[[nodiscard]] bool Near(double value, double wanted, double tolerance)
{
    if (std::abs(value - wanted) <= tolerance * wanted) return true;
    std::cerr << "Neon light on the wall is " << value << " instead of " << wanted << '\n';
    return false;
}

// Whether the picture holds the tube and no light at all beside it.
[[nodiscard]] bool OnlyTube(const std::vector<Vector>& pixels)
{
    return std::ranges::all_of(kPlaces, [&](Point at) {
        const auto& pixel = At(pixels, at);
        return pixel[0] == 0.0F && pixel[2] == 0.0F && pixel[1] == (at == kPlaces.back() ? kGreen : 0.0);
    });
}

// The wall right behind a tube gets the tube's light, spread as far as the wall is away, in its own paint.
void VerifyLightOnWall(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.TurnOn(50.0);
    for (const double behind : {0.5, 1.0, 3.0, 8.0})
    {
        const auto pixels = fixture.Light({.bars = {kTube}}, {.behind = {behind, behind}, .paint = {0.9, 0.5, 0.2}});
        for (const auto& at : kPlaces)
        {
            const double tube = at == kPlaces.back() ? kGreen : 0.0;
            const double wanted = 0.5 * 0.5 * kGreen * LightOnWall(kTube, at, behind);
            FO4HDR_WARP_CHECK(Near(At(pixels, at)[1] - tube, wanted, 0.15));
            FO4HDR_WARP_CHECK(At(pixels, at)[0] == 0.0F && At(pixels, at)[2] == 0.0F);
            FO4HDR_WARP_CHECK(tube > 0.0 || At(pixels, at)[3] == 0.0F);
        }
    }
}

// The light fades out where a wall lies 30 to 60 units behind the tube. It halves where the game's light is 0.5, by day
// or from however many lamps.
void VerifyFadingLight(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.TurnOn();
    const auto beside = [&](const Wall& wall) {
        return At(fixture.Light({.bars = {kTube}}, wall), kBeside)[1];
    };
    const double usual = beside({});
    FO4HDR_WARP_CHECK(usual > 0.5 && Near(beside({.daylight = 0.5}), 0.5 * usual, 0.01));
    FO4HDR_WARP_CHECK(Near(beside({.daylight = 0.1, .lamps = 0.4}), 0.5 * usual, 0.01));
    for (const double tag : {0.0, 129.0})
        FO4HDR_WARP_CHECK(Near(beside({.paint = {0.3, 0.2, 0.1}, .daylight = 0.5, .tag = tag}), 0.1 * usual, 0.01));
    // Seen from ten times as far, so that light from such a distance still falls into this small picture.
    fixture.SetUnits(1.0);
    for (const auto& [behind, share] : {std::pair{29.0, 1.0}, std::pair{45.0, 0.5}})
        FO4HDR_WARP_CHECK(Near(beside({.behind = {behind, behind}}),
            share * kGreen * LightOnWall(kTube, kBeside, behind, 1.0), 0.15));
    FO4HDR_WARP_CHECK(OnlyTube(fixture.Light({.bars = {kTube}}, {.behind = {61.0, 61.0}})));
}

// It fades out, too, on what lies 14 to 28 units off the wall it is for, as someone before the sign or a wall beyond
// its edge does.
void VerifyWhatGetsLight(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.TurnOn();
    // The tube stands before the left wall alone.
    const Bar left{.middle = {140.0, 100.0}, .length = 32.0, .width = 12.0};
    const auto steps = [&](double step) {
        const auto pixels = fixture.Light({.bars = {left}}, {.behind = {2.0, 2.0 + step}});
        return std::array{double{At(pixels, {159.5, 100.5})[1]}, double{At(pixels, {160.5, 100.5})[1]}};
    };
    const auto even = steps(0.0), ahead = steps(-29.0), beyond = steps(29.0), half = steps(21.0);
    FO4HDR_WARP_CHECK(even[1] > 0.1 && ahead[0] > 0.1 && beyond[0] == ahead[0]);
    FO4HDR_WARP_CHECK(ahead[1] == 0.0 && beyond[1] == 0.0 && Near(half[1], 0.5 * even[1], 0.05));
    // The first person, then the sky.
    for (const float depth : {0.0F, 0.005F, 1.0F})
    {
        const auto pixels = fixture.Light({.bars = {left}}, {.depthRight = depth});
        FO4HDR_WARP_CHECK(At(pixels, {160.5, 100.5})[1] == 0.0F && At(pixels, {159.5, 100.5})[1] > 0.1F);
    }
}

// Neon in front of nothing but its own frame, and what looks like neon but is not.
void VerifyWhatCasts(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.TurnOn(100.0, 100.0);
    const auto beside = [&](const NeonDraw& draw) { return At(fixture.Light(draw, {}), kBeside); };
    // Rounded by our own program, a red tube casts red light. White strips cast some only with a name, and dim lamps
    // none.
    const auto red = beside({.bars = {kTube}});
    FO4HDR_WARP_CHECK(Near(red[0], kNeonRed[0] * LightOnWall(kTube, kBeside, 2.0), 0.15));
    FO4HDR_WARP_CHECK(Near(red[1], red[0] * kNeonRed[1] / kNeonRed[0], 0.01));
    FO4HDR_WARP_CHECK(Near(beside({.bars = {kTube}, .named = 3.6})[0], red[0], 0.01));
    // Drawn twice as bright, it casts twice the light, and dimmed as much less. Under 10% its light fades out sooner, so
    // that a sign that is off does not pass on the light of the plate behind it.
    for (const auto& [percent, light] : {std::pair{200.0, 2.0}, std::pair{15.0, 0.15}, std::pair{8.0, 0.064}})
    {
        g_activeSettings.lighting.neonBrightnessPercent = percent;
        FO4HDR_WARP_CHECK(Near(beside({.bars = {kTube}, .named = 3.6})[0], light * red[0], 0.04));
    }
    g_activeSettings.lighting.neonBrightnessPercent = 0.0;
    fixture.NextFrame();
    constexpr std::array<FLOAT, 4> kPlate{0.3F, 0.3F, 0.3F, 1.0F};
    fixture.device.context->ClearRenderTargetView(fixture.scene.rtv.Get(), kPlate.data());
    SetEffectDraw({.widestTube = 3.6F});
    fixture.Draw({.bars = {kTube}, .named = 3.6});
    fixture.Finish({});
    FO4HDR_WARP_CHECK(At(fixture.Read(), kBeside)[0] == kPlate[0]);
    g_activeSettings.lighting.neonBrightnessPercent = 100.0;
    const Color white{4.0, 4.0, 3.6};
    FO4HDR_WARP_CHECK(beside({.bars = {kTube}, .color = white})[0] == 0.0F);
    FO4HDR_WARP_CHECK(beside({.bars = {kTube}, .color = {0.4, 0.01, 0.01}})[0] == 0.0F);
    const auto plain = fixture.Uniform({1.0F, 1.0F, 1.0F, 1.0F});
    const auto named = beside({.bars = {kTube}, .color = white, .painting = &plain, .named = kWidest});
    FO4HDR_WARP_CHECK(Near(named[0], white[0] * LightOnWall(kTube, kBeside, 2.0), 0.15));
}

// The light needs neon in the same frame, comes once a frame, and keeps away while the setting is off.
void VerifyWhenLightRuns(Device& device)
{
    NeonLightFixture fixture(device);
    // The programs do not wait for neon.
    g_activeSettings.lighting.neonSurfaceLightPercent = 100.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonLight.ready && !g_neonLight.mixed.srv);
    const auto* const program = g_neonLight.program.Get();
    fixture.TurnOn();
    FO4HDR_WARP_CHECK(g_neonLight.program.Get() == program);
    PublishGameLightGains(g_activeSettings);
    FO4HDR_WARP_CHECK(ReadGameLightGains().neonTubes && ReadGameLightGains().neonPlaces);
    // The game's average of the scene stays good until the light changes that.
    g_localToneMapping.average.view = fixture.noise.srv;
    fixture.NextFrame();
    fixture.Finish({});
    FO4HDR_WARP_CHECK(std::ranges::all_of(fixture.Read(), [](const Vector& pixel) { return pixel[1] == 0.0F; }));
    FO4HDR_WARP_CHECK(g_localToneMapping.average.view != nullptr);
    const auto once = fixture.Light({.bars = {kTube}}, {});
    FO4HDR_WARP_CHECK(g_localToneMapping.average.view == nullptr);
    fixture.Finish({});
    FO4HDR_WARP_CHECK(At(once, kBeside)[1] > 0.5F && fixture.Read() == once);
    // An earlier frame's tubes are forgotten, however many draws there were.
    const Bar other{.middle = {60.0, 40.0}, .length = 60.0, .width = 12.0};
    const auto alone = fixture.Light({.bars = {other}}, {});
    fixture.Light({.bars = {kTube}}, {});
    FO4HDR_WARP_CHECK(fixture.Light({.bars = {other}}, {}) == alone);

    // Nor do frames that count from 1 again after a load take an earlier one's for theirs.
    fixture.NextFrame();
    fixture.Draw({.bars = {kTube}});
    --g_neonTubes.litGeneration;
    fixture.Finish({});
    FO4HDR_WARP_CHECK(OnlyTube(fixture.Read()));

    // So far away that the widest tube is under 0.75 pixels wide, it casts none, and at 1.5 pixels all of it.
    const auto from = [&](double pixels) {
        fixture.NextFrame();
        SetEffectDraw({.viewWidth = static_cast<float>(kWidest * kPicture[0] / pixels)});
        fixture.Draw({.bars = {kTube}});
        fixture.Finish({});
        return At(fixture.Read(), kBeside)[1];
    };
    FO4HDR_WARP_CHECK(from(1.51) == At(once, kBeside)[1] && from(0.74) == 0.0F);
    FO4HDR_WARP_CHECK(Near(from(1.125), 0.5 * At(once, kBeside)[1], 0.01));

    g_activeSettings.lighting.neonSurfaceLightPercent = 0.0;
    FO4HDR_WARP_CHECK(OnlyTube(fixture.Light({.bars = {kTube}}, {})));
    FO4HDR_WARP_CHECK(!g_neonLight.device && !g_neonTubes.ready && !g_neonTubesActive);
    PublishGameLightGains(g_activeSettings);
    FO4HDR_WARP_CHECK(!ReadGameLightGains().neonPlaces);
}

// Only what lies in the part of the picture that the game layer tells casts light. The light is drawn some way around
// it, up to where none is left, so nothing of it is missing.
void VerifyLightKeepsToArea(Device& device)
{
    constexpr Extent kWide{1600U, 200U};
    const Bar left{.middle = {200.0, 100.0}, .length = 80.0, .width = 12.0};
    const Bar right{.middle = {1400.0, 100.0}, .length = 80.0, .width = 12.0};
    NeonLightFixture fixture(device, kWide);
    fixture.TurnOn();
    const auto alone = fixture.Light({.bars = {left}}, {});
    // Leaves light all over the images.
    (void)fixture.Light({.bars = {left, right}}, {});
    const auto kept = fixture.Light({.bars = {left, right}}, {}, {0.0F, 0.4F, 0.16F, 0.6F});
    const auto same = [&](std::size_t index) { return std::abs(kept[index][1] - alone[index][1]) < 1.0e-6F; };
    std::size_t alike{};
    for (std::size_t index = 0; index < kept.size(); ++index) alike += index % kWide[0] >= 1300U || same(index);
    FO4HDR_WARP_CHECK(alike == kept.size() && alone[114U * kWide[0] + 200U][1] > 0.5F);
    // The other tube shines without lighting the wall.
    FO4HDR_WARP_CHECK(kept[100U * kWide[0] + 1400U][1] == kGreen && kept[114U * kWide[0] + 1400U][1] == 0.0F);
}

// Under dynamic resolution everything is drawn into a corner of textures that keep their size, here one that no number
// of cells fills.
void VerifyLightInCorner(Device& device)
{
    NeonLightFixture fixture(device, {333U, 205U});
    fixture.view = {243U, 151U};
    fixture.SetUnits(kUnits);
    fixture.TurnOn();
    const Bar tube{.middle = {120.0, 75.0}, .length = 100.0, .width = 12.0};
    const auto pixels = fixture.Light({.bars = {tube}}, {});
    for (const Point at : {Point{120.5, 89.5}, Point{120.5, 115.5}, Point{80.5, 55.5}, Point{185.5, 75.5}})
    {
        const auto row = static_cast<std::size_t>(at[1]), column = static_cast<std::size_t>(at[0]);
        FO4HDR_WARP_CHECK(
            Near(pixels[row * fixture.drawn[0] + column][1], kGreen * LightOnWall(tube, at, 2.0), 0.15));
    }
    // Outside the corner nothing is drawn.
    for (const std::size_t outside : {75U * fixture.drawn[0] + 244U, 152U * fixture.drawn[0] + 120U})
        FO4HDR_WARP_CHECK(pixels[outside][1] == 0.0F);
}

// A scene of another mod's that cannot be drawn to stays as it is.
void VerifyLightWithoutTarget(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.TurnOn();
    fixture.NextFrame();
    fixture.Draw({.bars = {kTube}});
    const auto drawn = fixture.Read();
    const D3D11_SUBRESOURCE_DATA data{drawn.data(), kPicture[0] * static_cast<UINT>(sizeof(Vector)), 0};
    fixture.scene = CreateSizedTexture(*fixture.device.device.Get(),
        {kPicture[0], kPicture[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    fixture.Finish({});
    FO4HDR_WARP_CHECK(OnlyTube(fixture.Read()));
}

// Once the game has drawn its world, the scene gets the same light that the tone map would add, before an upscaler
// reads it. The tone map then adds none, and what the game averaged in between stays good.
void VerifyLightWithWorld(Device& device)
{
    const NeonDraw draw{.bars = {kTube}};
    const Wall wall{.paint = {1.0, 0.5, 1.0}, .daylight = 0.1};
    for (const Extent part : {kPicture, Extent{243U, 151U}})
    {
        NeonLightFixture fixture(device);
        fixture.view = part;
        fixture.SetUnits(kUnits);
        fixture.TurnOn();
        const auto wanted = fixture.Light(draw, wall);
        fixture.DrawWorld(draw, wall);
        fixture.EndWorld(draw);
        FO4HDR_WARP_CHECK(At(wanted, kBeside)[1] > 0.1F && fixture.Read() == wanted);
        FO4HDR_WARP_CHECK(g_keptNeonLightPercent == 100.0);
        g_localToneMapping.average.view = fixture.noise.srv;
        fixture.Finish(wall);
        FO4HDR_WARP_CHECK(fixture.Read() == wanted && g_localToneMapping.average.view != nullptr);

        // Under dynamic resolution the game's viewport can end within a pixel. That moves nothing; only the view gets a
        // hair wider.
        fixture.DrawWorld(draw, wall);
        for (auto* size : {&g_neonTubes.picture, &g_sceneLight.surfaces.region})
            for (float& edge : *size) edge += 0.6F;
        LightNeonSurfaces();
        FO4HDR_WARP_CHECK(std::ranges::equal(fixture.Read(), wanted, [](const Vector& pixel, const Vector& other) {
            return std::abs(pixel[1] - other[1]) <= 0.005F * other[1] + 1.0e-4F;
        }));

        // Another mod may have taken the targets away since the neon was drawn.
        fixture.DrawWorld(draw, wall);
        auto& context = *fixture.device.context.Get();
        context.OMSetRenderTargets(0, nullptr, nullptr);
        LightNeonSurfaces();
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11DepthStencilView> depth;
        context.OMGetRenderTargets(1, &target, &depth);
        FO4HDR_WARP_CHECK(!target && !depth && fixture.Read() == wanted);
    }
}

// Where it cannot run there, the light still comes at the tone map.
void VerifyLightAfterWorld(Device& device)
{
    const NeonDraw draw{.bars = {kTube}};
    NeonLightFixture fixture(device);
    fixture.TurnOn();
    const auto wanted = fixture.Light(draw, {});
    const auto waits = [&](const auto& prevent) {
        fixture.DrawWorld(draw, {});
        prevent();
        const bool dark = OnlyTube(fixture.Read());
        // As a light that came with an earlier frame's world leaves it.
        g_keptNeonLightPercent = 100.0;
        fixture.Finish({});
        return dark && g_keptNeonLightPercent == 0.0 && fixture.Read() == wanted;
    };
    FO4HDR_WARP_CHECK(waits([&] {
        ID3D11Buffer* none{};
        fixture.device.context->PSSetConstantBuffers(12, 1, &none);
        LightNeonSurfaces();
    }));
    FO4HDR_WARP_CHECK(waits([] {
        const auto thread = g_observedPresentThread.exchange(0U);
        LightNeonSurfaces();
        g_observedPresentThread = thread;
    }));
    // Nothing was drawn for this predicate, so the card would leave the light out.
    const D3D11_QUERY_DESC anything{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    ComPtr<ID3D11Predicate> predicate;
    CheckHresult(fixture.device.device->CreatePredicate(&anything, &predicate), "Create neon light predicate");
    fixture.device.context->Begin(predicate.Get());
    fixture.device.context->End(predicate.Get());
    FO4HDR_WARP_CHECK(waits([&] {
        fixture.device.context->SetPredication(predicate.Get(), FALSE);
        LightNeonSurfaces();
        fixture.device.context->SetPredication(nullptr, FALSE);
    }));
    // Without neon in the frame there is nothing to do.
    fixture.NextFrame();
    fixture.Compose({});
    LightNeonSurfaces();
    FO4HDR_WARP_CHECK(std::ranges::all_of(fixture.Read(), [](const Vector& pixel) { return pixel[1] == 0.0F; }));
    // Present gives the game its target back.
    fixture.DrawWorld(draw, {});
    FO4HDR_WARP_CHECK(g_neonTubes.scene.Get() == fixture.scene.rtv.Get());
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubes.scene);
}

// Under dynamic resolution the tone map's viewport can end within a pixel, too, and an upscaler can have the surfaces
// drawn into a copy of whole pixels. Each pixel still takes its own paint.
void VerifyLightOnStripes(Device& device)
{
    NeonLightFixture fixture(device);
    fixture.view = {243U, 151U};
    fixture.SetUnits(kUnits);
    fixture.TurnOn();
    std::vector<Vector> stripes(std::size_t{kPicture[0]} * kPicture[1]);
    for (std::size_t index = 0; index < stripes.size(); ++index)
        stripes[index].fill(index % kPicture[0] % 2U == 0U ? 1.0F : 0.0F);
    const D3D11_SUBRESOURCE_DATA data{stripes.data(), kPicture[0] * static_cast<UINT>(sizeof(Vector)), 0};
    const auto paint = CreateSizedTexture(*fixture.device.device.Get(),
        {kPicture[0], kPicture[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    const auto lit = [&](float past, float surfacesPast) {
        fixture.DrawWorld({.bars = {{.middle = {210.0, 75.0}, .length = 60.0, .width = 12.0}}}, {});
        g_sceneLight.surfaces.views[static_cast<std::size_t>(SceneSurface::albedo)] = paint.srv;
        for (float& edge : g_neonTubes.picture) edge += past;
        for (float& edge : g_sceneLight.surfaces.region) edge += surfacesPast;
        fixture.BindToneMap();
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, g_neonTubes.picture[0], g_neonTubes.picture[1], 0.0F, 1.0F};
        fixture.device.context->RSSetViewports(1, &viewport);
        fixture.device.context->Draw(3, 0);
        return fixture.Read();
    };
    const auto wanted = lit(0.0F, 0.0F);
    const auto striped = 90U * kPicture[0] + 230U;
    FO4HDR_WARP_CHECK(wanted[striped][1] > 0.1F && wanted[striped + 1U][1] == 0.0F);
    for (const float surfacesPast : {0.6F, 0.0F})
        FO4HDR_WARP_CHECK(std::ranges::equal(lit(0.6F, surfacesPast), wanted, [](const Vector& pixel, const Vector& other) {
            return std::abs(pixel[1] - other[1]) <= 0.005F * other[1] + 1.0e-4F;
        }));
}

// The picture that the game keeps for a menu is right for the setting its world was drawn with, which each world
// settles anew. Where its neon still waits for the light, it is as at 0%.
void VerifyKeptStrength(Device& device)
{
    const NeonDraw draw{.bars = {kTube}};
    NeonLightFixture fixture(device);
    const auto kept = [&](const auto& drawWorld) {
        g_keptNeonLightPercent = 7.0;
        drawWorld();
        LightNeonSurfaces();
        return g_keptNeonLightPercent;
    };
    // In the first frame with neon its images do not exist yet, which matters only to the light.
    g_activeSettings.lighting = {.neonRoundnessPercent = 100.0};
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(kept([&] { fixture.DrawWorld(draw, {}); }) == 0.0);
    ResetNeonTubeResources();
    g_activeSettings.lighting = {.neonSurfaceLightPercent = 60.0};
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(kept([&] { fixture.DrawWorld(draw, {}); }) == 0.0);
    FO4HDR_WARP_CHECK(kept([&] { fixture.DrawWorld(draw, {}); }) == 60.0);
    const auto withoutNeon = [&] {
        fixture.NextFrame();
        fixture.Compose({});
    };
    FO4HDR_WARP_CHECK(kept(withoutNeon) == 60.0);
    // Neon drawn while FO4Isotope does not shape the picture goes unseen.
    FO4HDR_WARP_CHECK(kept([&] {
        fixture.NextFrame();
        g_neonTubesActive = false;
        fixture.Draw(draw);
        fixture.Compose({});
    }) == 0.0);
    // Far away neon lights nothing at any setting.
    FO4HDR_WARP_CHECK(kept([&] {
        fixture.NextFrame();
        SetEffectDraw({.viewWidth = static_cast<float>(kWidest * kPicture[0] / 0.5)});
        fixture.Draw(draw);
        fixture.Compose({});
    }) == 60.0);
    // So at 0%, in one step and with the neon still marked for its shape, the game draws the scene behind a menu until
    // the next world has no light.
    const auto drawnBehindMenus = [] {
        PublishGameLightGains(g_activeSettings);
        return ReadGameLightGains().behindMenus;
    };
    FO4HDR_WARP_CHECK(!drawnBehindMenus());
    g_activeSettings.lighting = {.neonRoundnessPercent = 100.0};
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(drawnBehindMenus());
    FO4HDR_WARP_CHECK(kept([&] { fixture.DrawWorld(draw, {}); }) == 0.0 && !drawnBehindMenus());
}

// The scene twice as large, as an upscaler leaves it for the tone map.
void EnlargeScene(NeonLightFixture& fixture)
{
    const auto drawn = fixture.Read();
    fixture.Resize({2U * kPicture[0], 2U * kPicture[1]});
    std::vector<Vector> texels(4U * drawn.size());
    for (std::size_t index = 0; index < texels.size(); ++index)
        texels[index] = drawn[index / fixture.size[0] / 2U * kPicture[0] + index % fixture.size[0] / 2U];
    const D3D11_SUBRESOURCE_DATA data{texels.data(), fixture.size[0] * static_cast<UINT>(sizeof(Vector)), 0};
    fixture.scene = CreateSizedTexture(*fixture.device.device.Get(), {fixture.size[0], fixture.size[1],
        DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, &data});
}

// With an upscaler between the neon and the tone map, the light falls on the same places, whether or not the depth
// is enlarged with the picture.
void VerifyLightAfterUpscaling(Device& device)
{
    const Wall wall{.behind = {2.0, 40.0}, .paint = {1.0, 0.5, 1.0}};
    for (const bool depthFills : {false, true})
    {
        NeonLightFixture fixture(device);
        fixture.TurnOn();
        const auto drawn = fixture.Light({.bars = {kTube}}, wall);
        fixture.NextFrame();
        fixture.Draw({.bars = {kTube}});
        EnlargeScene(fixture);
        auto enlarged = wall;
        enlarged.depthFillsPicture = depthFills;
        fixture.Finish(enlarged);
        const auto pixels = fixture.Read();
        // Before the near wall on the left and the far one on the right.
        for (const Point at : {Point{120.5, 114.5}, Point{158.5, 114.5}, Point{161.5, 114.5}, Point{200.5, 114.5}})
        {
            const auto& pixel = pixels[static_cast<std::size_t>(2.0 * at[1]) * fixture.size[0] +
                static_cast<std::size_t>(2.0 * at[0])];
            // An RTX 5060 rounds what it filters to 16 bits, which moves the faint light on the far wall by 5%.
            FO4HDR_WARP_CHECK(Near(pixel[1], At(drawn, at)[1], 0.06));
        }
    }
}

} // namespace

void VerifyNeonLight(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyLightOnWall(native);
    VerifyFadingLight(native);
    VerifyWhatGetsLight(native);
    VerifyWhatCasts(native);
    VerifyWhenLightRuns(native);
    VerifyLightKeepsToArea(native);
    VerifyLightInCorner(native);
    VerifyLightWithoutTarget(native);
    VerifyLightWithWorld(native);
    VerifyLightAfterWorld(native);
    VerifyKeptStrength(native);
    VerifyLightOnStripes(native);
    VerifyLightAfterUpscaling(native);
    std::cout << "Neon light: against a tube's exact light on a wall, what gets and casts it, and the game's state checked\n";
}

} // namespace fo4hdr::tests::gpu
