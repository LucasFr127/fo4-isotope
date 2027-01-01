// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingDrawFixture.hpp"
#include "VanillaSettings.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"
#include "reference/HalationReference.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"

#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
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
    const auto tiles =
        static_cast<std::ptrdiff_t>(description.Width) * (description.Height - kLocalToneMappingFrameRows);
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
// viewport away from the corner and the switch turned off each leave the draw without the stage,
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

// SDR mode with the stage on, for as long as it lives.
struct SdrMode
{
    explicit SdrMode(Device& device)
    {
        SetSdrModeActive(true);
        g_activeSettings = VanillaSdrSettings();
        g_activeSettings.localToneMapping = DrawStageSettings();
        FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    }
    ~SdrMode() { SetSdrModeActive(false); }
    SdrMode(const SdrMode&) = delete;
    SdrMode& operator=(const SdrMode&) = delete;
};

// In SDR mode the tone map's substitution draw runs the stage as the HDR draw does, and
// returns every borrowed slot.
void VerifyLocalToneMappingSdrDraw(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    const SdrMode mode(device);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    FO4HDR_WARP_CHECK(StatusIs(kActive));
    CheckDrawCoefficients(fixture, DrawGains(FullReach(DrawBase()), true));
    fixture.CheckSentinels();
}

// Under dynamic resolution the tone map draws a region from the screen's top-left corner, here its left half, whose
// viewport ends within a pixel. That draw already runs the stage, on images of the region's whole pixels, leaving out
// the brighter ones past them; the coefficients past the region repeat its edge. The reach is the one this frame
// measures, not the full one of images that hold none yet. A full-screen draw goes back the same way.
void VerifyLocalToneMappingReducedRegion(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    // This display keeps the pull-downs, so the full reach shows in the gains.
    g_activeSettings.displayPeakNits = 400.0;
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    D3D11_VIEWPORT screen{};
    UINT viewports = 1;
    device.context->RSGetViewports(&viewports, &screen);
    constexpr unsigned kRegion = kWidth / 2;
    constexpr LocalToneMappingExtent kHalf{kRegion, kHeight};
    const auto game = SceneGame(1.0F);
    const auto measured = [&game](unsigned width) {
        return DrawGains(MeasuredReach(DrawBase(width), kDrawSettings, &game), false, 0.0, width);
    };
    auto half = screen;
    half.Width = kRegion + 0.67F;
    device.context->RSSetViewports(1, &half);
    FO4HDR_WARP_CHECK(fixture.DrawBound() && StatusIs(kActive));
    FO4HDR_WARP_CHECK(g_localToneMapping.region == kHalf);
    fixture.CheckSentinels();
    const auto region = measured(kRegion);
    CheckDrawCoefficients(fixture, region, kRegion);
    // The model's gains over the whole screen differ there, so the brighter pixels stayed out.
    const auto screenGains = measured(kWidth);
    FO4HDR_WARP_CHECK(LargestChange(region, {screenGains.begin(), screenGains.begin() + kRegion}) > 0.1);
    const auto fit = ReadTexels<std::array<float, 2>>(
        *device.context.Get(), g_localToneMapping.coefficients.texture.Get(), {kRegion + 1, kHeight});
    FO4HDR_WARP_CHECK(fit[kRegion] == fit[kRegion - 1]);
    // Present commits every frame, and the images keep the region the draws keep asking for.
    const auto images = g_localToneMapping.coefficients.texture;
    for (int frame = 0; frame < 3; ++frame)
    {
        fixture.Commit();
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(fixture.DrawBound() && StatusIs(kActive));
        FO4HDR_WARP_CHECK(g_localToneMapping.coefficients.texture == images);
    }

    device.context->RSSetViewports(1, &screen);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, screenGains);
    FO4HDR_WARP_CHECK(LargestChange(screenGains, DrawGains(FullReach(DrawBase()))) > 0.1);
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
// guide block, a glint brighter than Halation counts and the Pip-Boy's screen.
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
    constexpr std::array<Patch, 4> kPatches{{{9, 40, 14, 17, {9.0F, 4.0F, 1.0F, 1.0F}, kPlainTag},
        {31, 101, 2, 2, {3.0F, 5.0F, 6.0F, 1.0F}, kPlainTag},
        {50, 150, 1, 1, {900.0F, 700.0F, 300.0F, 1.0F}, kPlainTag},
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
    const auto expected = HalationBlurred(picture, HalationGathered(picture, film, gains),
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
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    g_gameplayReadyApplied = true;
    FO4HDR_WARP_CHECK(fixture.DrawLit() && LightIsGrey(fixture, kRegion));
    fixture.CheckSentinels();
    SetSdrModeActive(false);
}

// The shadow exposure's reach, the darkness it comes from, the stops held back and the exposure they move with.
using ShadowRows = std::array<float, kLocalToneMappingFrameRows>;

[[nodiscard]] D3D11_BOX ShadowBox()
{
    D3D11_TEXTURE2D_DESC description{};
    g_localToneMapping.brackets.texture->GetDesc(&description);
    return {0, description.Height - kLocalToneMappingFrameRows, 0, 1, description.Height, 1};
}

[[nodiscard]] ShadowRows ReadShadowRows(Device& device)
{
    D3D11_TEXTURE2D_DESC description{};
    g_localToneMapping.brackets.texture->GetDesc(&description);
    const auto texels = ReadTexels<float>(*device.context.Get(), g_localToneMapping.brackets.texture.Get(),
        {description.Width, description.Height});
    ShadowRows rows{};
    for (std::size_t row = 0; row < rows.size(); ++row)
        rows[row] = texels[(ShadowBox().top + row) * description.Width];
    return rows;
}

// While the game's exposure still adapts, the shadow exposure is on its way as well. In the first frame of another
// region, here one with fewer rows of tiles above its values, it goes on from there by the time since the last frame,
// rather than to where it is heading.
void VerifyShadowReachGoesOn(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    SetHalation(true);
    DrawHookedPicture(fixture, MakeHookedPicture({64U, 1440U}, GameExposure(1.0F)));
    const ShadowRows between{0.5F, 1.0F, 0.5F, ReadShadowRows(device)[3]};
    const auto box = ShadowBox();
    device.context->UpdateSubresource(
        g_localToneMapping.brackets.texture.Get(), 0, &box, between.data(), sizeof(float), 0);
    const auto last = g_localToneMapping.measuredCounter;
    const D3D11_VIEWPORT upscaled{0.0F, 0.0F, 42.0F, 960.0F, 0.0F, 1.0F};
    device.context->RSSetViewports(1, &upscaled);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBoth() && ShadowBox().top < box.top);
    const auto kept = ReadShadowRows(device);
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const double seconds =
        static_cast<double>(g_localToneMapping.measuredCounter - last) / static_cast<double>(frequency.QuadPart);
    const double moved = 1.0 - std::exp(-seconds / 0.25);
    // Where both are heading in this region.
    RestartLocalToneMappingReach();
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBoth());
    const auto settled = ReadShadowRows(device);
    FO4HDR_WARP_CHECK(std::abs(settled[1] - between[1]) > 0.3F && std::abs(settled[2] - between[2]) > 0.3F);
    FO4HDR_WARP_CHECK(std::abs(kept[1] - std::lerp(between[1], settled[1], moved)) < 1.0e-3);
    FO4HDR_WARP_CHECK(std::abs(kept[2] - between[2]) <= moved * std::abs(settled[2] - between[2]) + 1.0e-3);
    FO4HDR_WARP_CHECK(std::abs(kept[0] - std::max(kept[1] - kept[2], 0.0F)) < 1.0e-4F);
}

// Images refused for another region leave the draw without the stage, and no later frame tries again.
void VerifyRegionRefused(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindSentinels();
    const D3D11_VIEWPORT half{0.0F, 0.0F, kWidth / 2.0F, kHeight, 0.0F, 1.0F};
    device.context->RSSetViewports(1, &half);
    const FailingDeviceCreation failure(
        device.device.Get(), kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
    const auto before = g_refusedTextures.load();
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    const auto refused = g_refusedTextures.load();
    FO4HDR_WARP_CHECK(refused > before);
    fixture.CheckSentinels();
    for (int frame = 0; frame < 2; ++frame)
    {
        fixture.Commit();
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(StatusIs(kLocalToneMappingFailedStatus.text) && fixture.DrawUnbound());
    }
    FO4HDR_WARP_CHECK(g_refusedTextures.load() == refused);
}

// No frame goes without either stage where the picture's size changes.
void VerifyHalationAtNewRegion(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    SetHalation(true);
    fixture.Commit();
    fixture.BindToneMap();
    fixture.BindScene(fixture.greyScene.srv.Get());
    for (const unsigned width : {kWidth, kWidth / 2, kWidth})
    {
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(width), kHeight, 0.0F, 1.0F};
        device.context->RSSetViewports(1, &viewport);
        FO4HDR_WARP_CHECK(fixture.DrawBoth() && LightIsGrey(fixture, width));
        fixture.NextFrame();
    }
}

// A menu that pauses an upscaler brings back the whole scene with its guide block. Both stages have their images at
// once, and the programs are the ones that Present made at the start.
void VerifyProgramsStay(Device& device)
{
    constexpr LocalToneMappingExtent kScene{64U, 1440U};
    constexpr LocalToneMappingExtent kUpscaled{42U, 960U};
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = settings.halation = true;
    const auto takes = [&](LocalToneMappingExtent region, UINT block) {
        return ResizeLocalToneMapping(settings, region) && g_localToneMapping.block == block &&
            g_localToneMapping.halation.light.srv != nullptr;
    };
    ResetLocalToneMappingResources();
    CommitLocalToneMappingAtEndPresent(gpu, settings, kScene, 1);
    const auto start = g_localToneMapping;
    FO4HDR_WARP_CHECK(takes(kUpscaled, 3U));
    const auto programs = g_localToneMapping.programs;
    FO4HDR_WARP_CHECK(takes(kScene, 4U) && g_localToneMapping.programs == programs);
    const auto& menu = g_localToneMapping;
    FO4HDR_WARP_CHECK(menu.prepare == start.prepare && menu.measure == start.measure &&
        menu.halation.guide == start.halation.guide && menu.halation.gather == start.halation.gather);
    g_localToneMapping = saved;
}

// By day, Halation that only the night uses runs for no draw, but its images take the region the tone map draws.
void VerifyHalationWaitsAtRegion(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    constexpr LocalToneMappingExtent kHalf{kWidth / 2, kHeight};
    g_activeSettings.localToneMapping.enabled = g_activeSettings.halation = false;
    g_outdoorSettings[1].halation = true;
    fixture.Commit();
    fixture.BindToneMap();
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kHalf[0]), static_cast<float>(kHalf[1]), 0.0F, 1.0F};
    device.context->RSSetViewports(1, &viewport);
    for (int frame = 0; frame < 2; ++frame)
    {
        FO4HDR_WARP_CHECK(fixture.DrawUnbound());
        fixture.Commit();
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(g_localToneMapping.region == kHalf && g_localToneMapping.halation.light.srv);
    }
    // At dusk it runs in the first frame.
    SetHalation(true);
    FO4HDR_WARP_CHECK(fixture.DrawLit());
    g_outdoorSettings = {};
}

// Halation's images refused, Local Tone Mapping keeps its own, also where Halation wants another guide block, and
// the switch tries again, even where the images were refused for switching it off as well.
void VerifyHalationCreationFailure(Device& device, UINT rows)
{
    const Extent scene{64, rows};
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = true;
    ResetLocalToneMappingResources();
    CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 1);
    settings.halation = true;
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        const auto before = g_refusedTextures.load();
        CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 2);
        const auto refused = g_refusedTextures.load();
        FO4HDR_WARP_CHECK(refused > before);
        FO4HDR_WARP_CHECK(!g_localToneMapping.halation.light.srv && !g_localToneMapping.halation.guide);
        FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(gpu, scene) && StatusIs(kLocalToneMappingWaitingStatus.text));
        CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 3);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() == refused);
        FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(gpu, scene) && StatusIs(kLocalToneMappingWaitingStatus.text));
    }
    settings.halation = false;
    CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 4);
    settings.halation = true;
    CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 5);
    FO4HDR_WARP_CHECK(g_localToneMapping.halation.light.srv != nullptr);
    FO4HDR_WARP_CHECK(g_localToneMapping.block == LocalToneMappingBlock(rows));
    g_localToneMapping.halation = {.wanted = true};
    settings.halation = false;
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 6);
    }
    settings.halation = true;
    CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 7);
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

// A scene of the game's in FP16, with its average of every 4 by 4 pixels. The scene's shape is
// MakeHookedPicture's, so some blocks hold the Pip-Boy's screen, whole or in part.
struct AveragedFrame
{
    using Halves = std::array<std::uint16_t, 4>;

    LocalToneMappingDrawFixture& fixture;
    Extent size;
    DXGI_FORMAT format;
    Extent averages{size[0] / kSceneAverageBlock, size[1] / kSceneAverageBlock};
    HalationPicture picture{MakeHookedPicture(size, GameExposure(1.0F))};
    std::vector<Halves> pixels;
    std::vector<Halves> means{std::size_t{averages[0]} * averages[1]};
    ComPtr<ID3D11PixelShader> averageShader, brightShader;
    Texture scene, tag, target, average, bloom;

    explicit AveragedFrame(LocalToneMappingDrawFixture& value, Extent extent = {64U, 1440U},
        DXGI_FORMAT averageFormat = DXGI_FORMAT_R16G16B16A16_FLOAT) :
        fixture(value), size(extent), format(averageFormat)
    {
        auto& gpu = *fixture.device.device.Get();
        for (const auto& color : picture.pixels)
            pixels.push_back({FloatToBinary16(color.red), FloatToBinary16(color.green), FloatToBinary16(color.blue),
                FloatToBinary16(1.0F)});
        Average();
        const D3D11_SUBRESOURCE_DATA pixelData{pixels.data(), size[0] * sizeof(Halves), 0};
        const D3D11_SUBRESOURCE_DATA tagData{picture.tags.data(), size[0] * sizeof(std::uint32_t), 0};
        scene = CreateSizedTexture(gpu, {size[0], size[1], DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_SHADER_RESOURCE, &pixelData});
        tag = CreateSizedTexture(gpu,
            {size[0], size[1], DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tagData});
        target = CreateSizedTexture(gpu, {size[0], size[1], DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
        average = Image(averages, format);
        bloom = Image(averages, DXGI_FORMAT_R16G16B16A16_FLOAT);
        averageShader = GameShader(RenoDxShaderPass::sceneDownsample);
        brightShader = GameShader(RenoDxShaderPass::bloomBright);
        g_presentation.width = size[0];
        g_presentation.height = size[1];
        Commit();
        FO4HDR_WARP_CHECK(g_localToneMapping.block % kSceneAverageBlock == 0U && g_localToneMapping.prepareAverage);
        picture.block = g_localToneMapping.block;
    }

    // As the game's shader does it: a mean of four samples between four pixels each, of which one that is no number
    // counts as no light.
    void Average()
    {
        for (std::size_t block = 0; block < means.size(); ++block)
        {
            std::array<float, 3> sum{};
            for (std::size_t sample = 0; sample < 4U; ++sample)
            {
                const std::size_t row = 4U * (block / averages[0]) + 2U * (sample / 2U);
                const std::size_t first = row * size[0] + 4U * (block % averages[0]) + 2U * (sample % 2U);
                for (std::size_t channel = 0; channel < sum.size(); ++channel)
                {
                    float light{};
                    for (const std::size_t pixel : {first, first + 1U, first + size[0], first + size[0] + 1U})
                        light += Binary16ToFloat(pixels[pixel][channel]) / 16.0F;
                    sum[channel] += std::isfinite(light) ? light : 0.0F;
                }
            }
            means[block] = {FloatToBinary16(sum[0]), FloatToBinary16(sum[1]), FloatToBinary16(sum[2]),
                FloatToBinary16(1.0F)};
        }
    }

    template <class Texel>
    void Upload(const Texture& image, const std::vector<Texel>& texels, Extent extent) const
    {
        fixture.device.context->UpdateSubresource(
            image.texture.Get(), 0, nullptr, texels.data(), extent[0] * static_cast<UINT>(sizeof(Texel)), 0);
    }

    void SetAverage(const std::vector<Halves>& texels) const
    {
        if (format != DXGI_FORMAT_R11G11B10_FLOAT) return Upload(average, texels, averages);
        std::vector<DirectX::PackedVector::XMFLOAT3PK> packed;
        for (const auto& texel : texels)
            packed.emplace_back(Binary16ToFloat(texel[0]), Binary16ToFloat(texel[1]), Binary16ToFloat(texel[2]));
        Upload(average, packed, averages);
    }

    [[nodiscard]] Texture Image(Extent extent, DXGI_FORMAT of) const
    {
        return CreateSizedTexture(*fixture.device.device.Get(),
            {extent[0], extent[1], of, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
    }

    // The average with ten times white in the texels of these blocks, which tells whether a block was read from it.
    [[nodiscard]] std::vector<Halves> Marked(std::initializer_list<std::size_t> blocks) const
    {
        auto marked = means;
        const std::size_t texels = picture.block / kSceneAverageBlock;
        const std::size_t wide = picture.Blocks()[0];
        for (const auto block : blocks)
            for (std::size_t part = 0; part < texels * texels; ++part)
                marked[(block / wide * texels + part / texels) * averages[0] + block % wide * texels + part % texels] =
                    {0x4900, 0x4900, 0x4900, 0x3C00};
        return marked;
    }

    [[nodiscard]] ComPtr<ID3D11PixelShader> GameShader(RenoDxShaderPass pass) const
    {
        auto shader = CreatePixelShader(*fixture.device.device.Get(), generated::test::kSharedUiSyntheticPs);
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, shader.GetAddressOf());
        return shader;
    }

    void Commit() const
    {
        CommitLocalToneMappingAtEndPresent(g_rendererDevice.activeDevice, g_activeSettings, size, g_frame);
        FO4HDR_WARP_CHECK(!g_localToneMapping.average.image);
    }

    // One of the game's full-screen draws. Without an index buffer it covers nothing, so its target keeps what it has.
    void DrawPass(ID3D11PixelShader* shader, const Texture& from, const Texture& to) const
    {
        auto& context = *fixture.device.context.Get();
        ID3D11ShaderResourceView* const none = nullptr;
        context.PSSetShaderResources(0, 1, &none);
        context.OMSetRenderTargets(1, to.rtv.GetAddressOf(), nullptr);
        context.PSSetShaderResources(0, 1, from.srv.GetAddressOf());
        context.PSSetShader(shader, nullptr, 0);
        context.DrawIndexed(3, 0, 0);
    }

    // The average, the bloom that reads it, and then the tone map, whose guide this returns.
    [[nodiscard]] std::vector<float> Guide(const Texture& averaged, const Texture& image, const Texture& bloomInput)
    {
        DrawPass(averageShader.Get(), averaged, image);
        DrawPass(brightShader.Get(), bloomInput, bloom);
        return ToneMapGuide();
    }

    // The same in the frame after this one.
    [[nodiscard]] std::vector<float> NextGuide()
    {
        NextFrame();
        return Guide(scene, average, average);
    }

    [[nodiscard]] std::vector<float> ToneMapGuide()
    {
        auto& context = *fixture.device.context.Get();
        fixture.BindToneMap();
        fixture.BindScene(scene.srv.Get());
        context.PSSetShaderResources(3, 1, tag.srv.GetAddressOf());
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        const D3D11_VIEWPORT viewport{
            0.0F, 0.0F, static_cast<float>(size[0]), static_cast<float>(size[1]), 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.CSSetShaderResources(4, 1, bloom.srv.GetAddressOf());
        context.Draw(3, 0);
        // Otherwise the guide would be an earlier frame's.
        FO4HDR_WARP_CHECK(g_localToneMapping.ranFrame == g_frame);
        ComPtr<ID3D11ShaderResourceView> kept;
        context.CSGetShaderResources(4, 1, &kept);
        FO4HDR_WARP_CHECK(kept.Get() == bloom.srv.Get());
        return ReadTexels<float>(context, g_localToneMapping.base.texture.Get(), picture.Blocks());
    }

    void NextFrame() const
    {
        Commit();
        fixture.NextFrame();
    }
};

// Whether a guide is the one of the pixels in every block but one, up to a share of it.
[[nodiscard]] bool GuideWithin(
    const std::vector<float>& guide, const std::vector<float>& pixels, std::size_t without, double share)
{
    for (std::size_t block = 0; block < pixels.size(); ++block)
        if (block != without && !(std::abs(double{guide[block]} / pixels[block] - 1.0) < share)) return false;
    return guide.size() == pixels.size();
}

// The guide from the game's average is the guide from the scene's pixels, at every size that takes it: a block is one
// of its texels, or four from 1920 rows, of which the last may be missing. Where a pixel is the Pip-Boy's, the pixels
// themselves count. In SDR mode, whose average has 11 bits a channel, the guide is within one of their steps.
void VerifyGuideFromAverage(Device& device, Extent size, bool sdr = false)
{
    LocalToneMappingDrawFixture fixture(device);
    std::optional<SdrMode> mode;
    if (sdr) mode.emplace(device);
    AveragedFrame frame(fixture, size, sdr ? DXGI_FORMAT_R11G11B10_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT);
    const auto pixels = frame.ToneMapGuide();

    // Two blocks whose average tells whether it was read: a plain one, and one with a pixel of the screen.
    const std::size_t plain = frame.picture.BlockOf(120U * std::size_t{frame.size[0]} + 12U);
    const auto screen = static_cast<std::size_t>(std::ranges::find(frame.picture.tags, kPipBoyTag) -
        frame.picture.tags.begin());
    const std::size_t onScreen = frame.picture.BlockOf(screen);
    frame.SetAverage(frame.Marked({plain, onScreen}));

    const auto averaged = frame.NextGuide();
    FO4HDR_WARP_CHECK(GuideWithin(averaged, pixels, plain, sdr ? 1.0 / 64.0 : 6.0e-4));
    FO4HDR_WARP_CHECK(averaged[plain] > 5.0F * pixels[plain]);
    FO4HDR_WARP_CHECK(averaged[onScreen] == pixels[onScreen]);
}

// The guide takes the average only of this scene, in this frame and whole.
void VerifyAverageRefused(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    AveragedFrame frame(fixture);
    const auto pixels = frame.ToneMapGuide();
    const auto fromPixels = [&](const std::vector<float>& guide) { return guide == pixels; };
    // Of another picture, read by the bloom from another image, or left from the frame before.
    frame.NextFrame();
    FO4HDR_WARP_CHECK(fromPixels(frame.Guide(frame.target, frame.average, frame.average)));
    frame.NextFrame();
    FO4HDR_WARP_CHECK(fromPixels(frame.Guide(frame.scene, frame.average, frame.bloom)));
    frame.NextFrame();
    frame.DrawPass(frame.averageShader.Get(), frame.scene, frame.average);
    frame.DrawPass(frame.brightShader.Get(), frame.average, frame.bloom);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fromPixels(frame.ToneMapGuide()));
    // Another size, and another format.
    for (const auto& [extent, format] : {std::pair{Extent{32U, 720U}, DXGI_FORMAT_R16G16B16A16_FLOAT},
             std::pair{frame.averages, DXGI_FORMAT_R8G8B8A8_UNORM}})
    {
        frame.NextFrame();
        const auto image = frame.Image(extent, format);
        FO4HDR_WARP_CHECK(fromPixels(frame.Guide(frame.scene, image, image)));
    }
}

// The Pip-Boy's screens of one frame: every pixel's tag, and which guide blocks hold a part of one.
struct TaggedScreens
{
    const HalationPicture& picture;
    std::vector<std::uint32_t> tags = std::vector<std::uint32_t>(picture.tags.size(), kPlainTag);
    std::vector<bool> blocks = std::vector<bool>(std::size_t{picture.Blocks()[0]} * picture.Blocks()[1]);

    // Four by three, turned by an angle round its centre, as far as it is in the picture.
    void Add(std::array<double, 2> centre, double halfWidth, double angle)
    {
        const auto reach = static_cast<int>(1.3 * halfWidth) + 1;
        const std::array first{std::max(static_cast<int>(centre[0]) - reach, 0),
            std::max(static_cast<int>(centre[1]) - reach, 0)};
        const std::array end{std::min(static_cast<int>(centre[0]) + reach, static_cast<int>(picture.size[0]) - 1),
            std::min(static_cast<int>(centre[1]) + reach, static_cast<int>(picture.size[1]) - 1)};
        for (int y = first[1]; y <= end[1]; ++y)
            for (int x = first[0]; x <= end[0]; ++x)
            {
                const double right = x - centre[0];
                const double down = y - centre[1];
                const double across = std::abs(right * std::cos(angle) + down * std::sin(angle));
                const double along = std::abs(down * std::cos(angle) - right * std::sin(angle));
                if (across > halfWidth || along > 0.75 * halfWidth) continue;
                const auto pixel = static_cast<std::size_t>(y) * picture.size[0] + static_cast<std::size_t>(x);
                tags[pixel] = kPipBoyTag;
                blocks[picture.BlockOf(pixel)] = true;
            }
    }
};

// Eight tilted screens, each somewhere else in its thread group, with a large one now and then, and a level one at each
// corner of the picture.
[[nodiscard]] TaggedScreens ScreensOf(const HalationPicture& picture, int turn)
{
    const auto [width, height] = picture.size;
    const double block = picture.block;
    TaggedScreens screens{picture};
    for (int screen = 0; screen < 8; ++screen)
    {
        const bool large = turn % 6 == 5 && screen == 0;
        const std::array centre{width * (screen % 2 == 0 ? 0.25 : 0.7) + 8.0 * block * std::fmod(0.618 * turn + 0.37 * screen, 1.0),
            height * (0.4 + 0.15 * (screen / 2)) + 8.0 * block * std::fmod(0.41 * turn + 0.23 * screen, 1.0)};
        screens.Add(centre, block * (large ? 12.0 : 2.0 + 0.5 * ((turn + screen) % 6)), 0.7 * turn + 0.9 * screen);
    }
    for (const double x : {0.0, width - 1.0})
        for (const double y : {0.0, height - 1.0}) screens.Add({x, y}, block * (0.5 + 0.125 * turn), 0.0);
    return screens;
}

// The guide from the average leaves the Pip-Boy's screen out in the very frame it is drawn in, wherever it is, however it
// is turned and down to four by three blocks. Most blocks still come from the average.
void VerifyScreenLeftOut(Device& device, Extent size)
{
    LocalToneMappingDrawFixture fixture(device);
    AveragedFrame frame(fixture, size);
    // Ten times white in all of the average, so that a block read from it stands out.
    frame.SetAverage(std::vector(frame.means.size(), AveragedFrame::Halves{0x4900, 0x4900, 0x4900, 0x3C00}));
    for (int turn = 0; turn < 24; ++turn)
    {
        const auto screens = ScreensOf(frame.picture, turn);
        frame.Upload(frame.tag, screens.tags, size);
        const auto guide = frame.NextGuide();
        std::size_t taken{};
        for (std::size_t block = 0; block < guide.size(); ++block)
            taken += screens.blocks[block] && guide[block] > 1.0F ? 1U : 0U;
        const auto averaged = static_cast<std::size_t>(std::ranges::count_if(guide, [](float base) { return base > 5.0F; }));
        FO4HDR_WARP_CHECK(taken == 0U && averaged * 2U > guide.size());
    }
}

// Where a change of the guide block is refused, the stage draws on with the images it has, whichever way Halation was
// switched.
void VerifyStageOutlivesRefusal(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    AveragedFrame frame(fixture, {64U, 1080U});
    frame.SetAverage(frame.means);
    const auto outlives = [&](bool halation) {
        const auto before = frame.NextGuide();
        SetHalation(halation);
        {
            const FailingDeviceCreation failure(device.device.Get(), kDeviceCreateTexture2D,
                reinterpret_cast<void*>(&RefuseTexture2D));
            frame.Commit();
        }
        return g_localToneMapping.block == frame.picture.block && frame.NextGuide() == before && StatusIs(kActive);
    };
    FO4HDR_WARP_CHECK(outlives(true));
    SetHalation(false);
    frame.Commit();
    SetHalation(true);
    frame.Commit();
    frame.picture.block = 3U;
    FO4HDR_WARP_CHECK(outlives(false));
    SetHalation(false);
}

// A guide block is a whole number of the average's texels only where the average can be used. Halation reads the
// pixels, by day or at night, and so do a region short of the scene and a scene whose sides four does not divide. They
// keep the block nearest 360 rows.
void VerifyAveragedBlocks(Device& device)
{
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = true;
    // Whether a scene whose tone map draws this many rows gets this block, and the guide from the average with it.
    const auto takes = [&](Extent scene, UINT drawn, UINT block, bool averaged) {
        g_localToneMapping.requested = {scene[0], drawn};
        CommitLocalToneMappingAtEndPresent(gpu, settings, scene, 1);
        return g_localToneMapping.region[1] == drawn && g_localToneMapping.block == block &&
            (g_localToneMapping.prepareAverage != nullptr) == averaged;
    };
    ResetLocalToneMappingResources();
    FO4HDR_WARP_CHECK(takes({64, 720}, 720, 2, false));
    FO4HDR_WARP_CHECK(takes({64, 1080}, 1080, 4, true));
    FO4HDR_WARP_CHECK(takes({66, 1080}, 1080, 3, false));
    FO4HDR_WARP_CHECK(takes({64, 1050}, 1050, 3, false));
    FO4HDR_WARP_CHECK(takes({64, 2160}, 2160, 8, true));
    FO4HDR_WARP_CHECK(takes({64, 2160}, 1080, 3, false));
    g_outdoorSettings[1].halation = true;
    FO4HDR_WARP_CHECK(takes({64, 2160}, 2160, 6, false));
    g_outdoorSettings = {};
    FO4HDR_WARP_CHECK(takes({64, 1080}, 1080, 4, true));
    settings.halation = true;
    FO4HDR_WARP_CHECK(takes({64, 1080}, 1080, 3, false));
    settings.halation = false;
    FO4HDR_WARP_CHECK(takes({64, 1080}, 1080, 4, true));
    g_localToneMapping = saved;
}

// The game's mist leaves a pixel here and there that is no number. The average then misses the light of four, so the
// guide of that block is darker than from the pixels. In even light the local gain hardly moves for that. Beside a
// small lamp the four can hold most of the block's light.
void VerifyBrokenPixelInAverage(Device& device)
{
    LocalToneMappingDrawFixture fixture(device);
    AveragedFrame frame(fixture);
    auto& context = *fixture.device.context.Get();
    constexpr std::array<Extent, 4> kBroken{{{30U, 300U}, {13U, 45U}, {40U, 1300U}, {33U, 103U}}};
    // The last of them lies beside the lamp in these two blocks.
    constexpr std::array<std::size_t, 2> kLamp{25U * 16U + 7U, 25U * 16U + 8U};
    constexpr std::uint16_t kNoNumber{0x7E00};
    for (const auto& at : kBroken)
        std::ranges::fill_n(
            frame.pixels[std::size_t{at[1]} * frame.size[0] + at[0]].begin(), 3, kNoNumber);
    frame.Average();
    frame.Upload(frame.scene, frame.pixels, frame.size);
    frame.SetAverage(frame.means);
    const auto fit = [&] {
        return ReadTexels<std::array<float, 2>>(
            context, g_localToneMapping.coefficients.texture.Get(), frame.averages);
    };
    const auto pixels = frame.ToneMapGuide();
    const auto plain = fit();
    RestartLocalToneMappingReach();
    g_localToneMapping.measured = false;
    const auto averaged = frame.NextGuide();
    const auto fromAverage = fit();
    Worst guide{"guide of a block with a broken pixel (stops)", 0.42};
    Worst gain{"local gain round a broken pixel (EV)", 0.045};
    Worst lampGuide{"guide of a lamp's block with a broken pixel (stops)", 1.1};
    Worst lampGain{"local gain of a lamp's block with a broken pixel (EV)", 0.55};
    for (std::size_t block = 0; block < pixels.size(); ++block)
    {
        const bool lamp = std::ranges::find(kLamp, block) != kLamp.end();
        (lamp ? lampGuide : guide).Add(std::log2(averaged[block]), std::log2(pixels[block]));
        (lamp ? lampGain : gain).Add(FittedGain(fromAverage[block][0], fromAverage[block][1], pixels[block]),
            FittedGain(plain[block][0], plain[block][1], pixels[block]));
    }
    // Four of sixteen pixels go missing, and the gain follows by a tenth of that at most.
    FO4HDR_WARP_CHECK(guide.Within() && guide.value > 0.4 && gain.Within());
    FO4HDR_WARP_CHECK(lampGuide.Within() && lampGain.Within());
}

}  // namespace

void VerifyLocalToneMappingContext(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyLocalToneMappingDraw(native);
    VerifyLocalToneMappingSdrDraw(native);
    VerifyLocalToneMappingReducedRegion(native);
    VerifyShadowReachGoesOn(native);
    VerifyProgramsStay(native);
    VerifyRegionRefused(native);
    VerifyLocalToneMappingDrawGameKey(native);
    for (const Extent size : {Extent{64U, 1080U}, Extent{64U, 1440U}, Extent{64U, 2160U}, Extent{68U, 2164U}})
        VerifyGuideFromAverage(native, size);
    for (const UINT rows : {1440U, 2160U}) VerifyGuideFromAverage(native, {64U, rows}, true);
    VerifyAverageRefused(native);
    for (const Extent size : {Extent{256U, 1080U}, Extent{512U, 2160U}}) VerifyScreenLeftOut(native, size);
    VerifyStageOutlivesRefusal(native);
    VerifyAveragedBlocks(native);
    VerifyBrokenPixelInAverage(native);
    VerifyLocalToneMappingCreationFailure(native);
    VerifyHalationDraw(native);
    // Every guide block, and one frame wide enough for the blur to reach over several points.
    for (UINT block = 1; block <= kLocalToneMappingMaximumBlock; ++block)
        VerifyHalationFrame(native, {61U, 360U * block - 1U});
    VerifyHalationFrame(native, {689U, 719U});
    VerifyHalationSdrRegion(native);
    VerifyHalationAtNewRegion(native);
    VerifyHalationWaitsAtRegion(native);
    for (const UINT rows : {48U, 1080U}) VerifyHalationCreationFailure(native, rows);
}

}  // namespace fo4hdr::tests::gpu
