// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingDrawFixture.hpp"
#include "resources/NeonLightResources.hpp"
#include "resources/NeonTubeResources.hpp"
#include "resources/SoftGlowResources.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The textures the game's deferred composites read, at the screen's size and in its formats.
struct GameSurfaces
{
    Texture albedo, material, emissive, diffuse, specular, scene, menu;
    // What the lamp pass writes, and whether the composites have it bound.
    Texture tiledDiffuse, tiledSpecular;
    bool tiled{};
    ComPtr<ID3D11ShaderResourceView> depth;
    ComPtr<ID3D11Buffer> indices;

    // truePbr: as with Community Shaders' True PBR, which keeps emitted light in FP16.
    GameSurfaces(ID3D11Device& gpu, DXGI_FORMAT light, UINT width = kWidth, bool truePbr = false)
    {
        constexpr UINT kDrawn = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        const auto create = [&gpu, width](DXGI_FORMAT format) {
            return CreateSizedTexture(gpu, {width, kHeight, format, kDrawn});
        };
        albedo = create(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        material = create(DXGI_FORMAT_R8G8B8A8_UNORM);
        emissive = create(truePbr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        diffuse = create(light);
        specular = create(light);
        scene = create(light);
        menu = create(DXGI_FORMAT_R8G8B8A8_UNORM);
        for (auto* lamps : {&tiledDiffuse, &tiledSpecular})
            *lamps = CreateSizedTexture(gpu, {width, kHeight, DXGI_FORMAT_R11G11B10_FLOAT,
                D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS});
        D3D11_TEXTURE2D_DESC description{};
        diffuse.texture->GetDesc(&description);
        description.Format = DXGI_FORMAT_R24G8_TYPELESS;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> texture;
        CheckHresult(gpu.CreateTexture2D(&description, nullptr, &texture), "Create the game's depth");
        const CD3D11_SHADER_RESOURCE_VIEW_DESC view(
            D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, 0, 1);
        CheckHresult(gpu.CreateShaderResourceView(texture.Get(), &view, &depth), "View the game's depth");
        constexpr std::array<std::uint16_t, 3> kTriangle{0, 1, 2};
        const D3D11_SUBRESOURCE_DATA data{kTriangle.data(), 0, 0};
        const CD3D11_BUFFER_DESC buffer(sizeof(kTriangle), D3D11_BIND_INDEX_BUFFER);
        CheckHresult(gpu.CreateBuffer(&buffer, &data, &indices), "Create the composites' triangle");
    }

    void Light(ID3D11DeviceContext& context, float level) const
    {
        const std::array<FLOAT, 4> third{level / 3.0F, level / 3.0F, level / 3.0F, 1.0F};
        context.ClearRenderTargetView(diffuse.rtv.Get(), third.data());
    }

    // Surfaces of True PBR, whose light comes with their paint in it.
    void LightPainted(ID3D11DeviceContext& context, float level) const
    {
        constexpr std::array<FLOAT, 4> kPaint{0.25F, 0.25F, 0.25F, 0.0F}, kTag{0.0F, 0.0F, 0.0F, 128.0F / 255.0F};
        context.ClearRenderTargetView(albedo.rtv.Get(), kPaint.data());
        context.ClearRenderTargetView(material.rtv.Get(), kTag.data());
        Light(context, kPaint[0] * level);
    }

    // A compute pass that writes two textures. No program is needed for the hook to see it.
    static void Compute(ID3D11DeviceContext& context, const std::array<ID3D11UnorderedAccessView*, 2>& outputs)
    {
        const std::array<ID3D11UnorderedAccessView*, 2> none{};
        context.CSSetUnorderedAccessViews(0, static_cast<UINT>(outputs.size()), outputs.data(), nullptr);
        context.Dispatch(1, 1, 1);
        context.CSSetUnorderedAccessViews(0, static_cast<UINT>(none.size()), none.data(), nullptr);
    }

    // The game's compute pass for many lamps, between two of another mod's that write light in many steps.
    void LightLamps(ID3D11Device& gpu, ID3D11DeviceContext& context, float level) const
    {
        const auto create = [&gpu] {
            return CreateSizedTexture(gpu, {kWidth, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS});
        };
        const auto first = create(), second = create();
        const std::array<FLOAT, 4> third{level / 3.0F, level / 3.0F, level / 3.0F, 1.0F};
        for (int step = 0; step < 12; ++step) Compute(context, {first.uav.Get(), second.uav.Get()});
        Compute(context, {tiledDiffuse.uav.Get(), tiledSpecular.uav.Get()});
        Compute(context, {second.uav.Get(), first.uav.Get()});
        context.ClearUnorderedAccessViewFloat(tiledDiffuse.uav.Get(), third.data());
    }

    // A full-screen triangle with the inputs both composites read, into the scene or another target.
    // The first composite also reads the albedo, the second the depth.
    void Draw(ID3D11DeviceContext& context, bool first, const Texture& target, float width = kWidth) const
    {
        std::array<ID3D11ShaderResourceView*, 13> views{first ? albedo.srv.Get() : nullptr, nullptr, nullptr,
            material.srv.Get(), emissive.srv.Get(), diffuse.srv.Get(), specular.srv.Get(), first ? nullptr : depth.Get()};
        if (tiled) views[11] = tiledDiffuse.srv.Get();
        if (tiled) views[12] = tiledSpecular.srv.Get();
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, width, kHeight, 0.0F, 1.0F};
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        context.RSSetViewports(1, &viewport);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.PSSetShader(nullptr, nullptr, 0);
        context.PSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        context.DrawIndexed(3, 0, 0);
    }
    void Composite(ID3D11DeviceContext& context, float width = kWidth) const
    {
        Draw(context, true, scene, width);
        Draw(context, false, scene, width);
    }

    // The fog in a draw of its own, as with water in view.
    void Fog(ID3D11Device& gpu, ID3D11DeviceContext& context) const
    {
        CD3D11_BLEND_DESC description{CD3D11_DEFAULT{}};
        description.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
            D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        ComPtr<ID3D11BlendState> blend;
        CheckHresult(gpu.CreateBlendState(&description, &blend), "Create the fog's blend state");
        context.OMSetBlendState(blend.Get(), nullptr, D3D11_DEFAULT_SAMPLE_MASK);
        Draw(context, false, scene);
        context.OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    }
};

// The values the measuring pass left for the tone map.
[[nodiscard]] Float4 MeasuredLight(Device& device, std::size_t value = 0)
{
    return ReadBuffer<std::array<Float4, kSceneLightValues>>(device, g_sceneLight.light.Get())[value];
}

// A tone map after the frame's composites reads the light they drew with and the textures they read,
// once a frame, beside both other stages and in SDR, and every borrowed slot returns. Another mod that draws a
// picture of its own with that shader first, without the game's mask of materials, takes nothing from it.
void CheckSurfacedDraws(
    LocalToneMappingDrawFixture& fixture, DXGI_FORMAT light, bool stages, bool truePbr = false)
{
    auto& context = *fixture.device.context.Get();
    const GameSurfaces game(*fixture.device.device.Get(), light, kWidth, truePbr);
    fixture.NextFrame();
    if (truePbr) game.LightPainted(context, 0.75F);
    else game.Light(context, 0.75F);
    game.Composite(context);
    fixture.BindToneMap();
    ID3D11ShaderResourceView* noMask{};
    context.PSSetShaderResources(3, 1, &noMask);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    context.PSSetShaderResources(3, 1, fixture.tag.srv.GetAddressOf());
    fixture.BindSentinels();
    const auto references = References(game.depth.Get());
    FO4HDR_WARP_CHECK(fixture.DrawSurfaced(stages));
    fixture.CheckSentinels();
    FO4HDR_WARP_CHECK(References(game.depth.Get()) == references && g_sceneLightStatus.text == nullptr);
    const auto measured = MeasuredLight(fixture.device);
    FO4HDR_WARP_CHECK(std::abs(measured.red - std::log2(0.75F)) <= 0.02F);
    FO4HDR_WARP_CHECK(measured.green == 1.0F && measured.blue == 1.0F && measured.alpha == 1.0F);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    // Nor does the menu take a later tone map into a smaller target for one without the light.
    const auto smaller = CreateSizedTexture(*fixture.device.device.Get(),
        {kWidth / 2, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET});
    context.OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
    context.Draw(3, 0);
    FO4HDR_WARP_CHECK(g_sceneLightStatus.text == nullptr);
    // Present gives the game its textures back.
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_sceneLight.surfaces.Complete() && References(game.depth.Get()) == references - 1U);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!fixture.DrawSurfaced(stages));
    RestartSceneLight();
}

// The tone map hears of this frame's fog: 2 where it had a draw of its own, else 1, and below zero where it drew with
// the limit. The light of the game's lamp pass counts in the frames that had one, whatever else computed light in them,
// and not where only an earlier frame's textures are still bound.
void CheckFogAndLamps(LocalToneMappingDrawFixture& fixture, bool stages)
{
    auto& context = *fixture.device.context.Get();
    GameSurfaces game(*fixture.device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    game.tiled = true;
    for (const auto& [fog, lamps] : {std::pair{2.0F, true}, std::pair{-1.0F, false}, std::pair{1.0F, true}})
    {
        fixture.NextFrame();
        game.Light(context, 0.25F);
        if (lamps) game.LightLamps(*fixture.device.device.Get(), context, 0.5F);
        game.Composite(context);
        if (fog == 2.0F) game.Fog(*fixture.device.device.Get(), context);
        g_sceneLight.surfaces.fogLimited = fog < 0.0F;
        FO4HDR_WARP_CHECK((g_sceneLight.surfaces.View(SceneSurface::tiledSpecular) == game.tiledSpecular.srv.Get()) == lamps);
        fixture.BindToneMap();
        FO4HDR_WARP_CHECK(fixture.DrawSurfaced(stages));
        const auto light = MeasuredLight(fixture.device);
        FO4HDR_WARP_CHECK(std::abs(light.red - std::log2(lamps ? 0.75 : 0.25)) <= 0.02 && light.alpha == fog);
        FO4HDR_WARP_CHECK(MeasuredLight(fixture.device, 3).blue == (lamps ? 1.0F : 0.0F));
        fixture.Commit();
        RestartSceneLight();
    }
}

// Eight pairs of textures count in a frame, the first ones, and more do no harm.
void CheckManyLightPasses(LocalToneMappingDrawFixture& fixture)
{
    std::array<Texture, 10> images;
    for (auto& image : images)
        image = CreateSizedTexture(*fixture.device.device.Get(),
            {kWidth, kHeight, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_UNORDERED_ACCESS});
    fixture.NextFrame();
    for (std::size_t index = 0; index < images.size(); ++index)
        GameSurfaces::Compute(*fixture.device.context.Get(),
            {images[index].uav.Get(), images[(index + 1) % images.size()].uav.Get()});
    const auto pairs = g_sceneLight.surfaces.WrittenPairs();
    FO4HDR_WARP_CHECK(pairs.size() == 8);
    for (std::size_t index = 0; index < pairs.size(); ++index)
        FO4HDR_WARP_CHECK(pairs[index][0] == images[index].texture.Get());
    fixture.Commit();
    RestartSceneLight();
}

// A view too dark to measure keeps the last light, however long ago that was, but after a load nothing of it.
void CheckDarkView(LocalToneMappingDrawFixture& fixture)
{
    auto& context = *fixture.device.context.Get();
    const GameSurfaces game(*fixture.device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    const auto measure = [&](const std::array<FLOAT, 4>& stored) {
        fixture.NextFrame();
        context.ClearRenderTargetView(game.diffuse.rtv.Get(), stored.data());
        game.Composite(context);
        fixture.BindToneMap();
        FO4HDR_WARP_CHECK(fixture.DrawSurfaced(false));
        fixture.Commit();
        return std::pair{MeasuredLight(fixture.device).red, MeasuredLight(fixture.device, 2).red};
    };
    const auto warm = measure({0.3F, 0.2F, 0.1F, 1.0F});
    g_sceneLight.measuredCounter = 0;
    FO4HDR_WARP_CHECK(warm.second > 1.2F && measure({}) == warm);
    RestartSceneLight();
    const auto [level, red] = measure({});
    FO4HDR_WARP_CHECK(std::abs(level - std::log2(0.18F)) <= 1.0e-5F && red == 1.0F);
    RestartSceneLight();
}

void VerifySceneLightDraws(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.lighting.lampBrightnessPercent = 200.0;
    fixture.Commit();
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R16G16B16A16_FLOAT, false);
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R11G11B10_FLOAT, false);
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R11G11B10_FLOAT, false, true);
    CheckFogAndLamps(fixture, false);
    CheckManyLightPasses(fixture);
    CheckDarkView(fixture);
    g_activeSettings.localToneMapping.enabled = true;
    SetHalation(true);
    fixture.Commit();
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R11G11B10_FLOAT, true);
    // SDR mode brings its own profile.
    SetSdrModeActive(true);
    g_activeSettings.localToneMapping = DrawStageSettings();
    g_activeSettings.lighting.lampBrightnessPercent = 200.0;
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    SetHalation(true);
    fixture.Commit();
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R11G11B10_FLOAT, true);
    CheckFogAndLamps(fixture, true);
    SetSdrModeActive(false);
}

// What each stage left for a frame's tone map, as bits.
struct StageResults
{
    std::vector<std::array<std::uint32_t, 2>> fit;
    std::vector<std::uint32_t> halation;
    std::vector<std::array<std::uint16_t, 4>> glow;
    Float4 light{};
    // Whether Halation, the light meter and the glow have what they need.
    std::array<bool, 3> ready{};

    StageResults() = default;
    StageResults(Device& device, const LocalToneMappingDrawProbe& probe) :
        ready{g_localToneMapping.halation.light.srv != nullptr, g_sceneLight.measure != nullptr,
            g_softGlow.bloom.srv != nullptr}
    {
        auto& context = *device.context.Get();
        if (probe.view) fit = ReadTexels<std::array<std::uint32_t, 2>>(
            context, g_localToneMapping.coefficients.texture.Get(), {kWidth, kHeight});
        if (probe.light) halation = ReadTexels<std::uint32_t>(
            context, g_localToneMapping.halation.light.texture.Get(), {kWidth + 1U, kHeight + 1U});
        if (g_softGlow.bloom.texture) glow = ReadTexels<std::array<std::uint16_t, 4>>(
            context, g_softGlow.bloom.texture.Get(), {kWidth, kHeight});
        if (probe.slots[0]) light = MeasuredLight(device);
    }
};

// A frame with composites, then the tone map, in which the stages of these settings all reach the draw and
// the game finds its state as it left it. Right before, another mod draws with the same shader and bloom.
[[nodiscard]] StageResults RunEveryStage(Device& device, const HdrSettings& settings)
{
    LocalToneMappingDrawFixture fixture(device);
    const SoftGlowResources savedGlow{g_softGlow};
    auto& context = *device.context.Get();
    g_activeSettings = settings;
    SetHalation(settings.halation);
    g_replacements.configurationKey.surfaceControls = SurfaceControls(settings);
    const GameSurfaces game(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    const auto bloom = CreatePixels(*device.device.Get(), kDrawScene);
    StageResults results;
    // The first frame asks Present for the glow's images.
    for (const bool complete : {false, true})
    {
        g_localToneMapping.measured = false;
        fixture.Commit();
        CommitSoftGlowAtEndPresent(device.device.Get(), settings);
        fixture.NextFrame();
        game.Light(context, 0.75F);
        game.Composite(context);
        fixture.BindToneMap();
        fixture.BindSentinels();
        context.PSSetShaderResources(0, 1, bloom.srv.GetAddressOf());
        ID3D11ShaderResourceView* noMask{};
        context.PSSetShaderResources(3, 1, &noMask);
        context.Draw(3, 0);
        context.PSSetShaderResources(3, 1, fixture.tag.srv.GetAddressOf());
        LocalToneMappingDrawProbe probe(*fixture.record);
        context.Draw(3, 0);
        fixture.CheckSentinels();
        ComPtr<ID3D11ShaderResourceView> after;
        context.PSGetShaderResources(0, 1, &after);
        FO4HDR_WARP_CHECK(after.Get() == bloom.srv.Get());
        if (!complete) continue;
        const auto* read = SoftGlowActive(settings) ? g_softGlow.bloom.srv.Get() : bloom.srv.Get();
        FO4HDR_WARP_CHECK(probe.bloom.Get() == read);
        FO4HDR_WARP_CHECK(probe.Surfaced() == (SurfaceControls(settings) != 0U));
        results = StageResults(device, probe);
    }
    g_softGlow = savedGlow;
    return results;
}

// With every stage in one frame, each leaves what it leaves without the others.
void VerifyEveryStageTogether(Device& device)
{
    auto together = g_activeSettings;
    together.localToneMapping = DrawStageSettings();
    together.lighting = {.lampBrightnessPercent = 200.0, .highlightStrengthPercent = 150.0,
        .lightContrastPercent = 35.0};
    together.pipBoyBrightnessPercent = 150.0;
    together.autoWhiteBalancePercent = 50.0;
    together.halation = true;
    together.softGlowPercent = 60.0;
    auto withoutGlow = together;
    withoutGlow.softGlowPercent = 0.0;
    HdrSettings onlyGlow;
    onlyGlow.softGlowPercent = 60.0;
    onlyGlow.localToneMapping.enabled = false;
    const auto all = RunEveryStage(device, together);
    const auto stages = RunEveryStage(device, withoutGlow);
    const auto glow = RunEveryStage(device, onlyGlow);
    FO4HDR_WARP_CHECK(!all.fit.empty() && all.fit == stages.fit);
    FO4HDR_WARP_CHECK(!all.halation.empty() && all.halation == stages.halation);
    FO4HDR_WARP_CHECK(!all.glow.empty() && all.glow == glow.glow);
    FO4HDR_WARP_CHECK(all.light.alpha == 1.0F && all.light.red == stages.light.red);
    FO4HDR_WARP_CHECK(stages.glow.empty() && glow.fit.empty() && glow.halation.empty());
}

// What only the night uses is there by day, when no draw runs it, so that dusk has nothing to make.
void VerifyStagesReadyForNight(Device& device)
{
    HdrSettings day;
    day.localToneMapping.enabled = false;
    g_outdoorSettings.fill(day);
    auto& night = g_outdoorSettings[1];
    night.lighting.lightContrastPercent = night.softGlowPercent = 60.0;
    night.halation = true;
    const auto byDay = RunEveryStage(device, day);
    g_outdoorSettings = {};
    FO4HDR_WARP_CHECK(byDay.ready == (std::array{true, true, true}));
    FO4HDR_WARP_CHECK(byDay.halation.empty() && byDay.light.alpha == 0.0F);
    FO4HDR_WARP_CHECK(RunEveryStage(device, day).ready == (std::array<bool, 3>{}));
}

// Composites drawn at half the tone map's size, which an upscaler then enlarged from their whole pixels. Into the
// game's own depth, whose texture has the full size, it drew the full picture; a smaller copy for the composites keeps
// their size.
void VerifySceneLightAtHalfSize(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    auto& context = *device.context.Get();
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.lighting.lightContrastPercent = 50.0;
    fixture.Commit();
    for (const auto& [width, depthScale] : {std::pair{kWidth, 1.0F}, std::pair{kWidth / 2, 0.5F}})
    {
        const GameSurfaces game(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT, width);
        game.Composite(context, kWidth / 2 + 0.67F);
        fixture.BindToneMap();
        const D3D11_VIEWPORT screen{0.0F, 0.0F, kWidth, kHeight, 0.0F, 1.0F};
        context.RSSetViewports(1, &screen);
        FO4HDR_WARP_CHECK(fixture.DrawSurfaced() && MeasuredLight(device).green == 0.5F);
        FO4HDR_WARP_CHECK(MeasuredLight(device, 3).red == depthScale);
        fixture.NextFrame();
    }
}

// Half of the picture is Community Shaders' True PBR, whose light comes with its paint, and half the game's own, all in
// the same white light.
struct MixedSurfaces
{
    static constexpr float kLevel = 0.75F;
    ID3D11DeviceContext1& context;

    void Fill(const Texture& texture, const std::array<FLOAT, 4>& value, UINT from, UINT to) const
    {
        const D3D11_RECT part{static_cast<LONG>(from), 0, static_cast<LONG>(to), static_cast<LONG>(kHeight)};
        context.ClearView(texture.rtv.Get(), value.data(), &part, 1);
    }
    void Tag(const GameSurfaces& surfaces, UINT width) const
    {
        Fill(surfaces.material, {0.0F, 0.0F, 0.0F, 128.0F / 255.0F}, 0, width / 2U);
        Fill(surfaces.material, {}, width / 2U, width);
    }
    void Compose(const GameSurfaces& surfaces, UINT width) const
    {
        constexpr std::array<FLOAT, 4> kPaint{0.35F, 0.30F, 0.24F, 0.0F};
        constexpr float kThird = kLevel / 3.0F;
        Fill(surfaces.albedo, kPaint, 0, width);
        Fill(surfaces.diffuse, {kPaint[0] * kThird, kPaint[1] * kThird, kPaint[2] * kThird, 1.0F}, 0, width / 2U);
        Fill(surfaces.diffuse, {kThird, kThird, kThird, 1.0F}, width / 2U, width);
        Tag(surfaces, width);
    }
};

// An upscaler redraws the material tags over the full size of the game's texture and leaves the light in its corner.
// The measured light stays the same, as it does where the composites read small copies.
void VerifyTagsAfterUpscaling(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    auto& context = *device.context.Get();
    const MixedSurfaces mixed{*g_rendererDevice.activeContext1.Get()};
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.autoWhiteBalancePercent = 100.0;
    fixture.Commit();
    for (const UINT drawn : {kWidth / 2U, kWidth * 3U / 4U})
        for (const UINT width : {kWidth, drawn})
        {
            const GameSurfaces game(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT, width);
            mixed.Compose(game, drawn);
            game.Composite(context, static_cast<float>(drawn));
            mixed.Tag(game, width);
            fixture.BindToneMap();
            const D3D11_VIEWPORT screen{0.0F, 0.0F, kWidth, kHeight, 0.0F, 1.0F};
            context.RSSetViewports(1, &screen);
            FO4HDR_WARP_CHECK(fixture.DrawSurfaced());
            FO4HDR_WARP_CHECK(std::abs(MeasuredLight(device).red - std::log2(MixedSurfaces::kLevel)) <= 0.03F);
            const auto color = MeasuredLight(device, 2);
            FO4HDR_WARP_CHECK(std::abs(color.red - 1.0F) <= 0.02F && std::abs(color.blue - 1.0F) <= 0.02F);
            fixture.Commit();
            fixture.NextFrame();
            RestartSceneLight();
        }
}

// Under dynamic resolution the composites and the tone map draw the same part of their textures, whose edge lies within
// a pixel. Each pixel of the tone map still reads its own of the surfaces.
void VerifySceneLightAtReducedSize(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    auto& context = *device.context.Get();
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.lighting.lightContrastPercent = 50.0;
    fixture.Commit();
    const GameSurfaces game(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    constexpr float kDrawn = kWidth / 2 + 0.67F;
    game.Composite(context, kDrawn);
    fixture.BindToneMap();
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, kDrawn, kHeight, 0.0F, 1.0F};
    context.RSSetViewports(1, &viewport);
    FO4HDR_WARP_CHECK(fixture.DrawSurfaced() && MeasuredLight(device).green == 1.0F);
    // A pixel's width as a share of the picture.
    FO4HDR_WARP_CHECK(MeasuredLight(device, 1).alpha == 2.0F / kWidth);
}

// The surfaces come from the composites alone: not from a draw into another kind of target that still
// has their textures bound, nor from textures of different sizes. Without the second composite, or
// while no setting needs them, a tone map goes without, and says so only in the first case.
void VerifySceneLightWithoutSurfaces(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    auto& context = *device.context.Get();
    g_activeSettings.localToneMapping.enabled = false;
    const GameSurfaces game(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    const auto toneMapUnbound = [&] {
        fixture.BindToneMap();
        const D3D11_VIEWPORT screen{0.0F, 0.0F, kWidth, kHeight, 0.0F, 1.0F};
        context.RSSetViewports(1, &screen);
        const bool unbound = fixture.DrawUnbound();
        fixture.NextFrame();
        return unbound;
    };
    fixture.Commit();
    game.Composite(context);
    FO4HDR_WARP_CHECK(!g_sceneLight.measure && !g_sceneLight.surfaces.Complete());
    FO4HDR_WARP_CHECK(toneMapUnbound() && g_sceneLightStatus.text == nullptr);

    g_activeSettings.lighting.lightContrastPercent = 50.0;
    fixture.Commit();
    game.Draw(context, true, game.scene);
    FO4HDR_WARP_CHECK(toneMapUnbound() && g_sceneLightStatus.text == kSceneLightMissingStatus.text);
    game.Draw(context, true, game.scene);
    game.Draw(context, false, game.menu);
    FO4HDR_WARP_CHECK(toneMapUnbound());
    const GameSurfaces half(*device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT, kWidth / 2);
    auto mixed = game;
    mixed.emissive = half.emissive;
    mixed.Composite(context);
    FO4HDR_WARP_CHECK(toneMapUnbound());

    // The light of neon needs the surfaces, which the tone map itself then does not read.
    const auto contrast = std::exchange(g_activeSettings.lighting, {.neonSurfaceLightPercent = 50.0});
    fixture.Commit();
    game.Composite(context);
    FO4HDR_WARP_CHECK(g_sceneLight.surfaces.Complete());
    FO4HDR_WARP_CHECK(toneMapUnbound() && g_sceneLightStatus.text == nullptr);
    // Without them only a frame with neon in it is worth the note, not one that shows the game's picture behind a book.
    fixture.Commit();
    FO4HDR_WARP_CHECK(toneMapUnbound());
    FO4HDR_WARP_CHECK(g_sceneLightStatus.text == nullptr);
    g_neonTubes.litFrame = g_frame;
    g_neonTubes.litGeneration = g_evidence.resourceGeneration.load();
    FO4HDR_WARP_CHECK(toneMapUnbound());
    FO4HDR_WARP_CHECK(g_sceneLightStatus.text == kSceneLightMissingStatus.text);
    g_neonTubes.litFrame = g_neonLight.ranFrame = g_frame;
    FO4HDR_WARP_CHECK(toneMapUnbound());
    FO4HDR_WARP_CHECK(g_sceneLightStatus.text == nullptr);
    g_neonTubes.litFrame = g_neonTubes.litGeneration = g_neonLight.ranFrame = 0;
    g_activeSettings.lighting = contrast;
    fixture.Commit();

    // The note goes when the settings it is about are on at night alone, though the light meter stays.
    game.Draw(context, true, game.scene);
    FO4HDR_WARP_CHECK(toneMapUnbound() && g_sceneLightStatus.text == kSceneLightMissingStatus.text);
    g_outdoorSettings[1].lighting = std::exchange(g_activeSettings.lighting, {});
    fixture.Commit();
    FO4HDR_WARP_CHECK(g_sceneLight.measure && g_sceneLightStatus.text == nullptr);
    g_outdoorSettings = {};
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_sceneLight.measure);
}

}  // namespace

void VerifySceneLightContext(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifySceneLightDraws(native);
    VerifyEveryStageTogether(native);
    VerifyStagesReadyForNight(native);
    VerifySceneLightAtHalfSize(native);
    VerifyTagsAfterUpscaling(native);
    VerifySceneLightAtReducedSize(native);
    VerifySceneLightWithoutSurfaces(native);
}

}  // namespace fo4hdr::tests::gpu
