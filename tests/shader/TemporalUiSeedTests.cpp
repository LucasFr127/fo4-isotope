// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/FilmGrainResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <thread>
#include <utility>

namespace fo4hdr::tests::gpu {
namespace {

// Gameplay frames up to temporal AA, which the shipping program draws into the presented image.
struct TemporalUiSeedFixture : SharedPresentationContextFixture
{
    Texture scene, history, still, depth;
    ComPtr<ID3D11PixelShader> temporal;
    ComPtr<ID3D11Buffer> filter;
    ComPtr<ID3D11SamplerState> sampler;
    // The HUD draw's code, decoded.
    const double hudLight{std::pow(0.5, 2.2)};

    explicit TemporalUiSeedFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        auto& gpu = *device.device.Get();
        constexpr UINT bind = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        scene = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, bind);
        history = CreateTexture(gpu, DXGI_FORMAT_R8G8B8A8_UNORM, bind);
        still = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, bind);
        depth = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, bind);
        constexpr float zero[4]{}, one[4]{1, 1, 1, 1};
        device.context->ClearRenderTargetView(still.rtv.Get(), zero);
        device.context->ClearRenderTargetView(depth.rtv.Get(), one);
        temporal = CreatePixelShader(gpu, generated::kTemporalAa2);
        constexpr auto width = static_cast<float>(kWidth), height = static_cast<float>(kHeight);
        filter = CreateConstantBuffer(gpu, TemporalConstants{{{{1.0F / 128.0F, 0, width, height}, {},
            {1, 0, 0, 0}, {1 / width, 1 / height, 0, 0}, {1, 1, 0, 1}, {0, 0, width, height}}}});
        sampler = CreateClampPointSampler(gpu);
        PrepareObservedProductionBindings(device);
        auto settings = g_replacements.configurationKey;
        settings.displayPeakNits = 1000;
        settings.uiTransportWhiteNits = 203;
        g_replacements.configurationKey = settings;
        g_replacements.operatorConstants = CreateConstantBuffer(gpu, settings);
        for (std::size_t index = 0; index < g_replacements.ditheredOperatorConstants.size(); ++index)
        {
            settings.ditherTarget = static_cast<std::uint32_t>(index + 1);
            g_replacements.ditheredOperatorConstants[index] = CreateConstantBuffer(gpu, settings);
        }
    }

    static ComPtr<ID3D11Buffer>& Encoding()
    {
        return g_replacements.ditheredOperatorConstants[static_cast<std::size_t>(DitherTarget::sharedUi) - 1];
    }

    // The tone map and LUT have drawn into an internal image.
    void PrepareTemporalScene()
    {
        PrepareScene();
        constexpr float color[4]{0.5F, 0.5F, 0.5F, 1};
        device.context->ClearRenderTargetView(scene.rtv.Get(), color);
        g_scene.currentScene = scene.srv;
        g_scene.temporalPassObserved = false;
        g_scene.temporalSceneReady = false;
        PublishSharedUiScene(CaptureSharedUiWrite(true));
    }

    void DrawTemporal(ID3D11Buffer* expectedConstants, ID3D11RenderTargetView* target,
        RenoDxShaderPass pass = RenoDxShaderPass::taa2)
    {
        auto* context = device.context.Get();
        BindHud();
        const std::array targets{history.rtv.Get(), target};
        context->OMSetRenderTargets(2, targets.data(), nullptr);
        context->PSSetShader(temporal.Get(), nullptr, 0);
        const std::array inputs{scene.srv.Get(), still.srv.Get(), still.srv.Get(), depth.srv.Get(), still.srv.Get()};
        context->PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        std::array<ID3D11SamplerState*, 5> samplers{};
        samplers.fill(sampler.Get());
        context->PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        context->PSSetConstantBuffers(2, 1, filter.GetAddressOf());
        record->currentPass = pass;
        record->currentPassKnown = true;
        record->currentReplacementActive = true;
        record->expectedBoundShader = temporal.Get();
        ObservedConstantProbe probe{context, expectedConstants};
        ExecuteObservedDraw(*record, context,
            {[](void* arguments) {
                auto* observed = static_cast<ObservedConstantProbe*>(arguments);
                ObservedConstantProbe::Invoke(observed);
                FindContext(observed->context)->nextDraw(observed->context, 3, 0);
            }, &probe});
        FO4HDR_WARP_CHECK(probe.calls == 1);
        const std::array<ID3D11ShaderResourceView*, 5> unbound{};
        context->PSSetShaderResources(0, static_cast<UINT>(unbound.size()), unbound.data());
    }

    void Seed()
    {
        PrepareTemporalScene();
        DrawTemporal(Encoding().Get(), proxy.rtv.Get());
        FO4HDR_WARP_CHECK(SharedUiFrameReady() && SharedUiFrameEncoded() && SharedUiPaperWhite() == 203);
        FO4HDR_WARP_CHECK(g_scene.currentScene.Get() == proxy.srv.Get() && g_scene.temporalSceneReady);
        CheckEncodedSeed(proxy);
    }

    // Temporal AA stores linear light, and the first UI scope runs the seed pass.
    void CheckSeedPass()
    {
        PrepareTemporalScene();
        DrawTemporal(g_replacements.operatorConstants.Get(), proxy.rtv.Get());
        FO4HDR_WARP_CHECK(SharedUiFrameReady() && !SharedUiFrameEncoded());
        DrawHud(false);
        FO4HDR_WARP_CHECK(SharedUiFrameEncoded());
        PresentEncodedUi(0.5);
    }

    void CheckSeededFrames()
    {
        Seed();
        PresentEncodedUi(0.5);
        using enum ArmorUiOwner;
        for (const auto owner : {hud, powerArmor, powerArmorRain, flatMenu, workshop, itemPreview,
                 scopeMenu, other, screenSpace})
        {
            // An empty scope must not encode the image a second time.
            for (const bool write : {false, true})
            {
                Seed();
                g_activeSettings.uiPaperWhiteNits = 406;
                DrawHud(write, owner);
                PresentEncodedUi(write ? hudLight : 0.5);
            }
        }
        // UI drawn outside every scope blends in the same encoding.
        Seed();
        BindHud();
        device.context->Draw(3, 0);
        PresentEncodedUi(hudLight);
    }

    // The seed pass cannot run inside a native query, which this path does not need.
    void CheckNativeQuery()
    {
        const D3D11_QUERY_DESC description{D3D11_QUERY_OCCLUSION, 0};
        ComPtr<ID3D11Query> query;
        CheckHresult(device.device->CreateQuery(&description, &query), "Create native query over the first UI scope");
        Seed();
        device.context->Begin(query.Get());
        DrawHud();
        device.context->End(query.Get());
        PresentEncodedUi(hudLight);
    }

    void CheckLinearFallbacks()
    {
        const auto encoding = std::exchange(Encoding(), nullptr);
        CheckSeedPass();
        Encoding() = encoding;
        // VATS sends temporal AA into an internal image that depth of field reads.
        const auto internal = CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        PrepareTemporalScene();
        DrawTemporal(g_replacements.operatorConstants.Get(), internal.rtv.Get());
        FO4HDR_WARP_CHECK(SameResourceIdentity(g_scene.currentScene.Get(), internal.srv.Get()));
        FO4HDR_WARP_CHECK(g_scene.currentSceneDomain == LinearColorDomain::linearBt2020UiRelative);
        CompletePresentFrame(false, false);
        PrepareTemporalScene();
        const auto facade = std::exchange(g_presentation.applicationFacadeChain, nullptr);
        DrawTemporal(g_replacements.operatorConstants.Get(), proxy.rtv.Get());
        FO4HDR_WARP_CHECK(g_presentation.presentationProxyDomain == LinearColorDomain::linearBt2020UiRelative);
        g_presentation.applicationFacadeChain = facade;
        CompletePresentFrame(false, false);
        Seed();
        PresentEncodedUi(0.5);
    }

    struct LinearStore
    {
        RenoDxShaderPass pass{RenoDxShaderPass::taa2};
        // A UI scope opens, whose seed adds the grain; without one Present seeds the frame.
        bool scope{};
        // An upscaler copies the image back first, which leaves the scene assumed.
        bool copied{};
    };

    void CheckGrainedSeed(const LinearStore& frame, double light)
    {
        PrepareTemporalScene();
        DrawTemporal(g_replacements.operatorConstants.Get(), proxy.rtv.Get(), frame.pass);
        if (frame.copied)
        {
            device.context->CopyResource(proxy.staging.Get(), proxy.texture.Get());
            CopyBack();
        }
        if (frame.scope)
            const ArmorUiScope hud({.owner = ArmorUiOwner::hud, .threadId = GetCurrentThreadId(),
                .postAa = true, .hasRoot = true});
        FO4HDR_WARP_CHECK(SharedUiFrameEncoded() == frame.scope);
        FO4HDR_WARP_CHECK(SharedUiFrameReady() != frame.copied);
        if (frame.copied)
        {
            PresentReadable(light);
            return;
        }
        FO4HDR_WARP_CHECK(PreparePresentFrame(chain.Get(), true));
        FO4HDR_WARP_CHECK(SharedUiFrameEncoded());
        CheckOutputCode(QuantizeR10Unorm(EncodeSt2084Pq(light * 203)));
        CompletePresentFrame(true, false);
    }

    // Temporal AA adds the grain with the UI encoding. A linear store, TAA1's always, leaves it to
    // the seed. Grain added twice would show.
    void CheckFilmGrain()
    {
        constexpr float lift = 0.05F;
        auto& gpu = *device.device.Get();
        g_activeSettings.displayPeakNits = 1000;
        auto settings = g_replacements.configurationKey;
        settings.ditherTarget = static_cast<std::uint32_t>(DitherTarget::sharedUi);
        settings.filmGrainOffset = kLiftingOffset;
        settings.filmGrainScale = lift;
        const auto plainEncoding = std::exchange(Encoding(), CreateConstantBuffer(gpu, settings));
        const auto plainProgram = std::exchange(temporal, CreatePixelShader(gpu, generated::kTemporalAa2Grain));
        g_replacements.temporalAa2Grain = temporal;
        FO4HDR_WARP_CHECK(FindReplacement(RenoDxShaderPass::taa2) == g_replacements.temporalAa2.Get());
        g_filmGrain.sheet = LiftingSheet(gpu);
        g_filmGrain.offset = kLiftingOffset;
        g_filmGrain.scale = lift;
        FO4HDR_WARP_CHECK(FindReplacement(RenoDxShaderPass::taa2) == temporal.Get());
        FO4HDR_WARP_CHECK(FindReplacement(RenoDxShaderPass::taa) == g_replacements.temporalAa.Get());
        const double light = std::pow(std::pow(0.5 * 203 / 1000, 1 / 2.2) + lift, 2.2) * 1000 / 203;
        for (const bool scope : {false, true})
        {
            PrepareTemporalScene();
            DrawTemporal(Encoding().Get(), proxy.rtv.Get());
            if (scope) DrawHud(false);
            PresentEncodedUi(light);
        }
        temporal = CreatePixelShader(gpu, generated::kTemporalAa);
        CheckGrainedSeed({.pass = RenoDxShaderPass::taa, .scope = true}, light);
        temporal = g_replacements.temporalAa2Grain;
        Encoding() = nullptr;
        for (const bool scope : {true, false})
            for (const bool copied : {false, true}) CheckGrainedSeed({.scope = scope, .copied = copied}, light);
        g_filmGrain = {};
        Encoding() = plainEncoding;
        temporal = plainProgram;
    }

    void CopyBack()
    {
        device.context->CopyResource(proxy.texture.Get(), proxy.staging.Get());
    }

    void Clear()
    {
        constexpr float codes[4]{0.5F, 0.5F, 0.5F, 1};
        device.context->ClearRenderTargetView(proxy.rtv.Get(), codes);
    }

    void CheckReplacedScene(const std::function<void()>& replace, double light)
    {
        Seed();
        device.context->CopyResource(proxy.staging.Get(), proxy.texture.Get());
        FO4HDR_WARP_CHECK(SharedUiFrameReady());
        replace();
        FO4HDR_WARP_CHECK(!SharedUiFrameReady() && SharedUiPresentationForOutput()->assumed);
        PresentReadable(light);
        // The next frames keep the linear image such a mod may write, and its copy keeps the seed.
        CheckSeedPass();
        PrepareTemporalScene();
        DrawTemporal(g_replacements.operatorConstants.Get(), proxy.rtv.Get());
        device.context->CopyResource(proxy.staging.Get(), proxy.texture.Get());
        CopyBack();
        DrawHud(false);
        FO4HDR_WARP_CHECK(SharedUiFrameEncoded() && SharedUiPresentationForOutput()->assumed);
        PresentReadable(0.5);
        ResetSharedUiResources(true);
        FO4HDR_WARP_CHECK(EnsureSharedUiResources(device.device.Get()));
        Seed();
        PresentEncodedUi(0.5);
    }
};

}  // namespace

void VerifyTemporalUiSeed(Device& device)
{
    TemporalUiSeedFixture fixture(device);
    fixture.CheckSeededFrames();
    fixture.CheckNativeQuery();
    fixture.CheckLinearFallbacks();
    fixture.CheckFilmGrain();
    fixture.CheckReplacedScene([&] { fixture.CopyBack(); }, 0.5);
    fixture.CheckReplacedScene([&] { std::thread([&] { fixture.CopyBack(); }).join(); }, 0.5);
    fixture.CheckReplacedScene([&] { fixture.Clear(); }, fixture.hudLight);
}

}  // namespace fo4hdr::tests::gpu
