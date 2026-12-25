// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "LiveSettings.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "reference/HalationReference.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "resources/DeveloperExposureResources.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/ReplacementShaders.hpp"
#include "resources/SceneLightResources.hpp"
#include "resources/SoftGlowResources.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr std::string_view kActive{"Active."};
constexpr std::string_view kLocked{
    "The developer exposure lock holds the exposure, so Local Tone Mapping is paused."};
constexpr std::string_view kInputs{
    "This tone map's inputs are not the game's usual ones, so Local Tone Mapping is paused."};
constexpr std::string_view kResolution{
    "The scene is not drawn at the screen's size, so Local Tone Mapping is paused."};

[[nodiscard]] bool StatusIs(std::string_view text)
{
    return g_localToneMappingStatus.text != nullptr && text == g_localToneMappingStatus.text;
}

// The tone map's ImageSpace constants for a game exposure, with a neutral scene filter.
[[nodiscard]] ImageSpaceConstants ImageSpaceValues(const LocalToneMappingGameExposure& game)
{
    ImageSpaceConstants values{};
    values.values[1] = {static_cast<float>(game.maximum), static_cast<float>(game.minimum),
        static_cast<float>(game.middleGrey), 0.0F};
    values.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
    return values;
}

// Whether every view a getter returned is the expected one; each reference it added goes back.
template <class View, std::size_t Count>
[[nodiscard]] bool ReleaseAndMatch(const std::array<View*, Count>& views, View* expected)
{
    bool matches = true;
    for (auto* bound : views)
    {
        matches = matches && bound == expected;
        if (bound) bound->Release();
    }
    return matches;
}

// Every slot the stages borrow, t8 to t15, then t18 and t19.
using StageSlots = std::array<ID3D11ShaderResourceView*, kToneMapStageSlots + kTiledLightSlots>;

[[nodiscard]] StageSlots StageViewsOf(ID3D11DeviceContext* context)
{
    StageSlots views{};
    context->PSGetShaderResources(kSceneLightSlot, kToneMapStageSlots, views.data());
    context->PSGetShaderResources(kTiledLightSlot, kTiledLightSlots, views.data() + kToneMapStageSlots);
    return views;
}

// What the hooked draw forwards to the device at those slots and s4.
struct LocalToneMappingDrawProbe
{
    ContextRecord& record;
    Draw next;
    ComPtr<ID3D11PixelShader> shader;
    ComPtr<ID3D11ShaderResourceView> view, light, bloom;
    std::array<ComPtr<ID3D11ShaderResourceView>, std::tuple_size_v<StageSlots>> slots;
    ComPtr<ID3D11SamplerState> sampler;
    UINT calls{};
    static inline thread_local LocalToneMappingDrawProbe* active{};

    explicit LocalToneMappingDrawProbe(ContextRecord& observation) : record(observation), next(record.nextDraw)
    {
        FO4HDR_WARP_CHECK(active == nullptr);
        active = this;
        record.nextDraw = Invoke;
    }
    ~LocalToneMappingDrawProbe()
    {
        record.nextDraw = next;
        active = nullptr;
    }
    LocalToneMappingDrawProbe(const LocalToneMappingDrawProbe&) = delete;
    LocalToneMappingDrawProbe& operator=(const LocalToneMappingDrawProbe&) = delete;

    static void STDMETHODCALLTYPE Invoke(ID3D11DeviceContext* context, UINT count, UINT start)
    {
        auto& probe = *active;
        probe.shader.Reset();
        probe.view.Reset();
        probe.light.Reset();
        probe.sampler.Reset();
        context->PSGetShader(&probe.shader, nullptr, nullptr);
        const auto views = StageViewsOf(context);
        for (std::size_t slot = 0; slot < views.size(); ++slot) probe.slots[slot].Attach(views[slot]);
        probe.view = probe.slots[kLocalToneMappingSlot - kSceneLightSlot];
        probe.light = probe.slots[kHalationSlot - kSceneLightSlot];
        context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &probe.sampler);
        // Tone map A's bloom.
        probe.bloom.Reset();
        context->PSGetShaderResources(0, 1, &probe.bloom);
        ++probe.calls;
        probe.next(context, count, start);
    }

    [[nodiscard]] bool Bound() const
    {
        return calls == 1 && view && view.Get() == g_localToneMapping.coefficients.srv.Get() &&
            sampler.Get() == g_localToneMapping.sampler.Get();
    }
    [[nodiscard]] bool Lit() const
    {
        return calls == 1 && light && light.Get() == g_localToneMapping.halation.light.srv.Get() &&
            sampler.Get() == g_localToneMapping.sampler.Get();
    }
    [[nodiscard]] bool Unbound() const
    {
        return calls == 1 && !sampler && std::ranges::none_of(slots, [](const auto& slot) { return slot != nullptr; });
    }
    // The measured light, the frame's surfaces and nothing of the other stages.
    [[nodiscard]] bool Surfaced() const
    {
        const auto& surfaces = g_sceneLight.surfaces;
        const std::array expected{g_sceneLight.srv.Get(), surfaces.View(SceneSurface::depth), view.Get(), light.Get(),
            surfaces.View(SceneSurface::albedo), surfaces.View(SceneSurface::diffuse),
            surfaces.View(SceneSurface::specular), surfaces.View(SceneSurface::emissive),
            surfaces.View(SceneSurface::tiledDiffuse), surfaces.View(SceneSurface::tiledSpecular)};
        return calls == 1 && surfaces.Complete() && expected[0] != nullptr &&
            std::ranges::equal(slots, expected, [](const auto& slot, auto* value) { return slot.Get() == value; });
    }
};

constexpr std::array<Float4, kWidth> kDrawScene{{
    {0.002F, 0.002F, 0.002F, 1.0F},
    {0.01F, 0.008F, 0.006F, 1.0F},
    {0.05F, 0.05F, 0.05F, 1.0F},
    {0.18F, 0.18F, 0.18F, 1.0F},
    {1.0F, 0.9F, 0.8F, 1.0F},
    {3.0F, 3.0F, 3.0F, 1.0F},
    {8.0F, 6.0F, 4.0F, 1.0F},
    {5.0F, 5.0F, 5.0F, 1.0F},
}};
// Both exposures may reach their furthest, so the full reach of a frame not yet measured and
// the reach measured from this scene give different gains. The brightest region measures a
// highlight reach under the cap. The shipped Regional Contrast runs the renderer's whole pyramid.
constexpr CpuSettings kDrawSettings{.shadowExposureEv = kMaximumLocalToneMappingShadowExposureEv,
    .highlightExposureEv = kMaximumLocalToneMappingHighlightExposureEv,
    .regionalContrastPercent = fo4hdr::LocalToneMappingSettings{}.regionalContrastPercent};

// The renderer's settings for the model's, field for field, so no product default differs.
[[nodiscard]] fo4hdr::LocalToneMappingSettings DrawStageSettings()
{
    return {true, kDrawSettings.shadowExposureEv, kDrawSettings.highlightExposureEv, kDrawSettings.middleGrayEv,
        kDrawSettings.shadowThresholdEv, kDrawSettings.highlightThresholdEv, kDrawSettings.regionalContrastPercent};
}

// A production tone map in a hooked context, with the game's inputs bound, and a
// sentinel in every slot the stage borrows.
struct LocalToneMappingDrawFixture : SharedPresentationContextFixture
{
    LocalToneMappingResources savedResources{g_localToneMapping};
    SceneLightResources savedLight{g_sceneLight};
    StatusMessage savedStatus{g_localToneMappingStatus};
    DeveloperExposureResources savedExposure{g_developerExposure};
    ComPtr<ID3D11Buffer> nativeConstants, imageSpace, computeConstants, computeRange;
    Texture scene, greyScene, smallScene, exposure, tag, sentinel;
    ComPtr<ID3D11SamplerState> sentinelSampler;

    explicit LocalToneMappingDrawFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        // The production replacements draw only while the display takes HDR.
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        g_activeSettings.localToneMapping = DrawStageSettings();
        auto& gpu = *device.device.Get();
        nativeConstants = CreateConstantBuffer(gpu, OperatorConstants{});
        computeConstants = CreateConstantBuffer(gpu, ImageSpaceValues(SceneGame(1.0F)));
        computeRange = CreateConstantBuffer(gpu, std::array<ImageSpaceConstants, 8>{});
        SetGame(SceneGame(1.0F));
        scene = CreatePixels(gpu, kDrawScene);
        // Mid grey after the game's exposure.
        greyScene = CreatePixels(gpu, UniformPixels({0.25F, 0.25F, 0.25F, 1.0F}));
        smallScene = CreateSizedTexture(gpu, {kWidth / 2, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_SHADER_RESOURCE});
        tag = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE);
        sentinel = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE);
        sentinelSampler = CreateClampPointSampler(gpu);
    }

    ~LocalToneMappingDrawFixture()
    {
        ResetShaderRegistry();
        g_developerExposure = savedExposure;
        g_localToneMapping = savedResources;
        g_sceneLight = savedLight;
        g_localToneMappingStatus = savedStatus;
    }

    LocalToneMappingDrawFixture(const LocalToneMappingDrawFixture&) = delete;
    LocalToneMappingDrawFixture& operator=(const LocalToneMappingDrawFixture&) = delete;

    void Commit()
    {
        CommitLocalToneMappingAtEndPresent(device.device.Get(), g_activeSettings, {kWidth, kHeight}, g_frame);
        CommitSceneLightAtEndPresent(device.device.Get(), g_activeSettings);
    }

    // The measured luminance and ImageSpace constants the tone map reads.
    void SetGame(const LocalToneMappingGameExposure& game)
    {
        auto& gpu = *device.device.Get();
        const auto measured = static_cast<float>(game.measured);
        const D3D11_SUBRESOURCE_DATA data{&measured, sizeof(float), 0};
        exposure = CreateSizedTexture(gpu, {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
        imageSpace = CreateConstantBuffer(gpu, ImageSpaceValues(game));
    }

    // The next frame, with the heartbeat production draws need.
    static void NextFrame()
    {
        ++g_frame;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
    }

    void BindScene(ID3D11ShaderResourceView* view)
    {
        device.context->PSSetShaderResources(1, 1, &view);
    }

    // Tone map A with its scene at t1, the measured exposure at t2, the tag at t3 and the
    // ImageSpace constants at b2, drawn to the screen-sized proxy.
    void BindToneMap()
    {
        CreatedShaderIdentity identity{.descriptor = FindShaderDescriptor(RenoDxShaderPass::toneMapA)};
        auto* shader = hudShader.Get();
        identity.Register(S_OK, &shader);
        auto* target = proxy.rtv.Get();
        device.context->OMSetRenderTargets(1, &target, nullptr);
        device.context->PSSetShader(shader, nullptr, 0);
        const std::array constants{imageSpace.Get(), nativeConstants.Get()};
        device.context->PSSetConstantBuffers(2, 1, &constants[0]);
        device.context->PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants[1]);
        const std::array inputs{scene.srv.Get(), exposure.srv.Get(), tag.srv.Get()};
        device.context->PSSetShaderResources(1, static_cast<UINT>(inputs.size()), inputs.data());
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
    }

    // The game's own state in every slot the stages borrow, s4 among them, and compute's
    // shader inputs, sampler, outputs and constants, with a D3D11.1 range at b2.
    void BindSentinels()
    {
        auto* view = sentinel.srv.Get();
        auto* sampler = sentinelSampler.Get();
        StageSlots slots{};
        slots.fill(view);
        device.context->PSSetShaderResources(kSceneLightSlot, kToneMapStageSlots, slots.data());
        device.context->PSSetShaderResources(kTiledLightSlot, kTiledLightSlots, slots.data());
        device.context->PSSetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
        // Every compute input the passes bind: t0 to t3.
        const std::array<ID3D11ShaderResourceView*, 4> views{view, view, view, view};
        device.context->CSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        device.context->CSSetSamplers(0, 1, &sampler);
        auto* constants = computeConstants.Get();
        device.context->CSSetConstantBuffers(0, 1, &constants);
        auto* range = computeRange.Get();
        constexpr UINT first = 16;
        constexpr UINT count = 16;
        g_rendererDevice.activeContext1->CSSetConstantBuffers1(2, 1, &range, &first, &count);
    }

    void CheckSentinels()
    {
        const auto views = StageViewsOf(device.context.Get());
        ComPtr<ID3D11SamplerState> sampler;
        device.context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
        FO4HDR_WARP_CHECK(ReleaseAndMatch(views, sentinel.srv.Get()) && sampler.Get() == sentinelSampler.Get());
        std::array<ID3D11ShaderResourceView*, 4> computeViews{};
        device.context->CSGetShaderResources(0, static_cast<UINT>(computeViews.size()), computeViews.data());
        FO4HDR_WARP_CHECK(ReleaseAndMatch(computeViews, sentinel.srv.Get()));
        ComPtr<ID3D11SamplerState> computeSampler;
        device.context->CSGetSamplers(0, 1, &computeSampler);
        FO4HDR_WARP_CHECK(computeSampler.Get() == sentinelSampler.Get());
        ComPtr<ID3D11Buffer> constants, range;
        UINT first{};
        UINT count{};
        device.context->CSGetConstantBuffers(0, 1, &constants);
        g_rendererDevice.activeContext1->CSGetConstantBuffers1(2, 1, &range, &first, &count);
        FO4HDR_WARP_CHECK(constants.Get() == computeConstants.Get());
        FO4HDR_WARP_CHECK(range.Get() == computeRange.Get() && first == 16U && count == 16U);
        ComPtr<ID3D11ComputeShader> shader;
        device.context->CSGetShader(&shader, nullptr, nullptr);
        FO4HDR_WARP_CHECK(!shader);
        // Every output the passes bind, u0 to u7, and the tone map's own target.
        std::array<ID3D11UnorderedAccessView*, 8> unordered{};
        device.context->CSGetUnorderedAccessViews(0, static_cast<UINT>(unordered.size()), unordered.data());
        FO4HDR_WARP_CHECK(ReleaseAndMatch(unordered, static_cast<ID3D11UnorderedAccessView*>(nullptr)));
        ComPtr<ID3D11RenderTargetView> target;
        device.context->OMGetRenderTargets(1, &target, nullptr);
        FO4HDR_WARP_CHECK(target.Get() == proxy.rtv.Get());
    }

    // One hooked draw with Local Tone Mapping alone, with Halation alone or with both, by what
    // reached t10, t11 and s4.
    [[nodiscard]] bool DrawBound() { return Probed([](const auto& probe) { return probe.Bound() && !probe.light; }); }
    [[nodiscard]] bool DrawLit() { return Probed([](const auto& probe) { return probe.Lit() && !probe.view; }); }
    [[nodiscard]] bool DrawBoth() { return Probed([](const auto& probe) { return probe.Bound() && probe.Lit(); }); }
    // The light and surfaces reached the draw, with no other stage or with both.
    [[nodiscard]] bool DrawSurfaced(bool stages = false)
    {
        return Probed([stages](const auto& probe) {
            return probe.Surfaced() && (probe.view != nullptr) == stages && (probe.light != nullptr) == stages;
        });
    }
    [[nodiscard]] bool DrawUnbound() { return Probed([](const auto& probe) { return probe.Unbound(); }); }
    // Our program drew, and found nothing at t10, t11 or s4.
    [[nodiscard]] bool DrawOursUnbound()
    {
        return Probed([](const auto& probe) {
            return probe.shader.Get() == g_replacements.toneMapA.Get() && probe.Unbound();
        });
    }

private:
    template <class Check>
    [[nodiscard]] bool Probed(Check check)
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return check(probe);
    }
};

// The model's base of the hooked draw's 8x1 scene, or of the columns a narrower draw covers.
[[nodiscard]] LocalToneMappingPlane DrawBase(unsigned width = kWidth)
{
    std::vector<LocalToneMappingInputPixel> pixels;
    for (const auto& pixel : std::span(kDrawScene).first(width))
        pixels.push_back({pixel.red, pixel.green, pixel.blue, 1.0});
    const auto block = static_cast<int>(fo4hdr::LocalToneMappingBlock(kHeight));
    return LocalToneMappingBase({pixels, {static_cast<int>(width), kHeight}, block}, GameExposure(1.0F));
}

// The gain a fit (a, b) gives a base texel.
[[nodiscard]] double FittedGain(double a, double b, double base)
{
    return a * std::log2(std::max(base, 5.9604644775390625e-08)) + b;
}

// The gain the model's fit gives each base texel of the hooked draw's scene, at a reach, with
// the share of each pull-down the active HDR display keeps, or SDR keeps, and at mid grey
// `midGreyEv` stops from 0.18, over the draw's first `width` columns.
[[nodiscard]] std::vector<double> DrawGains(
    const LocalToneMappingBrackets& reach, bool sdrMode = false, double midGreyEv = 0.0, unsigned width = kWidth)
{
    const auto base = DrawBase(width);
    auto settings = kDrawSettings;
    settings.highlightWeight = fo4hdr::LocalToneMappingHighlightWeight(sdrMode, g_activeSettings.displayPeakNits);
    settings.middleGrayEv = midGreyEv;
    const auto frame = AtReach(base, settings, reach);
    std::vector<double> gains;
    for (std::size_t index = 0; index < base.values.size(); ++index)
        gains.push_back(
            FittedGain(frame.coefficients.a.values[index], frame.coefficients.b.values[index], base.values[index]));
    return gains;
}

// The coefficients of the frame's draw against the model's gains for its first `width` columns.
void CheckDrawCoefficients(
    LocalToneMappingDrawFixture& fixture, const std::vector<double>& expected, unsigned width = kWidth)
{
    const auto base = DrawBase(width);
    const Extent size{static_cast<UINT>(base.width), static_cast<UINT>(base.height)};
    const auto fit = ReadTexels<std::array<float, 2>>(
        *fixture.device.context.Get(), g_localToneMapping.coefficients.texture.Get(), size);
    Worst error{"hooked fitted gain (EV)", 0.03};
    for (std::size_t index = 0; index < fit.size(); ++index)
        error.Add(FittedGain(fit[index][0], fit[index][1], base.values[index]), expected[index]);
    FO4HDR_WARP_CHECK(error.Within());
}

// The reach the renderer stored for the next frame: the shadow reach, and the largest of the
// tiles' highlight reaches.
struct StoredDrawReach
{
    float shadow;
    float highlight;
};

[[nodiscard]] StoredDrawReach StoredReach(LocalToneMappingDrawFixture& fixture)
{
    D3D11_TEXTURE2D_DESC description{};
    g_localToneMapping.brackets.texture->GetDesc(&description);
    const auto texels = ReadTexels<float>(*fixture.device.context.Get(),
        g_localToneMapping.brackets.texture.Get(), {description.Width, description.Height});
    const auto tiles = static_cast<std::ptrdiff_t>(description.Width) * (description.Height - 1U);
    return {texels[static_cast<std::size_t>(tiles)], *std::max_element(texels.begin(), texels.begin() + tiles)};
}

// No reach at all, as a frame inside the band measures.
[[nodiscard]] LocalToneMappingBrackets ClosedReach()
{
    return LocalToneMappingUniformReach(DrawBase().Size(), 0.0, 0.0, LocalToneMappingBracketConstants{});
}

// After a restart a grey frame's measurement replaces the reach, from its own regions alone.
// The next frame takes that closed reach, and its own measurement, a moment later, moves the
// reach only part of the way toward the scene's.
void CheckReachRestart(LocalToneMappingDrawFixture& fixture, double measuredHighlight)
{
    RestartLocalToneMappingReach();
    fixture.NextFrame();
    fixture.BindScene(fixture.greyScene.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    const auto closed = StoredReach(fixture);
    FO4HDR_WARP_CHECK(closed.shadow == 0.0F && closed.highlight == 0.0F);
    fixture.NextFrame();
    fixture.BindScene(fixture.scene.srv.Get());
    // The last measurement a sixtieth of a second ago, however long the test itself took.
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    g_localToneMapping.measuredCounter = now.QuadPart - frequency.QuadPart / 60;
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, DrawGains(ClosedReach()));
    const auto followed = StoredReach(fixture);
    FO4HDR_WARP_CHECK(followed.highlight > 0.0F && followed.highlight < measuredHighlight - 1.0e-3);
}

// A scene of another size, a viewport away from the screen's top-left corner and the developer
// exposure lock each leave the draw without the stage, with their status.
void CheckPausedDraws(LocalToneMappingDrawFixture& fixture, Device& device)
{
    fixture.NextFrame();
    fixture.BindScene(fixture.smallScene.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawUnbound() && StatusIs(kInputs));
    fixture.BindScene(fixture.scene.srv.Get());
    fixture.CheckSentinels();

    fixture.NextFrame();
    D3D11_VIEWPORT screen{};
    UINT viewports = 1;
    device.context->RSGetViewports(&viewports, &screen);
    auto shifted = screen;
    shifted.TopLeftX = 1.0F;
    shifted.Width -= 1.0F;
    device.context->RSSetViewports(1, &shifted);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound() && StatusIs(kResolution));
    device.context->RSSetViewports(1, &screen);

    // The lock's held exposure draws with its own b13 and snapshot.
    fixture.NextFrame();
    auto& lock = g_developerExposure;
    lock.constants = fixture.nativeConstants;
    lock.srv = fixture.sentinel.srv;
    lock.state.Request(true);
    lock.state.Capture(g_frame, 1);
    lock.state.EndFrame(g_frame, 1, true);
    FO4HDR_WARP_CHECK(lock.state.Active() && fixture.DrawUnbound() && StatusIs(kLocked));
    lock.state.Reset();
}

// Switched off, the stage releases its images so the draw binds nothing; switched back on it
// starts again from the full reach. A reset, as a resize or device loss makes, does the same
// once the next commit makes the images again.
void CheckRestartsFromFullReach(LocalToneMappingDrawFixture& fixture, const std::vector<double>& full)
{
    g_activeSettings.localToneMapping.enabled = false;
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_localToneMapping.coefficients.srv && !g_localToneMapping.sampler);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());

    g_activeSettings.localToneMapping.enabled = true;
    fixture.Commit();
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, full);

    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    ResetLocalToneMappingResources();
    FO4HDR_WARP_CHECK(!g_localToneMapping.coefficients.srv && !g_localToneMapping.reachFollows);
    fixture.Commit();
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, full);
    fixture.CheckSentinels();
}

// The frame's first full-screen tone map runs the stage and binds its coefficients for
// that draw alone; later draws that frame bind none; every borrowed slot returns. The
// first frame takes the full reach, the next the reach the first measured, and a restart
// lets the next measurement replace the reach. The developer lock, a scene of another size, a
// draw short of the screen and the switch turned off each leave the draw without the stage,
// and turned back on, or reset as a resize resets it, it starts again from the full reach.
void VerifyLocalToneMappingDraw(Device& device)
{
    const auto full = DrawGains(FullReach(DrawBase()));
    const auto game = SceneGame(1.0F);
    const auto reach = MeasuredReach(DrawBase(), kDrawSettings, &game);
    const auto measured = DrawGains(reach);
    // Each draw's gains tell the full reach from a closed one. At the default 1000-nit peak
    // the display keeps no pull-down and this scene's shadows reach their cap either way, so
    // the stored reach itself tells the measured one from the full one below.
    FO4HDR_WARP_CHECK(LargestChange(full, DrawGains(ClosedReach())) > 0.1);
    LocalToneMappingDrawFixture fixture(device);
    fixture.Commit();
    FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(device.device.Get(), {kWidth, kHeight}));
    FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingWaitingStatus.text);
    fixture.BindToneMap();
    fixture.BindSentinels();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    fixture.CheckSentinels();
    FO4HDR_WARP_CHECK(StatusIs(kActive));
    CheckDrawCoefficients(fixture, full);
    // The first frame's measurement, from its own regions and under the settings' caps.
    const auto stored = StoredReach(fixture);
    FO4HDR_WARP_CHECK(std::abs(stored.shadow - reach.shadowEv) < 1.0e-3);
    FO4HDR_WARP_CHECK(std::abs(stored.highlight - LargestMove(reach.highlightEv)) < 1.0e-3 &&
        stored.highlight < kMaximumLocalToneMappingHighlightExposureEv - 0.1);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    fixture.CheckSentinels();
    // The next frame runs again, at the reach the first frame measured.
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, measured);
    CheckReachRestart(fixture, LargestMove(reach.highlightEv));
    CheckPausedDraws(fixture, device);

    // A frame whose heartbeat has not begun draws our program with bypass settings; it
    // still reads t10, so the game's view there must not reach it.
    ++g_frame;
    FO4HDR_WARP_CHECK(fixture.DrawOursUnbound());
    fixture.CheckSentinels();
    CheckRestartsFromFullReach(fixture, full);
}

std::atomic<unsigned> g_refusedTextures{};

HRESULT STDMETHODCALLTYPE RefuseTexture2D(
    ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D** texture) noexcept
{
    g_refusedTextures.fetch_add(1U);
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

// In SDR mode the tone map's substitution draw runs the stage as the HDR draw does, and
// returns every borrowed slot.
void VerifyLocalToneMappingSdrDraw(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    SetSdrModeActive(true);
    g_activeSettings.localToneMapping = DrawStageSettings();
    // The game's own SDR curve, which needs no operator table.
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    FO4HDR_WARP_CHECK(StatusIs(kActive));
    CheckDrawCoefficients(fixture, DrawGains(FullReach(DrawBase()), true));
    fixture.CheckSentinels();
    SetSdrModeActive(false);
}

// Under dynamic resolution the tone map draws a region from the screen's top-left corner, here
// its left half. That draw asks Present for images of the region and runs the stage on the next
// frame from the region's pixels alone, leaving out the brighter ones past it; the
// coefficients past the region repeat its edge. A full-screen draw then asks for the screen again.
void VerifyLocalToneMappingReducedRegion(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    D3D11_VIEWPORT screen{};
    UINT viewports = 1;
    device.context->RSGetViewports(&viewports, &screen);
    constexpr unsigned kRegion = kWidth / 2;
    constexpr LocalToneMappingExtent kHalf{kRegion, kHeight};
    constexpr LocalToneMappingExtent kScreen{kWidth, kHeight};
    auto half = screen;
    half.Width = static_cast<float>(kRegion);
    device.context->RSSetViewports(1, &half);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound() && g_localToneMapping.requested == kHalf);
    fixture.CheckSentinels();
    fixture.Commit();
    FO4HDR_WARP_CHECK(g_localToneMapping.region == kHalf);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound() && StatusIs(kActive));
    fixture.CheckSentinels();
    const auto region = DrawGains(FullReach(DrawBase(kRegion)), false, 0.0, kRegion);
    CheckDrawCoefficients(fixture, region, kRegion);
    // The model's gains over the whole screen differ there, so the brighter pixels stayed out.
    const auto screenGains = DrawGains(FullReach(DrawBase()));
    FO4HDR_WARP_CHECK(LargestChange(region, {screenGains.begin(), screenGains.begin() + kRegion}) > 0.1);
    const auto fit = ReadTexels<std::array<float, 2>>(
        *device.context.Get(), g_localToneMapping.coefficients.texture.Get(), {kRegion + 1, kHeight});
    FO4HDR_WARP_CHECK(fit[kRegion] == fit[kRegion - 1]);
    // Present commits every frame, and the images keep the region the draws keep asking for.
    for (int frame = 0; frame < 3; ++frame)
    {
        fixture.Commit();
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(g_localToneMapping.region == kHalf && fixture.DrawBound() && StatusIs(kActive));
    }

    device.context->RSSetViewports(1, &screen);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawUnbound() && g_localToneMapping.requested == kScreen);
    fixture.Commit();
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, screenGains);
}

// The renderer's passes take mid grey from the game's exposure: twice the measured luminance
// under twice the ImageSpace's Middle Gray keeps the exposure, and with it the scene's base,
// but doubles the key the exposure puts it at, so the draw's coefficients match the model at
// mid grey 0.36, more than 0.1 EV from the model's at 0.18.
void VerifyLocalToneMappingDrawGameKey(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    auto game = SceneGame(1.0F);
    game.measured = 2.0 * game.measured + 0.001;
    game.middleGrey *= 2.0;
    fixture.SetGame(game);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    FO4HDR_WARP_CHECK(StatusIs(kActive));
    const auto full = FullReach(DrawBase());
    const auto keyed = DrawGains(full, false, std::log2(LocalToneMappingMidGrey(game) / 0.18));
    CheckDrawCoefficients(fixture, keyed);
    fixture.CheckSentinels();
    const double moved = LargestChange(DrawGains(full), keyed);
    if (moved <= 0.1)
        std::cerr << "Local Tone Mapping hooked Middle Gray 0.36 moved the gain only " << moved << " EV\n";
    FO4HDR_WARP_CHECK(moved > 0.1);
}

// The light Halation bound, in its film's two layers, over the points of a region.
[[nodiscard]] std::vector<std::array<float, 2>> DrawnLight(LocalToneMappingDrawFixture& fixture, unsigned width)
{
    std::vector<std::array<float, 2>> light;
    for (const auto& point : ReadTexels<std::array<std::uint16_t, 2>>(*fixture.device.context.Get(),
             g_localToneMapping.halation.light.texture.Get(), {width + 1U, kHeight + 1U}))
        light.push_back({Binary16ToFloat(point[0]), Binary16ToFloat(point[1])});
    return light;
}

// The grey scene's own light at every point: an even picture's light is the picture.
[[nodiscard]] bool LightIsGrey(LocalToneMappingDrawFixture& fixture, unsigned width = kWidth)
{
    return std::ranges::all_of(DrawnLight(fixture, width), [](const auto& point) {
        return std::abs(point[0] - 0.25F) < 1.0e-3F && std::abs(point[1] - 0.25F) < 1.0e-3F;
    });
}

// Turns Halation on or off, with the film the renderer works out for the settings.
void SetHalation(bool on)
{
    g_activeSettings.halation = on;
    OperatorConstants built{};
    FO4HDR_WARP_CHECK(BuildOperatorSettings(g_activeSettings, built));
    FO4HDR_WARP_CHECK((built.halation != HalationShaderConstants{}) == on);
    g_replacements.configurationKey.halation = built.halation;
}

[[nodiscard]] ULONG References(IUnknown* object)
{
    object->AddRef();
    return object->Release();
}

// Halation before the frame's first full-screen tone map. With Local Tone Mapping its light joins
// coefficients that are the same as without it, and the developer lock pauses only that stage. By
// itself it leaves the status line alone. Its switch neither restarts the other stage's reach nor
// leaves its images behind.
void VerifyHalationDraw(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    SetHalation(true);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    const auto references = References(fixture.sentinel.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawBoth() && StatusIs(kActive));
    FO4HDR_WARP_CHECK(References(fixture.sentinel.srv.Get()) == references);
    fixture.CheckSentinels();
    const auto full = DrawGains(FullReach(DrawBase()));
    CheckDrawCoefficients(fixture, full);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    fixture.CheckSentinels();

    fixture.NextFrame();
    auto& lock = g_developerExposure;
    lock.constants = fixture.nativeConstants;
    lock.srv = fixture.sentinel.srv;
    lock.state.Request(true);
    lock.state.Capture(g_frame, 1);
    lock.state.EndFrame(g_frame, 1, true);
    FO4HDR_WARP_CHECK(lock.state.Active() && fixture.DrawLit() && StatusIs(kLocked));
    lock.state.Reset();

    SetHalation(false);
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_localToneMapping.halation.light.srv && g_localToneMapping.reachFollows);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());

    SetHalation(true);
    g_activeSettings.localToneMapping.enabled = false;
    fixture.Commit();
    fixture.BindScene(fixture.greyScene.srv.Get());
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawLit() && LightIsGrey(fixture));
    fixture.CheckSentinels();
    fixture.Commit();
    FO4HDR_WARP_CHECK(StatusIs(kLocalToneMappingWaitingStatus.text));
    // Local Tone Mapping comes back at the full reach, though its images stayed.
    g_activeSettings.localToneMapping.enabled = true;
    fixture.Commit();
    fixture.BindScene(fixture.scene.srv.Get());
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBoth());
    CheckDrawCoefficients(fixture, full);
    g_activeSettings.localToneMapping.enabled = false;
    SetHalation(false);
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_localToneMapping.sampler);
}

// A frame of a game's size: a dim slope with a colored lamp off its middle, one smaller than a
// guide block and the Pip-Boy's screen.
[[nodiscard]] HalationPicture MakeHookedPicture(Extent size, double exposure)
{
    HalationPicture picture{.size = size, .block = LocalToneMappingBlock(size[1]), .exposure = exposure};
    for (UINT y = 0; y < size[1]; ++y)
    {
        const float dim = 0.01F + 0.1F * static_cast<float>(y) / static_cast<float>(size[1]);
        picture.pixels.insert(picture.pixels.end(), size[0], {dim, dim * 0.9F, dim * 0.7F, 1.0F});
    }
    picture.tags.assign(picture.pixels.size(), kPlainTag);
    struct Patch
    {
        UINT left, top, width, height;
        Float4 color;
        std::uint32_t tag;
    };
    constexpr std::array<Patch, 3> kPatches{{{9, 40, 14, 17, {9.0F, 4.0F, 1.0F, 1.0F}, kPlainTag},
        {31, 101, 2, 2, {3.0F, 5.0F, 6.0F, 1.0F}, kPlainTag},
        {20, 201, 30, 25, {0.2F, 0.9F, 0.3F, 1.0F}, kPipBoyTag}}};
    for (const auto& patch : kPatches)
        for (UINT row = patch.top; row < patch.top + patch.height; ++row)
        {
            const auto first = std::size_t{row} * size[0] + patch.left;
            std::fill_n(picture.pixels.begin() + static_cast<std::ptrdiff_t>(first), patch.width, patch.color);
            std::fill_n(picture.tags.begin() + static_cast<std::ptrdiff_t>(first), patch.width, patch.tag);
        }
    return picture;
}

// Draws a picture of its own size through the hooks, with both stages on.
void DrawHookedPicture(LocalToneMappingDrawFixture& fixture, const HalationPicture& picture)
{
    auto& gpu = *fixture.device.device.Get();
    auto& context = *fixture.device.context.Get();
    const auto [width, height] = picture.size;
    const D3D11_SUBRESOURCE_DATA pixels{picture.pixels.data(), width * sizeof(Float4), 0};
    const D3D11_SUBRESOURCE_DATA tags{picture.tags.data(), width * sizeof(std::uint32_t), 0};
    const auto scene = CreateSizedTexture(gpu,
        {width, height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &pixels});
    const auto tag = CreateSizedTexture(gpu,
        {width, height, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tags});
    const auto target = CreateSizedTexture(gpu,
        {width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
    g_presentation.width = width;
    g_presentation.height = height;
    CommitLocalToneMappingAtEndPresent(&gpu, g_activeSettings, picture.size, g_frame);
    fixture.BindToneMap();
    fixture.BindScene(scene.srv.Get());
    context.PSSetShaderResources(3, 1, tag.srv.GetAddressOf());
    context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(width), static_cast<float>(height), 0.0F, 1.0F};
    context.RSSetViewports(1, &viewport);
    FO4HDR_WARP_CHECK(fixture.DrawBoth());
}

// The light a hooked draw reads is the reference's at every point, with the film, the blur, the
// guide block and the local gain the renderer picked.
void VerifyHalationFrame(Device& device, Extent size)
{
    LocalToneMappingDrawFixture fixture(device);
    SetHalation(true);
    constexpr float kMultiplier = 1.5F;
    g_replacements.configurationKey.sceneExposureMultiplier = kMultiplier;
    const auto picture = MakeHookedPicture(size, GameExposure(kMultiplier));
    DrawHookedPicture(fixture, picture);

    auto& context = *device.context.Get();
    const auto blocks = picture.Blocks();
    std::vector<LocalToneMappingCoefficient> fit;
    for (const auto& [a, b] : ReadTexels<std::array<float, 2>>(
             context, g_localToneMapping.coefficients.texture.Get(), blocks))
        fit.push_back({a, b});
    const auto gains = HalationGains(picture, fit);
    // The lamps, the dark and the screen take gains so different that one for all would show.
    FO4HDR_WARP_CHECK(std::ranges::max(gains) - std::ranges::min(gains) > 0.3);
    const Extent points{blocks[0] + 1U, blocks[1] + 1U};
    const auto film = ComputeHalationShaderConstants(g_activeSettings).value();
    const auto expected = HalationBlurred(HalationGathered(picture, film, gains), points,
        ComputeHalationBlur(g_activeSettings, {size[0], picture.block}));
    const auto drawn = ReadTexels<std::array<std::uint16_t, 2>>(
        context, g_localToneMapping.halation.light.texture.Get(), points);
    Worst error{"halation light of a hooked frame (relative)", 0.005};
    for (std::size_t value = 0; value < expected.size() * 2U; ++value)
    {
        const double light = expected[value / 2U][value % 2U];
        const double scale = std::max(light, 0.01);
        error.Add(Binary16ToFloat(drawn[value / 2U][value % 2U]) / scale, light / scale);
    }
    FO4HDR_WARP_CHECK(error.Within());
}

// In SDR mode Halation runs before the tone map's substitution draw, but not on the main menu or a
// loading screen, and under dynamic resolution it leaves out what lies past the region: here the
// scene's bright right half.
void VerifyHalationSdrRegion(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    SetSdrModeActive(true);
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    SetHalation(true);
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    constexpr unsigned kRegion = kWidth / 2;
    Pixels half = UniformPixels({50.0F, 50.0F, 50.0F, 1.0F});
    std::fill_n(half.begin(), kRegion, Float4{0.25F, 0.25F, 0.25F, 1.0F});
    const auto scene = CreatePixels(*device.device.Get(), half);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    fixture.BindScene(scene.srv.Get());
    D3D11_VIEWPORT viewport{};
    UINT viewports = 1;
    device.context->RSGetViewports(&viewports, &viewport);
    viewport.Width = static_cast<float>(kRegion);
    device.context->RSSetViewports(1, &viewport);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    fixture.Commit();
    fixture.NextFrame();
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    g_gameplayReadyApplied = true;
    FO4HDR_WARP_CHECK(fixture.DrawLit() && LightIsGrey(fixture, kRegion));
    fixture.CheckSentinels();
    SetSdrModeActive(false);
}

// Halation's images refused, Local Tone Mapping keeps its own, and the switch tries again.
void VerifyHalationCreationFailure(Device& device)
{
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = true;
    ResetLocalToneMappingResources();
    CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 1);
    settings.halation = true;
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 2);
        const auto refused = g_refusedTextures.load();
        FO4HDR_WARP_CHECK(!g_localToneMapping.halation.light.srv && !g_localToneMapping.halation.guide);
        FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(gpu, {64, 48}));
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 3);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() == refused);
    }
    settings.halation = false;
    CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 4);
    settings.halation = true;
    CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 5);
    FO4HDR_WARP_CHECK(g_localToneMapping.halation.light.srv != nullptr);
    g_localToneMapping = saved;
}

// A refused creation leaves no partial resources and is not retried each frame at the
// same size; another size retries, and a reset clears the refusal.
void VerifyLocalToneMappingCreationFailure(Device& device)
{
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = true;
    ResetLocalToneMappingResources();
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        const auto before = g_refusedTextures.load();
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 1);
        const auto refused = g_refusedTextures.load();
        FO4HDR_WARP_CHECK(refused > before && !LocalToneMappingResourcesMatch(gpu, {64, 48}));
        FO4HDR_WARP_CHECK(!g_localToneMapping.base.texture && g_localToneMapping.exposures.empty());
        FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingFailedStatus.text);
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 2);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() == refused);
        FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingFailedStatus.text);
        CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 3);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() > refused);
    }
    CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 4);
    FO4HDR_WARP_CHECK(!LocalToneMappingResourcesMatch(gpu, {128, 48}));
    ResetLocalToneMappingResources();
    CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 5);
    FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(gpu, {128, 48}));
    g_localToneMapping = saved;
}

// The textures the game's deferred composites read, at the screen's size and in its formats.
struct GameSurfaces
{
    Texture albedo, emissive, diffuse, specular, scene, menu;
    // What the lamp pass writes, and whether the composites have it bound.
    Texture tiledDiffuse, tiledSpecular;
    bool tiled{};
    ComPtr<ID3D11ShaderResourceView> depth;
    ComPtr<ID3D11Buffer> indices;

    GameSurfaces(ID3D11Device& gpu, DXGI_FORMAT light, UINT width = kWidth)
    {
        constexpr UINT kDrawn = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        const auto create = [&gpu, width](DXGI_FORMAT format) {
            return CreateSizedTexture(gpu, {width, kHeight, format, kDrawn});
        };
        albedo = create(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        emissive = create(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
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

    // The game's compute pass for many lamps. No program is needed for the hook to see it.
    void LightLamps(ID3D11DeviceContext& context, float level) const
    {
        const std::array outputs{tiledDiffuse.uav.Get(), tiledSpecular.uav.Get()};
        const std::array<ID3D11UnorderedAccessView*, 2> none{};
        const std::array<FLOAT, 4> third{level / 3.0F, level / 3.0F, level / 3.0F, 1.0F};
        context.CSSetUnorderedAccessViews(0, static_cast<UINT>(outputs.size()), outputs.data(), nullptr);
        context.Dispatch(1, 1, 1);
        context.CSSetUnorderedAccessViews(0, static_cast<UINT>(none.size()), none.data(), nullptr);
        context.ClearUnorderedAccessViewFloat(tiledDiffuse.uav.Get(), third.data());
    }

    // A full-screen triangle with the inputs both composites read, into the scene or another target.
    // The first composite also reads the albedo, the second the depth.
    void Draw(ID3D11DeviceContext& context, bool first, const Texture& target, float width = kWidth) const
    {
        std::array<ID3D11ShaderResourceView*, 13> views{first ? albedo.srv.Get() : nullptr, nullptr, nullptr,
            nullptr, emissive.srv.Get(), diffuse.srv.Get(), specular.srv.Get(), first ? nullptr : depth.Get()};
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
[[nodiscard]] Float4 MeasuredLight(Device& device)
{
    const CD3D11_BUFFER_DESC description(sizeof(Float4), 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    ComPtr<ID3D11Buffer> staging;
    CheckHresult(device.device->CreateBuffer(&description, nullptr, &staging), "Create the light's readback");
    const D3D11_BOX box{0, 0, 0, sizeof(Float4), 1, 1};
    device.context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, g_sceneLight.light.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read the light");
    const auto value = *static_cast<const Float4*>(mapped.pData);
    device.context->Unmap(staging.Get(), 0);
    return value;
}

// A tone map after the frame's composites reads the light they drew with and the textures they read,
// once a frame, beside both other stages and in SDR, and every borrowed slot returns.
void CheckSurfacedDraws(LocalToneMappingDrawFixture& fixture, DXGI_FORMAT light, bool stages)
{
    auto& context = *fixture.device.context.Get();
    const GameSurfaces game(*fixture.device.device.Get(), light);
    fixture.NextFrame();
    game.Light(context, 0.75F);
    game.Composite(context);
    fixture.BindToneMap();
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
// the limit. The light of the game's lamp pass counts in the frames that had one, and not where only an earlier
// frame's textures are still bound.
void CheckFogAndLamps(LocalToneMappingDrawFixture& fixture, bool stages)
{
    auto& context = *fixture.device.context.Get();
    GameSurfaces game(*fixture.device.device.Get(), DXGI_FORMAT_R11G11B10_FLOAT);
    game.tiled = true;
    for (const auto& [fog, lamps] : {std::pair{2.0F, true}, std::pair{-1.0F, false}, std::pair{1.0F, true}})
    {
        fixture.NextFrame();
        game.Light(context, 0.25F);
        if (lamps) game.LightLamps(context, 0.5F);
        game.Composite(context);
        if (fog == 2.0F) game.Fog(*fixture.device.device.Get(), context);
        g_sceneLight.surfaces.fogLimited = fog < 0.0F;
        FO4HDR_WARP_CHECK((g_sceneLight.surfaces.View(SceneSurface::tiledSpecular) == game.tiledSpecular.srv.Get()) == lamps);
        fixture.BindToneMap();
        FO4HDR_WARP_CHECK(fixture.DrawSurfaced(stages));
        const auto light = MeasuredLight(fixture.device);
        FO4HDR_WARP_CHECK(std::abs(light.red - std::log2(lamps ? 0.75 : 0.25)) <= 0.02 && light.alpha == fog);
        fixture.Commit();
        RestartSceneLight();
    }
}

void VerifySceneLightDraws(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    g_activeSettings.localToneMapping.enabled = false;
    g_activeSettings.lighting.lampBrightnessPercent = 200.0;
    fixture.Commit();
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R16G16B16A16_FLOAT, false);
    CheckSurfacedDraws(fixture, DXGI_FORMAT_R11G11B10_FLOAT, false);
    CheckFogAndLamps(fixture, false);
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
    Float4 light;

    StageResults() = default;
    StageResults(Device& device, const LocalToneMappingDrawProbe& probe)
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
// the game finds its state as it left it.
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
        .lightContrastPercent = 35.0, .pipBoyBrightnessPercent = 150.0};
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

    // Composites drawn at half the tone map's size, which another mod then enlarged.
    game.Composite(context, kWidth / 2.0F);
    fixture.BindToneMap();
    const D3D11_VIEWPORT screen{0.0F, 0.0F, kWidth, kHeight, 0.0F, 1.0F};
    context.RSSetViewports(1, &screen);
    FO4HDR_WARP_CHECK(fixture.DrawSurfaced() && MeasuredLight(device).green == 0.5F);
    g_activeSettings.lighting = {};
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_sceneLight.measure);
}

}  // namespace

void VerifySceneLightContext(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifySceneLightDraws(native);
    VerifyEveryStageTogether(native);
    VerifySceneLightWithoutSurfaces(native);
}

void VerifyLocalToneMappingContext(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyLocalToneMappingDraw(native);
    VerifyLocalToneMappingSdrDraw(native);
    VerifyLocalToneMappingReducedRegion(native);
    VerifyLocalToneMappingDrawGameKey(native);
    VerifyLocalToneMappingCreationFailure(native);
    VerifyHalationDraw(native);
    // Every guide block, and one frame wide enough for the blur to reach over several points.
    for (UINT block = 1; block <= kLocalToneMappingMaximumBlock; ++block)
        VerifyHalationFrame(native, {61U, 360U * block - 1U});
    VerifyHalationFrame(native, {689U, 719U});
    VerifyHalationSdrRegion(native);
    VerifyHalationCreationFailure(native);
}

}  // namespace fo4hdr::tests::gpu
