// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/FilmGrainResources.hpp"
#include "resources/SharedUiComposition.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <d3d11_1.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Pixel = std::array<float, 4>;
using HalfPixel = std::array<std::uint16_t, 4>;
using Codes = std::array<double, 3>;

// Larger than the noise tile, so a picture crosses its edge both ways.
constexpr UINT kPictureWidth = 264, kPictureHeight = 260;
constexpr std::size_t kPicturePixels = std::size_t{kPictureWidth} * kPictureHeight;
constexpr std::array<std::uint32_t, 2> kOffset{201, 77};
constexpr float kScale = 0.1F;
constexpr float kPeakNits = 1000.0F;

// How far FilmGrain.hlsli moves one copy of the noise tile, by the copy's column and row.
[[nodiscard]] constexpr std::array<std::uint32_t, 2> CopyShift(std::uint32_t column, std::uint32_t row)
{
    auto mixed = column * 0x9E3779B1U + row * 0x85EBCA77U;
    mixed = (mixed ^ (mixed >> 15U)) * 0xC2B2AE3DU;
    return {mixed >> 24U, (mixed >> 16U) % 256U};
}

// A sheet in which neighboring texels and channels all differ, so reading a wrong one shows. Like
// a film's, it has no strength at black and from entry 224 up.
struct TestSheet
{
    std::vector<std::int8_t> texels = std::vector<std::int8_t>(256U * 257U * 4U);
    ComPtr<ID3D11ShaderResourceView> srv;

    explicit TestSheet(ID3D11Device& gpu)
    {
        for (int row = 0; row < 257; ++row)
            for (int column = 0; column < 256; ++column)
                for (int channel = 0; channel < 4; ++channel)
                {
                    const int noise = (column * 73 + row * 151 + channel * 97) % 255 - 127;
                    const bool strong = column > 0 && column < 224;
                    const int strength = strong ? 30 + column * (channel + 2) % 90 : 0;
                    texels[At(row, column, channel)] = static_cast<std::int8_t>(row < 256 ? noise : strength);
                }
        const D3D11_SUBRESOURCE_DATA data{texels.data(), 256U * 4U, 0};
        srv = CreateSizedTexture(gpu, {256, 257, DXGI_FORMAT_R8G8B8A8_SNORM, D3D11_BIND_SHADER_RESOURCE, &data}).srv;
    }

    static std::size_t At(std::size_t row, std::size_t column, std::size_t channel)
    {
        return (row * 256U + column) * 4U + channel;
    }

    // The noise at a position of the moved picture: its copy's own, and over a copy's first 8
    // pixels a mix with the copies before it.
    [[nodiscard]] double Noise(std::uint32_t x, std::uint32_t y, std::size_t channel) const
    {
        const auto weights = [](std::uint32_t position) {
            const auto angle = std::min((position % 256U + 0.5) / 8.0, 1.0) * std::numbers::pi / 2.0;
            return std::array{std::sin(angle), std::cos(angle)};
        };
        const auto across = weights(x), down = weights(y);
        double noise{};
        for (std::uint32_t left = 0; left < 2U; ++left)
            for (std::uint32_t up = 0; up < 2U; ++up)
            {
                const auto shift = CopyShift(x / 256U - left, y / 256U - up);
                noise += across[left] * down[up] *
                    (texels[At((y + shift[1]) % 256U, (x + shift[0]) % 256U, channel)] / 127.0);
            }
        return noise;
    }

    // FilmGrain.hlsli's sum. Where the code lies on the line between two strengths, `nudge` picks
    // the lower or the upper one.
    [[nodiscard]] double Grained(double code, std::size_t pixel, std::size_t channel, double nudge) const
    {
        const auto x = static_cast<std::uint32_t>(pixel % kPictureWidth) + kOffset[0];
        const auto y = static_cast<std::uint32_t>(pixel / kPictureWidth) + kOffset[1];
        const auto entry = static_cast<std::size_t>(std::clamp(code + nudge, 0.0, 1.0) * 255.0 + 0.5);
        return std::clamp(
            code + Noise(x, y, channel) * (texels[At(256U, entry, channel)] / 127.0) * kScale, 0.0, 1.0);
    }
};

// Large grain would show a repeat where a copy is moved almost like the one beside or above it. Over
// 32 x 18 copies, an 8K picture, one pair in a hundred may be.
void CheckCopies()
{
    const auto alike = [](std::uint32_t one, std::uint32_t other) {
        const auto apart = (one - other) % 256U;
        return std::min(apart, 256U - apart) < 6U;
    };
    int close{}, pairs{};
    for (std::uint32_t row = 1; row < 18U; ++row)
        for (std::uint32_t column = 1; column < 32U; ++column)
            for (const auto& before : {CopyShift(column - 1U, row), CopyShift(column, row - 1U)})
            {
                const auto shift = CopyShift(column, row);
                close += alike(shift[0], before[0]) && alike(shift[1], before[1]) ? 1 : 0;
                ++pairs;
            }
    FO4HDR_WARP_CHECK(close * 100 <= pairs);
}

struct GrainCase
{
    std::string_view name;
    double tolerance;
};

// `after` is `before` with every pixel's own grain.
void CheckGrain(const TestSheet& sheet, const GrainCase& test, const std::vector<Codes>& before,
    const std::vector<Codes>& after)
{
    double worst{};
    std::size_t changed{};
    for (std::size_t pixel = 0; pixel < before.size(); ++pixel)
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto code = before[pixel][channel], actual = after[pixel][channel];
            const auto miss = [&](double nudge) {
                return std::abs(actual - sheet.Grained(code, pixel, channel, nudge));
            };
            worst = std::max(worst, std::min(miss(-1.0e-5), miss(1.0e-5)));
            changed += std::abs(actual - code) > 0.01 ? 1U : 0U;
        }
    std::cout << test.name << " film grain: largest error " << worst << " codes, changed " << changed << " of "
              << before.size() * 3U << '\n';
    FO4HDR_WARP_CHECK(worst <= test.tolerance);
    FO4HDR_WARP_CHECK(changed > before.size());
}

struct TemporalPicture
{
    std::vector<Pixel> color;
    std::vector<std::array<std::uint8_t, 4>> history;
    bool operator==(const TemporalPicture&) const = default;
};

// A dark-to-white ramp with an irregular texture and color, so that no two neighbors have the same
// luma, which rounding would order differently in two programs.
[[nodiscard]] Codes SceneCodes(std::size_t pixel)
{
    const auto ramp = 0.01 + 0.96 * static_cast<double>(pixel % kPictureWidth) / (kPictureWidth - 1U);
    const auto texture = [&](std::uint64_t channel) {
        const auto mixed = FilmGrainOffset(pixel * 3U + channel);
        return 0.9 + 0.1 * (mixed[0] * 256.0 + mixed[1]) / 65536.0;
    };
    return {ramp * texture(0), ramp * texture(1), ramp * texture(2)};
}

// Temporal AA over FP32 images, whose stores do not round the codes the grain is compared at.
class TemporalDraws
{
public:
    // `light` is the scene's light at display code 1.
    TemporalDraws(Device& device, ID3D11ShaderResourceView* sheet, double light, bool codes) :
        device_(device), sheet_(sheet)
    {
        auto& gpu = *device.device.Get();
        std::vector<Pixel> scene(kPicturePixels);
        for (std::size_t pixel = 0; pixel < scene.size(); ++pixel)
        {
            const auto source = SceneCodes(pixel);
            for (std::size_t channel = 0; channel < 3; ++channel)
                scene[pixel][channel] = static_cast<float>(
                    codes ? source[channel] : std::pow(source[channel], 2.2) * light);
        }
        const auto texture = [&gpu](const std::vector<Pixel>& pixels) {
            const D3D11_SUBRESOURCE_DATA data{pixels.data(), kPictureWidth * sizeof(Pixel), 0};
            return CreateSizedTexture(gpu, {kPictureWidth, kPictureHeight, DXGI_FORMAT_R32G32B32A32_FLOAT,
                D3D11_BIND_SHADER_RESOURCE, &data});
        };
        scene_ = texture(scene);
        still_ = texture(std::vector<Pixel>(kPicturePixels));
        depth_ = texture(std::vector<Pixel>(kPicturePixels, Pixel{0.5F, 0.0F, 0.0F, 1.0F}));
        color_ = CreateSizedTexture(gpu,
            {kPictureWidth, kPictureHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
        history_ = CreateSizedTexture(gpu,
            {kPictureWidth, kPictureHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET});
        constexpr auto width = static_cast<float>(kPictureWidth), height = static_cast<float>(kPictureHeight);
        filter_ = CreateConstantBuffer(gpu, TemporalConstants{{{{1.0F / 128.0F, 0, width, height}, {},
            {1, 0, 0, 0}, {1 / width, 1 / height, 0, 0}, {1, 1, 0.21F, 0.21F}, {0, 0, width, height}}}});
        sampler_ = CreateClampPointSampler(gpu);
        vertex_ = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    }

    [[nodiscard]] TemporalPicture Draw(ID3D11PixelShader* shader, const ToneMapConstants& settings)
    {
        auto& context = *device_.context.Get();
        const auto constants = CreateConstantBuffer(*device_.device.Get(), settings);
        const std::array inputs{scene_.srv.Get(), still_.srv.Get(), still_.srv.Get(), depth_.srv.Get(), still_.srv.Get()};
        std::array<ID3D11SamplerState*, 5> samplers{};
        samplers.fill(sampler_.Get());
        const std::array targets{history_.rtv.Get(), color_.rtv.Get()};
        const D3D11_VIEWPORT viewport{0, 0, kPictureWidth, kPictureHeight, 0, 1};
        context.IASetInputLayout(nullptr);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context.RSSetViewports(1, &viewport);
        context.VSSetShader(vertex_.Get(), nullptr, 0);
        context.PSSetShader(shader, nullptr, 0);
        context.PSSetConstantBuffers(2, 1, filter_.GetAddressOf());
        context.PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, constants.GetAddressOf());
        context.PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context.PSSetShaderResources(kFilmGrainSlot, 1, &sheet_);
        context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        context.OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
        context.Draw(3, 0);
        context.ClearState();
        return {ReadTexturePixels<Pixel>(device_, color_),
            ReadTexturePixels<std::array<std::uint8_t, 4>>(device_, history_)};
    }

private:
    Device& device_;
    ID3D11ShaderResourceView* sheet_;
    Texture scene_, still_, depth_, color_, history_;
    ComPtr<ID3D11Buffer> filter_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11VertexShader> vertex_;
};

[[nodiscard]] ToneMapConstants TemporalSettings(DitherTarget target, float peakNits = kPeakNits)
{
    ToneMapConstants settings{.productionMode = 3U, .displayPeakNits = peakNits,
        .sceneReferenceWhiteNits = kReferenceWhiteNits, .uiTransportWhiteNits = kReferenceWhiteNits};
    settings.thinLineThreshold = static_cast<float>(TemporalThinLineThreshold(peakNits));
    settings.ditherTarget = static_cast<std::uint32_t>(target);
    settings.filmGrainOffset = kOffset;
    settings.filmGrainScale = kScale;
    return settings;
}

[[nodiscard]] std::vector<Codes> CodesOf(const TemporalPicture& picture, const auto& convert)
{
    std::vector<Codes> codes(picture.color.size());
    std::ranges::transform(picture.color, codes.begin(), convert);
    return codes;
}

// UI-relative BT.2020 light as display codes.
[[nodiscard]] Codes DisplayCodes(const LinearRgb& light)
{
    const auto code = [](double value) {
        return std::pow(std::clamp(value * kReferenceWhiteNits / kPeakNits, 0.0, 1.0), 1.0 / 2.2);
    };
    return {code(light.red), code(light.green), code(light.blue)};
}

// The presented image stores the UI's encoding: signed gamma 2.2 of BT.709 light.
[[nodiscard]] Codes DisplayCodesOfUi(const Pixel& stored)
{
    const auto light = [](float code) { return std::copysign(std::pow(std::abs(double{code}), 2.2), double{code}); };
    return DisplayCodes(ConvertBt709ToBt2020({light(stored[0]), light(stored[1]), light(stored[2])}));
}

// HDR adds the grain once, to the presented image only: the history and every other target stay
// the plain program's, bit for bit.
void CheckHdrProgram(Device& device, const TestSheet& sheet)
{
    auto& gpu = *device.device.Get();
    const auto plain = CreatePixelShader(gpu, generated::kTemporalAa2);
    const auto grain = CreatePixelShader(gpu, generated::kTemporalAa2Grain);
    TemporalDraws draws(device, sheet.srv.Get(), kPeakNits / kReferenceWhiteNits, false);
    for (const auto target : {DitherTarget::none, DitherTarget::r11g11b10Float, DitherTarget::unorm8})
    {
        const auto settings = TemporalSettings(target);
        FO4HDR_WARP_CHECK(draws.Draw(grain.Get(), settings) == draws.Draw(plain.Get(), settings));
    }
    const auto linear = draws.Draw(plain.Get(), TemporalSettings(DitherTarget::none));
    auto settings = TemporalSettings(DitherTarget::sharedUi);
    const auto encoded = draws.Draw(plain.Get(), settings);
    const auto grained = draws.Draw(grain.Get(), settings);
    FO4HDR_WARP_CHECK(grained.history == encoded.history);
    CheckGrain(sheet, {"HDR temporal AA", 2.0e-4}, CodesOf(linear, [](const Pixel& pixel) {
        return DisplayCodes({pixel[0], pixel[1], pixel[2]});
    }), CodesOf(grained, DisplayCodesOfUi));
    settings.filmGrainScale = 0.0F;
    FO4HDR_WARP_CHECK(draws.Draw(grain.Get(), settings) == encoded);
}

[[nodiscard]] Codes StoredCodes(const Pixel& pixel) { return {pixel[0], pixel[1], pixel[2]}; }

// SDR filters the game's codes as they are. HDR's program does the same at a peak of 203 nits,
// where its code is the game's, so without grain or a dither the two give one picture.
void CheckGameCodes(Device& device, std::string_view name, const ComPtr<ID3D11PixelShader>& hdr,
    const std::vector<Codes>& actual)
{
    TemporalDraws light(device, nullptr, 1.0, false);
    const auto reference =
        light.Draw(hdr.Get(), TemporalSettings(DitherTarget::none, kReferenceWhiteNits));
    const auto expected = CodesOf(reference, [](const Pixel& pixel) {
        const auto code = [](float value) { return std::pow(std::max(double{value}, 0.0), 1.0 / 2.2); };
        return Codes{code(pixel[0]), code(pixel[1]), code(pixel[2])};
    });
    std::size_t apart{};
    for (std::size_t pixel = 0; pixel < actual.size(); ++pixel)
        for (std::size_t channel = 0; channel < 3; ++channel)
            apart += std::abs(actual[pixel][channel] - expected[pixel][channel]) > 1.0e-4 ? 1U : 0U;
    std::cout << name << ": " << apart << " codes differ from the 203-nit program\n";
    FO4HDR_WARP_CHECK(apart == 0U);
}

// Whatever peak the SDR profile holds changes nothing.
void CheckSdrProgram(Device& device, const TestSheet& sheet)
{
    auto& gpu = *device.device.Get();
    const auto sdr = CreatePixelShader(gpu, generated::kTemporalAa2SdrGrain);
    TemporalDraws codes(device, sheet.srv.Get(), 1.0, true);
    auto settings = TemporalSettings(DitherTarget::sharedUi);
    const auto grained = codes.Draw(sdr.Get(), settings);
    settings.filmGrainScale = 0.0F;
    const auto clean = codes.Draw(sdr.Get(), settings);
    const auto actual = CodesOf(clean, StoredCodes);
    CheckGameCodes(device, "SDR temporal AA without grain",
        CreatePixelShader(gpu, generated::kTemporalAa2), actual);
    FO4HDR_WARP_CHECK(grained.history == clean.history);
    CheckGrain(sheet, {"SDR temporal AA", 1.0e-5}, actual, CodesOf(grained, StoredCodes));
    settings.displayPeakNits = kReferenceWhiteNits;
    settings.thinLineThreshold = 0.02F;
    FO4HDR_WARP_CHECK(codes.Draw(sdr.Get(), settings) == clean);
}

// The largest move of a code from `exact`, as the share of the store's step that `share` makes of
// it, and the largest average move of a channel, in 8-bit codes.
[[nodiscard]] std::array<double, 2> DitherMoves(
    const TemporalPicture& exact, const TemporalPicture& dithered, const auto& share)
{
    double largest{}, average{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        double sum{};
        for (std::size_t pixel = 0; pixel < exact.color.size(); ++pixel)
        {
            const double code = exact.color[pixel][channel];
            const auto move = dithered.color[pixel][channel] - code;
            largest = std::max(largest, share(code, move, channel));
            sum += move * 255.0;
        }
        average = std::max(average, std::abs(sum) / static_cast<double>(exact.color.size()));
    }
    return {largest, average};
}

// An 8-bit store's dither moves each code by one at most and none on average, an 11-bit store's
// adds less than one stored step, and the history holds neither.
void CheckSdrDither(TemporalDraws& codes, ID3D11PixelShader* program, const TemporalPicture& exact)
{
    const auto eight = codes.Draw(program, TemporalSettings(DitherTarget::unorm8));
    const auto rounded = DitherMoves(exact, eight,
        [](double, double move, std::size_t) { return std::abs(move) * 255.0; });
    std::cout << "SDR temporal AA dither: largest " << rounded[0] << " codes, average "
              << rounded[1] << '\n';
    FO4HDR_WARP_CHECK(rounded[0] > 0.9 && rounded[0] < 1.0001 && rounded[1] < 0.01);
    const auto eleven = codes.Draw(program, TemporalSettings(DitherTarget::r11g11b10Float));
    // A stored step is at most a 64th of the value, for blue a 32nd, or of the smallest normal
    // below that.
    const auto truncated =
        DitherMoves(exact, eleven, [](double code, double move, std::size_t channel) {
            const auto step = std::max(code, 0x1p-14) / (channel == 2 ? 32.0 : 64.0);
            return move < -1.0e-7 ? 2.0 : move / step;
        });
    FO4HDR_WARP_CHECK(truncated[0] > 0.9 && truncated[0] < 1.0001);
    FO4HDR_WARP_CHECK(eight.history == exact.history && eleven.history == exact.history);
}

void CheckSdrDithers(Device& device, const TestSheet& sheet)
{
    auto& gpu = *device.device.Get();
    const auto temporal = CreatePixelShader(gpu, generated::kTemporalAaSdr);
    const auto temporal2 = CreatePixelShader(gpu, generated::kTemporalAa2Sdr);
    const auto grain = CreatePixelShader(gpu, generated::kTemporalAa2SdrGrain);
    TemporalDraws codes(device, sheet.srv.Get(), 1.0, true);
    const auto exact = codes.Draw(temporal.Get(), TemporalSettings(DitherTarget::none));
    const auto exact2 = codes.Draw(temporal2.Get(), TemporalSettings(DitherTarget::none));
    CheckGameCodes(device, "SDR temporal AA, power armor",
        CreatePixelShader(gpu, generated::kTemporalAa), CodesOf(exact, StoredCodes));
    CheckGameCodes(device, "SDR temporal AA", CreatePixelShader(gpu, generated::kTemporalAa2),
        CodesOf(exact2, StoredCodes));
    const auto shared = TemporalSettings(DitherTarget::sharedUi);
    FO4HDR_WARP_CHECK(codes.Draw(temporal2.Get(), shared) == exact2);
    CheckSdrDither(codes, temporal.Get(), exact);
    CheckSdrDither(codes, temporal2.Get(), exact2);
    const auto grained = codes.Draw(grain.Get(), TemporalSettings(DitherTarget::none));
    CheckSdrDither(codes, grain.Get(), grained);
}

// The UI seed adds the same grain to a scene that temporal AA stored without it, in place and
// through its copy alike. Light no display code holds keeps its value.
void CheckUiSeed(Device& device, const TestSheet& sheet)
{
    auto& gpu = *device.device.Get();
    ComPtr<ID3D11DeviceContext1> context1;
    CheckHresult(device.context.As(&context1), "Query context for the grained seed");
    constexpr UINT bind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
    std::vector<HalfPixel> scene(kPicturePixels);
    constexpr float sceneWhite = 300.0F, uiWhite = 203.0F, light = kPeakNits / sceneWhite;
    for (std::size_t pixel = 0; pixel < scene.size(); ++pixel)
    {
        const auto source = SceneCodes(pixel);
        const auto value = [&](std::size_t channel) {
            return FloatToBinary16(static_cast<float>(std::pow(source[channel], 2.2) * light));
        };
        scene[pixel] = {value(0), value(1), value(2), FloatToBinary16(1.0F)};
    }
    // An upscaler's overshoot in the first two pixels: past the peak, and below zero.
    const std::array outside{HalfPixel{FloatToBinary16(1.5F * light), FloatToBinary16(1.2F * light),
        FloatToBinary16(1.1F * light), FloatToBinary16(1.0F)}, HalfPixel{FloatToBinary16(-0.02F),
        FloatToBinary16(-0.01F), FloatToBinary16(-0.01F), FloatToBinary16(1.0F)}};
    std::ranges::copy(outside, scene.begin());
    const D3D11_SUBRESOURCE_DATA data{scene.data(), kPictureWidth * sizeof(HalfPixel), 0};
    const auto source = CreateSizedTexture(gpu,
        {kPictureWidth, kPictureHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    auto target = CreateSizedTexture(gpu, {kPictureWidth, kPictureHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, bind});
    SharedUiComposition seed;
    FO4HDR_WARP_CHECK(seed.Create(&gpu, kPictureWidth, kPictureHeight));
    const auto run = [&](const SharedUiGrain& grain, ID3D11UnorderedAccessView* uav) {
        device.context->CopyResource(target.texture.Get(), source.texture.Get());
        // The game's bindings at the slot the sheet borrows return.
        auto* theirs = source.srv.Get();
        device.context->PSSetShaderResources(1, 1, &theirs);
        device.context->CSSetShaderResources(1, 1, &theirs);
        FO4HDR_WARP_CHECK(seed.Seed(device.context.Get(), context1.Get(),
            {target.srv.Get(), target.rtv.Get(), {sceneWhite, uiWhite}, SharedUiSeedMode::linearScene, uav, grain}));
        ComPtr<ID3D11ShaderResourceView> pixelInput, computeInput;
        device.context->PSGetShaderResources(1, 1, &pixelInput);
        device.context->CSGetShaderResources(1, 1, &computeInput);
        FO4HDR_WARP_CHECK(pixelInput.Get() == theirs && computeInput.Get() == theirs);
        device.context->ClearState();
        return ReadTexturePixels<HalfPixel>(device, target);
    };
    const SharedUiGrain grain{sheet.srv.Get(), kOffset, kScale, kPeakNits};
    const auto plain = run({}, target.uav.Get());
    FO4HDR_WARP_CHECK(run({}, nullptr) == plain);
    FO4HDR_WARP_CHECK(run({nullptr, kOffset, kScale, kPeakNits}, target.uav.Get()) == plain);
    const auto grained = run(grain, target.uav.Get());
    FO4HDR_WARP_CHECK(run(grain, nullptr) == grained);
    FO4HDR_WARP_CHECK(std::equal(plain.begin(), plain.begin() + outside.size(), grained.begin()));
    const auto codes = [&](const std::vector<HalfPixel>& stored) {
        std::vector<Codes> result(stored.size());
        std::ranges::transform(stored, result.begin(), [&](const HalfPixel& pixel) {
            return DisplayCodesOfUi({Binary16ToFloat(pixel[0]), Binary16ToFloat(pixel[1]), Binary16ToFloat(pixel[2]), 1});
        });
        return result;
    };
    std::vector<Codes> before(scene.size());
    for (std::size_t pixel = 0; pixel < scene.size(); ++pixel)
        for (std::size_t channel = 0; channel < 3; ++channel)
            before[pixel][channel] = std::pow(
                std::clamp(Binary16ToFloat(scene[pixel][channel]) / double{light}, 0.0, 1.0), 1.0 / 2.2);
    // One FP16 step of the store, and of the largest channel through the conversion back.
    CheckGrain(sheet, {"UI seed", 4.0e-3}, before, codes(grained));
}

HRESULT STDMETHODCALLTYPE FailTexture2D(ID3D11Device*, const D3D11_TEXTURE2D_DESC*,
    const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D** texture) noexcept
{
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

[[nodiscard]] FilmGrainRequest DefaultRequest(double peakNits)
{
    HdrSettings settings{};
    settings.displayPeakNits = peakNits;
    return {.source = FilmGrainSourceFor(settings, false), .amountPercent = 100.0, .longEdge = 2560U, .filmFrame = 5U};
}

// The sheet follows its film, display and Grain Size, and the grain its amount, the picture's size
// and the film frame, whose changes alone keep the sheet.
void CheckResource(Device& device)
{
    auto* gpu = device.device.Get();
    ResetFilmGrainResources();
    FO4HDR_WARP_CHECK(!UpdateFilmGrain(gpu, {}));
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet);
    auto request = DefaultRequest(1000.0);
    FO4HDR_WARP_CHECK(UpdateFilmGrain(gpu, request));
    const auto sheet = g_filmGrain.sheet;
    FO4HDR_WARP_CHECK(sheet != nullptr);
    FO4HDR_WARP_CHECK(g_filmGrain.offset == FilmGrainOffset(5U));
    FO4HDR_WARP_CHECK(g_filmGrain.scale == g_filmGrain.sheetScale);
    FO4HDR_WARP_CHECK(!UpdateFilmGrain(gpu, request));
    request.filmFrame = 6U;
    FO4HDR_WARP_CHECK(UpdateFilmGrain(gpu, request));
    FO4HDR_WARP_CHECK(g_filmGrain.offset == FilmGrainOffset(6U));
    request.amountPercent = 50.0;
    request.longEdge = 3840U;
    FO4HDR_WARP_CHECK(UpdateFilmGrain(gpu, request));
    FO4HDR_WARP_CHECK(std::abs(g_filmGrain.scale / g_filmGrain.sheetScale - 0.75F) < 1.0e-6F);
    FO4HDR_WARP_CHECK(g_filmGrain.sheet == sheet);
    request.source->sizePercent = 200.0;
    (void)UpdateFilmGrain(gpu, request);
    FO4HDR_WARP_CHECK(g_filmGrain.sheet != nullptr);
    FO4HDR_WARP_CHECK(g_filmGrain.sheet != sheet);
    const auto coarse = g_filmGrain.sheet;
    (void)UpdateFilmGrain(gpu, DefaultRequest(600.0));
    FO4HDR_WARP_CHECK(g_filmGrain.sheet != nullptr);
    FO4HDR_WARP_CHECK(g_filmGrain.sheet != coarse);
    FO4HDR_WARP_CHECK(UpdateFilmGrain(gpu, {}));
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet);
    FO4HDR_WARP_CHECK(g_filmGrain.scale == 0.0F);
}

// A failed upload waits for another request or a reset instead of trying again every Present.
void CheckFailedUpload(Device& device)
{
    auto* gpu = device.device.Get();
    const auto request = DefaultRequest(1000.0);
    ResetFilmGrainResources();
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&FailTexture2D));
        FO4HDR_WARP_CHECK(!UpdateFilmGrain(gpu, request));
    }
    FO4HDR_WARP_CHECK(!UpdateFilmGrain(gpu, request));
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet);
    ResetFilmGrainResources();
    FO4HDR_WARP_CHECK(UpdateFilmGrain(gpu, request));
    FO4HDR_WARP_CHECK(g_filmGrain.sheet != nullptr);
    ResetFilmGrainResources();
}

// SDR mode with the settings that leave every shader to the game.
struct SdrTemporalFixture : SharedPresentationContextFixture
{
    SdrTemporalFixture(Device& source, bool dithering) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PluginConfiguration configuration{};
        configuration.sdrSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
        configuration.sdrSettings.localToneMapping.enabled = false;
        configuration.interfaceSettings.dithering = dithering;
        InitializeLiveSettings(configuration);
        SetSdrModeActive(true);
        FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    }
    ~SdrTemporalFixture()
    {
        ResetFilmGrainResources();
        SetSdrModeActive(false);
        ResetShaderRegistry();
        g_activeDithering = true;
    }
    SdrTemporalFixture(const SdrTemporalFixture&) = delete;
    SdrTemporalFixture& operator=(const SdrTemporalFixture&) = delete;

    void EndPresent() { CommitFilmGrainAtEndPresent(device.device.Get(), device.context.Get()); }

    // Flips the menu's Dithering switch as end Present commits it.
    void CommitDithering(bool on)
    {
        HdrInterfaceSettings draft{};
        draft.dithering = on;
        InitializeSettingsMenu({HdrSettings{}, g_activeSettings}, draft, false);
        SelectSettingsMenuProfile(true);
        CommitUiDraft(device.device.Get(), device.context.Get());
    }

    // Whether the game's temporal AA gives way to this program of ours when the game binds it, or
    // stays when that is null.
    bool Draws(const ComPtr<ID3D11PixelShader>& ours,
        RenoDxShaderPass pass = RenoDxShaderPass::taa2)
    {
        ResetShaderRegistry();
        auto* game = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &game);
        device.context->PSSetShader(game, nullptr, 0);
        ComPtr<ID3D11PixelShader> bound;
        device.context->PSGetShader(&bound, nullptr, nullptr);
        return bound.Get() == (ours ? ours.Get() : game);
    }

    // The stored red codes of a flat 0.5 that the bound shader filters in the game's own format.
    std::vector<std::uint8_t> DrawFlat()
    {
        auto& gpu = *device.device.Get();
        constexpr UINT bind = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        const auto image = [&gpu](DXGI_FORMAT format) { return CreateTexture(gpu, format, bind); };
        const auto scene = image(DXGI_FORMAT_R16G16B16A16_FLOAT), still = image(DXGI_FORMAT_R16G16B16A16_FLOAT);
        auto color = image(DXGI_FORMAT_R8G8B8A8_UNORM);
        const auto history = image(DXGI_FORMAT_R8G8B8A8_UNORM);
        constexpr float half[4]{0.5F, 0.5F, 0.5F, 1.0F};
        device.context->ClearRenderTargetView(scene.rtv.Get(), half);
        constexpr auto width = static_cast<float>(kWidth), height = static_cast<float>(kHeight);
        const auto filter = CreateConstantBuffer(gpu, TemporalConstants{{{{1.0F / 128.0F, 0, width, height}, {},
            {1, 0, 0, 0}, {1 / width, 1 / height, 0, 0}, {1, 1, 0, 1}, {0, 0, width, height}}}});
        const auto sampler = CreateClampPointSampler(gpu);
        const std::array inputs{scene.srv.Get(), still.srv.Get(), still.srv.Get(), still.srv.Get(), still.srv.Get()};
        std::array<ID3D11SamplerState*, 5> samplers{};
        samplers.fill(sampler.Get());
        const std::array targets{history.rtv.Get(), color.rtv.Get()};
        device.context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
        device.context->PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        device.context->PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        device.context->PSSetConstantBuffers(2, 1, filter.GetAddressOf());
        device.context->Draw(3, 0);
        ComPtr<ID3D11ShaderResourceView> borrowed;
        device.context->PSGetShaderResources(kFilmGrainSlot, 1, &borrowed);
        FO4HDR_WARP_CHECK(!borrowed);
        device.context->OMSetRenderTargets(1, proxy.rtv.GetAddressOf(), nullptr);
        std::vector<std::uint8_t> codes;
        for (const auto& texel : ReadTexturePixels<std::array<std::uint8_t, 4>>(device, color))
            codes.push_back(texel[0]);
        return codes;
    }
};

// Without Dithering, the film grain switch alone decides in gameplay who draws temporal AA in SDR,
// and the end of Present applies it.
void CheckSdrFrames(Device& device)
{
    SdrTemporalFixture fixture(device, false);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet && fixture.Draws(nullptr));
    g_activeSettings.filmGrain = true;
    g_liveSettingsThreadCompatible = false;
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet);
    g_liveSettingsThreadCompatible = true;
    fixture.EndPresent();
    const auto& grain = g_replacements.temporalAa2Grain;
    FO4HDR_WARP_CHECK(g_filmGrain.sheet && !g_filmGrain.source->displayPeakNits);
    FO4HDR_WARP_CHECK(fixture.Draws(grain));
    // A sheet that raises every code by the scale shows which constants and texture a draw read.
    g_filmGrain.sheet = LiftingSheet(*device.device.Get());
    g_filmGrain.offset = kLiftingOffset;
    g_filmGrain.scale = 0.1F;
    FO4HDR_WARP_CHECK(PublishReplacementSettings(device.context.Get(), g_activeSettings, g_settingsGeneration));
    FO4HDR_WARP_CHECK(fixture.Draws(grain));
    const auto codes = fixture.DrawFlat();
    FO4HDR_WARP_CHECK(std::ranges::all_of(codes, [](std::uint8_t code) { return code == 153U; }));
    if (codes.front() != 153U)
        std::cerr << "SDR film grain stored " << unsigned{codes.front()} << '\n';
    // The game's own shader draws on loading screens and without the constants that place the grain.
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(fixture.Draws(nullptr));
    g_gameplayReadyApplied = true;
    const auto constants = std::exchange(g_replacements.ditheredOperatorConstants[2], nullptr);
    FO4HDR_WARP_CHECK(fixture.Draws(nullptr));
    g_replacements.ditheredOperatorConstants[2] = constants;
    g_activeSettings.filmGrain = false;
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!g_filmGrain.sheet && fixture.Draws(nullptr));
    FO4HDR_WARP_CHECK(!g_replacements.sdrSubstitutionDisabled);
}

// Whether both codes round a value half way between them, and no other is stored.
[[nodiscard]] bool SpreadOver(const std::vector<std::uint8_t>& codes, std::uint8_t lower)
{
    const auto count = [&codes](int code) { return std::ranges::count(codes, code); };
    const auto below = count(lower), above = count(lower + 1);
    return below > 0 && above > 0 && below + above == static_cast<std::ptrdiff_t>(codes.size());
}

// With Dithering on, ours takes both of the game's temporal AAs as soon as a tone-map or LUT
// setting leaves neutral, on loading screens too, and film grain's program dithers its own codes
// whatever the settings.
void CheckSdrDitheredFrames(Device& device)
{
    SdrTemporalFixture fixture(device, true);
    const auto& temporal = g_replacements.temporalAa;
    const auto& temporal2 = g_replacements.temporalAa2;
    const auto& grain = g_replacements.temporalAa2Grain;
    FO4HDR_WARP_CHECK(fixture.Draws(nullptr, RenoDxShaderPass::taa) && fixture.Draws(nullptr));
    g_activeSettings.vanillaColorGradingLuminancePercent = 50.0;
    FO4HDR_WARP_CHECK(fixture.Draws(temporal2));
    g_activeSettings.vanillaColorGradingLuminancePercent = 100.0;
    g_activeSettings.exposureEv = 0.5;
    for (const auto pass : {RenoDxShaderPass::taa, RenoDxShaderPass::taa2})
    {
        const auto& ours = pass == RenoDxShaderPass::taa ? temporal : temporal2;
        FO4HDR_WARP_CHECK(fixture.Draws(ours, pass) && SpreadOver(fixture.DrawFlat(), 127U));
    }
    // A loading screen. Before a frame's first draw, a bind would end it and leave Present a check.
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(fixture.Draws(temporal, RenoDxShaderPass::taa) && fixture.Draws(temporal2));
    FO4HDR_WARP_CHECK(!g_gameplayReadyApplied.exchange(true));
    fixture.CommitDithering(false);
    FO4HDR_WARP_CHECK(fixture.Draws(nullptr, RenoDxShaderPass::taa) && fixture.Draws(nullptr));
    fixture.CommitDithering(true);
    // The end of Present brings the grain's strength, which follows the picture's size, to the
    // constants that dither.
    g_activeSettings.filmGrain = true;
    const auto width = std::exchange(g_presentation.width, 2560U);
    fixture.EndPresent();
    g_presentation.width = width;
    g_filmGrain.sheet = LiftingSheet(*device.device.Get());
    g_filmGrain.offset = kLiftingOffset;
    FO4HDR_WARP_CHECK(fixture.Draws(temporal, RenoDxShaderPass::taa));
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(fixture.Draws(temporal2));
    g_gameplayReadyApplied = true;
    FO4HDR_WARP_CHECK(fixture.Draws(grain));
    const auto placed = fixture.DrawFlat();
    FO4HDR_WARP_CHECK(std::ranges::min(placed) > 128U);
    g_activeSettings.exposureEv = 0.0;
    g_filmGrain.scale = 26.0F / 255.0F;
    FO4HDR_WARP_CHECK(PublishReplacementSettings(
        device.context.Get(), g_activeSettings, g_settingsGeneration));
    FO4HDR_WARP_CHECK(fixture.Draws(grain) && SpreadOver(fixture.DrawFlat(), 153U));
    FO4HDR_WARP_CHECK(!g_replacements.sdrSubstitutionDisabled);
}

}  // namespace

ComPtr<ID3D11ShaderResourceView> LiftingSheet(ID3D11Device& gpu)
{
    const std::vector<std::int8_t> ones(256U * 257U * 4U, 127);
    const D3D11_SUBRESOURCE_DATA data{ones.data(), 256U * 4U, 0};
    return CreateSizedTexture(gpu, {256, 257, DXGI_FORMAT_R8G8B8A8_SNORM, D3D11_BIND_SHADER_RESOURCE, &data}).srv;
}

void VerifyFilmGrain(Device& device)
{
    const TestSheet sheet(*device.device.Get());
    CheckCopies();
    CheckHdrProgram(device, sheet);
    CheckSdrProgram(device, sheet);
    CheckSdrDithers(device, sheet);
    CheckUiSeed(device, sheet);
    CheckResource(device);
    CheckFailedUpload(device);
    CheckDebugMessages(device);
    CheckSdrFrames(device);
    CheckSdrDitheredFrames(device);
}

}  // namespace fo4hdr::tests::gpu
