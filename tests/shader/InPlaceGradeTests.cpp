// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingDrawFixture.hpp"
#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "ToneCurveLanes.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "passes/InPlaceGradePass.hpp"
#include "passes/ToneCurveHistogramPass.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr Extent kSize{203U, 130U};
constexpr UINT kLookEdge{16};
constexpr UINT kSceneFlags{D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS};

using Half4 = std::array<std::uint16_t, 4>;
using Picture = std::vector<Half4>;
using DirectX::PackedVector::XMFLOAT3PK;

// A light of the scene, from far below black to past every display, as an FP16 number.
[[nodiscard]] std::uint16_t RandomLight(std::mt19937& random)
{
    const auto exponent = std::uniform_int_distribution<int>{4, 26}(random);
    const auto mantissa = std::uniform_int_distribution<int>{0, 1023}(random);
    const bool negative = std::uniform_int_distribution<int>{0, 19}(random) == 0;
    return static_cast<std::uint16_t>((negative ? 0x8000 : 0) | exponent << 10 | mantissa);
}

[[nodiscard]] Picture RandomScene(std::uint32_t seed)
{
    std::mt19937 random(seed);
    Picture scene(std::size_t{kSize[0]} * kSize[1]);
    for (auto& pixel : scene) pixel = {RandomLight(random), RandomLight(random), RandomLight(random), 0x3C00};
    return scene;
}

// A scene that 11 bits hold exactly, so that both formats give the LUT pass the same light.
[[nodiscard]] Picture ElevenBitScene()
{
    auto scene = RandomScene(5);
    for (auto& pixel : scene)
        for (std::size_t channel = 0; channel < 3U; ++channel) pixel[channel] &= channel == 2U ? 0x7FE0 : 0x7FF0;
    return scene;
}

// The end of the game's chain between tone map and temporal AA in a hooked context: a copy of the scene to a second
// texture, and the LUT pass that writes it back.
struct InPlaceFixture : SharedPresentationContextFixture
{
    Texture scene, copy, other;
    std::array<Texture3D, 4> looks;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> toneMapShader, copyShader, lutShader;
    ComPtr<ID3D11Buffer> indices, weights, copyConstants, sentinelConstants;
    ComPtr<ID3D11SamplerState> point, linear, sentinelSampler;
    Picture source{RandomScene(1)};
    Extent region{kSize};

    explicit InPlaceFixture(Device& device, UINT sceneFlags = kSceneFlags) : SharedPresentationContextFixture(device)
    {
        BindHud();
        g_activeSettings = {};
        g_activeSettings.saturationPercent = 120.0;
        g_activeSettings.vanillaColorGradingLuminancePercent = 80.0;
        g_activeSettings.toneCurve.curves[0] = CurveOf({{0.0, 3.0}, {40.0, 30.0}, {100.0, 100.0}, {200.0, 170.0}});
        FO4HDR_WARP_CHECK(BuildReplacementShaders(this->device.device.Get()));
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        g_presentation.width = kSize[0];
        g_presentation.height = kSize[1];
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        g_scene.temporalSceneReady = g_scene.productionOperatorApplied = false;
        CreateImages(sceneFlags);
        CreateBindings();
    }
    ~InPlaceFixture()
    {
        ForgetHeldSceneCopy();
        ResetSceneResources();
        ResetShaderRegistry();
    }
    InPlaceFixture(const InPlaceFixture&) = delete;
    InPlaceFixture& operator=(const InPlaceFixture&) = delete;

    void CreateImages(UINT sceneFlags)
    {
        auto& gpu = *device.device.Get();
        const auto image = [&](UINT flags) {
            return CreateSizedTexture(gpu, {kSize[0], kSize[1], LatchedSceneTargetFormat(), flags});
        };
        scene = image(sceneFlags);
        copy = image(kSceneFlags);
        other = image(kSceneFlags);
        std::mt19937 random(7);
        for (auto& look : looks)
        {
            std::vector<std::uint32_t> texels(kLookEdge * kLookEdge * kLookEdge);
            for (auto& texel : texels) texel = random() | 0xFF000000U;
            const D3D11_SUBRESOURCE_DATA data{texels.data(), 4U * kLookEdge, 4U * kLookEdge * kLookEdge};
            const D3D11_TEXTURE3D_DESC description{kLookEdge, kLookEdge, kLookEdge, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            CheckHresult(gpu.CreateTexture3D(&description, &data, &look.texture), "In-place look");
            CheckHresult(gpu.CreateShaderResourceView(look.texture.Get(), nullptr, &look.srv), "In-place look view");
        }
    }

    void CreateBindings()
    {
        auto& gpu = *device.device.Get();
        vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
        const auto create = [&gpu](const CreatedShaderIdentity& identity) {
            auto shader = CreatePixelShader(gpu, generated::test::kSharedUiSyntheticPs);
            identity.Register(S_OK, shader.GetAddressOf());
            return shader;
        };
        toneMapShader = create({.descriptor = FindShaderDescriptor(RenoDxShaderPass::toneMapA)});
        copyShader = create({.copy = true});
        lutShader = create({.descriptor = FindShaderDescriptor(RenoDxShaderPass::lut)});
        constexpr std::array<std::uint16_t, 3> triangle{0, 1, 2};
        const D3D11_BUFFER_DESC description{sizeof(triangle), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0};
        const D3D11_SUBRESOURCE_DATA data{triangle.data(), 0, 0};
        CheckHresult(gpu.CreateBuffer(&description, &data, &indices), "In-place indices");
        weights = CreateConstantBuffer(gpu, std::array{Float4{}, Float4{0.4F, 0.3F, 0.2F, 0.1F}});
        copyConstants = CreateConstantBuffer(gpu, HudConstants{.width = kSize[0], .height = kSize[1], .operation = 5U,
            .color = {1.0F, 1.0F, 1.0F, 1.0F}, .rectangle = {0.0F, 0.0F, 4096.0F, 4096.0F}});
        sentinelConstants = CreateConstantBuffer(gpu, std::array<Float4, 64>{});
        point = CreateClampPointSampler(gpu);
        linear = CreateClampLinearSampler(gpu);
        sentinelSampler = CreateClampPointSampler(gpu);
    }

    // A frame whose tone map has just run, with the scene in its texture and something else in the other one.
    void BeginFrame()
    {
        ++g_frame;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
        g_scene.temporalSceneReady = g_scene.productionOperatorApplied = false;
        BindFullScreen(toneMapShader.Get(), other, scene);
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
        DrawFullScreen();
        Store(scene, source);
        Store(copy, Picture(source.size(), Half4{0x4500, 0x4500, 0x4500, 0x3C00}));
    }

    void Store(const Texture& target, const Picture& picture)
    {
        const auto upload = [&](const auto& texels) {
            device.context->UpdateSubresource(
                target.texture.Get(), 0, nullptr, texels.data(), kSize[0] * sizeof(texels[0]), 0);
        };
        if (LatchedSceneTargetFormat() == DXGI_FORMAT_R16G16B16A16_FLOAT) return upload(picture);
        std::vector<XMFLOAT3PK> packed;
        for (const auto& pixel : picture)
            packed.emplace_back(Binary16ToFloat(pixel[0]), Binary16ToFloat(pixel[1]), Binary16ToFloat(pixel[2]));
        upload(packed);
    }

    void BindFullScreen(ID3D11PixelShader* shader, const Texture& from, const Texture& to)
    {
        auto& context = *device.context.Get();
        ID3D11ShaderResourceView* const none = nullptr;
        context.PSSetShaderResources(0, 1, &none);
        context.OMSetRenderTargets(1, to.rtv.GetAddressOf(), nullptr);
        context.PSSetShaderResources(0, 1, from.srv.GetAddressOf());
        context.PSSetShader(shader, nullptr, 0);
        const D3D11_VIEWPORT viewport{
            0.0F, 0.0F, static_cast<float>(region[0]), static_cast<float>(region[1]), 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.RSSetState(g_presentation.presentRasterizer.Get());
        context.OMSetDepthStencilState(g_presentation.presentDepth.Get(), 0);
        context.OMSetBlendState(g_presentation.presentBlend.Get(), nullptr, 0xFFFFFFFFU);
        context.PSSetSamplers(0, 1, point.GetAddressOf());
        context.PSSetConstantBuffers(0, 1, copyConstants.GetAddressOf());
    }

    void DrawFullScreen() { device.context->DrawIndexed(3, 0, 0); }

    void BindCopy() { BindFullScreen(copyShader.Get(), scene, copy); }

    void BindLut() { BindLut(copy, scene); }

    void BindLut(const Texture& from, const Texture& to)
    {
        BindFullScreen(lutShader.Get(), from, to);
        auto& context = *device.context.Get();
        std::array<ID3D11ShaderResourceView*, 4> views{};
        std::ranges::transform(looks, views.begin(), [](const auto& look) { return look.srv.Get(); });
        context.PSSetShaderResources(3, static_cast<UINT>(views.size()), views.data());
        std::array<ID3D11SamplerState*, 4> samplers{};
        samplers.fill(linear.Get());
        context.PSSetSamplers(3, static_cast<UINT>(samplers.size()), samplers.data());
        context.PSSetConstantBuffers(2, 1, weights.GetAddressOf());
    }

    [[nodiscard]] Picture Read(Texture& texture) { return ReadTexturePixels<Half4>(device, texture); }
};

// Calls that reached the device, and whether each was ours.
struct CallCounts
{
    UINT draws{};
    UINT dispatches{};
};

struct CallProbe
{
    ContextRecord& record;
    DrawIndexed nextDraw{record.nextDrawIndexed};
    fo4hdr::Dispatch nextDispatch{record.nextDispatch};
    CallCounts counts;
    static inline thread_local CallProbe* active{};

    explicit CallProbe(ContextRecord& observation) : record(observation)
    {
        active = this;
        record.nextDrawIndexed = [](ID3D11DeviceContext* context, UINT count, UINT start, INT base) {
            ++active->counts.draws;
            active->nextDraw(context, count, start, base);
        };
        record.nextDispatch = [](ID3D11DeviceContext* context, UINT x, UINT y, UINT z) {
            ++active->counts.dispatches;
            active->nextDispatch(context, x, y, z);
        };
    }
    ~CallProbe()
    {
        record.nextDrawIndexed = nextDraw;
        record.nextDispatch = nextDispatch;
        active = nullptr;
    }
    CallProbe(const CallProbe&) = delete;
    CallProbe& operator=(const CallProbe&) = delete;
};

// How far two FP16 numbers of one sign lie apart, in steps.
[[nodiscard]] int Steps(std::uint16_t left, std::uint16_t right)
{
    const auto place = [](std::uint16_t value) { return value & 0x8000 ? -(value & 0x7FFF) : int{value}; };
    return std::abs(place(left) - place(right));
}

struct Comparison
{
    int worst{};
    std::size_t differing{};
};

// Over a region of both pictures, or over what lies outside of it.
[[nodiscard]] Comparison Compare(const Picture& left, const Picture& right, Extent region, bool outside = false)
{
    Comparison result;
    for (std::size_t index = 0; index < left.size(); ++index)
    {
        const Extent at{static_cast<UINT>(index % kSize[0]), static_cast<UINT>(index / kSize[0])};
        const bool inside = at[0] < region[0] && at[1] < region[1];
        if (inside == outside) continue;
        for (std::size_t channel = 0; channel < 4U; ++channel)
        {
            const int steps = Steps(left[index][channel], right[index][channel]);
            result.worst = std::max(result.worst, steps);
            result.differing += steps != 0;
        }
    }
    return result;
}

// The picture as the game's two draws give it, with the copy made.
[[nodiscard]] Picture DrawnPicture(InPlaceFixture& fixture)
{
    const auto program = std::exchange(g_replacements.lutInPlace, nullptr);
    fixture.BeginFrame();
    CallProbe probe(*fixture.record);
    fixture.BindCopy();
    fixture.DrawFullScreen();
    FO4HDR_WARP_CHECK(probe.counts.draws == 1 && !g_sceneCopyHeld);
    fixture.BindLut();
    FO4HDR_WARP_CHECK(fixture.record->currentReplacementActive);
    fixture.DrawFullScreen();
    FO4HDR_WARP_CHECK(probe.counts.draws == 2 && probe.counts.dispatches == 0);
    g_replacements.lutInPlace = program;
    return fixture.Read(fixture.scene);
}

// In place of the copy and the LUT's draw comes one dispatch, with the same picture. The second texture keeps what it
// held. Under dynamic resolution it covers the part of the textures that the draws do.
void VerifySamePicture(InPlaceFixture& fixture)
{
    const auto drawn = DrawnPicture(fixture);
    for (const Extent region : {kSize, Extent{101U, 77U}})
    {
        fixture.region = region;
        fixture.BeginFrame();
        const auto stale = fixture.Read(fixture.copy);
        {
            CallProbe probe(*fixture.record);
            fixture.BindCopy();
            fixture.DrawFullScreen();
            FO4HDR_WARP_CHECK(g_sceneCopyHeld && probe.counts.draws == 0);
            fixture.BindLut();
            fixture.DrawFullScreen();
            FO4HDR_WARP_CHECK(!g_sceneCopyHeld && probe.counts.draws == 0 && probe.counts.dispatches == 1);
        }
        const auto graded = fixture.Read(fixture.scene);
        const auto [worst, differing] = Compare(graded, drawn, region);
        std::cout << "In-place LUT in " << region[0] << 'x' << region[1] << ": " << differing << " of "
                  << 4U * region[0] * region[1] << " values differ, by " << worst << " FP16 steps at most\n";
        FO4HDR_WARP_CHECK(differing == 0U);
        FO4HDR_WARP_CHECK(Compare(graded, fixture.source, region, true).differing == 0);
        FO4HDR_WARP_CHECK(fixture.Read(fixture.copy) == stale);
        // The pass counts as drawn: the frame's temporal AA may follow.
        FO4HDR_WARP_CHECK(g_scene.productionOperatorApplied);
    }
    fixture.region = kSize;
}

// The game's own things at the compute stage: every slot that the pass borrows and those beside them, with a range of a
// larger constant buffer.
struct ComputeSentinels
{
    static constexpr UINT kFirst{16}, kCount{32};
    static constexpr std::array<UINT, 3> kConstantSlots{0U, 2U, 13U};
    InPlaceFixture& fixture;

    explicit ComputeSentinels(InPlaceFixture& value) : fixture(value)
    {
        auto& context = *fixture.device.context.Get();
        std::array<ID3D11ShaderResourceView*, 8> views{};
        views.fill(fixture.other.srv.Get());
        std::array<ID3D11SamplerState*, 8> samplers{};
        samplers.fill(fixture.sentinelSampler.Get());
        context.CSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        context.CSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        for (const UINT slot : kConstantSlots)
            g_rendererDevice.activeContext1->CSSetConstantBuffers1(
                slot, 1, fixture.sentinelConstants.GetAddressOf(), &kFirst, &kCount);
    }
    ~ComputeSentinels() { fixture.device.context->ClearState(); }
    ComputeSentinels(const ComputeSentinels&) = delete;
    ComputeSentinels& operator=(const ComputeSentinels&) = delete;

    void CheckConstants() const
    {
        for (const UINT slot : kConstantSlots)
        {
            ComPtr<ID3D11Buffer> buffer;
            UINT first{}, count{};
            g_rendererDevice.activeContext1->CSGetConstantBuffers1(slot, 1, &buffer, &first, &count);
            FO4HDR_WARP_CHECK(buffer.Get() == fixture.sentinelConstants.Get());
            FO4HDR_WARP_CHECK(first == kFirst && count == kCount);
        }
    }

    void Check() const
    {
        auto& context = *fixture.device.context.Get();
        std::array<ID3D11ShaderResourceView*, 8> views{};
        std::array<ID3D11SamplerState*, 8> samplers{};
        context.CSGetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        context.CSGetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        FO4HDR_WARP_CHECK(ReleaseAndMatch(views, fixture.other.srv.Get()));
        FO4HDR_WARP_CHECK(ReleaseAndMatch(samplers, fixture.sentinelSampler.Get()));
        CheckConstants();
        ComPtr<ID3D11ComputeShader> shader;
        ComPtr<ID3D11UnorderedAccessView> output;
        context.CSGetShader(&shader, nullptr, nullptr);
        context.CSGetUnorderedAccessViews(0, 1, &output);
        FO4HDR_WARP_CHECK(!shader && !output);
    }
};

// The game and other mods find the compute stage and the targets as they left them.
void VerifyBorrowedState(InPlaceFixture& fixture)
{
    auto& context = *fixture.device.context.Get();
    fixture.BeginFrame();
    fixture.BindCopy();
    fixture.DrawFullScreen();
    fixture.BindLut();
    const ComputeSentinels sentinels(fixture);
    fixture.DrawFullScreen();
    FO4HDR_WARP_CHECK(!g_sceneCopyHeld);
    sentinels.Check();
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> input;
    context.OMGetRenderTargets(1, &target, nullptr);
    context.PSGetShaderResources(0, 1, &input);
    FO4HDR_WARP_CHECK(target.Get() == fixture.scene.rtv.Get() && input.Get() == fixture.copy.srv.Get());
}

using Work = std::pair<std::string_view, std::function<void(InPlaceFixture&)>>;

// Any other work between the two draws finds the copy made, and the LUT then draws as it would have.
void VerifyOtherWorkGetsTheCopy(InPlaceFixture& fixture)
{
    const auto drawn = DrawnPicture(fixture);
    const std::array works{
        Work{"a draw", [](InPlaceFixture& f) {
            f.BindFullScreen(f.hudShader.Get(), f.copy, f.other);
            f.DrawFullScreen();
        }},
        Work{"a dispatch", [](InPlaceFixture& f) { f.device.context->Dispatch(1, 1, 1); }},
        Work{"a copy", [](InPlaceFixture& f) {
            f.device.context->CopyResource(f.other.texture.Get(), f.copy.texture.Get());
        }},
        Work{"a copy of a region", [](InPlaceFixture& f) {
            f.device.context->CopySubresourceRegion(
                f.other.texture.Get(), 0, 0, 0, 0, f.copy.texture.Get(), 0, nullptr);
        }},
        Work{"a cleared target", [](InPlaceFixture& f) {
            constexpr std::array<float, 4> kBlack{};
            f.device.context->ClearRenderTargetView(f.other.rtv.Get(), kBlack.data());
        }},
        Work{"a cleared view", [](InPlaceFixture& f) {
            constexpr std::array<float, 4> kBlack{};
            f.device.context->ClearUnorderedAccessViewFloat(f.other.uav.Get(), kBlack.data());
        }},
        Work{"a command list", [](InPlaceFixture& f) {
            ComPtr<ID3D11DeviceContext> deferred;
            ComPtr<ID3D11CommandList> commands;
            CheckHresult(f.device.device->CreateDeferredContext(0, &deferred), "In-place deferred context");
            deferred->CopyResource(f.other.texture.Get(), f.copy.texture.Get());
            CheckHresult(deferred->FinishCommandList(FALSE, &commands), "In-place command list");
            FO4HDR_WARP_CHECK(g_sceneCopyHeld);
            f.device.context->ExecuteCommandList(commands.Get(), TRUE);
        }},
        Work{"a reset", [](InPlaceFixture&) { ResetSceneTracking(); }}};
    for (const auto& [name, work] : works)
    {
        fixture.BeginFrame();
        fixture.BindCopy();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(g_sceneCopyHeld);
        work(fixture);
        const bool made = !g_sceneCopyHeld && fixture.Read(fixture.copy) == fixture.source;
        fixture.BindLut();
        fixture.DrawFullScreen();
        const bool same = Compare(fixture.Read(fixture.scene), drawn, kSize).differing == 0;
        if (!made || !same)
            std::cerr << name << " after the held copy: made " << made << ", same picture " << same << '\n';
        FO4HDR_WARP_CHECK(made && same);
    }
}

// A LUT that writes another image, as the game's last effect does without temporal AA, reads the scene where it lies.
// It draws the same picture, the copy is never made, and the game finds its own view after it.
void VerifyLastLut(InPlaceFixture& fixture)
{
    const auto drawn = DrawnPicture(fixture);
    const auto draw = [&fixture](const Texture& from) {
        fixture.BindLut(from, fixture.other);
        fixture.DrawFullScreen();
        return fixture.Read(fixture.other);
    };
    for (const Extent region : {kSize, Extent{101U, 77U}})
    {
        fixture.region = region;
        // The test's draws stretch their whole input over a smaller region, which a copy of that region cannot match.
        fixture.BeginFrame();
        const auto expected = draw(fixture.scene);
        FO4HDR_WARP_CHECK(region != kSize || Compare(expected, drawn, kSize).differing == 0);
        fixture.BeginFrame();
        const auto stale = fixture.Read(fixture.copy);
        CallProbe probe(*fixture.record);
        fixture.BindCopy();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(Compare(draw(fixture.copy), expected, kSize).differing == 0);
        FO4HDR_WARP_CHECK(!g_sceneCopyHeld && probe.counts.draws == 1 && probe.counts.dispatches == 0);
        ComPtr<ID3D11ShaderResourceView> input;
        fixture.device.context->PSGetShaderResources(0, 1, &input);
        FO4HDR_WARP_CHECK(input.Get() == fixture.copy.srv.Get());
        FO4HDR_WARP_CHECK(fixture.Read(fixture.copy) == stale && fixture.Read(fixture.scene) == fixture.source);
        FO4HDR_WARP_CHECK(g_scene.productionOperatorApplied);
    }
    fixture.region = kSize;
}

// Any other LUT needs the copy: one that reads something else and writes over the scene, one that also has the scene
// as a target, and one that draws another part of the picture than was copied.
void VerifyOtherLuts(InPlaceFixture& fixture)
{
    const auto drawn = DrawnPicture(fixture);
    const auto after = [&](const std::function<void()>& bind) {
        fixture.BeginFrame();
        fixture.BindCopy();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(g_sceneCopyHeld);
        bind();
        fixture.DrawFullScreen();
        fixture.region = kSize;
        return !g_sceneCopyHeld && fixture.Read(fixture.copy) == fixture.source;
    };
    FO4HDR_WARP_CHECK(after([&] { fixture.BindLut(fixture.other, fixture.scene); }));
    FO4HDR_WARP_CHECK(after([&] {
        fixture.BindLut(fixture.copy, fixture.other);
        const std::array targets{fixture.other.rtv.Get(), fixture.scene.rtv.Get()};
        fixture.device.context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
    }));
    FO4HDR_WARP_CHECK(Compare(fixture.Read(fixture.other), drawn, kSize).differing == 0);
    FO4HDR_WARP_CHECK(after([&] {
        fixture.region = {101U, 77U};
        fixture.BindLut(fixture.copy, fixture.other);
    }));
}

// The copy runs at once wherever the LUT pass may need it or leaves nothing certain.
void VerifyWhenTheCopyRuns(InPlaceFixture& fixture)
{
    auto& gpu = *fixture.device.device.Get();
    auto& context = *fixture.device.context.Get();
    const auto runs = [&](const std::function<void()>& change) {
        fixture.BeginFrame();
        fixture.BindCopy();
        change();
        fixture.DrawFullScreen();
        const bool drew = !g_sceneCopyHeld;
        ForgetHeldSceneCopy();
        return drew;
    };
    FO4HDR_WARP_CHECK(!runs([] {}));
    // One that enlarges what the tone map drew, as an upscaler's would.
    FO4HDR_WARP_CHECK(runs([&] {
        g_scene.toneMapRegion = {kSize[0] / 2U, kSize[1] / 2U};
    }));

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].RenderTargetWriteMask = 7;
    ComPtr<ID3D11BlendState> noAlpha, additive;
    CheckHresult(gpu.CreateBlendState(&blend, &noAlpha), "In-place blend");
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
        D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 15};
    CheckHresult(gpu.CreateBlendState(&blend, &additive), "In-place blend");
    for (auto* state : {noAlpha.Get(), additive.Get()})
        FO4HDR_WARP_CHECK(runs([&] { context.OMSetBlendState(state, nullptr, 0xFFFFFFFFU); }));

    D3D11_RASTERIZER_DESC scissor{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    scissor.ScissorEnable = TRUE;
    ComPtr<ID3D11RasterizerState> scissored;
    CheckHresult(gpu.CreateRasterizerState(&scissor, &scissored), "In-place rasterizer");
    FO4HDR_WARP_CHECK(runs([&] { context.RSSetState(scissored.Get()); }));
    FO4HDR_WARP_CHECK(runs([&] {
        const D3D11_VIEWPORT aside{8.0F, 0.0F, 64.0F, 64.0F, 0.0F, 1.0F};
        context.RSSetViewports(1, &aside);
    }));
    FO4HDR_WARP_CHECK(runs([&] {
        const std::array targets{fixture.copy.rtv.Get(), fixture.other.rtv.Get()};
        context.OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
    }));

    D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(gpu.CreateQuery(&occlusion, &query), "In-place query");
    FO4HDR_WARP_CHECK(runs([&] { context.Begin(query.Get()); }));
    context.End(query.Get());

    FO4HDR_WARP_CHECK(runs([&] { g_activeSettings.colorGradingMethod = ColorGradingMethod::affine; }));
    g_activeSettings.colorGradingMethod = ColorGradingMethod::rgbRatio;
    FO4HDR_WARP_CHECK(runs([] { g_configuration.productionRequested = false; }));
    g_configuration.productionRequested = true;
    // Another copy of the game's, after its LUT pass or in a frame without a tone map.
    FO4HDR_WARP_CHECK(runs([] { g_heartbeat.Observe(RenoDxShaderPass::lut); }));
    FO4HDR_WARP_CHECK(runs([] { g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), ++g_frame); }));
}

// Without High Precision the scene keeps the game's 11 bits, on which the pass cannot work in place. The game's copy
// runs at once. The LUT's draw then stores the picture of FP16 dithered, each value within a step of it and none off on
// average, where the format alone would take half a step away.
void VerifyElevenBitScene(InPlaceFixture& fixture, const Picture& expected)
{
    const auto read = [&fixture](Texture& image) { return ReadTexturePixels<std::uint32_t>(fixture.device, image); };
    fixture.BeginFrame();
    CallProbe probe(*fixture.record);
    fixture.BindCopy();
    fixture.DrawFullScreen();
    FO4HDR_WARP_CHECK(!g_sceneCopyHeld && probe.counts.draws == 1 && read(fixture.copy) == read(fixture.scene));
    fixture.BindLut();
    fixture.DrawFullScreen();
    FO4HDR_WARP_CHECK(probe.counts.draws == 2 && probe.counts.dispatches == 0 && g_scene.productionOperatorApplied);
    const auto stored = ReadTexturePixels<XMFLOAT3PK>(fixture.device, fixture.scene);
    std::size_t apart{};
    double drift{};
    for (std::size_t index = 0; index < stored.size() * 3U; ++index)
    {
        DirectX::XMFLOAT3 pixel;
        DirectX::XMStoreFloat3(&pixel, DirectX::PackedVector::XMLoadFloat3PK(&stored[index / 3U]));
        const auto channel = index % 3U;
        const double exact = Binary16ToFloat(expected[index / 3U][channel]);
        const double step = std::ldexp(1.0, std::max(std::ilogb(exact), -14) - (channel == 2U ? 5 : 6));
        const double moved = (std::array{pixel.x, pixel.y, pixel.z}[channel] - exact) / step;
        drift += moved / static_cast<double>(stored.size() * 3U);
        apart += std::abs(moved) > 1.05;
    }
    std::cout << "LUT on an 11-bit scene: " << apart << " values over a step off the FP16 picture, " << drift
              << " steps on average\n";
    FO4HDR_WARP_CHECK(apart == 0U && std::abs(drift) < 0.1);
}

// The Tone Curve's histogram repeats the LUT's draw, which reads the copy, so the copy cannot wait while a page shows the
// graph. The picture stays the same.
void VerifyMeasuredDraw(InPlaceFixture& fixture)
{
    const auto drawn = DrawnPicture(fixture);
    RequestToneCurveHistogram(0);
    CommitToneCurveHistogramAtEndPresent(fixture.device.device.Get());
    fixture.BeginFrame();
    {
        CallProbe probe(*fixture.record);
        fixture.BindCopy();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(!g_sceneCopyHeld && probe.counts.draws == 1);
        fixture.BindLut();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(probe.counts.draws == 3 && ToneCurveHistogram() != nullptr);
    }
    FO4HDR_WARP_CHECK(fixture.Read(fixture.scene) == drawn);
    for (int frame = 0; frame < 60; ++frame) CommitToneCurveHistogramAtEndPresent(nullptr);
}

} // namespace

void VerifyInPlaceGrade(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    Picture elevenBits;
    {
        InPlaceFixture fixture(native);
        if (!g_replacements.lutInPlace)
        {
            std::cout << "In-place LUT: no typed reads from FP16 on this device\n";
            return;
        }
        VerifySamePicture(fixture);
        VerifyBorrowedState(fixture);
        VerifyOtherWorkGetsTheCopy(fixture);
        VerifyLastLut(fixture);
        VerifyOtherLuts(fixture);
        VerifyWhenTheCopyRuns(fixture);
        VerifyMeasuredDraw(fixture);
        fixture.source = ElevenBitScene();
        elevenBits = DrawnPicture(fixture);
    }
    {
        // A scene texture that the game did not make for unordered writes.
        InPlaceFixture fixture(native, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        fixture.BeginFrame();
        fixture.BindCopy();
        fixture.DrawFullScreen();
        FO4HDR_WARP_CHECK(!g_sceneCopyHeld && fixture.Read(fixture.copy) == fixture.source);
    }
    FO4HDR_WARP_CHECK(!LatchScenePromotion(true, false));
    {
        InPlaceFixture fixture(native);
        fixture.source = ElevenBitScene();
        VerifyElevenBitScene(fixture, elevenBits);
    }
    FO4HDR_WARP_CHECK(LatchScenePromotion(true, true));
}

} // namespace fo4hdr::tests::gpu
