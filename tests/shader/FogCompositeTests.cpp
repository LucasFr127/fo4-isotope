// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "DxbcChecksum.hpp"
#include "hooks/DeviceHooks.hpp"
#include "hooks/HookRecords.hpp"
#include "passes/FogCompositePass.hpp"
#include "resources/SceneLightResources.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Light = std::array<float, 4>;

constexpr UINT kSurfaces{64};
constexpr Light kFogColor{0.07F, 0.055F, 0.02F, 0.0F};
constexpr double kNoLimit{std::numeric_limits<double>::infinity()};

// Orange surfaces from a 64th of white to 2000 times white, behind fog that hides none to all of them. The last
// have one or all channels that are no number, or one that is infinite.
[[nodiscard]] std::array<Light, kSurfaces> Surfaces()
{
    std::array<Light, kSurfaces> surfaces{};
    for (std::size_t index = 0; index < surfaces.size(); ++index)
    {
        const auto light = std::exp2(static_cast<float>(index) * 17.0F / 59.0F - 6.0F);
        surfaces[index] = {1.6F * light, light, 0.4F * light, static_cast<float>(index % 5U) / 4.0F};
    }
    constexpr auto kNoNumber = std::numeric_limits<float>::quiet_NaN();
    surfaces[60] = {kNoNumber, 1.0F, 1.0F, 0.5F};
    surfaces[61] = {0.1F, 0.1F, kNoNumber, 0.5F};
    surfaces[62] = {kNoNumber, kNoNumber, kNoNumber, 0.25F};
    surfaces[63] = {1.0F, std::numeric_limits<float>::infinity(), 1.0F, 0.5F};
    return surfaces;
}

// Whether a channel shows as expected. What is no number must stay so, or a broken pixel would light up.
[[nodiscard]] bool Shows(double shown, double expected, double surface)
{
    if (!std::isfinite(expected)) return std::isnan(expected) ? std::isnan(shown) : shown == expected;
    // Full fog leaves little of a bright surface, but its rounding.
    return std::abs(shown - expected) <= 1.0e-6 * std::max({std::abs(expected), surface, 1.0});
}

// Whether a surface shows as it must in the fog, with this limit on the mean it resists by.
[[nodiscard]] bool ShowsInFog(const Light& shown, const Light& surface, double limit)
{
    const double whole = (double{surface[0]} + surface[1] + surface[2]) / 3.0;
    const double mean = whole > limit ? limit : whole;
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double fog = kFogColor[channel] + mean * (mean - kFogColor[channel]);
        const double expected = surface[channel] + surface[3] * (fog - surface[channel]);
        if (Shows(shown[channel], expected, std::isfinite(surface[channel]) ? surface[channel] : 0.0)) continue;
        std::cerr << "surface " << surface[channel] << " of mean " << mean << " behind " << surface[3] << " fog shows "
                  << shown[channel] << " for " << expected << '\n';
        return false;
    }
    return true;
}

// The device's own creation, and one before it that gives a stand-in with one of the game's checksums its own back.
fo4hdr::CreatePixelShader g_createPixelShader{};
constexpr fo4hdr::CreatePixelShader kCreateStandIn = [](ID3D11Device* device, const void* bytecode, SIZE_T length,
                                                         ID3D11ClassLinkage* linkage, ID3D11PixelShader** shader) {
    const auto* bytes = static_cast<const std::byte*>(bytecode);
    std::vector<std::byte> container(bytes, bytes + length);
    const auto checksum = ComputeDxbcChecksum(container);
    std::memcpy(container.data() + sizeof(std::uint32_t), checksum.data(), sizeof(checksum));
    return g_createPixelShader(device, container.data(), container.size(), linkage, shader);
};

struct FogCompositeFixture : SharedPresentationContextFixture
{
    DeviceRecord& hooks{g_devices.front()};
    Texture target;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11Buffer> fog, indices;
    Texture surfaces;

    explicit FogCompositeFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        auto& gpu = *device.device.Get();
        g_createPixelShader =
            reinterpret_cast<fo4hdr::CreatePixelShader>((*reinterpret_cast<void***>(&gpu))[kDeviceCreatePixelShader]);
        FO4HDR_WARP_CHECK(FindDevice(&gpu) == nullptr && hooks.identity.Publish(&gpu, 1));
        hooks.nextCreatePixelShader = kCreateStandIn;
        // The light controls need to know the fog's limit.
        g_activeSettings.lighting.lampBrightnessPercent = 200.0;
        g_observedPresentThread = GetCurrentThreadId();
        CommitSceneLightAtEndPresent(&gpu, g_activeSettings);
        target = CreateSizedTexture(gpu, {kSurfaces, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
        const auto light = Surfaces();
        const D3D11_SUBRESOURCE_DATA texels{light.data(), sizeof(light), 0};
        surfaces = CreateSizedTexture(
            gpu, {kSurfaces, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texels});
        vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
        fog = CreateConstantBuffer(gpu, kFogColor);
        constexpr std::array<std::uint16_t, 6> kTwoTriangles{0, 1, 2, 0, 1, 2};
        const D3D11_BUFFER_DESC description{sizeof(kTwoTriangles), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER};
        const D3D11_SUBRESOURCE_DATA data{kTwoTriangles.data(), 0, 0};
        CheckHresult(gpu.CreateBuffer(&description, &data, &indices), "Create composite indices");
    }
    ~FogCompositeFixture()
    {
        ResetSceneLightResources();
        hooks.nextCreatePixelShader = nullptr;
        FO4HDR_WARP_CHECK(hooks.identity.Retire(device.device.Get(), 1));
        ResetShaderRegistry();
    }
    FogCompositeFixture(const FogCompositeFixture&) = delete;
    FogCompositeFixture& operator=(const FogCompositeFixture&) = delete;

    // What the game gets for this program while its container carries this checksum.
    [[nodiscard]] ComPtr<ID3D11PixelShader> Create(
        std::span<const std::byte> program, const std::array<std::uint32_t, 4>& checksum) const
    {
        std::vector<std::byte> container(program.begin(), program.end());
        std::memcpy(container.data() + sizeof(std::uint32_t), checksum.data(), sizeof(checksum));
        ComPtr<ID3D11PixelShader> shader;
        CheckHresult(HookCreatePixelShader(device.device.Get(), container.data(), container.size(), nullptr, &shader),
            "Create composite stand-in");
        return shader;
    }

    [[nodiscard]] std::vector<Light> Draw(ID3D11PixelShader* shader, UINT indexCount = 3)
    {
        auto& context = *device.context.Get();
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kSurfaces), 1.0F, 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetConstantBuffers(0, 1, fog.GetAddressOf());
        context.PSSetShaderResources(0, 1, surfaces.srv.GetAddressOf());
        context.PSSetShader(shader, nullptr, 0);
        ++g_frame;
        context.DrawIndexed(indexCount, 0, 0);
        ComPtr<ID3D11PixelShader> bound;
        context.PSGetShader(&bound, nullptr, nullptr);
        FO4HDR_WARP_CHECK(bound.Get() == shader);
        return ReadTexturePixels<Light>(device, target);
    }
};

// Whether every surface shows as in fog with this limit, and the tone map of the frame hears of it.
[[nodiscard]] bool FogHoldsTo(std::span<const Light> shown, double limit)
{
    const bool heard = g_sceneLight.surfaces.frame == g_frame && g_sceneLight.surfaces.Fog() < 0.0F;
    if (heard != (limit < kNoLimit)) return false;
    const auto surfaces = Surfaces();
    for (std::size_t index = 0; index < surfaces.size(); ++index)
        if (!ShowsInFog(shown[index], surfaces[index], limit)) return false;
    return true;
}

// Where the surface's mean is up to twice white, both pictures are the same bit for bit.
void CheckOrdinarySurfaces(std::span<const Light> limited, std::span<const Light> game)
{
    std::size_t ordinary{};
    for (const auto& surface : Surfaces())
        if (surface[0] + surface[1] + surface[2] <= 6.0F) ++ordinary;
    FO4HDR_WARP_CHECK(ordinary > 20 && ordinary < 40);
    FO4HDR_WARP_CHECK(std::memcmp(limited.data(), game.data(), ordinary * sizeof(Light)) == 0);
}

// HDR and SDR draw the limited copy of each composite the running game's manifest names, only for a full-screen
// triangle. Where neither draws the picture, the game's own does.
void VerifyFogDraws(Device& device)
{
    FogCompositeFixture fixture(device);
    for (const auto& checksum : ActiveRuntimeProfile()->fogCompositeHashes)
    {
        const auto composite = fixture.Create(generated::test::kFogCompositePs, checksum);
        FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), 2.0));
    }
    const auto composite =
        fixture.Create(generated::test::kFogCompositePs, ActiveRuntimeProfile()->fogCompositeHashes.front());
    const auto limited = fixture.Draw(composite.Get());
    const auto game = fixture.Draw(composite.Get(), 6);
    FO4HDR_WARP_CHECK(FogHoldsTo(game, kNoLimit));
    CheckOrdinarySurfaces(limited, game);
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), kNoLimit));
    g_gameplayReadyApplied = true;
    // HDR that was asked for but has no resources, as after a failed attempt with SDR mode switched off.
    const auto generation = std::exchange(g_presentation.colorDomainGeneration, 0);
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), kNoLimit));
    g_presentation.colorDomainGeneration = generation;
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), 2.0));

    auto unknown = ActiveRuntimeProfile()->fogCompositeHashes.front();
    ++unknown.back();
    const auto foreign = fixture.Create(generated::test::kFogCompositePs, unknown);
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(foreign.Get()), kNoLimit));

    // SDR mode, here with the game's own curve, and light controls of its own.
    SetSdrModeActive(true);
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    g_activeSettings.lighting.lampBrightnessPercent = 200.0;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), 2.0));
    g_replacements.sdrSubstitutionDisabled = true;
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), kNoLimit));
    SetSdrModeActive(false);
    // Neither mode, as with SDR mode switched off and HDR not asked for.
    g_configuration.productionRequested = false;
    FO4HDR_WARP_CHECK(FogHoldsTo(fixture.Draw(composite.Get()), kNoLimit));
}

void VerifyWhatTheToneMapHears()
{
    SceneSurfaces surfaces;
    FO4HDR_WARP_CHECK(surfaces.Fog() == 1.0F);
    surfaces.fogLimited = true;
    FO4HDR_WARP_CHECK(surfaces.Fog() == -1.0F);
    surfaces.fogApart = true;
    FO4HDR_WARP_CHECK(surfaces.Fog() == -2.0F);
}

// Programs of another form, and containers cut short, have no limited copy.
void VerifyOtherPrograms()
{
    const std::span<const std::byte> composite{generated::test::kFogCompositePs};
    FO4HDR_WARP_CHECK(!LimitFogMean(composite).empty());
    FO4HDR_WARP_CHECK(LimitFogMean(generated::test::kFogCompositeSecondMeanPs).empty());
    FO4HDR_WARP_CHECK(LimitFogMean(generated::test::kFullscreenStatePs).empty());
    for (std::size_t size = 0; size < composite.size(); ++size)
        FO4HDR_WARP_CHECK(LimitFogMean(composite.first(size)).empty());
}

}  // namespace

void VerifyFogComposites(Device& device)
{
    VerifyOtherPrograms();
    VerifyWhatTheToneMapHears();
    auto native = CreateNativeContextDevice(device);
    VerifyFogDraws(native);
    CheckDebugMessages(device);
    std::cout << "Fog composites: every one of the game's limited in HDR and SDR, and unchanged up to twice white\n";
}

}  // namespace fo4hdr::tests::gpu
