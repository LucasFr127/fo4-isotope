// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/NeonTubeResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Row = std::array<Float4, kWidth>;
using Vector4 = std::array<float, 4>;

// The game's pattern holds 0 to 63 of 255, and its pixel stores the color plus that over 128,
// less 1/512.
constexpr double kDitherRange = 1.0 / 512.0;

// cb12 as the game fills it: rows x, y and w of the previous view-projection at c31, c32 and
// c34, and of the current one at c37, c38 and c40.
struct SkyFrameConstants
{
    std::array<Vector4, 41> rows{};
};
static_assert(sizeof(SkyFrameConstants) == 656);

constexpr Vector4 kPreviousX{0.5F, 0.25F, 0.125F, 0.0F}, kPreviousY{-0.25F, 0.75F, 0.0F, 0.125F},
    kPreviousW{0.125F, 0.0F, 0.25F, 1.0F};
constexpr Vector4 kCurrentX{0.75F, -0.25F, 0.0F, 0.25F}, kCurrentY{0.0F, 1.0F, 0.25F, -0.5F},
    kCurrentW{0.0F, 0.25F, 0.5F, 1.0F};

struct SkyCase
{
    const char* name;
    bool textured;
    // The game leaves the color as it is at a scale of zero.
    float scale;
};

struct SkyFrame
{
    Row color, motion;
};

constexpr Float4 kSkyTexel{0.5F, 0.25F, 2.0F, 1.0F};

[[nodiscard]] SkyFrame DrawSky(Device& device, const SkyCase& test, std::uint32_t ditherTarget)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto vertex = test.textured ? CreateVertexShader(gpu, generated::test::kFullscreenSkyDomeTexturedVs) :
        CreateVertexShader(gpu, generated::test::kFullscreenSkyDomeVs);
    const auto pixel = test.textured ? CreatePixelShader(gpu, generated::kSkyDomeTextured) :
        CreatePixelShader(gpu, generated::kSkyDome);
    std::array<Texture, 2> targets;
    for (auto& target : targets)
        target = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const D3D11_SUBRESOURCE_DATA texel{&kSkyTexel, sizeof(kSkyTexel), 0};
    const auto texture = CreateSizedTexture(gpu,
        {1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texel});
    const auto sampler = CreateClampPointSampler(gpu);
    const auto scale = CreateConstantBuffer(gpu, Vector4{9.0F, test.scale, 9.0F, 9.0F});
    SkyFrameConstants frame;
    frame.rows[31] = kPreviousX;
    frame.rows[32] = kPreviousY;
    frame.rows[34] = kPreviousW;
    frame.rows[37] = kCurrentX;
    frame.rows[38] = kCurrentY;
    frame.rows[40] = kCurrentW;
    const auto matrices = CreateConstantBuffer(gpu, frame);
    ToneMapConstants settings{};
    settings.ditherTarget = ditherTarget;
    const auto live = CreateConstantBuffer(gpu, settings);
    context.PSSetConstantBuffers(12, 1, matrices.GetAddressOf());
    const std::array views{targets[0].rtv.Get(), targets[1].rtv.Get()};
    DrawFullscreen(context, {vertex.Get(), pixel.Get(), scale.Get(), live.Get(), texture.srv.GetAddressOf(), 1,
        sampler.GetAddressOf(), 1, views.data(), static_cast<UINT>(views.size())});
    const auto read = [&](const Texture& target) {
        context.CopyResource(target.staging.Get(), target.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckHresult(context.Map(target.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map sky dome output");
        Row row{};
        std::memcpy(row.data(), mapped.pData, sizeof(row));
        context.Unmap(target.staging.Get(), 0);
        return row;
    };
    return {read(targets[0]), read(targets[1])};
}

// The mean of the game's 64 stored values for a color, each held at black or above as the tone
// map holds them.
[[nodiscard]] double GameMean(double color)
{
    double sum{};
    for (int step = 0; step < 64; ++step)
        sum += std::max(color + step / 255.0 / 128.0 - kDitherRange, 0.0);
    return sum / 64.0;
}

[[nodiscard]] double Projected(const Vector4& row, const Vector4& position)
{
    double sum{};
    for (std::size_t index = 0; index < row.size(); ++index) sum += static_cast<double>(row[index]) * position[index];
    return sum;
}

// The pixel shows the mean of the game's pattern, to a 64th of its range, and no pattern of its own.
void CheckSkyColor(const SkyCase& test, const Float4& pixel, float u)
{
    const Float4 texel = test.textured ? kSkyTexel : Float4{1.0F, 1.0F, 1.0F, 1.0F};
    const double scale = test.scale > 0.0F ? test.scale : 1.0;
    const std::array authored{u * texel.red * scale, u * 0.5 * texel.green * scale, u * 0.25 * texel.blue * scale};
    const std::array stored{pixel.red, pixel.green, pixel.blue};
    for (std::size_t channel = 0; channel < stored.size(); ++channel)
    {
        const double color = authored[channel], expected = GameMean(color);
        const bool matches = std::abs(stored[channel] - expected) <= kDitherRange / 64.0 + 1.0e-6 * color;
        if (!matches)
            std::cerr << test.name << ": u=" << u << " channel=" << channel << " color=" << color
                      << " stored=" << stored[channel] << " expected=" << expected << '\n';
        FO4HDR_WARP_CHECK(matches && stored[channel] >= 0.0F);
    }
    FO4HDR_WARP_CHECK(pixel.alpha == 1.0F);
}

// The motion vector is the game's.
void CheckSkyMotion(const Float4& motion, float u)
{
    const float v = 0.5F;
    const Vector4 world{u, v, 2.0F, 1.0F}, previous{u + 0.25F, v - 0.5F, 3.0F, 1.0F};
    const double now = Projected(kCurrentW, world), before = Projected(kPreviousW, previous);
    const double x = -0.5 * (Projected(kCurrentX, world) / now - Projected(kPreviousX, previous) / before);
    const double y = 0.5 * (Projected(kCurrentY, world) / now - Projected(kPreviousY, previous) / before);
    FO4HDR_WARP_CHECK(std::abs(motion.red - x) <= 1.0e-6 && std::abs(motion.green - y) <= 1.0e-6);
    FO4HDR_WARP_CHECK(motion.blue == 1.0F && motion.alpha == 1.0F);
}

void CheckSky(Device& device, const SkyCase& test)
{
    const auto frame = DrawSky(device, test, 0U);
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const float u = (static_cast<float>(index) + 0.5F) / static_cast<float>(kWidth);
        CheckSkyColor(test, frame.color[index], u);
        CheckSkyMotion(frame.motion[index], u);
    }
}

// Into an 11-bit target the sky takes the store dither, up to one stored step over its color.
void CheckSkyDither(Device& device)
{
    const SkyCase test{"dithered", false, 0.25F};
    const auto exact = DrawSky(device, test, 0U), dithered = DrawSky(device, test, 1U);
    bool moved{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const double value = exact.color[index].red, change = dithered.color[index].red - value;
        FO4HDR_WARP_CHECK(change >= 0.0 && change < std::ldexp(1.0, std::ilogb(value) - 6));
        moved = moved || change > 0.0;
    }
    FO4HDR_WARP_CHECK(moved);
    FO4HDR_WARP_CHECK(std::memcmp(exact.motion.data(), dithered.motion.data(), sizeof(Row)) == 0);
}

[[nodiscard]] const RenoDxShaderDescriptor* Identified(const DxbcChecksum& checksum)
{
    std::array<std::uint32_t, 5> header{0x43425844};
    std::ranges::copy(checksum, header.begin() + 1);
    CreatedShaderIdentity identity;
    identity.Observe(header.data(), sizeof(header), false);
    return identity.descriptor;
}

// The passes of RuntimeProfile::renoDxShaderHashes.
constexpr std::array kRenoDxPasses{RenoDxShaderPass::gameDof, RenoDxShaderPass::taa, RenoDxShaderPass::taa2};

// The runtime manifest's checksum identifies each program; one word off stays the game's.
void CheckManifestIdentity()
{
    const auto& profile = *ActiveRuntimeProfile();
    for (std::size_t index = 0; index < kManifestShaders.size(); ++index)
    {
        auto checksum = profile.manifestShaderHashes[index];
        FO4HDR_WARP_CHECK(Identified(checksum) == &kManifestShaders[index]);
        FO4HDR_WARP_CHECK(FindShaderDescriptor(kManifestShaders[index].pass) == &kManifestShaders[index]);
        ++checksum.back();
        FO4HDR_WARP_CHECK(Identified(checksum) == nullptr);
    }
    for (std::size_t index = 0; index < kRenoDxPasses.size(); ++index)
        FO4HDR_WARP_CHECK(
            Identified(profile.renoDxShaderHashes[index]) == FindShaderDescriptor(kRenoDxPasses[index]));
}

// A recompile that keeps reflection data takes each role that the manifest gives the program without it.
void CheckRecompiledIdentity()
{
    const auto game = IdentifyDxbc(generated::test::kUiBackdropStrippedPs).stored.value();
    const auto matched = [&](auto name) {
        auto profile = *ActiveRuntimeProfile();
        name(profile) = game;
        CreatedShaderIdentity identity;
        identity.MatchManifest(profile, IdentifyDxbc(generated::kUiBackdrop));
        return identity;
    };
    for (std::size_t index = 0; index < kManifestShaders.size(); ++index)
        FO4HDR_WARP_CHECK(matched([index](auto& profile) -> auto& { return profile.manifestShaderHashes[index]; })
                              .descriptor == &kManifestShaders[index]);
    for (std::size_t index = 0; index < kRenoDxPasses.size(); ++index)
        FO4HDR_WARP_CHECK(matched([index](auto& profile) -> auto& { return profile.renoDxShaderHashes[index]; })
                              .descriptor == FindShaderDescriptor(kRenoDxPasses[index]));
    FO4HDR_WARP_CHECK(matched([](auto& profile) -> auto& { return profile.sceneCopyHash; }).copy);
    for (std::size_t index = 0; index < std::tuple_size_v<decltype(RuntimeProfile::neonTubeShaderHashes)>; ++index)
        FO4HDR_WARP_CHECK(
            matched([index](auto& profile) -> auto& { return profile.neonTubeShaderHashes[index]; }).neonTube == index);
    FO4HDR_WARP_CHECK(
        matched([](auto& profile) -> auto& { return profile.lateGameUiCompositeHash; }).lateGameUiComposite);
    FO4HDR_WARP_CHECK(
        matched([](auto& profile) -> auto& { return profile.lateGameUiBackdropHash; }).lateGameUiBackdrop);
    FO4HDR_WARP_CHECK(
        matched([](auto& profile) -> auto& { return profile.nativeSceneCompositeHash; }).nativeSceneComposite);
}

// What a shader of ours may stand in for: one with every input it has, in its place, and the same target.
void CheckWhatTakesItsPlace()
{
    const std::span<const std::byte> ours{generated::kNeonTubeVertexColor}, theirs{generated::test::kNeonTubeForeignVertexColorPs};
    FO4HDR_WARP_CHECK(TakesPlaceOf(ours, theirs) && NeonProgramsFor(theirs) == 0b1010U);
    FO4HDR_WARP_CHECK(NeonProgramsFor(generated::test::kNeonTubeForeignPs) == 0b0101U);
    for (const std::span<const std::byte> other :
        {std::span<const std::byte>{generated::test::kNeonTubeForeignTwoTargetsPs}, {generated::test::kNeonTubeStandInPs}, {}})
        FO4HDR_WARP_CHECK(NeonProgramsFor(other) == 0U);
    // An element's words past its chunk's tag and size and the two before the elements: a name, an index, a system
    // value, a type and a register, then the channels.
    for (const auto* const tag : {"ISGN", "OSGN"})
        for (const std::size_t word : {0U, 1U, 2U, 3U, 4U, 5U})
        {
            std::vector<std::byte> changed(theirs.begin(), theirs.end());
            const auto name = std::as_bytes(std::span{tag, 4U});
            const auto chunk = std::ranges::search(changed, name).begin();
            FO4HDR_WARP_CHECK(chunk != changed.end());
            chunk[16 + 4 * static_cast<std::ptrdiff_t>(word)] ^= std::byte{1};
            FO4HDR_WARP_CHECK(!TakesPlaceOf(ours, changed));
            chunk[16 + 4 * static_cast<std::ptrdiff_t>(word)] ^= std::byte{1};
            FO4HDR_WARP_CHECK(TakesPlaceOf(ours, changed));
        }
    for (std::size_t size = 0; size < theirs.size(); size += 4U) (void)TakesPlaceOf(ours, theirs.first(size));
}

// The lists that hold a shader's address: its pass, both late UI roles, the copy and the neon tubes.
[[nodiscard]] std::array<bool, 5> Lists(ID3D11PixelShader* shader)
{
    return {FindShader(shader) != nullptr, IsLateGameUiShader(shader), IsLateGameUiBackdropShader(shader),
        IsCopyShader(shader), FindNeonTubeShader(shader).has_value()};
}

// What another mod does as it rebuilds its copies: they are freed, and an address returns for a shader of another kind.
void CheckFreedShaders(Device& device)
{
    ResetShaderRegistry();
    const auto create = [&] { return CreatePixelShader(*device.device.Get(), generated::kVideo); };
    const std::array identities{CreatedShaderIdentity{.descriptor = &kManifestShaders.front()},
        CreatedShaderIdentity{.lateGameUiComposite = true}, CreatedShaderIdentity{.lateGameUiBackdrop = true},
        CreatedShaderIdentity{.copy = true}, CreatedShaderIdentity{.neonTube = 1}};
    int returned{};
    for (std::size_t list = 0; list < identities.size(); ++list)
    {
        // One stays while others come and go, in the first list more than any has places.
        const int rounds = list == 0 ? 300 : 10;
        const auto kept = create();
        auto first = create();
        std::array<bool, 5> listed{};
        listed[list] = true;
        identities[list].Register(S_OK, first.GetAddressOf());
        auto* lasting = kept.Get();
        identities[list].Register(S_OK, &lasting);
        first.Reset();
        for (int round = 0; round < rounds; ++round)
        {
            device.context->Flush();
            auto copy = create();
            auto* const address = copy.Get();
            FO4HDR_WARP_CHECK(Lists(address) == (std::array<bool, 5>{}));
            identities[list].Register(S_OK, copy.GetAddressOf());
            FO4HDR_WARP_CHECK(Lists(address) == listed && Lists(kept.Get()) == listed);
            copy.Reset();
            device.context->Flush();
            const auto other = create();
            FO4HDR_WARP_CHECK(Lists(other.Get()) == (std::array<bool, 5>{}));
            returned += other.Get() == address;
        }
    }
    FO4HDR_WARP_CHECK(returned > 0);
    ResetShaderRegistry();
}

// The game's own shader for a pass may be gone. That the device has had it is enough for another mod's to take the pass.
void CheckPassOutlivesItsShader(Device& device)
{
    const auto* const distanceBlur = FindShaderDescriptor(RenoDxShaderPass::gameDof);
    auto stock = CreatePixelShader(*device.device.Get(), generated::kVideo);
    CreatedShaderIdentity{.descriptor = distanceBlur}.Register(S_OK, stock.GetAddressOf());
    stock.Reset();
    device.context->Flush();
    const auto foreign = CreatePixelShader(*device.device.Get(), generated::kVideo);
    const auto scoped = [&] {
        const auto previous = EnterNativeImageSpacePass(NativeImageSpacePass::distantBlur);
        const auto identity = IdentifyBoundShader(foreign.Get());
        ExitNativeImageSpacePass(previous);
        return identity;
    };
    FO4HDR_WARP_CHECK(scoped().foreign && scoped().descriptor == distanceBlur);
    ResetShaderRegistry();
    FO4HDR_WARP_CHECK(!scoped().foreign);
}

// In production HDR the game's sky program gives way to ours, whose draw reads the operator
// constants for its target: plain into FP16, and dithered into the game's own 11-bit format.
struct SkyDrawFixture : SharedPresentationContextFixture
{
    explicit SkyDrawFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        auto& gpu = *device.device.Get();
        g_replacements.skyDome = CreatePixelShader(gpu, generated::kSkyDome);
        g_replacements.skyDomeTextured = CreatePixelShader(gpu, generated::kSkyDomeTextured);
        g_replacements.ditheredOperatorConstants[0] = CreateConstantBuffer(gpu, OperatorConstants{});
    }
    ~SkyDrawFixture() { ResetShaderRegistry(); }
    SkyDrawFixture(const SkyDrawFixture&) = delete;
    SkyDrawFixture& operator=(const SkyDrawFixture&) = delete;

    void CheckDraw(RenoDxShaderPass pass, ID3D11PixelShader* ours)
    {
        ResetShaderRegistry();
        auto* game = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &game);
        const auto half = CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET);
        device.context->OMSetRenderTargets(1, half.rtv.GetAddressOf(), nullptr);
        device.context->PSSetShader(game, nullptr, 0);
        {
            NativeReplacementDrawProbe probe(*record, ours, g_replacements.operatorConstants.Get());
            device.context->Draw(3, 0);
            FO4HDR_WARP_CHECK(probe.calls == 1);
        }
        CheckDitheredSceneDraw(ours);
        FO4HDR_WARP_CHECK(g_productionHealthy.load());
        // Until gameplay is ready, the game's own sky draws.
        g_gameplayReadyApplied = false;
        device.context->PSSetShader(game, nullptr, 0);
        FO4HDR_WARP_CHECK(record->currentPassKnown && !record->currentReplacementActive);
        g_gameplayReadyApplied = true;
    }
};

}  // namespace

void VerifySkyDome(Device& device)
{
    for (const bool textured : {false, true})
        for (const float scale : {0.0F, 0.002F, 0.01F, 3.0F})
            CheckSky(device, {textured ? "textured sky" : "sky", textured, scale});
    CheckSkyDither(device);
    CheckManifestIdentity();
    CheckRecompiledIdentity();
    CheckWhatTakesItsPlace();
    CheckFreedShaders(device);
    CheckPassOutlivesItsShader(device);
    CheckDebugMessages(device);
}

void VerifySkyDomeContext(Device& device)
{
    SkyDrawFixture fixture(device);
    fixture.CheckDraw(RenoDxShaderPass::skyDome, g_replacements.skyDome.Get());
    fixture.CheckDraw(RenoDxShaderPass::skyDomeTextured, g_replacements.skyDomeTextured.Get());
}

}  // namespace fo4hdr::tests::gpu
