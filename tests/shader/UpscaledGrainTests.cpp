// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FilmGrainTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "hooks/SwapChainHooks.hpp"
#include "passes/UpscaledGrainPass.hpp"
#include "resources/FilmGrainResources.hpp"
#include "FO4Isotope/output/NativeLutObservation.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Rgba8 = std::array<std::uint8_t, 4>;
using Image = std::vector<Rgba8>;

// What the game draws of the back buffer before the upscaler, two thirds of each edge.
constexpr UINT kSmallWidth = 176, kSmallHeight = 173;
constexpr D3D11_BOX kSmall{0, 0, 0, kSmallWidth, kSmallHeight, 1};
constexpr D3D11_VIEWPORT kDrawn{0, 0, kSmallWidth + 0.4F, kSmallHeight + 0.4F, 0, 1};
constexpr D3D11_VIEWPORT kWhole{0, 0, kPictureWidth, kPictureHeight, 0, 1};
constexpr std::array<FLOAT, 4> kTransparent{};

// Every channel, alpha too, through all its codes, also with the others dark or bright.
[[nodiscard]] Image UpscaledPicture()
{
    Image picture(kPicturePixels);
    for (std::size_t pixel = 0; pixel < picture.size(); ++pixel)
        for (std::size_t channel = 0; channel < 4; ++channel)
            picture[pixel][channel] = static_cast<std::uint8_t>(FilmGrainOffset(pixel * 4U + channel)[0]);
    return picture;
}

// A smooth one, whose enlarged codes a test can tell, from black to strong colors and white.
[[nodiscard]] Codes SmallCodes(UINT x, UINT y)
{
    const auto across = std::round(255.0 * x / (kSmallWidth - 1U)), down = std::round(255.0 * y / (kSmallHeight - 1U));
    return {across, down, std::round((across + down) / 2.0)};
}

[[nodiscard]] Image SmallPicture()
{
    Image picture;
    for (UINT y = 0; y < kSmallHeight; ++y)
        for (UINT x = 0; x < kSmallWidth; ++x)
        {
            const auto codes = SmallCodes(x, y);
            picture.push_back({static_cast<std::uint8_t>(codes[0]), static_cast<std::uint8_t>(codes[1]),
                static_cast<std::uint8_t>(codes[2]), 255});
        }
    return picture;
}

// The smooth picture enlarged to the back buffer's size, at one of its pixels.
[[nodiscard]] Codes EnlargedCodes(std::size_t pixel)
{
    const auto place = [](std::size_t at, UINT size, UINT drawn) {
        return std::clamp((static_cast<double>(at) + 0.5) * drawn / size - 0.5, 0.0, drawn - 1.0);
    };
    const auto x = place(pixel % kPictureWidth, kPictureWidth, kSmallWidth);
    const auto y = place(pixel / kPictureWidth, kPictureHeight, kSmallHeight);
    const auto left = static_cast<UINT>(x), top = static_cast<UINT>(y);
    const auto right = std::min(left + 1U, kSmallWidth - 1U), bottom = std::min(top + 1U, kSmallHeight - 1U);
    const std::array corners{SmallCodes(left, top), SmallCodes(right, top), SmallCodes(left, bottom), SmallCodes(right, bottom)};
    Codes codes{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        codes[channel] = std::lerp(std::lerp(corners[0][channel], corners[1][channel], x - left),
            std::lerp(corners[2][channel], corners[3][channel], x - left), y - top) / 255.0;
    return codes;
}

struct Layer
{
    Codes grain{};
    double alpha{};
};

// UpscaledGrain.ps.hlsl's sums for a pixel of a picture with these codes.
[[nodiscard]] Layer LayerOf(const TestSheet& sheet, const Codes& codes, std::size_t pixel)
{
    Codes strength{};
    for (std::size_t channel = 0; channel < 3; ++channel) strength[channel] = sheet.Strength(codes[channel], channel, 0.0);
    const auto share = std::ranges::max(strength) / std::max(std::ranges::max(codes), 1.0 / 255.0);
    Layer layer;
    double darkest{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const auto limit = codes[channel] * share;
        layer.grain[channel] = std::clamp(sheet.Noise(pixel, channel) * strength[channel], -limit, limit);
        darkest = std::max(darkest, -layer.grain[channel] / std::max(codes[channel], 1.0e-6));
    }
    layer.alpha = std::ceil(std::min(darkest, 1.0) * 255.0 - 0.01) / 255.0;
    return layer;
}

// The largest distance in 8-bit codes between the stored pixels and what they should hold, with how many of
// them grain has changed by more than one code.
struct Distance
{
    double worst{};
    std::size_t changed{};
    // For a layer, after the upscaler's blend, where its cap on dark channels cannot matter.
    double worstShown{};
    std::size_t shown{};
};

// The upscaler's picture with every pixel's own grain and its alpha as it was.
[[nodiscard]] Distance FromGrained(const TestSheet& sheet, const Image& stored, const Image& picture)
{
    Distance distance;
    for (std::size_t pixel = 0; pixel < stored.size(); ++pixel)
    {
        if (stored[pixel][3] != picture[pixel][3]) distance.worst = 255.0;
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto expected = sheet.Grained(picture[pixel][channel] / 255.0, pixel, channel, 0.0) * 255.0;
            distance.worst = std::max(distance.worst, std::abs(stored[pixel][channel] - expected));
            distance.changed += std::abs(int{stored[pixel][channel]} - int{picture[pixel][channel]}) > 1 ? 1U : 0U;
        }
    }
    return distance;
}

// Whether a filtered code lies where a rounding error could pick the strength beside its own.
[[nodiscard]] bool BetweenStrengths(double code)
{
    const auto entry = code * 255.0;
    return std::abs(entry - std::floor(entry) - 0.5) < 0.02;
}

[[nodiscard]] double LayerError(const Rgba8& stored, const Codes& codes, const Layer& layer)
{
    // At the edge between two alphas either may be stored, and the color then belongs to that one.
    const auto alpha = stored[3] / 255.0;
    auto worst = std::abs(alpha - layer.alpha) * 255.0 > 1.01 ? 255.0 : 0.0;
    for (std::size_t channel = 0; channel < 3; ++channel)
        worst = std::max(worst, std::abs(stored[channel] -
            std::clamp(layer.grain[channel] + codes[channel] * alpha, 0.0, 1.0) * 255.0));
    return worst;
}

// The grain alone, as a layer over the enlarged smooth picture.
[[nodiscard]] Distance FromLayer(const TestSheet& sheet, const Image& stored)
{
    Distance distance;
    for (std::size_t pixel = 0; pixel < stored.size(); ++pixel)
    {
        const auto codes = EnlargedCodes(pixel);
        distance.changed += stored[pixel] != Rgba8{} ? 1U : 0U;
        if (std::ranges::any_of(codes, BetweenStrengths)) continue;
        distance.worst = std::max(distance.worst, LayerError(stored[pixel], codes, LayerOf(sheet, codes, pixel)));
        if (std::ranges::min(codes) < 0.99 * std::ranges::max(codes)) continue;
        ++distance.shown;
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto shown = stored[pixel][channel] / 255.0 + codes[channel] * (1.0 - stored[pixel][3] / 255.0);
            distance.worstShown = std::max(distance.worstShown,
                255.0 * std::abs(std::min(shown, 1.0) - sheet.Grained(codes[channel], pixel, channel, 0.0)));
        }
    }
    return distance;
}

[[nodiscard]] bool Empty(const Image& image)
{
    return std::ranges::all_of(image, [](const Rgba8& pixel) { return pixel == Rgba8{}; });
}

HRESULT STDMETHODCALLTYPE PresentNothing(IDXGISwapChain*, UINT, UINT) noexcept { return S_OK; }

// SDR mode on a chain of the game's own format, whose Present and ResizeBuffers run through our hooks, with the
// settings that leave every shader to the game.
struct UpscaledFixture : SharedPresentationContextFixture
{
    const TestSheet& sheet;
    PresentationWindow gameWindow;
    ComPtr<IDXGISwapChain1> gameChain;
    Texture backBuffer;
    // The upscaler's own full-size texture.
    Texture work;
    SwapChainRecord& chainRecord{g_swapChains.front()};

    UpscaledFixture(Device& source, const TestSheet& grainSheet) :
        SharedPresentationContextFixture(source), sheet(grainSheet)
    {
        BindHud();
        // Only HDR has the facade.
        g_presentation.applicationFacadeChain = nullptr;
        g_presentation.width = kPictureWidth;
        g_presentation.height = kPictureHeight;
        PluginConfiguration configuration{};
        configuration.sdrSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
        configuration.sdrSettings.localToneMapping.enabled = false;
        configuration.sdrSettings.filmGrain = true;
        configuration.interfaceSettings.dithering = false;
        InitializeLiveSettings(configuration);
        SetSdrModeActive(true);
        FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
        SetNativeLutObserverStatus(NativeLutObserverStatus::ready);
        gameChain = CreatePresentationChain(device, gameWindow.handle, kPictureWidth, kPictureHeight);
        CheckHresult(gameChain->ResizeBuffers(0, kPictureWidth, kPictureHeight, DXGI_FORMAT_R8G8B8A8_UNORM, 0),
            "Give the game's chain 8 bits");
        backBuffer = GetPresentationBuffer(device, *gameChain.Get());
        work = CreateSizedTexture(*device.device.Get(), {kPictureWidth, kPictureHeight, DXGI_FORMAT_R8G8B8A8_UNORM,
            D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS});
        FO4HDR_WARP_CHECK(chainRecord.identity.Publish(gameChain.Get(), 1));
        auto** const table = *reinterpret_cast<void***>(gameChain.Get());
        chainRecord.nextPresent = &PresentNothing;
        chainRecord.nextResizeBuffers = reinterpret_cast<ResizeBuffers>(table[kSwapChainResizeBuffers]);
        chainRecord.ownsRendererClaim = true;
        Present();
    }
    ~UpscaledFixture()
    {
        (void)chainRecord.identity.Retire(gameChain.Get(), 1);
        chainRecord.nextPresent = nullptr;
        chainRecord.nextResizeBuffers = nullptr;
        chainRecord.ownsRendererClaim = false;
        SetSdrModeActive(false);
        ResetUpscaledGrain();
        ResetFilmGrainResources();
        SetNativeLutObserverStatus(NativeLutObserverStatus::unavailable);
        ResetShaderRegistry();
        g_activeDithering = true;
    }
    UpscaledFixture(const UpscaledFixture&) = delete;
    UpscaledFixture& operator=(const UpscaledFixture&) = delete;

    // Ends the frame, and gives the next one the test's grain at a place and strength it can tell.
    void Present()
    {
        CheckHresult(HookPresent(gameChain.Get(), 0, 0), "Present a frame of the game's chain");
        if (!g_filmGrain.sheet || !g_sdrModeActive.load()) return;
        g_filmGrain.sheet = sheet.srv;
        g_filmGrain.offset = kOffset;
        g_filmGrain.scale = kScale;
        FO4HDR_WARP_CHECK(PublishReplacementSettings(device.context.Get(), g_activeSettings, g_settingsGeneration));
    }

    void DrawPass(RenoDxShaderPass pass, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& region = kDrawn)
    {
        ResetShaderRegistry();
        auto* game = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &game);
        device.context->PSSetShader(game, nullptr, 0);
        device.context->RSSetViewports(1, &region);
        device.context->OMSetRenderTargets(1, &target, nullptr);
        device.context->Draw(3, 0);
    }

    // The engine's LUT pass, after which nothing averages frames if the picture is settled. True when it added
    // the grain itself.
    bool DrawLut(bool settled = false)
    {
        NativeLutObservation observation{};
        observation.pictureSettled = observation.settledInPlay = settled;
        const NativeLutScope scope(observation);
        DrawPass(RenoDxShaderPass::lut, backBuffer.rtv.Get());
        ComPtr<ID3D11PixelShader> bound;
        device.context->PSGetShader(&bound, nullptr, nullptr);
        return bound.Get() == g_replacements.lutGrain.Get();
    }

    // doodlum's Upscaling after the game's image-space effects: the picture out of the back buffer, and the
    // upscaled one back into it. It may leave its texture bound for writing.
    Image CopyBack(const Image& upscaled)
    {
        auto& context = *device.context.Get();
        context.OMSetRenderTargets(0, nullptr, nullptr);
        context.CopyResource(work.texture.Get(), backBuffer.texture.Get());
        context.UpdateSubresource(work.texture.Get(), 0, nullptr, upscaled.data(), kPictureWidth * sizeof(Rgba8), 0);
        context.CSSetUnorderedAccessViews(0, 1, work.uav.GetAddressOf(), nullptr);
        context.CopyResource(backBuffer.texture.Get(), work.texture.Get());
        return ReadTexturePixels<Rgba8>(device, backBuffer);
    }

    // Upscaling Custom there: it takes the drawn part and clears the back buffer for the UI.
    Image ClearForUi(const std::array<FLOAT, 4>& color = kTransparent)
    {
        auto& context = *device.context.Get();
        static const auto drawn = SmallPicture();
        context.UpdateSubresource(backBuffer.texture.Get(), 0, &kSmall, drawn.data(), kSmallWidth * sizeof(Rgba8), 0);
        context.OMSetRenderTargets(0, nullptr, nullptr);
        context.CopySubresourceRegion(work.texture.Get(), 0, 0, 0, 0, backBuffer.texture.Get(), 0, &kSmall);
        context.ClearRenderTargetView(backBuffer.rtv.Get(), color.data());
        return ReadTexturePixels<Rgba8>(device, backBuffer);
    }
};

// Every binding that the layer's draw borrows.
[[nodiscard]] auto Bindings(ID3D11DeviceContext& context)
{
    ComPtr<ID3D11ShaderResourceView> table, grain, first;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11UnorderedAccessView> written;
    ComPtr<ID3D11RenderTargetView> target;
    std::array<FLOAT, 4> factors{};
    UINT mask{}, reference{}, count{1};
    D3D11_VIEWPORT viewport{};
    context.PSGetShaderResources(kProductionOperatorLutSlot, 1, &table);
    context.PSGetShaderResources(kFilmGrainSlot, 1, &grain);
    context.PSGetShaderResources(0, 1, &first);
    context.PSGetSamplers(kProductionOperatorSamplerSlot, 1, &sampler);
    context.PSGetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants);
    context.PSGetShader(&pixel, nullptr, nullptr);
    context.VSGetShader(&vertex, nullptr, nullptr);
    context.OMGetBlendState(&blend, factors.data(), &mask);
    context.OMGetDepthStencilState(&depth, &reference);
    context.OMGetRenderTargets(1, &target, nullptr);
    context.RSGetState(&rasterizer);
    context.RSGetViewports(&count, &viewport);
    context.CSGetUnorderedAccessViews(0, 1, &written);
    return std::tuple{table.Get(), grain.Get(), first.Get(), sampler.Get(), constants.Get(), pixel.Get(), vertex.Get(),
        blend.Get(), depth.Get(), rasterizer.Get(), written.Get(), target.Get(), mask, viewport.Width, viewport.Height};
}

// Binds something of the game's at every slot that the layer borrows.
void BindGame(UpscaledFixture& fixture, ID3D11SamplerState* sampler)
{
    auto& context = *fixture.device.context.Get();
    auto* const view = fixture.proxy.srv.Get();
    for (const UINT slot : {0U, kProductionOperatorLutSlot, kFilmGrainSlot}) context.PSSetShaderResources(slot, 1, &view);
    context.PSSetSamplers(kProductionOperatorSamplerSlot, 1, &sampler);
    context.PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, fixture.hudConstants.GetAddressOf());
}

// A picture that doodlum's Upscaling copies back gets each pixel's own grain, once, and the game's bindings stay.
void CheckCopies(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    const auto sampler = CreateClampPointSampler(*fixture.device.device.Get());
    FO4HDR_WARP_CHECK(!fixture.DrawLut());
    BindGame(fixture, sampler.Get());
    // The copy's own changes: no target, and the upscaler's texture bound for writing.
    fixture.device.context->OMSetRenderTargets(0, nullptr, nullptr);
    fixture.device.context->CSSetUnorderedAccessViews(0, 1, fixture.work.uav.GetAddressOf(), nullptr);
    const auto before = Bindings(*fixture.device.context.Get());
    const auto stored = fixture.CopyBack(picture);
    FO4HDR_WARP_CHECK(Bindings(*fixture.device.context.Get()) == before);
    const auto distance = FromGrained(fixture.sheet, stored, picture);
    std::cout << "film grain after an upscaler's copy: largest error " << distance.worst << " codes, changed "
              << distance.changed << " of " << stored.size() * 3U << '\n';
    FO4HDR_WARP_CHECK(distance.worst < 0.51 && distance.changed > stored.size());
    // A second copy in the frame brings no more.
    FO4HDR_WARP_CHECK(fixture.CopyBack(picture) == picture);
    fixture.Present();
}

// Upscaling Custom's settings file, which it saves with a byte order mark.
void WriteSettings(const std::filesystem::path& settings, std::string_view keys)
{
    std::ofstream(settings, std::ios::trunc) << "\xEF\xBB\xBF[Settings]\niQualityMode = 1\n" << keys;
}

// The cleared back buffer of the first frame that does, or does not, take grain, within the time that a change of
// the settings file may need.
[[nodiscard]] Image ClearedOnce(UpscaledFixture& fixture, bool grain)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    for (;;)
    {
        FO4HDR_WARP_CHECK(!fixture.DrawLut());
        auto stored = fixture.ClearForUi();
        fixture.Present();
        if (Empty(stored) != grain || std::chrono::steady_clock::now() > deadline) return stored;
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
}

// The buffer stays clear until the settings file has been read, and while that turns frame generation on.
void CheckFrameGeneration(UpscaledFixture& fixture, const std::filesystem::path& settings)
{
    WriteSettings(settings, "iFrameGenerationMode = 1\n");
    for (int frame = 0; frame < 10; ++frame)
    {
        FO4HDR_WARP_CHECK(!fixture.DrawLut() && Empty(fixture.ClearForUi()));
        fixture.Present();
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    for (const auto* on : {"iFrameGenerationMode = 1\n", "iFrameGenerationMode = 0\nbDynamicMFGEnabled = 1\n"})
    {
        WriteSettings(settings, on);
        FO4HDR_WARP_CHECK(Empty(ClearedOnce(fixture, false)));
        WriteSettings(settings, "iFrameGenerationMode = 0\n");
        FO4HDR_WARP_CHECK(!Empty(ClearedOnce(fixture, true)));
    }
}

// Upscaling Custom's cleared back buffer takes the grain as a layer that its blend lays over its own picture.
void CheckLayer(UpscaledFixture& fixture)
{
    const auto distance = FromLayer(fixture.sheet, ClearedOnce(fixture, true));
    std::cout << "film grain in a cleared UI layer: largest error " << distance.worst << " codes, in "
              << distance.changed << " of " << kPicturePixels << " pixels\n";
    std::cout << "over the upscaler's picture: largest error " << distance.worstShown << " codes in " << distance.shown
              << " grays\n";
    FO4HDR_WARP_CHECK(distance.worst < 0.52 && distance.changed > kPicturePixels * 3U / 4U);
    FO4HDR_WARP_CHECK(distance.worstShown < 0.75 && distance.shown > 400U);
    // The mod may lend the LUT pass a target that is smaller than the game's viewport.
    const auto lent = CreateSizedTexture(*fixture.device.device.Get(),
        {kSmallWidth, kSmallHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET});
    fixture.DrawPass(RenoDxShaderPass::lut, lent.rtv.Get(), kWhole);
    FO4HDR_WARP_CHECK(FromLayer(fixture.sheet, fixture.ClearForUi()).worst < 0.52);
    fixture.Present();
    // Nor does the layer go onto a target that is cleared to a color, or that holds no picture yet.
    FO4HDR_WARP_CHECK(!fixture.DrawLut());
    const auto black = fixture.ClearForUi({0, 0, 0, 1});
    FO4HDR_WARP_CHECK(std::ranges::all_of(black, [](const Rgba8& pixel) { return pixel == Rgba8{0, 0, 0, 255}; }));
    fixture.Present();
    FO4HDR_WARP_CHECK(Empty(fixture.ClearForUi()));
    fixture.Present();
}

// The grain waits for the upscaler only where neither temporal AA nor the LUT pass has added it, and the LUT pass
// leaves it to an upscaler that took the last picture.
void CheckTurns(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    const auto grained = [&] { return fixture.CopyBack(picture) != picture; };
    for (const auto pass : {RenoDxShaderPass::taa, RenoDxShaderPass::taa2})
    {
        FO4HDR_WARP_CHECK(!fixture.DrawLut());
        fixture.DrawPass(pass, fixture.backBuffer.rtv.Get());
        FO4HDR_WARP_CHECK(!grained());
        fixture.Present();
    }
    fixture.Present();
    // What is copied or cleared before the LUT pass is no upscaler's picture.
    FO4HDR_WARP_CHECK(!grained() && Empty(fixture.ClearForUi()));
    FO4HDR_WARP_CHECK(fixture.DrawLut(true));
    fixture.Present();
    FO4HDR_WARP_CHECK(fixture.DrawLut(true) && !grained());
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut(true) && grained());
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut(true) && grained());
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut(true));
    fixture.Present();
    FO4HDR_WARP_CHECK(fixture.DrawLut(true));
    fixture.Present();
}

// What leaves an upscaler's copy as it is.
void CheckLeftAlone(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    const auto kept = [&](auto&& change, auto&& restore) {
        FO4HDR_WARP_CHECK(!fixture.DrawLut());
        change();
        const bool same = fixture.CopyBack(picture) == picture;
        restore();
        fixture.Present();
        return same;
    };
    const auto nothing = [] {};
    FO4HDR_WARP_CHECK(!kept(nothing, nothing));
    auto* const context = fixture.device.context.Get();
    // Another thread's copy, a predicate, and a query that counts the frame's work.
    FO4HDR_WARP_CHECK(!fixture.DrawLut());
    std::thread([&] { context->CopyResource(fixture.backBuffer.texture.Get(), fixture.work.texture.Get()); }).join();
    FO4HDR_WARP_CHECK(fixture.CopyBack(picture) != picture);
    fixture.Present();
    ComPtr<ID3D11Predicate> predicate;
    constexpr D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    CheckHresult(fixture.device.device->CreatePredicate(&occlusion, &predicate), "Create a predicate");
    context->Begin(predicate.Get());
    context->End(predicate.Get());
    FO4HDR_WARP_CHECK(kept([&] { context->SetPredication(predicate.Get(), TRUE); },
        [&] { context->SetPredication(nullptr, FALSE); }));
    // A loading screen, which the frame's first bind would end, ENB, HDR, and the switch itself.
    FO4HDR_WARP_CHECK(!fixture.DrawLut());
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && fixture.CopyBack(picture) == picture);
    g_gameplayReadyApplied = true;
    fixture.Present();
    g_evidence.enbDetected = true;
    FO4HDR_WARP_CHECK(kept(nothing, nothing));
    g_evidence.enbDetected = false;
    g_sdrModeActive = false;
    fixture.Present();
    g_sdrModeActive = true;
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && fixture.CopyBack(picture) == picture);
    fixture.Present();
    g_activeSettings.filmGrain = false;
    fixture.Present();
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet && !fixture.DrawLut() && fixture.CopyBack(picture) == picture);
    g_activeSettings.filmGrain = true;
    fixture.Present();
    FO4HDR_WARP_CHECK(!kept(nothing, nothing));
}

// The layer holds the back buffer only until the game resizes it, and follows the new one.
void CheckResize(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && fixture.CopyBack(picture) != picture);
    fixture.device.context->OMSetRenderTargets(0, nullptr, nullptr);
    fixture.backBuffer = {};
    CheckHresult(HookResizeBuffers(fixture.gameChain.Get(), 0, kPictureWidth, kPictureHeight,
        DXGI_FORMAT_R8G8B8A8_UNORM, 0), "Resize the game's chain after the layer drew on it");
    fixture.backBuffer = GetPresentationBuffer(fixture.device, *fixture.gameChain.Get());
    fixture.Present();
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut());
    const auto distance = FromGrained(fixture.sheet, fixture.CopyBack(picture), picture);
    FO4HDR_WARP_CHECK(distance.worst < 0.51 && distance.changed > picture.size());
    fixture.Present();
}

HRESULT STDMETHODCALLTYPE FailPixelShader(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*,
    ID3D11PixelShader** shader) noexcept
{
    if (shader != nullptr) *shader = nullptr;
    return E_OUTOFMEMORY;
}

// A device that refuses the program is not asked again until the grain is turned on anew.
void CheckRefusal(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    ResetUpscaledGrain();
    {
        const FailingDeviceCreation failure(
            fixture.device.device.Get(), kDeviceCreatePixelShader, reinterpret_cast<void*>(&FailPixelShader));
        fixture.Present();
    }
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && fixture.CopyBack(picture) == picture);
    ResetUpscaledGrain();
    fixture.Present();
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && fixture.CopyBack(picture) != picture);
    fixture.Present();
}

// The game's folder as an upscaler's settings file and module see it, for the scope's lifetime.
class GameFolder
{
public:
    GameFolder() : previous_(std::filesystem::current_path()), folder_(std::filesystem::temp_directory_path() /
        ("fo4isotope-upscaled-grain-" + std::to_string(GetCurrentProcessId())))
    {
        std::filesystem::create_directories(Settings().parent_path());
        std::filesystem::current_path(folder_);
    }
    ~GameFolder()
    {
        if (upscaler_ != nullptr) FreeLibrary(upscaler_);
        std::error_code ignored;
        std::filesystem::current_path(previous_, ignored);
        std::filesystem::remove_all(folder_, ignored);
    }
    GameFolder(const GameFolder&) = delete;
    GameFolder& operator=(const GameFolder&) = delete;

    [[nodiscard]] std::filesystem::path Settings() const { return folder_ / "Data/MCM/Settings/Upscaling.ini"; }

    // Any small library under the name that both upscalers have.
    void LoadUpscaler()
    {
        std::array<wchar_t, MAX_PATH> system{};
        FO4HDR_WARP_CHECK(GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size())) != 0);
        const auto library = folder_ / "Upscaling.dll";
        std::filesystem::copy_file(std::filesystem::path(system.data()) / "version.dll", library);
        upscaler_ = LoadLibraryW(library.c_str());
        FO4HDR_WARP_CHECK(upscaler_ != nullptr);
    }

private:
    std::filesystem::path previous_, folder_;
    HMODULE upscaler_{};
};

// With HDR off in the INI, a context takes the hooks for copies and clears for the upscaler's sake.
void CheckHooksWithHdrOff()
{
    auto device = CreateDevice(false);
    PresentationContextFixture fixture(device);
    g_configuration.productionRequested = false;
    FO4HDR_WARP_CHECK(InstallContextShadow(device.context.Get()));
    fixture.record = FindContext(device.context.Get());
    FO4HDR_WARP_CHECK(fixture.record != nullptr);
    const auto& shadow = fixture.record->shadow;
    FO4HDR_WARP_CHECK(shadow[kContextCopyResource] == reinterpret_cast<void*>(&HookCopyResource));
    FO4HDR_WARP_CHECK(shadow[kContextClearRenderTargetView] == reinterpret_cast<void*>(&HookClearRenderTargetView));
}

// SDR mode after a failed attempt at HDR has the hooks for copies and clears without either upscaler. The LUT pass
// then adds the grain wherever it may, and no copy or clear takes any.
void CheckWithoutUpscaler(UpscaledFixture& fixture)
{
    static const auto picture = UpscaledPicture();
    fixture.Present();
    for (const bool settled : {false, true, true})
    {
        FO4HDR_WARP_CHECK(fixture.DrawLut(settled) == settled);
        FO4HDR_WARP_CHECK(fixture.CopyBack(picture) == picture);
        fixture.Present();
    }
    FO4HDR_WARP_CHECK(!fixture.DrawLut() && Empty(fixture.ClearForUi()));
    fixture.Present();
}

}  // namespace

void VerifyUpscaledGrain(Device& device)
{
    const TestSheet sheet(*device.device.Get());
    UpscaledFixture fixture(device, sheet);
    GameFolder folder;
    CheckWithoutUpscaler(fixture);
    folder.LoadUpscaler();
    fixture.Present();
    CheckCopies(fixture);
    CheckFrameGeneration(fixture, folder.Settings());
    CheckLayer(fixture);
    CheckTurns(fixture);
    CheckLeftAlone(fixture);
    CheckResize(fixture);
    CheckRefusal(fixture);
    CheckHooksWithHdrOff();
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
