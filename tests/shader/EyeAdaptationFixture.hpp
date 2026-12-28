// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's light meter, eye adaptation step and tone map in a hooked context, with models of what our passes make of
// the level, for the tests of Auto Exposure.
#pragma once

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/ConstantBufferRanges.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "passes/EyeAdaptationPass.hpp"
#include "reference/OperatorLutTestSupport.hpp"
#include "resources/ComputeImage.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace fo4hdr::tests::gpu {

// The game's constants of the step are the second range of a larger buffer.
inline constexpr UINT kStepRegisters{32};
inline constexpr UINT kStepSlot{2};
// Where the tone maps read the level.
inline constexpr UINT kToneMapLevelSlot{2};
// The last level of the game's light meter: 3 by 2 texels.
using Meter = std::array<float, 6>;
// The share of the way that the game goes in a frame at its most common speed, 5, at 60 and 144 frames a second.
inline const float kShare{1.0F - std::pow(0.95F, 30.0F / 60.0F)};
inline const float kFastShare{1.0F - std::pow(0.95F, 30.0F / 144.0F)};
// At a slow one, 2, and 144 frames.
inline const float kSlowShare{1.0F - std::pow(0.98F, 30.0F / 144.0F)};
inline constexpr double kDark{0.02};
inline constexpr double kLight{0.5};

// What the game's step reads in one frame.
struct Frame
{
    Meter light{};
    float share{kShare};
};

[[nodiscard]] inline Meter Even(double level)
{
    Meter meter{};
    meter.fill(static_cast<float>(level));
    return meter;
}

// A picture brighter in some places than in others, whose texels differ from their neighbors.
[[nodiscard]] inline Meter Uneven(double level)
{
    constexpr std::array kShares{0.5, 1.5, 1.0, 0.8, 1.2, 0.9};
    Meter meter{};
    std::ranges::transform(kShares, meter.begin(), [level](double part) { return static_cast<float>(level * part); });
    return meter;
}

// The step's reading of the meter: 16 samples in turn, of which those that are no number count as 0.
[[nodiscard]] inline double Reading(const Meter& meter)
{
    double sum{};
    for (std::size_t sample = 0; sample < 16; ++sample)
        if (std::isfinite(meter[sample % meter.size()])) sum += meter[sample % meter.size()] / 16.0;
    return sum;
}

// The game's texture keeps six bits of a level's mantissa and drops the rest.
[[nodiscard]] inline double Kept(double level)
{
    int exponent{};
    const double part = std::frexp(level, &exponent);
    return std::ldexp(std::floor(part * 128.0), exponent - 7);
}

[[nodiscard]] inline std::uint32_t Packed(double level)
{
    // Under 2^-14 the texture counts in even steps.
    if (level < std::ldexp(1.0, -14)) return static_cast<std::uint32_t>(std::ldexp(level, 20));
    int exponent{};
    const double part = std::frexp(level, &exponent);
    return static_cast<std::uint32_t>(exponent + 14) << 6U | (static_cast<std::uint32_t>(part * 128.0) - 64U);
}

[[nodiscard]] inline double Unpacked(std::uint32_t texel)
{
    const auto exponent = static_cast<int>(texel >> 6U & 31U);
    const double part = (texel & 63U) / 64.0;
    if (exponent == 31) return std::numeric_limits<double>::quiet_NaN();
    return exponent == 0 ? std::ldexp(part, -14) : std::ldexp(1.0 + part, exponent - 15);
}

// The change of exposure between two levels.
[[nodiscard]] inline double StopsApart(double level, double other)
{
    return std::abs(std::log2((level + 0.001) / (other + 0.001)));
}
// The largest step of the game's texture.
inline constexpr double kStep{0.0226};

// The level the texture should get, frame by frame from a level the game wrote there itself, at a speed that is a factor
// on the game's own.
struct Adaptation
{
    double speed{1.0};
    double game{}, stops{}, settled{}, due{};

    double Next(const Frame& frame)
    {
        const double before = std::exchange(game, GameStep(frame));
        const bool stuck = frame.share > 0.0F && game == before;
        const bool arrived = stuck || StopsApart(game, Reading(frame.light)) < 0.25;
        settled = 1.0 - (1.0 - settled) * (1.0 - frame.share);
        if (arrived && settled > 0.95) settled = 1.0;
        const double aim = std::log2(game + 0.001);
        stops = speed < 1.0 && settled > 0.9999 ? Slower(aim, frame) : aim;
        return Kept(std::exp2(stops) - 0.001);
    }

    // The game's step, which drops what its texture cannot hold, as many times as the slider says.
    [[nodiscard]] double GameStep(const Frame& frame)
    {
        const double reading = Reading(frame.light);
        double level = game;
        for (due += std::max(speed, 1.0); due >= 1.0; --due) level = Kept(level + (reading - level) * frame.share);
        return level;
    }

    // The slow half's next place in stops: between where it is and where the game's step would take it from there.
    [[nodiscard]] double Slower(double aim, const Frame& frame) const
    {
        const double left = 1.0 - frame.share;
        const double shown = std::exp2(stops) - 0.001;
        const double reading = Reading(frame.light);
        const double reach = shown + (reading - shown) * frame.share;
        const double furthest = std::log2((reading > shown ? reach : Kept(reach)) + 0.001);
        const double slow = stops + (aim - stops) * (1.0 - std::pow(left, speed / (1.0 - speed)));
        return std::clamp(slow, std::min(stops, furthest), std::max(stops, furthest));
    }
};

// The game's average of its scene, which Steady Exposure sorts in blocks of two texels each way. At an odd size the
// last blocks have one.
inline constexpr UINT kAverageWidth{39};
inline constexpr UINT kAverageHeight{23};
inline constexpr UINT kBlocksWide{(kAverageWidth + 1U) / 2U};
inline constexpr UINT kBlocksHigh{(kAverageHeight + 1U) / 2U};
using Average = std::array<Float4, std::size_t{kAverageWidth} * kAverageHeight>;

// Something bright, by the blocks that it fills from a corner.
struct Patch
{
    double light{};
    UINT wide{};
    UINT high{};
};

// A room of one light with something brighter in it, and maybe something else in the opposite corner.
struct Room
{
    double light{};
    Patch bright{};
    Patch other{};

    [[nodiscard]] double At(UINT x, UINT y) const
    {
        if (x < bright.wide && y < bright.high) return bright.light;
        return x + other.wide >= kBlocksWide && y + other.high >= kBlocksHigh ? other.light : light;
    }
    // A color whose luminance that is.
    [[nodiscard]] Average Picture() const
    {
        Average picture{};
        for (std::size_t texel = 0; texel < picture.size(); ++texel)
        {
            const auto x = static_cast<UINT>(texel % kAverageWidth) / 2U;
            const auto y = static_cast<UINT>(texel / kAverageWidth) / 2U;
            picture[texel] = {static_cast<float>(At(x, y) / 0.2125 / 2.0), static_cast<float>(At(x, y) / 0.7154 / 2.0),
                0.0F, 1.0F};
        }
        return picture;
    }
    // The light with nothing over `limit`, as the game's meter weighs the picture.
    [[nodiscard]] double Limited(double limit) const
    {
        constexpr std::array kColumns{4, 3, 3, 4, 2, 2, 4, 3, 3, 4};
        constexpr std::array kRows{3, 2, 3, 3, 2, 3};
        double sum{}, weights{};
        for (UINT y = 0; y < kBlocksHigh; ++y)
            for (UINT x = 0; x < kBlocksWide; ++x)
            {
                const double weight = kColumns[x * 10U / kBlocksWide] * kRows[y * 6U / kBlocksHigh];
                sum += weight * std::min(At(x, y), limit);
                weights += weight;
            }
        return sum / weights;
    }
    [[nodiscard]] double Plain() const { return Limited(std::numeric_limits<double>::infinity()); }
    // The light that nothing in view passes four times, found from both sides.
    [[nodiscard]] double Steady() const
    {
        double low{}, high = Plain();
        for (int step = 0; step < 100; ++step)
        {
            const double middle = (low + high) / 2.0;
            (Limited(4.0 * (middle + 0.001)) > middle ? low : high) = middle;
        }
        return high;
    }
    // The light that Steady Exposure's level needs at least: that, or one stop less than the game's reading.
    [[nodiscard]] double Least() const { return std::max(Steady(), (Plain() + 0.001) / 2.0 - 0.001); }
};

// Longer than any change of light takes, in seconds.
inline constexpr double kLongTime{1.0e6};

// One frame of the game with a room in view: the share of the way that its step goes, 0 in a pause, and the time since
// the frame before.
struct Sight
{
    Room room;
    float share{kShare};
    double seconds{kLongTime};
};

// Steady Exposure's level from where the game's had settled: the game's steps toward the game's reading, but none while
// it lies between that and the least it needs.
struct SteadyAdaptation : Adaptation
{
    // For how many seconds it has had far to go up.
    double rising{};

    // After a frame of which the level without it has made `without`.
    double Next(const Sight& sight, const Adaptation& without)
    {
        if (sight.share > 0.0F) Move(sight, without);
        else (void)GameStep({Even(sight.room.Plain()), 0.0F});
        return std::exp2(stops) - 0.001;
    }

private:
    static constexpr double kAnyStops{64.0};

    void Move(const Sight& sight, const Adaptation& without)
    {
        const double reading = sight.room.Plain();
        const double least = sight.room.Least();
        const double shown = std::exp2(stops) - 0.001;
        if (shown < least) game = std::max(game, shown);
        const double next = GameStep({Even(reading), sight.share});
        const double most = Most(sight, next);
        if (game > reading) game = next;
        else if (game < least) game = Up(sight, {next, std::exp2(without.stops) - 0.001}, most);
        stops = speed < 1.0 ? Picture(sight, most) : std::log2(game + 0.001);
    }

    // The stops that the picture may go toward light in this frame, all of them once it has had far to go for longer than
    // a flash. The game's step no longer moves a level that the texture holds short of the light, but under 100% the
    // picture can still be on its way there.
    [[nodiscard]] double Most(const Sight& sight, double next)
    {
        const double shown = std::exp2(stops) - 0.001;
        const bool moves = next > game || std::abs(game - shown) > 0.02 * (game + 0.001);
        const bool remains = (sight.room.Least() + 0.001) / (shown + 0.001) > 1.5;
        const double gone = rising > 0.0 ? rising + std::min(sight.seconds, 0.05) : 1.0e-6;
        rising = moves && remains ? gone : 0.0;
        return rising > 0.2 ? kAnyStops : 3.0 * sight.seconds;
    }

    // Toward light: by the game's step, or by its share of the way to the level without it, whichever is further.
    [[nodiscard]] double Up(const Sight& sight, std::array<double, 2> ways, double most) const
    {
        const double furthest = std::exp2(std::min(most * std::max(speed, 1.0 / speed), kAnyStops));
        const double up = std::max(ways[0], game + (ways[1] - game) * sight.share);
        return std::max(game, std::min({up, sight.room.Least(), (game + 0.001) * furthest - 0.001}));
    }

    // Under 100% the picture follows in a slower step.
    [[nodiscard]] double Picture(const Sight& sight, double most) const
    {
        const double shown = std::exp2(stops) - 0.001;
        const double least = sight.room.Least();
        const double slower = Slower(std::log2(game + 0.001), {Even(sight.room.Plain()), sight.share});
        if (shown > sight.room.Plain()) return slower;
        return shown < least ? std::min({slower, std::log2(least + 0.001), stops + most}) : stops;
    }
};

inline HRESULT STDMETHODCALLTYPE RefuseTexture2D(
    ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D** texture) noexcept
{
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

// What a hooked draw reads the light level from.
struct LevelProbe
{
    ContextRecord& record;
    Draw next;
    ComPtr<ID3D11ShaderResourceView> level;
    static inline thread_local LevelProbe* active{};

    explicit LevelProbe(ContextRecord& observation) : record(observation), next(record.nextDraw)
    {
        active = this;
        record.nextDraw = Invoke;
    }
    ~LevelProbe()
    {
        record.nextDraw = next;
        active = nullptr;
    }
    LevelProbe(const LevelProbe&) = delete;
    LevelProbe& operator=(const LevelProbe&) = delete;

    static void STDMETHODCALLTYPE Invoke(ID3D11DeviceContext* context, UINT count, UINT start)
    {
        context->PSGetShaderResources(kToneMapLevelSlot, 1, active->level.ReleaseAndGetAddressOf());
        active->next(context, count, start);
    }
};

// Steady Exposure's texel: its level and the light that this heads for.
struct SteadyTexel
{
    double level{};
    double light{};
};

struct EyeAdaptationFixture : SharedPresentationContextFixture
{
    // Each frame reads the one that the frame before wrote.
    std::array<Texture, 2> levels;
    std::size_t last{};
    // The seconds that Steady Exposure's level had in the last look. The step itself takes a part of them.
    double gone{};
    Texture meter, average, luminance;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> step, meterStep, toneMap;
    ComPtr<ID3D11SamplerState> sampler;
    // What the game's own compute passes leave bound.
    ComPtr<ID3D11ComputeShader> tiled;
    ComPtr<ID3D11Buffer> tiledConstants;
    ComPtr<ID3D11SamplerState> tiledSampler;
    std::array<ComputeImage, 3> tiledInputs, tiledOutputs;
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
        average = CreateSizedTexture(
            gpu, {kAverageWidth, kAverageHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE});
        luminance = CreateSizedTexture(gpu, {kAverageWidth / 4U, kAverageHeight / 4U, DXGI_FORMAT_R11G11B10_FLOAT, kBoth});
        step = CreateKnown(RenoDxShaderPass::eyeAdaptation);
        // What these two draw is no matter.
        meterStep = CreateKnown(RenoDxShaderPass::sceneLuminance);
        toneMap = CreateKnown(RenoDxShaderPass::toneMapA);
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

    // The stand-in for the game's step under the name of a pass.
    [[nodiscard]] ComPtr<ID3D11PixelShader> CreateKnown(RenoDxShaderPass pass) const
    {
        auto shader = CreatePixelShader(*device.device.Get(), generated::test::kEyeAdaptationPs);
        auto* created = shader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &created);
        return shader;
    }

    void EndPresent(double speed) const
    {
        g_activeSettings.autoExposureSpeedPercent = 100.0 * speed;
        CommitEyeAdaptationAtEndPresent(device.device.Get(), g_activeSettings);
        ++g_frame;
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
        for (UINT slot = 0; slot < tiledInputs.size(); ++slot)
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
        for (UINT slot = 0; slot < tiledInputs.size(); ++slot)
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

    // The step of the game's meter that reads the average of the scene.
    void DrawMeter(const Average& picture) const
    {
        auto& context = *device.context.Get();
        context.UpdateSubresource(average.texture.Get(), 0, nullptr, picture.data(), kAverageWidth * sizeof(Float4), 0);
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, kAverageWidth / 4.0F, kAverageHeight / 4.0F, 0.0F, 1.0F};
        context.OMSetRenderTargets(1, luminance.rtv.GetAddressOf(), nullptr);
        context.RSSetViewports(1, &viewport);
        context.IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetShader(meterStep.Get(), nullptr, 0);
        context.PSSetShaderResources(0, 1, average.srv.GetAddressOf());
        context.DrawIndexed(3, 0, 0);
    }

    // A tone map that the game gives this level: Steady Exposure's texel if it read that instead. The game's level
    // is bound again after the draw.
    std::optional<SteadyTexel> ToneMap(const Texture& level) const
    {
        auto& context = *device.context.Get();
        context.OMSetRenderTargets(1, proxy.rtv.GetAddressOf(), nullptr);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetShader(toneMap.Get(), nullptr, 0);
        context.PSSetShaderResources(kToneMapLevelSlot, 1, level.srv.GetAddressOf());
        const LevelProbe probe(*record);
        context.Draw(3, 0);
        ComPtr<ID3D11ShaderResourceView> after;
        context.PSGetShaderResources(kToneMapLevelSlot, 1, &after);
        FO4HDR_WARP_CHECK(after == level.srv);
        if (probe.level == level.srv) return std::nullopt;
        FO4HDR_WARP_CHECK(probe.level && probe.level == g_steadyExposure.level.srv);
        const auto texel = ReadTexels<std::array<std::uint16_t, 4>>(
            context, g_steadyExposure.level.texture.Get(), {1U, 1U}).front();
        FO4HDR_WARP_CHECK(test::HalfToDouble(texel[3]) == 2.0F);
        return SteadyTexel{test::HalfToDouble(texel[0]), test::HalfToDouble(texel[1])};
    }

    // One frame of the game with this in view: its meter, its step and its tone map.
    std::optional<SteadyTexel> Look(const Sight& sight)
    {
        DrawMeter(sight.room.Picture());
        LARGE_INTEGER now{}, frequency{};
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&now);
        const auto rate = static_cast<double>(frequency.QuadPart);
        const auto before = now.QuadPart - static_cast<std::int64_t>(sight.seconds * rate);
        g_steadyExposure.counter = before;
        (void)Step({Even(sight.room.Plain()), sight.share});
        gone = static_cast<double>(g_steadyExposure.counter - before) / rate;
        return ToneMap(levels[last]);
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

}  // namespace fo4hdr::tests::gpu
