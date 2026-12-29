// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// A production tone map in a hooked context, for the tests of what runs before it.
#pragma once

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "LiveSettings.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/DeveloperExposureResources.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "resources/ReplacementShaders.hpp"
#include "resources/SceneLightResources.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <tuple>

namespace fo4hdr::tests::gpu {

// The tone map's ImageSpace constants for a game exposure, with a neutral scene filter.
[[nodiscard]] inline ImageSpaceConstants ImageSpaceValues(const LocalToneMappingGameExposure& game)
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

[[nodiscard]] inline StageSlots StageViewsOf(ID3D11DeviceContext* context)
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

inline constexpr std::array<Float4, kWidth> kDrawScene{{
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
inline constexpr CpuSettings kDrawSettings{.shadowExposureEv = kMaximumLocalToneMappingShadowExposureEv,
    .highlightExposureEv = kMaximumLocalToneMappingHighlightExposureEv,
    .regionalContrastPercent = fo4hdr::LocalToneMappingSettings{}.regionalContrastPercent};

// The renderer's settings for the model's, field for field, so no product default differs.
[[nodiscard]] inline fo4hdr::LocalToneMappingSettings DrawStageSettings()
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
        // The models take the game's own exposure.
        g_activeSettings.autoExposureDarkPlacesPercent = g_activeSettings.autoExposureBrightPlacesPercent = 100.0;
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
        // Every compute input the passes bind but t4, which only the guide from the game's average reads.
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

// Turns Halation on or off, with the film the renderer works out for the settings.
inline void SetHalation(bool on)
{
    g_activeSettings.halation = on;
    OperatorConstants built{};
    FO4HDR_WARP_CHECK(BuildOperatorSettings(g_activeSettings, built));
    FO4HDR_WARP_CHECK((built.halation != HalationShaderConstants{}) == on);
    g_replacements.configurationKey.halation = built.halation;
}

[[nodiscard]] inline ULONG References(IUnknown* object)
{
    object->AddRef();
    return object->Release();
}

}  // namespace fo4hdr::tests::gpu
