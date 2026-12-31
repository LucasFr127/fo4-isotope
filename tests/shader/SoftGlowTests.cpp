// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/SoftGlowResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// One channel of an image.
struct Plane
{
    Extent size{};
    std::vector<double> values;

    [[nodiscard]] double Texel(double x, double y) const
    {
        const auto column = static_cast<std::size_t>(std::clamp(x, 0.0, size[0] - 1.0));
        const auto row = static_cast<std::size_t>(std::clamp(y, 0.0, size[1] - 1.0));
        return values[row * size[0] + column];
    }
    // What a linear clamping sampler reads.
    [[nodiscard]] double Read(std::array<double, 2> uv) const
    {
        const double x = uv[0] * size[0] - 0.5;
        const double y = uv[1] * size[1] - 0.5;
        const double left = std::floor(x);
        const double top = std::floor(y);
        const double upper = std::lerp(Texel(left, top), Texel(left + 1.0, top), x - left);
        const double lower = std::lerp(Texel(left, top + 1.0), Texel(left + 1.0, top + 1.0), x - left);
        return std::lerp(upper, lower, y - top);
    }
    [[nodiscard]] double Sum() const { return std::accumulate(values.begin(), values.end(), 0.0); }
};

template <class Value>
[[nodiscard]] Plane MakePlane(Extent size, Value value)
{
    Plane plane{size, {}};
    for (UINT y = 0; y < size[1]; ++y)
        for (UINT x = 0; x < size[0]; ++x)
            plane.values.push_back(value(std::array{(x + 0.5) / size[0], (y + 0.5) / size[1]}));
    return plane;
}

// Half the size through 13 reads (Jimenez 2014), from the part of the finer image a picture covers.
[[nodiscard]] Plane Lower(const Plane& finer, Extent size, std::array<double, 2> scale)
{
    return MakePlane(size, [&](std::array<double, 2> uv) {
        const auto read = [&](double x, double y) {
            std::array<double, 2> at{};
            const std::array offset{x, y};
            for (std::size_t axis = 0; axis < at.size(); ++axis)
                at[axis] = std::min((uv[axis] + offset[axis] / size[axis]) * scale[axis],
                    scale[axis] - 0.5 / finer.size[axis]);
            return finer.Read(at);
        };
        double sum = 0.125 * read(0.0, 0.0);
        for (const double x : {-1.0, 1.0})
            for (const double y : {-1.0, 1.0}) sum += 0.125 * read(0.5 * x, 0.5 * y) + 0.03125 * read(x, y);
        for (const double step : {-1.0, 1.0}) sum += 0.0625 * (read(step, 0.0) + read(0.0, step));
        return sum;
    });
}

[[nodiscard]] double Tent(const Plane& wider, std::array<double, 2> uv)
{
    double sum{};
    for (const int y : {-1, 0, 1})
        for (const int x : {-1, 0, 1})
            sum += (2 - std::abs(x)) * (2 - std::abs(y)) / 16.0 *
                wider.Read({uv[0] + double(x) / wider.size[0], uv[1] + double(y) / wider.size[1]});
    return sum;
}

// A picture, the bloom the game made for it and the part of that texture it covers.
struct GlowPicture
{
    Extent picture;
    Extent bloom;
    std::array<double, 2> scale{1.0, 1.0};
};

// Soft Glow and Soft Glow Size as fractions.
struct GlowCase
{
    double amount{1.0};
    double size{1.0};
};

// How much of the bloom's light a level holds: five weights, each moved by the size and shared between the
// levels it then lies between.
[[nodiscard]] double LevelWeight(std::size_t level, double size)
{
    constexpr std::array kWeights{0.20, 0.16, 0.13, 0.09, 0.07};
    double sum{};
    for (std::size_t index = 0; index < kWeights.size(); ++index)
    {
        const double place = std::clamp(static_cast<double>(index) + std::log2(size), -1.0, 5.0);
        sum += kWeights[index] * std::max(1.0 - std::abs(place - static_cast<double>(level)), 0.0);
    }
    return sum;
}

// The bloom with part of its light spread over the levels.
[[nodiscard]] Plane SoftGlowModel(const Plane& bloom, const GlowPicture& frame, const GlowCase& at)
{
    const auto halved = [](Extent size) { return Extent{(size[0] + 1U) / 2U, (size[1] + 1U) / 2U}; };
    const auto columns = static_cast<UINT>(std::lround(180.0 * frame.picture[0] / frame.picture[1]));
    std::vector<Plane> levels{Lower(bloom, {columns, 180U}, frame.scale)};
    while (levels.size() < 6U) levels.push_back(Lower(levels.back(), halved(levels.back().size), {1.0, 1.0}));
    auto glow = levels.back();
    double spread = LevelWeight(levels.size() - 1, at.size);
    for (auto& value : glow.values) value *= spread;
    for (std::size_t level = levels.size() - 1; level-- > 0;)
    {
        const double weight = LevelWeight(level, at.size);
        spread += weight;
        glow = MakePlane(levels[level].size, [&](std::array<double, 2> uv) {
            return weight * levels[level].Read(uv) + Tent(glow, uv);
        });
    }
    return MakePlane(frame.bloom, [&](std::array<double, 2> uv) {
        return (1.0 - spread * at.amount) * bloom.Read(uv) +
            at.amount * Tent(glow, {uv[0] / frame.scale[0], uv[1] / frame.scale[1]});
    });
}

// A tone map of a picture of its own size in a hooked context, with the game's bloom.
struct GlowFixture : SharedPresentationContextFixture
{
    SoftGlowResources savedGlow{g_softGlow};
    GlowPicture frame;
    // How much of the picture's size the tone map draws, as under dynamic resolution.
    double drawn{1.0};
    Texture target, bloom;

    GlowFixture(Device& source, const GlowPicture& picture, const Plane& light) :
        SharedPresentationContextFixture(source), frame(picture)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        g_activeSettings.localToneMapping.enabled = false;
        g_presentation.width = frame.picture[0];
        g_presentation.height = frame.picture[1];
        auto& gpu = *device.device.Get();
        target = CreateSizedTexture(gpu, {frame.picture[0], frame.picture[1], DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
        std::vector<Float4> pixels;
        for (const double value : light.values)
            pixels.push_back({static_cast<float>(value), static_cast<float>(0.5 * value), 0.0F, 1.0F});
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), frame.bloom[0] * static_cast<UINT>(sizeof(Float4)), 0};
        bloom = CreateSizedTexture(gpu,
            {frame.bloom[0], frame.bloom[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }
    ~GlowFixture()
    {
        ResetShaderRegistry();
        g_softGlow = savedGlow;
    }
    GlowFixture(const GlowFixture&) = delete;
    GlowFixture& operator=(const GlowFixture&) = delete;

    void Commit() { CommitSoftGlowAtEndPresent(device.device.Get(), g_activeSettings); }

    [[nodiscard]] bool ReplacesBrightPass()
    {
        ResetShaderRegistry();
        auto* shader = hudShader.Get();
        const auto* pass = FindShaderDescriptor(RenoDxShaderPass::bloomBright);
        CreatedShaderIdentity{.descriptor = pass}.Register(S_OK, &shader);
        device.context->PSSetShader(shader, nullptr, 0);
        return record->currentReplacementActive;
    }

    // The bright pass that is bound draws with the constants that hold the settings.
    void CheckBrightPassDraw()
    {
        device.context->OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        NativeReplacementDrawProbe probe(
            *record, g_replacements.bloomBright.Get(), g_replacements.operatorConstants.Get());
        device.context->Draw(3, 0);
        FO4HDR_WARP_CHECK(probe.calls == 1);
    }

    // Draws tone map A, whose bloom is at t0 with its scale in cb2[4].zw, or New A, at t1 and in xy, and
    // returns what the draw read there.
    [[nodiscard]] ComPtr<ID3D11ShaderResourceView> Draw(RenoDxShaderPass pass)
    {
        const bool newLayout = pass == RenoDxShaderPass::toneMapNewA;
        ResetShaderRegistry();
        ++g_frame;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
        ImageSpaceConstants game{};
        const std::array scale{static_cast<float>(frame.scale[0]), static_cast<float>(frame.scale[1])};
        // The other pair would misplace the bloom.
        game.values[4] = newLayout ? Float4{scale[0], scale[1], 0.3F, 0.3F} : Float4{0.3F, 0.3F, scale[0], scale[1]};
        const auto constants = CreateConstantBuffer(*device.device.Get(), game);
        auto* shader = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &shader);
        auto& context = *device.context.Get();
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(drawn * frame.picture[0]),
            static_cast<float>(drawn * frame.picture[1]), 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.PSSetShader(shader, nullptr, 0);
        context.PSSetConstantBuffers(2, 1, constants.GetAddressOf());
        slot_ = newLayout ? 1U : 0U;
        context.PSSetShaderResources(slot_, 1, bloom.srv.GetAddressOf());
        // In place of the game's mask of materials, which no picture but the game's has.
        context.PSSetShaderResources(3, 1, bloom.srv.GetAddressOf());
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
        next_ = record->nextDraw;
        active_ = this;
        record->nextDraw = Probe;
        context.Draw(3, 0);
        record->nextDraw = next_;
        ComPtr<ID3D11ShaderResourceView> after;
        context.PSGetShaderResources(slot_, 1, &after);
        FO4HDR_WARP_CHECK(after.Get() == bloom.srv.Get());
        return std::move(read_);
    }

private:
    static void STDMETHODCALLTYPE Probe(ID3D11DeviceContext* context, UINT count, UINT start)
    {
        active_->read_.Reset();
        context->PSGetShaderResources(active_->slot_, 1, &active_->read_);
        active_->next_(context, count, start);
    }

    static inline thread_local GlowFixture* active_{};
    fo4hdr::Draw next_{};
    ComPtr<ID3D11ShaderResourceView> read_;
    UINT slot_{};
};

[[nodiscard]] Plane ReadGlow(GlowFixture& fixture, std::size_t channel)
{
    const auto texels = ReadTexels<std::array<std::uint16_t, 4>>(
        *fixture.device.context.Get(), g_softGlow.bloom.texture.Get(), fixture.frame.bloom);
    Plane plane{fixture.frame.bloom, {}};
    for (const auto& texel : texels) plane.values.push_back(Binary16ToFloat(texel[channel]));
    return plane;
}

// A round light at a share of the picture, its radius in heights of it.
[[nodiscard]] Plane Lamp(const GlowPicture& frame, std::array<double, 2> place, double radius = 0.05)
{
    const double aspect = static_cast<double>(frame.picture[0]) / frame.picture[1];
    return MakePlane(frame.bloom, [&](std::array<double, 2> uv) {
        const double x = (uv[0] / frame.scale[0] - place[0]) * aspect;
        const double y = uv[1] / frame.scale[1] - place[1];
        return std::hypot(x, y) < radius ? 4.0 : 0.0;
    });
}

// The frame's first tone map reads the bloom of the model, in both of the game's layouts, in a picture
// that covers part of its bloom texture too, and every later one the game's own.
void VerifyHookedSoftGlow(Device& device)
{
    constexpr GlowPicture kWhole{{320U, 180U}, {80U, 45U}};
    constexpr GlowPicture kReduced{{640U, 300U}, {160U, 90U}, {0.75, 0.8}};
    for (const auto& frame : {kWhole, kReduced})
        for (const auto pass : {RenoDxShaderPass::toneMapA, RenoDxShaderPass::toneMapNewA})
        {
            const auto light = Lamp(frame, {0.4, 0.55});
            GlowFixture fixture(device, frame, light);
            g_activeSettings.softGlowPercent = 80.0;
            // The first draw asks Present for images of the bloom's size.
            FO4HDR_WARP_CHECK(fixture.Draw(pass).Get() == fixture.bloom.srv.Get());
            fixture.Commit();
            FO4HDR_WARP_CHECK(g_softGlow.bloom.srv != nullptr);
            FO4HDR_WARP_CHECK(fixture.Draw(pass).Get() == g_softGlow.bloom.srv.Get());
            const auto red = ReadGlow(fixture, 0);
            const auto green = ReadGlow(fixture, 1);
            const auto expected = SoftGlowModel(light, frame, {.amount = 0.8});
            Worst error{"soft glow", 0.01};
            for (std::size_t index = 0; index < red.values.size(); ++index)
            {
                error.Add(red.values[index], expected.values[index]);
                error.Add(2.0 * green.values[index], expected.values[index]);
            }
            FO4HDR_WARP_CHECK(error.Within());
            --g_frame;
            FO4HDR_WARP_CHECK(fixture.Draw(pass).Get() == fixture.bloom.srv.Get());
        }
}

// The distance from the middle of the picture, in heights of it, that holds 95% of its light.
[[nodiscard]] double Reach(const Plane& glow)
{
    std::vector<std::array<double, 2>> texels;
    for (UINT y = 0; y < glow.size[1]; ++y)
        for (UINT x = 0; x < glow.size[0]; ++x)
            texels.push_back({std::hypot(x + 0.5 - glow.size[0] / 2.0, y + 0.5 - glow.size[1] / 2.0),
                glow.values[std::size_t{y} * glow.size[0] + x]});
    std::ranges::sort(texels);
    double left = 0.95 * glow.Sum();
    const auto last = std::ranges::find_if(texels, [&left](const auto& texel) { return (left -= texel[1]) <= 0.0; });
    return (*last)[0] / glow.size[1];
}

// Soft Glow Size from end to end gives the model's levels from the images that were there, each with all of the light,
// and twice the size reaches twice as far.
void VerifySoftGlowSizeSlider(Device& device)
{
    constexpr GlowPicture kFrame{{640U, 360U}, {160U, 90U}};
    const auto light = Lamp(kFrame, {0.5, 0.5}, 0.02);
    GlowFixture fixture(device, kFrame, light);
    g_activeSettings.softGlowPercent = 100.0;
    (void)fixture.Draw(RenoDxShaderPass::toneMapA);
    fixture.Commit();
    const auto image = g_softGlow.bloom.texture;
    const auto glowAt = [&](double size) {
        g_activeSettings.softGlowSizePercent = 100.0 * size;
        fixture.Commit();
        FO4HDR_WARP_CHECK(fixture.Draw(RenoDxShaderPass::toneMapA).Get() == g_softGlow.bloom.srv.Get());
        FO4HDR_WARP_CHECK(g_softGlow.bloom.texture == image);
        return ReadGlow(fixture, 0);
    };
    for (const double size : {0.25, 0.4, 1.0, 1.5, 2.0, 4.0})
    {
        const auto glow = glowAt(size);
        const auto expected = SoftGlowModel(light, kFrame, {.size = size});
        // Reads round at the lamp's edge. Away from it a glow without its widest level would be off by 0.002 or more.
        Worst error{"soft glow size", 0.01};
        Worst away{"soft glow size away from the lamp", 0.0003};
        for (std::size_t index = 0; index < glow.values.size(); ++index)
        {
            const bool atLamp = expected.values[index] > 0.05;
            (atLamp ? error : away).Add(glow.values[index], expected.values[index]);
        }
        FO4HDR_WARP_CHECK(error.Within() && away.Within());
        FO4HDR_WARP_CHECK(std::abs(glow.Sum() / light.Sum() - 1.0) <= 0.01);
    }
    const double wider = Reach(glowAt(2.0)) / Reach(glowAt(1.0));
    if (!(std::abs(wider - 2.0) <= 0.15)) std::cerr << "Soft Glow Size 200% reaches " << wider << " times as far\n";
    FO4HDR_WARP_CHECK(std::abs(wider - 2.0) <= 0.15);
}

// No frame goes without the glow where an upscaler has the same picture drawn smaller, or in full again for a menu.
void VerifySoftGlowAtReducedSize(Device& device)
{
    constexpr GlowPicture kFrame{{640U, 360U}, {160U, 90U}};
    GlowFixture fixture(device, kFrame, Lamp(kFrame, {0.5, 0.5}));
    g_activeSettings.softGlowPercent = 100.0;
    (void)fixture.Draw(RenoDxShaderPass::toneMapA);
    fixture.Commit();
    const auto image = g_softGlow.bloom.texture;
    FO4HDR_WARP_CHECK(image != nullptr);
    for (const double drawn : {1.0, 2.0 / 3.0, 0.5, 1.0})
    {
        fixture.drawn = drawn;
        FO4HDR_WARP_CHECK(fixture.Draw(RenoDxShaderPass::toneMapA).Get() == g_softGlow.bloom.srv.Get());
        fixture.Commit();
        FO4HDR_WARP_CHECK(g_softGlow.bloom.texture == image);
    }
}

// Production HDR draws the bright pass itself only while a setting changes it and there is bloom.
void VerifyBrightPassInHdr(Device& device)
{
    constexpr GlowPicture kFrame{{320U, 180U}, {80U, 45U}};
    GlowFixture fixture(device, kFrame, Lamp(kFrame, {0.5, 0.5}));
    FO4HDR_WARP_CHECK(!fixture.ReplacesBrightPass());
    for (const auto setting : {&HdrSettings::softGlowPercent, &HdrSettings::bloomThresholdPercent,
             &HdrSettings::bloomSaturationPercent})
    {
        g_activeSettings.*setting = 30.0;
        FO4HDR_WARP_CHECK(fixture.ReplacesBrightPass());
        fixture.CheckBrightPassDraw();
        g_activeSettings.bloomStrengthPercent = 0.0;
        FO4HDR_WARP_CHECK(!fixture.ReplacesBrightPass());
        g_activeSettings.bloomStrengthPercent = 100.0;
        g_activeSettings.*setting = HdrSettings{}.*setting;
    }
}

// Even bloom stays even, a light keeps its light, and off, or without bloom, nothing runs.
void VerifySoftGlowKeepsLight(Device& device)
{
    constexpr GlowPicture kFrame{{320U, 180U}, {80U, 45U}};
    const auto even = MakePlane(kFrame.bloom, [](auto) { return 0.4; });
    const auto lamp = Lamp(kFrame, {0.5, 0.5});
    for (const auto* light : {&even, &lamp})
    {
        GlowFixture fixture(device, kFrame, *light);
        g_activeSettings.softGlowPercent = 100.0;
        (void)fixture.Draw(RenoDxShaderPass::toneMapA);
        fixture.Commit();
        (void)fixture.Draw(RenoDxShaderPass::toneMapA);
        const auto glow = ReadGlow(fixture, 0);
        FO4HDR_WARP_CHECK(std::abs(glow.Sum() / light->Sum() - 1.0) <= 0.01);
        const auto [least, most] = std::ranges::minmax(glow.values);
        if (light == &even) FO4HDR_WARP_CHECK(least > 0.399 && most < 0.401);
        g_activeSettings.bloomStrengthPercent = 0.0;
        fixture.Commit();
        FO4HDR_WARP_CHECK(g_softGlow.bloom.srv == nullptr);
        FO4HDR_WARP_CHECK(fixture.Draw(RenoDxShaderPass::toneMapA).Get() == fixture.bloom.srv.Get());
    }
}

// The same lamp glows as wide in a picture of twice the size: at two places away from it, the share of
// its light is the same. A lamp covers a few texels more or less in each.
void VerifySoftGlowSize(Device& device)
{
    constexpr GlowPicture kSmall{{1280U, 720U}, {320U, 180U}};
    constexpr GlowPicture kLarge{{2560U, 1440U}, {640U, 360U}};
    std::vector<double> glows;
    for (const auto& frame : {kSmall, kLarge})
    {
        const auto light = Lamp(frame, {0.5, 0.5});
        GlowFixture fixture(device, frame, light);
        g_activeSettings.softGlowPercent = 100.0;
        (void)fixture.Draw(RenoDxShaderPass::toneMapA);
        fixture.Commit();
        (void)fixture.Draw(RenoDxShaderPass::toneMapA);
        const auto glow = ReadGlow(fixture, 0);
        // A tenth, then a fifth of the picture's height below the lamp.
        const double mean = light.Sum() / static_cast<double>(light.values.size());
        for (const double below : {0.6, 0.7}) glows.push_back(glow.Read({0.5, below}) / mean);
    }
    for (std::size_t place = 0; place < 2U; ++place)
    {
        const double stops = std::abs(std::log2(glows[place] / glows[place + 2U]));
        if (!(stops <= 0.1)) std::cerr << "Soft glow differs by " << stops << " stops at twice the size\n";
        FO4HDR_WARP_CHECK(glows[place] > 0.1 && stops <= 0.1);
    }
}

// The bright pass's constants, as the game lays them out.
struct BrightConstants
{
    Float4 threshold{};
    Float4 unused{9.0F, 9.0F, 9.0F, 9.0F};
    std::array<Float4, 16> samples{};
};

// The scale a place gives its bloom over the usual threshold of 0.5, and the settings as fractions.
struct BrightCase
{
    double scale{0.2};
    double softGlow{};
    double threshold{1.0};
    double saturation{1.0};
};

// The bright pass on a column of light.
[[nodiscard]] std::vector<Float4> DrawBrightPass(
    Device& device, const std::vector<Float4>& light, const BrightCase& at)
{
    auto& gpu = *device.device.Get();
    const auto height = static_cast<UINT>(light.size());
    const D3D11_SUBRESOURCE_DATA data{light.data(), sizeof(Float4), 0};
    const auto source = CreateSizedTexture(gpu,
        {1U, height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    const auto output = CreateSizedTexture(gpu, {1U, height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
    BrightConstants game{.threshold = {0.5F, static_cast<float>(at.scale), 0.0F, 0.0F}};
    for (UINT index = 0; index < 15U; ++index)
        game.samples[index] = {0.0F, (static_cast<float>(index) - 7.0F) / static_cast<float>(height), 1.0F / 15.0F, 0.0F};
    const auto constants = CreateConstantBuffer(gpu, game);
    ToneMapConstants settings{};
    settings.colorAdaptationRow2.alpha = static_cast<float>(at.softGlow);
    settings.bloomThresholdChange = static_cast<float>(at.threshold - 1.0);
    settings.bloomSaturationChange = static_cast<float>(at.saturation - 1.0);
    const auto ours = CreateConstantBuffer(gpu, settings);
    const auto vertex = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    const auto pixel = CreatePixelShader(gpu, generated::kBloomBrightPass);
    const auto sampler = CreateClampPointSampler(gpu);
    const std::array views{source.srv.Get(), source.srv.Get()};
    const std::array samplers{sampler.Get(), sampler.Get()};
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, 1.0F, static_cast<float>(height), 0.0F, 1.0F};
    auto& context = *device.context.Get();
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.RSSetViewports(1, &viewport);
    context.VSSetShader(vertex.Get(), nullptr, 0);
    context.PSSetShader(pixel.Get(), nullptr, 0);
    context.PSSetConstantBuffers(2, 1, constants.GetAddressOf());
    context.PSSetConstantBuffers(13, 1, ours.GetAddressOf());
    context.PSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
    context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
    context.OMSetRenderTargets(1, output.rtv.GetAddressOf(), nullptr);
    context.Draw(3, 0);
    context.ClearState();
    return ReadTexels<Float4>(context, output.texture.Get(), {1U, height});
}

[[nodiscard]] std::array<double, 3> Channels(const Float4& color) { return {color.red, color.green, color.blue}; }

[[nodiscard]] double BloomLuminance(const std::array<double, 3>& color)
{
    return 0.2125 * color[0] + 0.7154 * color[1] + 0.0721 * color[2];
}

// What the bloom gets of a channel: past the game's threshold at the place's scale, and what a lower one lets in at
// 0.4 of itself at most.
[[nodiscard]] double Passed(double channel, const BrightCase& at)
{
    const double start = 0.5 * at.threshold;
    if (channel <= start) return 0.0;
    const double low = std::min(at.scale, 0.4);
    if (start >= 0.5) return (channel - start) * at.scale;
    return channel <= 0.5 ? (channel - start) * low : (0.5 - start) * low + (channel - 0.5) * at.scale;
}

// The light that the threshold leaves of a color, moved toward the light's own color.
[[nodiscard]] std::array<double, 3> Bright(const Float4& light, const BrightCase& at)
{
    auto source = Channels(light);
    for (auto& channel : source) channel = std::max(channel, 0.0);
    std::array<double, 3> bright{};
    std::ranges::transform(source, bright.begin(), [&at](double channel) { return Passed(channel, at); });
    const double share = BloomLuminance(bright) / std::max(BloomLuminance(source), 1.0e-6);
    for (std::size_t channel = 0; channel < bright.size(); ++channel)
        bright[channel] = std::lerp(bright[channel], source[channel] * share, at.softGlow);
    return bright;
}

// The fifteen even samples around a row, with the glow's color weaker or stronger.
[[nodiscard]] std::array<double, 3> BrightSum(const std::vector<Float4>& light, int row, const BrightCase& at)
{
    std::array<double, 3> sum{};
    for (int tap = -7; tap <= 7; ++tap)
    {
        const auto place = std::clamp(row + tap, 0, static_cast<int>(light.size()) - 1);
        const auto bright = Bright(light[static_cast<std::size_t>(place)], at);
        for (std::size_t channel = 0; channel < sum.size(); ++channel) sum[channel] += bright[channel] / 15.0;
    }
    const double gray = BloomLuminance(sum);
    for (auto& channel : sum) channel = std::max(std::lerp(gray, channel, at.saturation), 0.0);
    return sum;
}

// The bright pass is the game's at the defaults, keeps the light's own color at Soft Glow 100% with the same luminance,
// follows Bloom Threshold and Bloom Saturation, also where a place's bloom is scaled by 7, and takes negative light for
// none.
void VerifyBloomBrightPass(Device& device)
{
    std::vector<Float4> light(40, Float4{0.3F, 0.2F, 0.1F, 1.0F});
    light[9] = {6.0F, 2.4F, 0.7F, 1.0F};
    light[21] = {0.4F, 0.9F, 3.0F, 1.0F};
    light[30] = {1.5F, 1.5F, 1.5F, 1.0F};
    // Red neon over glass that went negative: hardly any luminance is left.
    light[36] = {2.09F, -0.59F, -0.65F, 1.0F};
    for (const auto& at : {BrightCase{}, BrightCase{.softGlow = 0.4}, BrightCase{.softGlow = 1.0},
             BrightCase{.threshold = 0.0}, BrightCase{.softGlow = 1.0, .threshold = 0.3},
             BrightCase{.threshold = 2.0}, BrightCase{.softGlow = 0.5, .threshold = 4.0},
             BrightCase{.scale = 7.0, .threshold = 0.0},
             BrightCase{.scale = 7.0, .softGlow = 0.5, .threshold = 0.5},
             BrightCase{.scale = 7.0, .softGlow = 1.0, .threshold = 1.5},
             BrightCase{.saturation = 0.0}, BrightCase{.softGlow = 1.0, .saturation = 0.5},
             BrightCase{.threshold = 0.5, .saturation = 2.0}})
    {
        const auto pixels = DrawBrightPass(device, light, at);
        for (std::size_t row = 0; row < light.size(); ++row)
        {
            const auto expected = BrightSum(light, static_cast<int>(row), at);
            const auto drawn = Channels(pixels[row]);
            for (std::size_t channel = 0; channel < expected.size(); ++channel)
                FO4HDR_WARP_CHECK(std::abs(drawn[channel] - expected[channel]) <= 1.0e-5);
            FO4HDR_WARP_CHECK(std::abs(pixels[row].alpha - BloomLuminance(Channels(light[row]))) <= 1.0e-5);
        }
    }
}

// Under light that is not finite, each of the pass's four paths stays within an FP16 image.
void VerifyBrightPassUnderBrokenLight(Device& device)
{
    std::vector<Float4> light(40, Float4{0.3F, 0.2F, 0.1F, 1.0F});
    // Three such rows pass the end of FP16 at this scale.
    const float infinity = std::numeric_limits<float>::infinity();
    std::fill_n(light.begin() + 9, 3, Float4{infinity, infinity, 1.0F, 1.0F});
    light[21].red = std::numeric_limits<float>::quiet_NaN();
    for (const auto& at : {BrightCase{.scale = 7.0, .saturation = 2.0},
             BrightCase{.scale = 7.0, .softGlow = 1.0, .saturation = 2.0},
             BrightCase{.scale = 7.0, .threshold = 0.0, .saturation = 2.0},
             BrightCase{.scale = 7.0, .softGlow = 1.0, .threshold = 0.0, .saturation = 2.0}})
        for (const auto& pixel : DrawBrightPass(device, light, at))
            FO4HDR_WARP_CHECK(std::ranges::all_of(
                Channels(pixel), [](double channel) { return channel >= 0.0 && channel <= 65504.0; }));
}

}  // namespace

void VerifySoftGlow(Device& device)
{
    VerifyBloomBrightPass(device);
    VerifyBrightPassUnderBrokenLight(device);
    auto native = CreateNativeContextDevice(device);
    VerifyBrightPassInHdr(native);
    VerifyHookedSoftGlow(native);
    VerifySoftGlowSizeSlider(native);
    VerifySoftGlowAtReducedSize(native);
    VerifySoftGlowKeepsLight(native);
    VerifySoftGlowSize(native);
    std::cout << "Soft glow: the bright pass, the levels against a separate model, their light and size checked\n";
}

}  // namespace fo4hdr::tests::gpu
