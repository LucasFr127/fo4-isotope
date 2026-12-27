// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "PresentFrame.hpp"
#include "HostedPresentation.hpp"
#include "d3d11/ConstantBufferRanges.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "passes/EyeAdaptationPass.hpp"
#include "resources/ComputeImage.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <ranges>
#include <utility>

namespace fo4hdr::tests::gpu {
namespace {

// The game's constants of the step are the second range of a larger buffer.
constexpr UINT kStepRegisters{32};
constexpr UINT kStepSlot{2};
// The last level of the game's light meter: 3 by 2 texels.
using Meter = std::array<float, 6>;
// The share of the way that the game goes in a frame at its most common speed, 5, at 60 and 144 frames a second.
const float kShare{1.0F - std::pow(0.95F, 30.0F / 60.0F)};
const float kFastShare{1.0F - std::pow(0.95F, 30.0F / 144.0F)};
// At a slow one, 2, and 144 frames.
const float kSlowShare{1.0F - std::pow(0.98F, 30.0F / 144.0F)};
constexpr double kDark{0.02};
constexpr double kLight{0.5};

// What the game's step reads in one frame.
struct Frame
{
    Meter light{};
    float share{kShare};
};

// Speed as a factor on the game's own, and Full Adaptation.
struct Pace
{
    double speed{1.0};
    bool full{};
};

[[nodiscard]] Meter Even(double level)
{
    Meter meter{};
    meter.fill(static_cast<float>(level));
    return meter;
}

// A picture brighter in some places than in others, whose texels differ from their neighbors.
[[nodiscard]] Meter Uneven(double level)
{
    constexpr std::array kShares{0.5, 1.5, 1.0, 0.8, 1.2, 0.9};
    Meter meter{};
    std::ranges::transform(kShares, meter.begin(), [level](double part) { return static_cast<float>(level * part); });
    return meter;
}

// The step's reading of the meter: 16 samples in turn, of which those that are no number count as 0.
[[nodiscard]] double Reading(const Meter& meter)
{
    double sum{};
    for (std::size_t sample = 0; sample < 16; ++sample)
        if (std::isfinite(meter[sample % meter.size()])) sum += meter[sample % meter.size()] / 16.0;
    return sum;
}

// The game's texture keeps six bits of a level's mantissa and drops the rest.
[[nodiscard]] double Kept(double level)
{
    int exponent{};
    const double part = std::frexp(level, &exponent);
    return std::ldexp(std::floor(part * 128.0), exponent - 7);
}

[[nodiscard]] std::uint32_t Packed(double level)
{
    // Under 2^-14 the texture counts in even steps.
    if (level < std::ldexp(1.0, -14)) return static_cast<std::uint32_t>(std::ldexp(level, 20));
    int exponent{};
    const double part = std::frexp(level, &exponent);
    return static_cast<std::uint32_t>(exponent + 14) << 6U | (static_cast<std::uint32_t>(part * 128.0) - 64U);
}

[[nodiscard]] double Unpacked(std::uint32_t texel)
{
    const auto exponent = static_cast<int>(texel >> 6U & 31U);
    const double part = (texel & 63U) / 64.0;
    if (exponent == 31) return std::numeric_limits<double>::quiet_NaN();
    return exponent == 0 ? std::ldexp(part, -14) : std::ldexp(1.0 + part, exponent - 15);
}

// The change of exposure between two levels.
[[nodiscard]] double StopsApart(double level, double other)
{
    return std::abs(std::log2((level + 0.001) / (other + 0.001)));
}
// The largest step of the game's texture.
constexpr double kStep{0.0226};

// The level the texture should get, frame by frame from a level the game wrote there itself.
struct Adaptation
{
    Pace pace;
    double game{}, stops{}, settled{}, due{};

    double Next(const Frame& frame)
    {
        const double before = std::exchange(game, GameStep(frame));
        const bool stuck = frame.share > 0.0F && game == before;
        const bool arrived = stuck || StopsApart(game, Reading(frame.light)) < 0.25;
        settled = 1.0 - (1.0 - settled) * (1.0 - frame.share);
        if (arrived && settled > 0.95) settled = 1.0;
        const double aim = std::log2(game + 0.001);
        stops = pace.speed < 1.0 && settled > 0.9999 ? Slower(aim, frame) : aim;
        return Kept(std::exp2(stops) - 0.001);
    }

    // The game's step, which drops what its texture cannot hold, as many times as the slider says. In full nothing is
    // dropped, and one step is as good.
    [[nodiscard]] double GameStep(const Frame& frame)
    {
        const double reading = Reading(frame.light);
        const double times = std::max(pace.speed, 1.0);
        if (pace.full) return game + (reading - game) * (1.0 - std::pow(1.0 - frame.share, times));
        double level = game;
        for (due += times; due >= 1.0; --due) level = Kept(level + (reading - level) * frame.share);
        return level;
    }

    // The slow half's next place in stops: between where it is and where the game's step would take it from there.
    [[nodiscard]] double Slower(double aim, const Frame& frame) const
    {
        const double left = 1.0 - frame.share;
        const double shown = std::exp2(stops) - 0.001;
        const double reading = Reading(frame.light);
        const double reach = shown + (reading - shown) * frame.share;
        const double furthest = std::log2((pace.full || reading > shown ? reach : Kept(reach)) + 0.001);
        const double slow = stops + (aim - stops) * (1.0 - std::pow(left, pace.speed / (1.0 - pace.speed)));
        return std::clamp(slow, std::min(stops, furthest), std::max(stops, furthest));
    }
};

constexpr Pace kFourTimes{4.0};

struct EyeAdaptationFixture : SharedPresentationContextFixture
{
    // Each frame reads the one that the frame before wrote.
    std::array<Texture, 2> levels;
    std::size_t last{};
    Texture meter;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> step;
    ComPtr<ID3D11SamplerState> sampler;
    // What the game's own compute passes leave bound.
    ComPtr<ID3D11ComputeShader> tiled;
    ComPtr<ID3D11Buffer> tiledConstants;
    ComPtr<ID3D11SamplerState> tiledSampler;
    std::array<ComputeImage, 2> tiledInputs, tiledOutputs;
    ComPtr<ID3D11Buffer> indices;

    explicit EyeAdaptationFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        g_observedPresentThread = GetCurrentThreadId();
        auto& gpu = *device.device.Get();
        constexpr UINT kBoth{D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE};
        for (auto& level : levels) level = CreateSizedTexture(gpu, {1, 1, DXGI_FORMAT_R11G11B10_FLOAT, kBoth});
        meter = CreateSizedTexture(gpu, {3, 2, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE});
        vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
        step = CreatePixelShader(gpu, generated::test::kEyeAdaptationPs);
        Identify(step.Get());
        sampler = CreateClampLinearSampler(gpu);
        constexpr std::array<std::uint16_t, 3> kTriangle{0, 1, 2};
        const D3D11_BUFFER_DESC description{sizeof(kTriangle), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER};
        const D3D11_SUBRESOURCE_DATA data{kTriangle.data()};
        CheckHresult(gpu.CreateBuffer(&description, &data, &indices), "Create the step's triangle");
        tiled = CreateShader(gpu, generated::kSceneLightMeasureCs);
        tiledSampler = CreateClampPointSampler(gpu);
        FO4HDR_WARP_CHECK(CreateDynamicConstants(&gpu, 32U * sizeof(Float4), tiledConstants));
        for (auto* images : {&tiledInputs, &tiledOutputs})
            for (auto& image : *images)
                FO4HDR_WARP_CHECK(CreateComputeImage(&gpu, {1U, 1U}, DXGI_FORMAT_R32_FLOAT, image));
    }
    ~EyeAdaptationFixture()
    {
        ResetEyeAdaptation();
        ResetShaderRegistry();
    }
    EyeAdaptationFixture(const EyeAdaptationFixture&) = delete;
    EyeAdaptationFixture& operator=(const EyeAdaptationFixture&) = delete;

    static void Identify(ID3D11PixelShader* shader)
    {
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(RenoDxShaderPass::eyeAdaptation)}.Register(
            S_OK, &shader);
    }

    void EndPresent(const Pace& pace) const
    {
        g_activeSettings.autoExposureSpeedPercent = 100.0 * pace.speed;
        g_activeSettings.autoExposureFullAdaptation = pace.full;
        CommitEyeAdaptationAtEndPresent(device.device.Get(), g_activeSettings);
    }

    // The game writes a level itself, as after a load door.
    void Write(std::uint32_t texel)
    {
        device.context->UpdateSubresource(levels[last].texture.Get(), 0, nullptr, &texel, sizeof(texel), 0);
    }

    // A range of a larger buffer, as mods bind them.
    [[nodiscard]] static ConstantBufferRangeSlot TiledConstants(UINT slot)
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::compute, slot};
    }
    [[nodiscard]] static ConstantBufferRangeSlot GameConstants()
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kStepSlot};
    }

    void BindTiled() const
    {
        auto& context = *device.context.Get();
        constexpr UINT kSecondHalf{16};
        context.CSSetShader(tiled.Get(), nullptr, 0);
        for (const UINT slot : {0U, kStepSlot})
            TiledConstants(slot).Set(tiledConstants.GetAddressOf(), &kSecondHalf, &kSecondHalf);
        context.CSSetSamplers(0, 1, tiledSampler.GetAddressOf());
        for (UINT slot = 0; slot < 2U; ++slot)
        {
            context.CSSetShaderResources(slot, 1, tiledInputs[slot].srv.GetAddressOf());
            context.CSSetUnorderedAccessViews(slot, 1, tiledOutputs[slot].uav.GetAddressOf(), nullptr);
        }
    }

    // Everything the pass borrows is the game's again.
    void CheckTiled() const
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11ComputeShader> program;
        ComPtr<ID3D11SamplerState> bound;
        context.CSGetShader(&program, nullptr, nullptr);
        context.CSGetSamplers(0, 1, &bound);
        FO4HDR_WARP_CHECK(program == tiled && bound == tiledSampler);
        for (const UINT slot : {0U, kStepSlot})
        {
            ComPtr<ID3D11Buffer> constants;
            UINT first{}, count{};
            TiledConstants(slot).Get(&constants, &first, &count);
            FO4HDR_WARP_CHECK(constants == tiledConstants && first == 16U && count == 16U);
        }
        for (UINT slot = 0; slot < 2U; ++slot)
        {
            ComPtr<ID3D11ShaderResourceView> input;
            ComPtr<ID3D11UnorderedAccessView> written;
            context.CSGetShaderResources(slot, 1, &input);
            context.CSGetUnorderedAccessViews(slot, 1, &written);
            FO4HDR_WARP_CHECK(input == tiledInputs[slot].srv && written == tiledOutputs[slot].uav);
        }
    }

    void CheckStep(const Texture& from, const Texture& into, ID3D11Buffer* constants) const
    {
        auto& context = *device.context.Get();
        ComPtr<ID3D11RenderTargetView> drawn;
        std::array<ComPtr<ID3D11ShaderResourceView>, 2> inputs;
        ComPtr<ID3D11SamplerState> read;
        ComPtr<ID3D11PixelShader> shader;
        ComPtr<ID3D11Buffer> bound;
        UINT first{}, count{};
        context.OMGetRenderTargets(1, &drawn, nullptr);
        for (UINT slot = 0; slot < 2U; ++slot) context.PSGetShaderResources(slot, 1, &inputs[slot]);
        context.PSGetSamplers(0, 1, &read);
        context.PSGetShader(&shader, nullptr, nullptr);
        GameConstants().Get(&bound, &first, &count);
        FO4HDR_WARP_CHECK(drawn == into.rtv && inputs[0] == meter.srv && inputs[1] == from.srv && read == sampler);
        FO4HDR_WARP_CHECK(shader == step && bound.Get() == constants);
        FO4HDR_WARP_CHECK(first == kStepRegisters && count == kStepRegisters);
    }

    [[nodiscard]] ComPtr<ID3D11Buffer> StepConstants(float share) const
    {
        std::array<Float4, 2U * kStepRegisters> values{};
        // Outside the range, a step that would go all the way.
        values[1].blue = 1.0F;
        auto* const game = values.data() + kStepRegisters;
        game[1].blue = share;
        game[7] = {1.0F / 3.0F, 0.5F, 0.0F, 0.0F};
        for (int sample = 0; sample < 16; ++sample)
        {
            const int texel = sample % 6;
            const auto column = static_cast<float>(texel % 3);
            const auto row = static_cast<float>(texel / 3);
            game[8 + sample] = {column - 1.0F, row - 0.5F, 1.0F / 16.0F, 0.0F};
        }
        return CreateConstantBuffer(*device.device.Get(), values);
    }

    // One frame of the game: its step from the texture written last into the other. Returns what that one keeps.
    double Step(const Frame& frame)
    {
        auto& context = *device.context.Get();
        context.UpdateSubresource(meter.texture.Get(), 0, nullptr, frame.light.data(), 3U * sizeof(float), 0);
        const auto constants = StepConstants(frame.share);
        const auto& from = levels[last];
        auto& into = levels[1U - last];
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F};
        ID3D11ShaderResourceView* const none{};
        context.PSSetShaderResources(1, 1, &none);
        context.RSSetViewports(1, &viewport);
        context.OMSetRenderTargets(1, into.rtv.GetAddressOf(), nullptr);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetShader(step.Get(), nullptr, 0);
        context.PSSetShaderResources(0, 1, meter.srv.GetAddressOf());
        context.PSSetShaderResources(1, 1, from.srv.GetAddressOf());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        GameConstants().Set(constants.GetAddressOf(), &kStepRegisters, &kStepRegisters);
        BindTiled();
        context.DrawIndexed(3, 0, 0);
        CheckTiled();
        CheckStep(from, into, constants.Get());
        last = 1U - last;
        return Unpacked(ReadTexturePixels<std::uint32_t>(device, into).front());
    }

    // The level after this many frames.
    double Stay(const Frame& frame, int frames)
    {
        double level{};
        for (int count = 0; count < frames; ++count) level = Step(frame);
        return level;
    }

    // Whether a step from a dark place goes at four times the game's speed rather than at its own.
    [[nodiscard]] bool Changes()
    {
        const auto after = [](double gone) { return Kept(kDark + (kLight - kDark) * gone); };
        Write(Packed(kDark));
        const double level = Step({Even(kLight), 0.1F});
        const bool changes = StopsApart(level, after(1.0 - std::pow(0.9, 4.0))) <= kStep;
        FO4HDR_WARP_CHECK(changes || StopsApart(level, after(0.1)) <= kStep);
        return changes;
    }
};

// With the settings at their defaults, the game's own step.
void CheckGame(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent({});
    fixture.Write(Packed(kDark));
    double expected = Kept(kDark);
    for (int frame = 0; frame < 60; ++frame)
    {
        expected = Kept(expected + (kLight - expected) * kShare);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(kLight)}), expected) <= kStep);
    }
    FO4HDR_WARP_CHECK(StopsApart(expected, kLight) > 0.5);
}

// From a dark place into the light and back, each frame's level is the model's.
void CheckModel(EyeAdaptationFixture& fixture, const Pace& pace)
{
    fixture.EndPresent(pace);
    fixture.Write(Packed(kDark));
    Adaptation model{.pace = pace, .game = Kept(kDark)};
    double worst{};
    for (const auto& [light, frames] : {std::pair{kDark, 130}, std::pair{kLight, 200}, std::pair{kDark, 200}})
        for (int count = 0; count < frames; ++count)
        {
            const Frame frame{Uneven(light)};
            worst = std::max(worst, StopsApart(fixture.Step(frame), model.Next(frame)));
        }
    if (!(worst <= kStep))
        std::cerr << "Eye adaptation at " << pace.speed << (pace.full ? " in full" : "") << ": off by " << worst
                  << " stops\n";
    FO4HDR_WARP_CHECK(worst <= kStep);
}

// The game's level stops short of a brighter one, further so at more frames a second. With Full Adaptation it arrives.
void CheckFullAdaptation(EyeAdaptationFixture& fixture)
{
    const auto lacking = [&](float share, bool full) {
        fixture.EndPresent({.full = full});
        fixture.Write(Packed(kDark));
        const double level = fixture.Stay({Even(kLight), share}, 600);
        FO4HDR_WARP_CHECK(level <= kLight);
        return StopsApart(level, kLight);
    };
    const double game = lacking(kShare, false);
    FO4HDR_WARP_CHECK(game > 0.4 && lacking(kFastShare, false) > game + 0.2);
    FO4HDR_WARP_CHECK(lacking(kShare, true) <= kStep && lacking(kFastShare, true) <= kStep);
}

// A settled level is the texel that the game's own step keeps, so a speed next to 100% does not step away from it.
void CheckSettled(EyeAdaptationFixture& fixture)
{
    for (const double speed : {0.05, 0.99, 1.01})
    {
        fixture.EndPresent({speed});
        for (const double level : {0.004, 0.011, 0.02, 0.07, 0.13, 0.3, 0.9, 2.1})
        {
            fixture.Write(Packed(level));
            FO4HDR_WARP_CHECK(fixture.Stay({Even(level)}, 130) == Kept(level));
        }
    }
}

// Right under 100% the picture is at most two frames behind the game, also on the way into the dark, where the
// texture's rounding makes the game faster, the more so at many frames a second.
void CheckRightUnderDefault(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent({0.99});
    for (const auto& [from, to] : {std::pair{kLight, kDark}, std::pair{kDark, kLight}})
    {
        fixture.Write(Packed(from));
        (void)fixture.Stay({Even(from)}, 130);
        std::array game{Kept(from), Kept(from), Kept(from)};
        for (int frame = 0; frame < 400; ++frame)
        {
            game = {Kept(game[0] + (to - game[0]) * kFastShare), game[0], game[1]};
            const double level = fixture.Step({Even(to), kFastShare});
            FO4HDR_WARP_CHECK(StopsApart(level, game[0]) <= StopsApart(game[2], game[0]) + 2.0 * kStep);
        }
    }
}

// Above 100% the picture goes the game's way that many times as fast and ends where the game does, also at many frames
// a second, where the texture's rounding makes the game faster into the dark and ends it far short of a brighter level.
void CheckFaster(EyeAdaptationFixture& fixture)
{
    for (const double speed : {1.1, 1.5, 2.0, 4.0})
        for (const auto& [from, to] : {std::pair{kDark, kLight}, std::pair{kLight, kDark}})
        {
            fixture.EndPresent({speed});
            fixture.Write(Packed(from));
            double game = Kept(from);
            for (double due{}; const int frame : std::views::iota(0, 300))
            {
                for (due += speed; due >= 1.0; --due) game = Kept(game + (to - game) * kSlowShare);
                const double level = fixture.Step({Even(to), kSlowShare});
                if (StopsApart(level, game) <= kStep) continue;
                std::cerr << "Eye adaptation at " << speed << ", frame " << frame << ": " << level << " for " << game
                          << '\n';
                FO4HDR_WARP_CHECK(false);
                break;
            }
        }
}

// At 5%, a second of light hardly moves a level that had settled, where the game's goes most of the way.
void CheckFlash(EyeAdaptationFixture& fixture)
{
    const auto moved = [&](double speed, double dark) {
        fixture.EndPresent({speed});
        fixture.Write(Packed(dark));
        const double before = fixture.Stay({Even(dark)}, 130);
        const double after = fixture.Stay({Even(kLight)}, 60);
        // Once the light has gone, the picture does not go on darkening.
        for (int frame = 0; frame < 60; ++frame) FO4HDR_WARP_CHECK(fixture.Step({Even(dark)}) <= after);
        return StopsApart(after, before);
    };
    FO4HDR_WARP_CHECK(moved(1.0, kDark) > 2.0);
    // The texture's steps are coarser near black, down to the smallest level it holds.
    for (const double dark : {kDark, 1.0e-3, 2.0e-5, 1.0e-6}) FO4HDR_WARP_CHECK(moved(0.05, dark) < 0.7);
}

// A new place counts at once at any speed: the game writes its reading, and the level goes on from there at the
// game's speed until it has arrived, however far off that reading was.
void CheckLoadDoor(EyeAdaptationFixture& fixture)
{
    fixture.EndPresent({0.05, true});
    for (const auto& [first, light] :
        {std::pair{kLight, kDark}, std::pair{kLight, 0.1}, std::pair{kDark, kLight}, std::pair{30.0, 0.1}})
    {
        fixture.Write(Packed(0.1));
        (void)fixture.Stay({Even(0.1)}, 130);
        fixture.Write(Packed(first));
        for (double expected = Kept(first); StopsApart(expected, light) > 0.3;)
        {
            expected += (light - expected) * kShare;
            FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(light)}), expected) <= kStep);
        }
    }
    // A new place as bright as the picture already is looks like none, while the game's step was still far ahead.
    fixture.Write(Packed(kDark));
    (void)fixture.Stay({Even(kDark)}, 130);
    const double shown = fixture.Stay({Even(kLight)}, 60);
    fixture.Write(Packed(shown));
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(shown)}, 60), shown) <= kStep);
    // A menu opened on the way stops the game's step, which is no arrival.
    fixture.EndPresent({0.05});
    fixture.Write(Packed(30.0));
    double game = Kept(30.0);
    for (int frame = 0; frame < 200; ++frame)
    {
        const float share = frame / 10 == 14 ? 0.0F : kShare;
        game = Kept(game + (0.1 - game) * share);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(0.1), share}), game) <= kStep);
    }
    // A place brighter than its first reading, where the game's step stops short: the slow speed begins there, and
    // a flash counts for little.
    fixture.Write(Packed(kDark));
    const double stopped = fixture.Stay({Even(kLight), kSlowShare}, 760);
    FO4HDR_WARP_CHECK(StopsApart(stopped, kLight) > 0.5);
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(4.0), kSlowShare}, 60), stopped) < 0.3);
    // In a strobe the level never comes near what it reads, and the slow speed begins all the same.
    fixture.EndPresent({0.05, true});
    fixture.Write(Packed(kDark));
    double strobe{};
    for (int frame = 0; frame < 400; ++frame) strobe = fixture.Step({Even(frame % 2 == 0 ? kDark : 4.0)});
    FO4HDR_WARP_CHECK(StopsApart(fixture.Stay({Even(4.0)}, 60), strobe) < 0.3);
}

// A menu pauses the game, whose share is then 0, and with it every speed.
void CheckPause(EyeAdaptationFixture& fixture)
{
    for (const auto& pace : {Pace{0.05}, Pace{0.05, true}, Pace{4.0}, Pace{4.0, true}})
    {
        fixture.EndPresent(pace);
        fixture.Write(Packed(kDark));
        (void)fixture.Stay({Even(kDark)}, 130);
        const double level = fixture.Stay({Even(kLight)}, 20);
        for (int count = 0; count < 30; ++count) FO4HDR_WARP_CHECK(fixture.Step({Even(4.0), 0.0F}) == level);
    }
}

// Moving the slider does not move the picture by itself, which a paused game shows. The level goes on from where it
// was, no faster than the slider allows, also from under 100%, where the game's step is far ahead of it.
void CheckSliderMoves(EyeAdaptationFixture& fixture)
{
    constexpr std::array kPaces{Pace{0.05}, Pace{0.25, true}, Pace{0.99}, Pace{1.0, true}, Pace{1.01}, Pace{4.0, true}};
    for (const auto& from : kPaces)
        for (const auto& to : kPaces)
        {
            fixture.EndPresent(from);
            fixture.Write(Packed(kDark));
            (void)fixture.Stay({Even(kDark)}, 130);
            const double level = fixture.Stay({Even(kLight)}, 20);
            fixture.EndPresent(to);
            FO4HDR_WARP_CHECK(StopsApart(fixture.Step({Even(kLight), 0.0F}), level) <= kStep);
            const double next = level + (kLight - level) * (1.0 - std::pow(1.0 - kShare, std::max(to.speed, 1.0)));
            const double stepped = fixture.Step({Even(kLight)});
            FO4HDR_WARP_CHECK(StopsApart(stepped, level) <= StopsApart(next, level) + 2.0 * kStep);
            FO4HDR_WARP_CHECK(to.speed < 1.0 || StopsApart(stepped, next) <= 2.0 * kStep);
        }
}

// Texels of the meter that are no number count as 0, as in the game's step, a level that is none gives way to the
// reading. After a share that is none the next frame starts from the reading, and one past the whole way changes
// nothing. The first frame of a black picture stays black.
void CheckBrokenLevels(EyeAdaptationFixture& fixture)
{
    constexpr float kNan{std::numeric_limits<float>::quiet_NaN()};
    constexpr float kInfinity{std::numeric_limits<float>::infinity()};
    constexpr Meter kBroken{0.5F, kNan, 0.25F, kInfinity, 1.0F, 0.125F};
    constexpr std::uint32_t kPackedNan{31U << 6U | 1U};
    // Between texels, linear sampling would spread what is no number to its neighbors.
    fixture.sampler = CreateClampPointSampler(*fixture.device.device.Get());
    for (const double speed : {0.05, 4.0})
    {
        ResetEyeAdaptation();
        fixture.EndPresent({speed});
        fixture.Write(0U);
        // After a long first frame.
        FO4HDR_WARP_CHECK(fixture.Step({Even(0.0), 0.96F}) == 0.0);
        fixture.Write(kPackedNan);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= kStep);
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= 2.0 * kStep);
        (void)fixture.Step({kBroken, kNan});
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), Reading(kBroken)) <= kStep);
        // More than the whole way, as a mod's adaptation speed past 100 can ask for.
        const double settled = fixture.Stay({kBroken}, 130);
        (void)fixture.Step({kBroken, 1.2F});
        FO4HDR_WARP_CHECK(StopsApart(fixture.Step({kBroken}), settled) <= kStep);
    }
}

// Inside another mod's query, or under its predicate, owned work could change what the mod sees or be skipped.
void CheckForeignQueries(EyeAdaptationFixture& fixture)
{
    auto& gpu = *fixture.device.device.Get();
    auto& context = *fixture.device.context.Get();
    const D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(gpu.CreateQuery(&occlusion, &query), "Create eye adaptation query");
    context.Begin(query.Get());
    FO4HDR_WARP_CHECK(!fixture.Changes());
    context.End(query.Get());

    const D3D11_QUERY_DESC anything{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    ComPtr<ID3D11Predicate> predicate;
    CheckHresult(gpu.CreatePredicate(&anything, &predicate), "Create eye adaptation predicate");
    context.Begin(predicate.Get());
    (void)fixture.Changes();
    context.End(predicate.Get());
    // The draw above was seen, so draws go on.
    context.SetPredication(predicate.Get(), FALSE);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    context.SetPredication(nullptr, FALSE);
    FO4HDR_WARP_CHECK(fixture.Changes());
}

HRESULT STDMETHODCALLTYPE RefuseTexture2D(
    ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D** texture) noexcept
{
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

// What only the night needs is there by day without running, so that dusk makes nothing new. A device that refuses it
// keeps the game's step, and is not asked again.
void CheckResources(EyeAdaptationFixture& fixture)
{
    const auto endPresentRefused = [&] {
        const FailingDeviceCreation refusal(
            fixture.device.device.Get(), kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        fixture.EndPresent(kFourTimes);
    };
    ResetEyeAdaptation();
    g_outdoorSettings[1].autoExposureSpeedPercent = 400.0;
    fixture.EndPresent({});
    FO4HDR_WARP_CHECK(!fixture.Changes());
    endPresentRefused();
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_outdoorSettings = {};
    ResetEyeAdaptation();
    endPresentRefused();
    FO4HDR_WARP_CHECK(!fixture.Changes());
    fixture.EndPresent(kFourTimes);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    ResetEyeAdaptation();
}

// Only the game's step changes, on the thread that presents, while the settings shape the picture, in every mode.
void CheckWhenItChanges(EyeAdaptationFixture& fixture)
{
    g_activeSettings.autoExposureSpeedPercent = 400.0;
    CompletePresentFrame(true, true);
    FO4HDR_WARP_CHECK(fixture.Changes());
    const auto game = std::exchange(
        fixture.step, CreatePixelShader(*fixture.device.device.Get(), generated::test::kEyeAdaptationPs));
    FO4HDR_WARP_CHECK(!fixture.Changes());
    fixture.step = game;
    g_observedPresentThread = GetCurrentThreadId() + 1U;
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_observedPresentThread = GetCurrentThreadId();
    CheckForeignQueries(fixture);
    fixture.EndPresent({});
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_gameplayReadyApplied = false;
    fixture.EndPresent(kFourTimes);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    g_gameplayReadyApplied = true;

    g_hostedHdrActive = true;
    const bool hostMatched = g_hostedState.matches.exchange(true);
    fixture.EndPresent(kFourTimes);
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_hostedState.matches = hostMatched;
    g_hostedHdrActive = false;

    SetSdrModeActive(true);
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(fixture.device.device.Get()));
    fixture.EndPresent(kFourTimes);
    FO4HDR_WARP_CHECK(fixture.Changes());
    g_replacements.sdrSubstitutionDisabled = true;
    fixture.EndPresent(kFourTimes);
    FO4HDR_WARP_CHECK(!fixture.Changes());
    SetSdrModeActive(false);
}

}  // namespace

void VerifyEyeAdaptation(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    EyeAdaptationFixture fixture(native);
    CheckGame(fixture);
    for (const auto& pace : {Pace{0.05}, Pace{0.25, true}, Pace{1.0, true}, Pace{1.5}, Pace{4.0, true}})
        CheckModel(fixture, pace);
    CheckFullAdaptation(fixture);
    CheckSettled(fixture);
    CheckRightUnderDefault(fixture);
    CheckFaster(fixture);
    CheckFlash(fixture);
    CheckLoadDoor(fixture);
    CheckPause(fixture);
    CheckSliderMoves(fixture);
    CheckBrokenLevels(fixture);
    CheckResources(fixture);
    CheckWhenItChanges(fixture);
    std::cout << "Eye adaptation: Speed and Full Adaptation follow their model around the game's draw\n";
}

}  // namespace fo4hdr::tests::gpu
