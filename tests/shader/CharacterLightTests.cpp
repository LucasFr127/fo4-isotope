// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "GameLightGains.hpp"
#include "PresentFrame.hpp"
#include "d3d11/ConstantBufferRanges.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "passes/CharacterLightPass.hpp"
#include "resources/ComputeImage.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kDepthSlot{3};
constexpr UINT kLightLevelSlot{8};
// The character light's six indices.
constexpr UINT kLightIndices{6};
// The light level of a dark place.
constexpr float kDark{0.0025F};
// From black through the level below which the light fades, 0.02, to four times white.
constexpr std::array kLevels{0.0F, 0.0005F, kDark, 0.01F, 0.0199F, 0.02F, 0.0201F, 0.06F, 0.18F, 4.0F};

// The strength of the game's character light at a light level, by itself and fading in the dark.
[[nodiscard]] double GameStrength(double level) { return 1.5 + 96.0 * level; }
[[nodiscard]] double FadedStrength(double level) { return std::min(1.5, 75.0 * level) + 96.0 * level; }

struct CharacterLightFixture : SharedPresentationContextFixture
{
    Texture target;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> light;
    ComPtr<ID3D11Buffer> indices;
    // The game's light pass tests the stencil of the depth texture it also reads.
    ComPtr<ID3D11DepthStencilView> depthView;
    ComPtr<ID3D11ShaderResourceView> depth;
    // What the game's own compute passes leave bound.
    ComPtr<ID3D11ComputeShader> tiled;
    ComPtr<ID3D11Buffer> tiledConstants;
    ComputeImage tiledInput, tiledOutput;

    explicit CharacterLightFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        g_observedPresentThread = GetCurrentThreadId();
        auto& gpu = *device.device.Get();
        target = CreateSizedTexture(gpu, {1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
        vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
        light = CreatePixelShader(gpu, generated::test::kCharacterLightPs);
        constexpr std::array<std::uint16_t, 12> kTriangles{0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2};
        const D3D11_BUFFER_DESC description{sizeof(kTriangles), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER};
        const D3D11_SUBRESOURCE_DATA data{kTriangles.data(), 0, 0};
        CheckHresult(gpu.CreateBuffer(&description, &data, &indices), "Create character light indices");
        CreateDepth(gpu);
        const auto& program = generated::kSceneLightMeasureCs;
        CheckHresult(gpu.CreateComputeShader(program.data(), program.size(), nullptr, &tiled), "Create tiled lights");
        FO4HDR_WARP_CHECK(CreateDynamicConstants(&gpu, 32U * sizeof(Float4), tiledConstants));
        for (auto* image : {&tiledInput, &tiledOutput})
            FO4HDR_WARP_CHECK(CreateComputeImage(&gpu, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, *image));
    }
    ~CharacterLightFixture()
    {
        ResetCharacterLightLevel();
        ResetShaderRegistry();
    }
    CharacterLightFixture(const CharacterLightFixture&) = delete;
    CharacterLightFixture& operator=(const CharacterLightFixture&) = delete;

    void CreateDepth(ID3D11Device& gpu)
    {
        const D3D11_TEXTURE2D_DESC description{1, 1, 1, 1, DXGI_FORMAT_R24G8_TYPELESS, {1, 0}, D3D11_USAGE_DEFAULT,
            D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0};
        ComPtr<ID3D11Texture2D> texture;
        CheckHresult(gpu.CreateTexture2D(&description, nullptr, &texture), "Create light pass depth");
        D3D11_DEPTH_STENCIL_VIEW_DESC written{DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D,
            D3D11_DSV_READ_ONLY_DEPTH, {}};
        CheckHresult(gpu.CreateDepthStencilView(texture.Get(), &written, &depthView), "Create light pass stencil");
        D3D11_SHADER_RESOURCE_VIEW_DESC read{DXGI_FORMAT_R24_UNORM_X8_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D, {}};
        read.Texture2D.MipLevels = 1;
        CheckHresult(gpu.CreateShaderResourceView(texture.Get(), &read, &depth), "Read light pass depth");
    }

    void EndPresent(bool fades) const
    {
        g_activeSettings.lighting.characterLightFades = fades;
        CommitCharacterLightLevelAtEndPresent(device.device.Get(), g_activeSettings);
    }

    // A range of a larger buffer, as mods bind them.
    [[nodiscard]] static ConstantBufferRangeSlot TiledConstants()
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::compute, 0};
    }

    // Everything the pass borrows or could disturb is the game's.
    void CheckBindings(const Texture& level) const
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11RenderTargetView> drawn;
        ComPtr<ID3D11DepthStencilView> stencil;
        context.OMGetRenderTargets(1, &drawn, &stencil);
        FO4HDR_WARP_CHECK(drawn == target.rtv && stencil == depthView);
        ComPtr<ID3D11ShaderResourceView> readDepth, readLevel, input;
        context.PSGetShaderResources(kDepthSlot, 1, &readDepth);
        context.PSGetShaderResources(kLightLevelSlot, 1, &readLevel);
        context.CSGetShaderResources(0, 1, &input);
        FO4HDR_WARP_CHECK(readDepth == depth && readLevel == level.srv && input == tiledInput.srv);
        ComPtr<ID3D11Buffer> constants;
        UINT first{}, count{};
        TiledConstants().Get(&constants, &first, &count);
        FO4HDR_WARP_CHECK(constants == tiledConstants && first == 16U && count == 16U);
        ComPtr<ID3D11UnorderedAccessView> written;
        ComPtr<ID3D11ComputeShader> program;
        context.CSGetUnorderedAccessViews(0, 1, &written);
        context.CSGetShader(&program, nullptr, nullptr);
        FO4HDR_WARP_CHECK(written == tiledOutput.uav && program == tiled);
    }

    // What the light draws from this texture.
    [[nodiscard]] float Draw(const Texture& level, UINT indexCount = kLightIndices)
    {
        auto& context = *device.context.Get();
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), depthView.Get());
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetShader(light.Get(), nullptr, 0);
        context.PSSetShaderResources(kDepthSlot, 1, depth.GetAddressOf());
        context.PSSetShaderResources(kLightLevelSlot, 1, level.srv.GetAddressOf());
        context.CSSetShader(tiled.Get(), nullptr, 0);
        constexpr UINT kSecondHalf{16};
        TiledConstants().Set(tiledConstants.GetAddressOf(), &kSecondHalf, &kSecondHalf);
        context.CSSetShaderResources(0, 1, tiledInput.srv.GetAddressOf());
        context.CSSetUnorderedAccessViews(0, 1, tiledOutput.uav.GetAddressOf(), nullptr);
        context.DrawIndexed(indexCount, 0, 0);
        CheckBindings(level);
        return ReadTexturePixels<std::array<float, 4>>(device, target).front()[0];
    }

    [[nodiscard]] Texture Level(float value) const
    {
        const D3D11_SUBRESOURCE_DATA texel{&value, sizeof(value), 0};
        return CreateSizedTexture(
            *device.device.Get(), {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texel});
    }

    // Whether the light in a dark place fades.
    [[nodiscard]] bool Fades()
    {
        const double drawn = Draw(Level(kDark));
        const bool fades = std::abs(drawn - FadedStrength(kDark)) < 1.0e-5;
        FO4HDR_WARP_CHECK(fades || std::abs(drawn - GameStrength(kDark)) < 1.0e-5);
        return fades;
    }
};

// Every level draws the game's strength without the switch and the fading one with it, which from 0.02 up are the
// same bit for bit. A level that is infinite or no number stays so.
void CheckLevels(CharacterLightFixture& fixture)
{
    for (const float value : kLevels)
    {
        const auto level = fixture.Level(value);
        fixture.EndPresent(false);
        const float game = fixture.Draw(level);
        fixture.EndPresent(true);
        const float faded = fixture.Draw(level);
        FO4HDR_WARP_CHECK(std::abs(game - GameStrength(value)) <= 1.0e-5 * GameStrength(value));
        FO4HDR_WARP_CHECK(std::abs(faded - FadedStrength(value)) <= 1.0e-5 * GameStrength(value));
        if (value >= 0.02F)
            FO4HDR_WARP_CHECK(std::bit_cast<std::uint32_t>(faded) == std::bit_cast<std::uint32_t>(game));
    }
    FO4HDR_WARP_CHECK(std::isnan(fixture.Draw(fixture.Level(std::numeric_limits<float>::quiet_NaN()))));
    FO4HDR_WARP_CHECK(std::isinf(fixture.Draw(fixture.Level(std::numeric_limits<float>::infinity()))));
    // The game's own format, whose first channel holds 1.28125 / 512 here.
    constexpr std::uint32_t kPacked{6U << 6 | 18U};
    const D3D11_SUBRESOURCE_DATA texel{&kPacked, sizeof(kPacked), 0};
    const auto own = CreateSizedTexture(*fixture.device.device.Get(),
        {1, 1, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texel});
    FO4HDR_WARP_CHECK(std::abs(fixture.Draw(own) - FadedStrength(1.28125 / 512.0)) < 1.0e-5);
}

// Settings that make the light stronger than the game's, and the level up to which it then grows.
struct StrongLight
{
    double rim{};
    double fill{};
    double highestLevel{};
};

constexpr std::array kStrongLights{StrongLight{101.0, 0.0, 1.5 / 1.01}, StrongLight{50.0, 50.0, 0.75},
    StrongLight{400.0, 0.0, 0.375}, StrongLight{0.0, 200.0, 0.25}, StrongLight{400.0, 200.0, 0.15}};

// A stronger light grows with the level only so far, whether it fades in the dark or not. Below that, and at every
// level while it is no stronger than the game's, it is as without the limit.
void CheckHighestLevel(CharacterLightFixture& fixture)
{
    auto& lighting = g_activeSettings.lighting;
    const auto holdsTo = [&](double highest, bool fades) {
        fixture.EndPresent(fades);
        const auto strength = fades ? FadedStrength : GameStrength;
        const auto matches = [&](float value) {
            const double expected = strength(std::min<double>(value, highest));
            return std::abs(fixture.Draw(fixture.Level(value)) - expected) <= 1.0e-5 * expected;
        };
        return std::ranges::all_of(kLevels, matches) && matches(1000.0F);
    };
    for (const auto& [rim, fill, highest] : kStrongLights)
    {
        lighting.rimLightPercent = rim;
        lighting.fillLightPercent = fill;
        FO4HDR_WARP_CHECK(holdsTo(highest, false) && holdsTo(highest, true));
        const auto endless = fixture.Draw(fixture.Level(std::numeric_limits<float>::infinity()));
        FO4HDR_WARP_CHECK(std::abs(endless - FadedStrength(highest)) <= 1.0e-5 * FadedStrength(highest));
    }
    lighting.rimLightPercent = 70.0;
    lighting.fillLightPercent = 10.0;
    FO4HDR_WARP_CHECK(holdsTo(1000.0, false) && holdsTo(1000.0, true));
    // Another mod's own strength counts only beside settings that make the light stronger.
    SetCharacterLightStrengths({4.0F, 0.0F});
    FO4HDR_WARP_CHECK(holdsTo(1000.0, true));
    lighting = {.rimLightPercent = 200.0};
    FO4HDR_WARP_CHECK(holdsTo(0.375, false));
    SetCharacterLightStrengths({1.0F, 1.0F});
    FO4HDR_WARP_CHECK(holdsTo(0.375, false));
    SetCharacterLightStrengths({1.0F, 0.0F});
    FO4HDR_WARP_CHECK(holdsTo(0.75, false));
    SetCharacterLightStrengths({});
    lighting = {};
}

// The game's meter sees the light on people, so the light raises the level it follows. With someone in a white coat
// who fills the view it still settles, at the ends of both sliders.
void CheckLightSettles(CharacterLightFixture& fixture)
{
    constexpr double kRoom{0.03};
    // What such a person adds to the level for each unit of the light's strength.
    constexpr double kWhiteCoat{0.004};
    auto& lighting = g_activeSettings.lighting;
    for (const auto& [rim, fill, highest] : kStrongLights)
    {
        lighting.rimLightPercent = rim;
        lighting.fillLightPercent = fill;
        fixture.EndPresent(false);
        double level{kRoom};
        for (int frame = 0; frame < 32; ++frame)
            level = kRoom + kWhiteCoat * (rim + 3.0 * fill) / 100.0 * fixture.Draw(fixture.Level(static_cast<float>(level)));
        FO4HDR_WARP_CHECK(level < 0.75);
    }
    lighting = {};
}

// The end of a frame hands the settings to the light's draw and to the game.
void CheckEndOfFrame(CharacterLightFixture& fixture)
{
    fixture.EndPresent(false);
    g_activeSettings.lighting = {.rimLightPercent = 50.0, .fillLightPercent = 10.0, .characterLightFades = true};
    CompletePresentFrame(true, true);
    FO4HDR_WARP_CHECK(fixture.Fades());
    const auto gains = ReadGameLightGains();
    FO4HDR_WARP_CHECK(gains.rim == 0.5F && gains.fill == 0.1F);
    // A light stronger than the game's does not reach the game while nothing would end its growth.
    g_activeSettings.lighting.fillLightPercent = 200.0;
    CompletePresentFrame(true, true);
    FO4HDR_WARP_CHECK(ReadGameLightGains().fill == 2.0F);
    ResetCharacterLightLevel();
    PublishGameLightGains(g_activeSettings);
    FO4HDR_WARP_CHECK(ReadGameLightGains().rim == 1.0F && ReadGameLightGains().fill == 0.0F);
    g_activeSettings.lighting = {};
    CompletePresentFrame(true, true);
    FO4HDR_WARP_CHECK(!fixture.Fades() && ReadGameLightGains().rim == 1.0F);
}

// Only a draw of six indices that reads one floating-point texel is the character light.
void CheckOtherDraws(CharacterLightFixture& fixture)
{
    const auto drawsAsTheGame = [&](const Texture& texture, UINT indexCount, double level = kDark) {
        return std::abs(fixture.Draw(texture, indexCount) - GameStrength(level)) < 1.0e-5;
    };
    const auto dark = fixture.Level(kDark);
    fixture.EndPresent(true);
    FO4HDR_WARP_CHECK(!drawsAsTheGame(dark, kLightIndices));
    FO4HDR_WARP_CHECK(drawsAsTheGame(dark, 3) && drawsAsTheGame(dark, 12));

    constexpr std::array<float, 2> kTwoTexels{kDark, kDark};
    const D3D11_SUBRESOURCE_DATA texels{kTwoTexels.data(), sizeof(kTwoTexels), 0};
    auto& gpu = *fixture.device.device.Get();
    const auto wide = CreateSizedTexture(gpu, {2, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texels});
    FO4HDR_WARP_CHECK(drawsAsTheGame(wide, kLightIndices));
    // A plain color of one texel, as dark.
    constexpr std::uint16_t kCode{164};
    const D3D11_SUBRESOURCE_DATA code{&kCode, sizeof(kCode), 0};
    const auto color = CreateSizedTexture(gpu, {1, 1, DXGI_FORMAT_R16_UNORM, D3D11_BIND_SHADER_RESOURCE, &code});
    FO4HDR_WARP_CHECK(drawsAsTheGame(color, kLightIndices, kCode / 65535.0));
}

// Inside another mod's query, or under its predicate, owned work could change what the mod sees or be skipped.
void CheckForeignQueries(CharacterLightFixture& fixture)
{
    auto& gpu = *fixture.device.device.Get();
    auto& context = *fixture.device.context.Get();
    const D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(gpu.CreateQuery(&occlusion, &query), "Create character light query");
    context.Begin(query.Get());
    FO4HDR_WARP_CHECK(!fixture.Fades());
    context.End(query.Get());

    const D3D11_QUERY_DESC anything{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    ComPtr<ID3D11Predicate> predicate;
    CheckHresult(gpu.CreatePredicate(&anything, &predicate), "Create character light predicate");
    context.Begin(predicate.Get());
    (void)fixture.Fades();
    context.End(predicate.Get());
    // The draw above was seen, so draws go on.
    context.SetPredication(predicate.Get(), FALSE);
    FO4HDR_WARP_CHECK(!fixture.Fades());
    context.SetPredication(nullptr, FALSE);
    FO4HDR_WARP_CHECK(fixture.Fades());
}

constexpr std::size_t kDeviceCreateComputeShader{18};

HRESULT STDMETHODCALLTYPE RefuseComputeShader(
    ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11ComputeShader** shader) noexcept
{
    if (shader != nullptr) *shader = nullptr;
    return E_OUTOFMEMORY;
}

// What only the night needs is there by day without running, so that dusk makes no program.
void CheckReadyForNight(CharacterLightFixture& fixture)
{
    ResetCharacterLightLevel();
    g_outdoorSettings[1].lighting.characterLightFades = true;
    fixture.EndPresent(false);
    FO4HDR_WARP_CHECK(!fixture.Fades());
    {
        const FailingDeviceCreation refusal(fixture.device.device.Get(), kDeviceCreateComputeShader,
            reinterpret_cast<void*>(&RefuseComputeShader));
        fixture.EndPresent(true);
    }
    FO4HDR_WARP_CHECK(fixture.Fades());
    g_outdoorSettings = {};
}

// The light fades in HDR and SDR while the settings shape the picture, and never in another thread's draws.
void CheckWhenItFades(CharacterLightFixture& fixture)
{
    fixture.EndPresent(true);
    FO4HDR_WARP_CHECK(fixture.Fades());
    g_observedPresentThread = GetCurrentThreadId() + 1U;
    FO4HDR_WARP_CHECK(!fixture.Fades());
    g_observedPresentThread = GetCurrentThreadId();
    CheckForeignQueries(fixture);
    ResetCharacterLightLevel();
    FO4HDR_WARP_CHECK(!fixture.Fades());
    g_gameplayReadyApplied = false;
    fixture.EndPresent(true);
    FO4HDR_WARP_CHECK(!fixture.Fades());
    g_gameplayReadyApplied = true;
    SetSdrModeActive(true);
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    fixture.EndPresent(true);
    FO4HDR_WARP_CHECK(fixture.Fades());
    g_replacements.sdrSubstitutionDisabled = true;
    fixture.EndPresent(true);
    FO4HDR_WARP_CHECK(!fixture.Fades());
    SetSdrModeActive(false);
}

}  // namespace

void VerifyCharacterLight(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    CharacterLightFixture fixture(native);
    CheckLevels(fixture);
    CheckHighestLevel(fixture);
    CheckLightSettles(fixture);
    CheckEndOfFrame(fixture);
    CheckOtherDraws(fixture);
    CheckReadyForNight(fixture);
    CheckWhenItFades(fixture);
    CheckDebugMessages(device);
    std::cout << "Character light: fades below a light level of 0.02 in HDR and SDR, and is the game's from there up\n";
}

}  // namespace fo4hdr::tests::gpu
