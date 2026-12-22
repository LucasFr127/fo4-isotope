// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "LiveSettings.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "resources/DeveloperExposureResources.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/ReplacementShaders.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <span>
#include <string_view>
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

// What the hooked draw forwards to the device at t10 and s4.
struct LocalToneMappingDrawProbe
{
    ContextRecord& record;
    Draw next;
    ComPtr<ID3D11PixelShader> shader;
    ComPtr<ID3D11ShaderResourceView> view;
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
        probe.sampler.Reset();
        context->PSGetShader(&probe.shader, nullptr, nullptr);
        context->PSGetShaderResources(kLocalToneMappingSlot, 1, &probe.view);
        context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &probe.sampler);
        ++probe.calls;
        probe.next(context, count, start);
    }

    [[nodiscard]] bool Bound() const
    {
        return calls == 1 && view && view.Get() == g_localToneMapping.coefficients.srv.Get() &&
            sampler.Get() == g_localToneMapping.sampler.Get();
    }
    [[nodiscard]] bool Unbound() const { return calls == 1 && !view && !sampler; }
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
        g_localToneMappingStatus = savedStatus;
    }

    LocalToneMappingDrawFixture(const LocalToneMappingDrawFixture&) = delete;
    LocalToneMappingDrawFixture& operator=(const LocalToneMappingDrawFixture&) = delete;

    void Commit()
    {
        CommitLocalToneMappingAtEndPresent(device.device.Get(), g_activeSettings, {kWidth, kHeight}, g_frame);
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

    // The game's own state in every slot the stage borrows: t10 and s4, and compute's
    // shader inputs, sampler, outputs and constants, with a D3D11.1 range at b2.
    void BindSentinels()
    {
        auto* view = sentinel.srv.Get();
        auto* sampler = sentinelSampler.Get();
        device.context->PSSetShaderResources(kLocalToneMappingSlot, 1, &view);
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
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11SamplerState> sampler;
        device.context->PSGetShaderResources(kLocalToneMappingSlot, 1, &view);
        device.context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
        FO4HDR_WARP_CHECK(view.Get() == sentinel.srv.Get() && sampler.Get() == sentinelSampler.Get());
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
        // Every output the passes bind, u0 to u4, and the tone map's own target.
        std::array<ID3D11UnorderedAccessView*, 5> unordered{};
        device.context->CSGetUnorderedAccessViews(0, static_cast<UINT>(unordered.size()), unordered.data());
        FO4HDR_WARP_CHECK(ReleaseAndMatch(unordered, static_cast<ID3D11UnorderedAccessView*>(nullptr)));
        ComPtr<ID3D11RenderTargetView> target;
        device.context->OMGetRenderTargets(1, &target, nullptr);
        FO4HDR_WARP_CHECK(target.Get() == proxy.rtv.Get());
    }

    // One hooked draw, and what reached t10 and s4.
    [[nodiscard]] bool DrawBound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.Bound();
    }
    [[nodiscard]] bool DrawUnbound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.Unbound();
    }
    // Our program drew, and found nothing at t10 or s4.
    [[nodiscard]] bool DrawOursUnbound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.shader.Get() == g_replacements.toneMapA.Get() && probe.Unbound();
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

}  // namespace

void VerifyLocalToneMappingContext(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyLocalToneMappingDraw(native);
    VerifyLocalToneMappingSdrDraw(native);
    VerifyLocalToneMappingReducedRegion(native);
    VerifyLocalToneMappingDrawGameKey(native);
    VerifyLocalToneMappingCreationFailure(native);
}

}  // namespace fo4hdr::tests::gpu
