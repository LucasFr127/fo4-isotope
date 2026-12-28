// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "hooks/HookRecords.hpp"
#include "resources/FilmGrainResources.hpp"
#include "resources/PresentationResources.hpp"
#include "resources/ReplacementShaders.hpp"
#include "DisplayDiscovery.hpp"
#include "GraphicsDiagnostics.hpp"
#include "IdleGamePasses.hpp"
#include "LiveSettings.hpp"
#include "OperatorConstants.hpp"
#include "RendererLifetime.hpp"
#include "ShaderRegistry.hpp"
#include "SharedSdrFrame.hpp"
#include "VanillaSettings.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/output/NativeLutObservation.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <array>
#include <initializer_list>
#include <thread>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Pass = RenoDxShaderPass;
using Scope = NativeImageSpacePass;

constexpr std::initializer_list<Pass> kUpdatedSet{Pass::toneMapNewA, Pass::toneMapNewB, Pass::lut};

struct EffectScope
{
    Scope scope;
    Pass pass;
    bool replaced;
};
// A foreign depth of field keeps its own blend, so its identity only advances the scene.
constexpr std::array<EffectScope, 6> kEffectScopes{{{Scope::temporalAa, Pass::taa2, true},
    {Scope::temporalAaPipboy, Pass::taa2, true}, {Scope::temporalAaPowerArmorPipboy, Pass::taa, true},
    {Scope::bokehDofBlend, Pass::dofBlender, false}, {Scope::distantBlur, Pass::gameDof, false},
    {Scope::fxaa, Pass::fxaa, true}}};

// Stand-ins for the stock shaders the engine creates; `foreign` stays unregistered.
struct StockPassSet
{
    std::vector<ComPtr<ID3D11PixelShader>> stock;
    ComPtr<ID3D11PixelShader> foreign;

    StockPassSet(Device& device, std::initializer_list<Pass> passes)
    {
        ResetShaderRegistry();
        for (const auto pass : passes)
        {
            auto* shader = stock.emplace_back(
                CreatePixelShader(*device.device.Get(), generated::test::kSharedUiTemporalPs)).Get();
            CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &shader);
        }
        foreign = CreatePixelShader(*device.device.Get(), generated::test::kSharedUiTemporalPs);
    }
    // The registry keeps raw pointers, so released stand-ins must leave it.
    ~StockPassSet() { ResetShaderRegistry(); }
    StockPassSet(const StockPassSet&) = delete;
    StockPassSet& operator=(const StockPassSet&) = delete;
};

void BindInScope(Device& device, Scope scope, ID3D11PixelShader* shader)
{
    const auto previous = EnterNativeImageSpacePass(scope);
    device.context->PSSetShader(shader, nullptr, 0);
    ExitNativeImageSpacePass(previous);
}

// Another mod saves the bound shader, draws with one of its own and puts the saved one back, which can be ours.
void DrawInBetween(Device& device, ID3D11PixelShader* own)
{
    ComPtr<ID3D11PixelShader> saved;
    device.context->PSGetShader(&saved, nullptr, nullptr);
    device.context->PSSetShader(own, nullptr, 0);
    device.context->Draw(3, 0);
    device.context->PSSetShader(saved.Get(), nullptr, 0);
}

// Production replacements are eligible here, as in the presentation-context suite.
struct EnginePassScopeFixture : SharedPresentationContextFixture
{
    ComPtr<ID3D11PixelShader> temporalShader;
    ComPtr<ID3D11Buffer> nativeConstants;
    Texture lut, history;

    explicit EnginePassScopeFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_activeSettings.videoWhiteNits = 203;
        nativeConstants = CreateConstantBuffer(*device.device.Get(), OperatorConstants{});
        temporalShader = CreatePixelShader(*device.device.Get(), generated::test::kSharedUiTemporalPs);
        lut = CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        history = CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    }

    ~EnginePassScopeFixture() { ResetShaderRegistry(); }

    void CheckForeign(Pass pass)
    {
        FO4HDR_WARP_CHECK(record->currentPassKnown && record->currentPassForeign);
        FO4HDR_WARP_CHECK(record->currentPass == pass);
    }

    void CheckUnknown() { FO4HDR_WARP_CHECK(!record->currentPassKnown && !record->currentPassForeign); }

    void CheckScopes()
    {
        const StockPassSet set(device, kUpdatedSet);
        auto* foreign = set.foreign.Get();
        for (const auto& [scope, pass] : std::array{std::pair{Scope::toneMapCinematic, Pass::toneMapNewA},
                 std::pair{Scope::toneMapCinematicFade, Pass::toneMapNewB}, std::pair{Scope::lut, Pass::lut}})
        {
            BindInScope(device, scope, foreign);
            CheckForeign(pass);
            FO4HDR_WARP_CHECK(record->currentReplacementActive && record->nativePixelShader.Get() == foreign);
            FO4HDR_WARP_CHECK((g_evidence.foreignShaderMask.load() & RenoDxShaderBit(pass)) != 0);
        }
        device.context->PSSetShader(foreign, nullptr, 0);
        CheckUnknown();

        // Only the first non-null bind in a scope takes its pass; nested scopes restore.
        const auto outer = EnterNativeImageSpacePass(Scope::toneMapCinematic);
        BindInScope(device, Scope::lut, foreign);
        CheckForeign(Pass::lut);
        device.context->PSSetShader(nullptr, nullptr, 0);
        CheckUnknown();
        device.context->PSSetShader(foreign, nullptr, 0);
        CheckForeign(Pass::toneMapNewA);
        device.context->PSSetShader(foreign, nullptr, 0);
        CheckUnknown();
        ExitNativeImageSpacePass(outer);

        // A scope belongs to its thread.
        std::thread([] { (void)EnterNativeImageSpacePass(Scope::lut); }).join();
        device.context->PSSetShader(foreign, nullptr, 0);
        CheckUnknown();

        // A replay without retained state forgets the classification.
        BindInScope(device, Scope::lut, foreign);
        CheckForeign(Pass::lut);
        ComPtr<ID3D11DeviceContext> deferred;
        ComPtr<ID3D11CommandList> commands;
        CheckHresult(device.device->CreateDeferredContext(0, &deferred), "Create pass scope replay context");
        CheckHresult(deferred->FinishCommandList(FALSE, &commands), "Record pass scope replay");
        device.context->ExecuteCommandList(commands.Get(), FALSE);
        CheckUnknown();

        // A stock bind closes its scope, so a later foreign bind there keeps stock identity only.
        const auto stock = EnterNativeImageSpacePass(Scope::lut);
        device.context->PSSetShader(set.stock.back().Get(), nullptr, 0);
        FO4HDR_WARP_CHECK(record->currentPassKnown && !record->currentPassForeign);
        FO4HDR_WARP_CHECK(record->currentPass == Pass::lut);
        device.context->PSSetShader(foreign, nullptr, 0);
        CheckUnknown();
        ExitNativeImageSpacePass(stock);
    }

    // The pass that was bound before goes on, whether its shader is the game's or a mod's in the game's place.
    void CheckInBetween()
    {
        const StockPassSet set(device, kUpdatedSet);
        const auto own = CreatePixelShader(*device.device.Get(), generated::test::kSharedUiTemporalPs);
        const auto goesOn = [&](const ComPtr<ID3D11PixelShader>& shader, Pass pass, bool foreign) {
            FO4HDR_WARP_CHECK(record->currentReplacementActive && record->nativePixelShader == shader);
            DrawInBetween(device, own.Get());
            FO4HDR_WARP_CHECK(record->currentReplacementActive && record->nativePixelShader == shader);
            FO4HDR_WARP_CHECK(record->currentPassKnown && record->currentPass == pass);
            FO4HDR_WARP_CHECK(record->currentPassForeign == foreign);
        };
        device.context->PSSetShader(set.stock.back().Get(), nullptr, 0);
        goesOn(set.stock.back(), Pass::lut, false);
        BindInScope(device, Scope::toneMapCinematic, set.foreign.Get());
        goesOn(set.foreign, Pass::toneMapNewA, true);
        device.context->PSSetShader(own.Get(), nullptr, 0);
        DrawInBetween(device, set.foreign.Get());
        CheckUnknown();
    }

    void CheckVariants()
    {
        {
            const StockPassSet original(device, {Pass::toneMapA, Pass::toneMapB, Pass::lut});
            BindInScope(device, Scope::toneMapCinematicFade, original.foreign.Get());
            CheckForeign(Pass::toneMapB);
        }
        // Cleared registry slots must not complete the original family; rejections are recorded.
        for (const auto passes : {std::initializer_list{Pass::toneMapB, Pass::lut},
                 std::initializer_list{Pass::toneMapNewA, Pass::lut},
                 std::initializer_list{Pass::toneMapA, Pass::toneMapB, Pass::toneMapNewA,
                     Pass::toneMapNewB, Pass::lut}})
        {
            const StockPassSet set(device, passes);
            g_evidence.foreignScopeRejectMask = 0;
            BindInScope(device, Scope::toneMapCinematicFade, set.foreign.Get());
            CheckUnknown();
            std::uint32_t registered{};
            for (const auto pass : passes) registered |= RenoDxShaderBit(pass);
            FO4HDR_WARP_CHECK(g_evidence.foreignScopeRejectMask.load() ==
                std::uint32_t{1} << static_cast<std::uint8_t>(Scope::toneMapCinematicFade));
            FO4HDR_WARP_CHECK(g_evidence.foreignScopeRegisteredMask.load() == registered);
        }
    }

    void CheckClassInstances()
    {
        ComPtr<ID3D11ClassLinkage> linkage;
        ComPtr<ID3D11PixelShader> linked;
        ComPtr<ID3D11ClassInstance> instance;
        CheckHresult(device.device->CreateClassLinkage(&linkage), "Create scoped shader linkage");
        const auto& code = generated::test::kFullscreenStatePs;
        CheckHresult(device.device->CreatePixelShader(code.data(), code.size(), linkage.Get(), &linked),
            "Create scoped linked shader");
        CheckHresult(linkage->CreateClassInstance("ForeignPixelValue", 0, 0, 0, 0, &instance),
            "Create scoped shader class");
        const StockPassSet set(device, kUpdatedSet);
        // A class-instance bind stays untracked and leaves the scope to the next bind.
        const auto previous = EnterNativeImageSpacePass(Scope::lut);
        auto* value = instance.Get();
        device.context->PSSetShader(linked.Get(), &value, 1);
        CheckUnknown();
        device.context->PSSetShader(set.foreign.Get(), nullptr, 0);
        CheckForeign(Pass::lut);
        ExitNativeImageSpacePass(previous);
    }

    // An effect scope takes its pass only while that stock shader is registered, and records
    // the rejection otherwise.
    void CheckEffectScopes()
    {
        for (const auto& effect : kEffectScopes)
        {
            {
                const StockPassSet set(device, {effect.pass});
                BindInScope(device, effect.scope, set.foreign.Get());
                CheckForeign(effect.pass);
                FO4HDR_WARP_CHECK(record->currentReplacementActive == effect.replaced);
            }
            const StockPassSet set(device, kUpdatedSet);
            g_evidence.foreignScopeRejectMask = 0;
            BindInScope(device, effect.scope, set.foreign.Get());
            CheckUnknown();
            FO4HDR_WARP_CHECK(g_evidence.foreignScopeRejectMask.load() ==
                std::uint32_t{1} << static_cast<std::uint8_t>(effect.scope));
        }
    }

    // A stock bind inside a scope records that scope's pass, the evidence for its mapping;
    // a foreign bind leaves the evidence alone.
    void CheckScopeStockEvidence()
    {
        const StockPassSet set(device, {Pass::taa2, Pass::dofBlender});
        BindInScope(device, Scope::temporalAaPipboy, set.stock[0].Get());
        FO4HDR_WARP_CHECK(ScopeStockPass(Scope::temporalAaPipboy) == Pass::taa2);
        BindInScope(device, Scope::bokehDofBlend, set.stock[1].Get());
        FO4HDR_WARP_CHECK(ScopeStockPass(Scope::bokehDofBlend) == Pass::dofBlender);
        BindInScope(device, Scope::temporalAaPipboy, set.foreign.Get());
        FO4HDR_WARP_CHECK(ScopeStockPass(Scope::temporalAaPipboy) == Pass::taa2);
    }

    // A scope-identified depth-of-field blend that consumes the selected scene advances it.
    void CheckEffectSceneAdvance()
    {
        const StockPassSet set(device, {Pass::dofBlender});
        g_heartbeat.Observe(Pass::toneMapA);
        g_heartbeat.Observe(Pass::lut);
        g_scene.currentScene = lut.srv;
        g_scene.currentSceneDomain = LinearColorDomain::linearBt2020UiRelative;
        g_scene.productionOperatorApplied = true;
        g_scene.temporalPassObserved = true;
        g_scene.temporalSceneReady = true;
        BindHud();
        auto* input = lut.srv.Get();
        device.context->PSSetShaderResources(0, 1, &input);
        BindInScope(device, Scope::bokehDofBlend, set.foreign.Get());
        CheckForeign(Pass::dofBlender);
        device.context->Draw(3, 0);
        FO4HDR_WARP_CHECK(g_scene.currentScene.Get() == proxy.srv.Get());
    }

    // The game leaves its distance blur out at 0% and the empty motion blur of 1.10.163 always, each after it drew
    // once with the game's own shader. Another mod's shader keeps the effect, and a loading screen starts over.
    void CheckIdlePasses()
    {
        const auto idle = [] {
            PublishIdleGamePasses(g_activeSettings);
            const auto passes = ReadIdleGamePasses();
            return std::pair{passes.distanceBlur, passes.motionBlur};
        };
        constexpr std::pair kNone{false, false}, kBoth{true, true}, kMotionBlur{false, true};
        const StockPassSet set(device, {Pass::gameDof, Pass::vignette});
        g_activeSettings.distanceBlurStrengthPercent = 0.0;
        FO4HDR_WARP_CHECK(idle() == kNone);
        for (const auto& shader : set.stock) device.context->PSSetShader(shader.Get(), nullptr, 0);
        FO4HDR_WARP_CHECK(idle() == kBoth && idle() == kBoth);
        g_activeSettings.distanceBlurStrengthPercent = 1.0;
        FO4HDR_WARP_CHECK(idle() == kMotionBlur);
        g_activeSettings.distanceBlurStrengthPercent = 0.0;
        BindInScope(device, Scope::distantBlur, set.foreign.Get());
        FO4HDR_WARP_CHECK(idle() == kMotionBlur);
        BindInScope(device, Scope::distantBlur, set.stock.front().Get());
        FO4HDR_WARP_CHECK(idle() == kBoth);
        g_gameplayReadyApplied = false;
        FO4HDR_WARP_CHECK(idle() == kNone);
        g_gameplayReadyApplied = true;
        FO4HDR_WARP_CHECK(idle() == kNone);
        g_activeSettings.distanceBlurStrengthPercent = 100.0;
    }

    void CompleteOriginalLut()
    {
        CreatedShaderIdentity identity{.descriptor = FindShaderDescriptor(Pass::taa)};
        auto* shader = temporalShader.Get();
        identity.Register(S_OK, &shader);
        const std::array targets{history.rtv.Get(), proxy.rtv.Get()};
        device.context->OMSetRenderTargets(2, targets.data(), nullptr);
        auto* input = lut.srv.Get();
        device.context->PSSetShaderResources(0, 1, &input);
        device.context->PSSetShader(shader, nullptr, 0);
        device.context->Draw(3, 0);
    }

    void CheckOriginalLutExclusion()
    {
        const StockPassSet set(device, kUpdatedSet);
        auto* foreign = set.foreign.Get();
        auto* target = lut.rtv.Get();
        device.context->OMSetRenderTargets(1, &target, nullptr);
        BindInScope(device, Scope::lut, foreign);
        auto* constants = nativeConstants.Get();
        device.context->PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants);
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
        g_productionHealthy = false;
        {
            NativeReplacementDrawProbe probe(*record, foreign, nativeConstants.Get());
            device.context->Draw(3, 0);
            FO4HDR_WARP_CHECK(probe.calls == 1);
        }
        CheckForeign(Pass::lut);
        FO4HDR_WARP_CHECK(record->expectedBoundShader == foreign);
        // A foreign LUT is no original SDR producer, so the temporal copy cannot complete it.
        CompleteOriginalLut();
        FO4HDR_WARP_CHECK(!SharedSdrFrameReady());
    }
};

// The same in SDR, where the draw would be black without our constants. What the settings change in between counts.
void CheckSdrInBetween(Device& device)
{
    SharedPresentationContextFixture fixture(device);
    fixture.BindHud();
    g_activeSettings = VanillaSdrSettings();
    g_activeSettings.exposureEv = 0.5;
    g_sdrModeActive = true;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    const StockPassSet set(device, {Pass::toneMapA, Pass::toneMapB, Pass::lut});
    device.context->PSSetShader(set.stock.front().Get(), nullptr, 0);
    DrawInBetween(device, set.foreign.Get());
    {
        NativeReplacementDrawProbe probe(*fixture.record, g_replacements.toneMapASdr.Get(),
            g_replacements.operatorConstants.Get());
        device.context->Draw(3, 0);
        FO4HDR_WARP_CHECK(probe.calls == 1);
    }
    g_activeSettings.exposureEv = 0.0;
    DrawInBetween(device, set.foreign.Get());
    ComPtr<ID3D11PixelShader> bound;
    device.context->PSGetShader(&bound, nullptr, nullptr);
    FO4HDR_WARP_CHECK(bound == set.stock.front() && !fixture.record->currentReplacementActive);
    g_sdrModeActive = false;
}

// SDR mode substitutes a scope-identified LUT exactly like the stock one, also when it only dithers
// what another pass changed. A foreign temporal AA gives way to film grain alone.
void CheckSdrReplacement(Device& device)
{
    SharedPresentationContextFixture fixture(device);
    fixture.BindHud();
    g_activeSettings = VanillaSdrSettings();
    g_activeSettings.vanillaColorGradingLuminancePercent = 50.0;
    g_activeDithering = true;
    g_sdrModeActive = true;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    const auto bound = [&device](Scope scope, const ComPtr<ID3D11PixelShader>& binding) {
        BindInScope(device, scope, binding.Get());
        ComPtr<ID3D11PixelShader> shader;
        device.context->PSGetShader(&shader, nullptr, nullptr);
        return shader;
    };
    const auto sheet = CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE);
    {
        const StockPassSet set(device, {Pass::taa2, Pass::taa});
        const auto& game = set.stock;
        FO4HDR_WARP_CHECK(bound(Scope::temporalAa, game[0]) == g_replacements.temporalAa2);
        FO4HDR_WARP_CHECK(bound(Scope::temporalAaPowerArmorPipboy, game[1]) == g_replacements.temporalAa);
        for (const auto& [scope, pass] : {std::pair{Scope::temporalAa, Pass::taa2},
                 std::pair{Scope::temporalAaPowerArmorPipboy, Pass::taa}})
        {
            FO4HDR_WARP_CHECK(bound(scope, set.foreign) == set.foreign);
            FO4HDR_WARP_CHECK(fixture.record->currentPassForeign && fixture.record->currentPass == pass);
        }
        g_filmGrain.sheet = sheet.srv;
        FO4HDR_WARP_CHECK(bound(Scope::temporalAa, set.foreign) == g_replacements.temporalAa2Grain);
        g_filmGrain.sheet.Reset();
        g_activeSettings.vanillaColorGradingLuminancePercent = 100.0;
        FO4HDR_WARP_CHECK(bound(Scope::temporalAa, game[0]) == game[0]);
    }
    {
        const StockPassSet set(device, kUpdatedSet);
        FO4HDR_WARP_CHECK(bound(Scope::lut, set.foreign) == set.foreign);
        {
            SetNativeLutObserverStatus(NativeLutObserverStatus::ready);
            NativeLutObservation settled{};
            settled.pictureSettled = true;
            const NativeLutScope observed(settled);
            g_filmGrain.sheet = sheet.srv;
            FO4HDR_WARP_CHECK(bound(Scope::lut, set.foreign) == g_replacements.lutGrain);
            g_filmGrain.sheet.Reset();
            SetNativeLutObserverStatus(NativeLutObserverStatus::unavailable);
        }
        g_activeSettings.exposureEv = 0.5;
        FO4HDR_WARP_CHECK(bound(Scope::lut, set.foreign) == g_replacements.lutSdr);
        g_activeSettings.exposureEv = 0.0;
        g_activeSettings.vanillaColorGradingLuminancePercent = 50.0;
        FO4HDR_WARP_CHECK(bound(Scope::lut, set.foreign) == g_replacements.lutSdr);
    }
    g_sdrModeActive = false;
}

}  // namespace

void VerifyEnginePassScopes(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    {
        EnginePassScopeFixture fixture(native);
        fixture.CheckScopes();
        fixture.CheckInBetween();
        fixture.CheckVariants();
        fixture.CheckClassInstances();
    }
    {
        EnginePassScopeFixture fixture(native);
        fixture.CheckOriginalLutExclusion();
    }
    {
        EnginePassScopeFixture fixture(native);
        fixture.CheckEffectScopes();
        fixture.CheckIdlePasses();
        fixture.CheckScopeStockEvidence();
        fixture.CheckEffectSceneAdvance();
    }
    CheckSdrReplacement(native);
    CheckSdrInBetween(native);
}

}  // namespace fo4hdr::tests::gpu
