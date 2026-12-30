// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "ToneMapPrograms.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderPixels.hpp"
#include "reference/ShaderReference.hpp"
#include "DrawObservation.hpp"
#include "LiveSettings.hpp"
#include "resources/FilmGrainResources.hpp"
#include "resources/ReplacementShaders.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kSize = 64;
constexpr std::size_t kPixels = std::size_t{kSize} * kSize;

struct StoreCase
{
    std::uint32_t target;
    std::array<std::uint32_t, 3> padding{};
};
static_assert(sizeof(StoreCase) == 16);

// One R11G11B10_FLOAT channel: five exponent bits over six or five mantissa bits.
double DecodeSmallFloat(std::uint32_t bits, std::uint32_t mantissaBits)
{
    const auto mantissa = bits & ((1U << mantissaBits) - 1U);
    const auto exponent = static_cast<int>(bits >> mantissaBits);
    const auto fraction = static_cast<double>(mantissa) / static_cast<double>(1U << mantissaBits);
    return exponent == 0 ? std::ldexp(fraction, -14) : std::ldexp(1.0 + fraction, exponent - 15);
}

// The stored step at value: six mantissa bits for red and green, five for blue, and under
// 2^-14 the smallest normal's, since the format keeps denormals.
double SmallFloatStep(double value, std::uint32_t mantissaBits)
{
    return std::ldexp(1.0, std::max(std::ilogb(value), -14) - static_cast<int>(mantissaBits));
}

struct StoreFrame
{
    Device& device;
    const PresentationShaders& shaders;
};

// A 64x64 frame of one value through the store dither, read back as stored texels.
std::vector<std::uint32_t> DrawStore(const StoreFrame& frame, const Float4& light,
    DXGI_FORMAT format, std::uint32_t target)
{
    auto& device = frame.device;
    auto& gpu = *device.device.Get();
    const std::vector<Float4> pixels(kPixels, light);
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), kSize * sizeof(Float4), 0};
    auto source = CreateSizedTexture(gpu, {kSize, kSize, DXGI_FORMAT_R32G32B32A32_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data});
    auto output = CreateSizedTexture(gpu, {kSize, kSize, format, D3D11_BIND_RENDER_TARGET});
    const auto constants = CreateConstantBuffer(gpu, StoreCase{target});
    DrawPresentation(device, {&frame.shaders, constants.Get(), {source.srv.Get(), nullptr, nullptr, nullptr},
        output.rtv.Get(), kSize, kSize});
    device.context->CopyResource(output.staging.Get(), output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map store dither texels");
    std::vector<std::uint32_t> texels(kPixels);
    for (UINT y = 0; y < kSize; ++y)
        std::memcpy(texels.data() + std::size_t{y} * kSize,
            static_cast<const std::byte*>(mapped.pData) + y * mapped.RowPitch, kSize * sizeof(std::uint32_t));
    device.context->Unmap(output.staging.Get(), 0);
    return texels;
}

// Direct3D 11.3 §3.2.2 has float-to-float conversions round toward zero, which the 11-bit
// dither relies on: 0.7 of a step above 0.5 stores 0.5, where nearest rounding goes up.
void VerifyFloat11Truncation(const StoreFrame& frame)
{
    const Float4 light{0.5F + 0.7F / 128.0F, 0.5F + 0.7F / 128.0F, 0.5F + 0.7F / 64.0F, 1.0F};
    const auto texel = DrawStore(frame, light, DXGI_FORMAT_R11G11B10_FLOAT, 0U).front();
    FO4HDR_WARP_CHECK(DecodeSmallFloat(texel & 0x7FFU, 6U) == 0.5);
    FO4HDR_WARP_CHECK(DecodeSmallFloat((texel >> 11U) & 0x7FFU, 6U) == 0.5);
    FO4HDR_WARP_CHECK(DecodeSmallFloat(texel >> 22U, 5U) == 0.5);
}

// The truncating store keeps each texel on the step below or above the value, and the
// uniform noise makes them average to it, in the denormals under 2^-14 too; off, every
// texel truncates. 1.955e-5 is about half a step past a denormal.
void VerifyFloat11Store(const StoreFrame& frame)
{
    for (const auto value : {1.955e-5F, 0.5F + 0.3F / 128.0F, 0.0123F, 3.7F, 211.0F})
    {
        const Float4 light{value, value * 0.75F, value * 1.25F, 1.0F};
        const auto on = DrawStore(frame, light, DXGI_FORMAT_R11G11B10_FLOAT, 1U);
        const auto off = DrawStore(frame, light, DXGI_FORMAT_R11G11B10_FLOAT, 0U);
        const std::array exact{double{light.red}, double{light.green}, double{light.blue}};
        constexpr std::array<std::uint32_t, 3> mantissaBits{6U, 6U, 5U};
        constexpr std::array<std::uint32_t, 3> shifts{0U, 11U, 22U};
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const auto bits = mantissaBits[channel];
            const auto step = SmallFloatStep(exact[channel], bits);
            const auto floor = std::floor(exact[channel] / step) * step;
            double sum{};
            for (std::size_t index = 0; index < kPixels; ++index)
            {
                const auto mask = channel == 2 ? 0x3FFU : 0x7FFU;
                const auto stored = DecodeSmallFloat((on[index] >> shifts[channel]) & mask, bits);
                FO4HDR_WARP_CHECK(stored == floor || stored == floor + step);
                FO4HDR_WARP_CHECK(DecodeSmallFloat((off[index] >> shifts[channel]) & mask, bits) == floor);
                sum += stored;
            }
            // Five standard errors of a mean whose texels spread at most half a step.
            FO4HDR_WARP_CHECK(std::abs(sum / kPixels - exact[channel]) <=
                5.0 * 0.5 * step / std::sqrt(static_cast<double>(kPixels)));
        }
    }
    // Green takes the noise with the other sign, so near a step it never rises where red does.
    const auto gray = 0.5F + 0.3F / 128.0F;
    const auto rises = [](std::uint32_t texel, std::uint32_t shift) {
        return DecodeSmallFloat((texel >> shift) & 0x7FFU, 6U) > 0.5;
    };
    FO4HDR_WARP_CHECK(std::ranges::none_of(
        DrawStore(frame, {gray, gray, gray, 1.0F}, DXGI_FORMAT_R11G11B10_FLOAT, 1U),
        [&rises](std::uint32_t texel) { return rises(texel, 0U) && rises(texel, 11U); }));
    // Zero stays zero, with no noise to lift it.
    const auto black = DrawStore(frame, {0.0F, 0.0F, 0.0F, 1.0F}, DXGI_FORMAT_R11G11B10_FLOAT, 1U);
    FO4HDR_WARP_CHECK(std::ranges::all_of(black, [](std::uint32_t texel) { return texel == 0U; }));
}

// How far the codes of one 8-bit channel average from the exact one, which each stays within a
// code of, and black and white keep.
double Unorm8MeanError(const std::vector<std::uint32_t>& texels, std::uint32_t shift, double exact)
{
    double sum{};
    for (const auto texel : texels)
    {
        const auto code = static_cast<double>((texel >> shift) & 0xFFU);
        FO4HDR_WARP_CHECK(
            std::abs(code - exact) <= 1.0 + D3D11_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP);
        if (exact == 0.0 || exact == 255.0) FO4HDR_WARP_CHECK(code == exact);
        sum += code;
    }
    return std::abs(sum / kPixels - exact);
}

// The 8-bit store rounds to nearest, so triangular noise averages to the value, a quarter code
// from either end too. The API lets a store round a tenth of a code off, which would hide a small
// bias of the noise, so a float target keeps the noise for rounding it here.
void VerifyUnorm8Store(const StoreFrame& frame)
{
    double worst{};
    for (const auto value : {0.0F, 0.25F / 255.0F, 0.2037F, 0.5F, 0.81F, 254.75F / 255.0F, 1.0F})
    {
        const Float4 light{value, value, value, 1.0F};
        const auto exact = 255.0 * value;
        const auto on = DrawStore(frame, light, DXGI_FORMAT_R8G8B8A8_UNORM, 2U);
        for (const std::uint32_t shift : {0U, 8U, 16U})
            FO4HDR_WARP_CHECK(Unorm8MeanError(on, shift, exact) <=
                5.0 * std::sqrt(0.25 / kPixels) + D3D11_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP - 0.5);
        double sum{};
        for (const auto texel : DrawStore(frame, light, DXGI_FORMAT_R32_FLOAT, 2U))
            sum += std::clamp(std::round(255.0 * std::bit_cast<float>(texel)), 0.0, 255.0);
        worst = std::max(worst, std::abs(sum / kPixels - exact));
    }
    std::cout << "8-bit store dither: worst tile-mean error " << worst << " codes\n";
    FO4HDR_WARP_CHECK(worst <= 0.01);
}

[[nodiscard]] Texture TargetView(ID3D11Device& gpu, DXGI_FORMAT format)
{
    return CreateSizedTexture(gpu, {4, 4, format, D3D11_BIND_RENDER_TARGET});
}

// The draw's color target picks the store: R11G11B10_FLOAT, or an 8-bit UNORM view without
// sRGB encoding. TAA's color is its second target, and with Dithering off nothing dithers.
void VerifyDitherTargetSelection(Device& device)
{
    auto& gpu = *device.device.Get();
    const auto r11 = TargetView(gpu, DXGI_FORMAT_R11G11B10_FLOAT);
    const auto rgba8 = TargetView(gpu, DXGI_FORMAT_R8G8B8A8_UNORM);
    const auto bgra8 = TargetView(gpu, DXGI_FORMAT_B8G8R8A8_UNORM);
    const auto srgb8 = TargetView(gpu, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    const auto half = TargetView(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT);
    const auto savedDithering = g_activeDithering;
    g_activeDithering = true;
    DrawObservation record{};
    record.currentPass = RenoDxShaderPass::lut;
    const auto primary = [&record](const Texture& view) {
        record.currentPrimaryRtv = view.rtv.Get();
        return DrawDitherTarget(record);
    };
    FO4HDR_WARP_CHECK(primary(r11) == DitherTarget::r11g11b10Float);
    FO4HDR_WARP_CHECK(primary(rgba8) == DitherTarget::unorm8 && primary(bgra8) == DitherTarget::unorm8);
    FO4HDR_WARP_CHECK(primary(srgb8) == DitherTarget::none && primary(half) == DitherTarget::none);
    record.currentPrimaryRtv = nullptr;
    FO4HDR_WARP_CHECK(DrawDitherTarget(record) == DitherTarget::none);
    record.currentPass = RenoDxShaderPass::taa2;
    record.currentPrimaryRtv = rgba8.rtv.Get();
    record.currentSecondaryRtv = r11.rtv.Get();
    FO4HDR_WARP_CHECK(DrawDitherTarget(record) == DitherTarget::r11g11b10Float);
    g_activeDithering = false;
    FO4HDR_WARP_CHECK(DrawDitherTarget(record) == DitherTarget::none);
    g_activeDithering = savedDithering;
}

[[nodiscard]] ComPtr<ID3D11Buffer> CreateOperatorBuffer(ID3D11Device& gpu)
{
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = sizeof(OperatorConstants);
    description.Usage = D3D11_USAGE_DYNAMIC;
    description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> buffer;
    CheckHresult(gpu.CreateBuffer(&description, nullptr, &buffer), "Create operator constants");
    return buffer;
}

[[nodiscard]] OperatorConstants ReadOperatorBuffer(Device& device, ID3D11Buffer* buffer)
{
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = sizeof(OperatorConstants);
    description.Usage = D3D11_USAGE_STAGING;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> staging;
    CheckHresult(device.device->CreateBuffer(&description, nullptr, &staging), "Create constants readback");
    device.context->CopyResource(staging.Get(), buffer);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map constants readback");
    OperatorConstants constants{};
    std::memcpy(&constants, mapped.pData, sizeof(constants));
    device.context->Unmap(staging.Get(), 0);
    return constants;
}

// SDR's temporal AA reads the copy for its second target, or without a dither or that copy
// temporal AA's own, which holds the film grain's place too, and the shared one only without
// either.
void VerifySdrTemporalConstants(const Texture& r11, const Texture& rgba8)
{
    auto& copies = g_replacements.ditheredOperatorConstants;
    DrawObservation record{};
    record.currentPass = RenoDxShaderPass::taa2;
    record.currentPrimaryRtv = rgba8.rtv.Get();
    const auto bound = [&record](const Texture& view) {
        record.currentSecondaryRtv = view.rtv.Get();
        return FilmGrainConstantsFor(record);
    };
    FO4HDR_WARP_CHECK(bound(rgba8) == copies[1].Get() && bound(r11) == copies[0].Get());
    const auto dithered = std::exchange(copies[1], nullptr);
    FO4HDR_WARP_CHECK(bound(rgba8) == copies[2].Get());
    copies[1] = dithered;
    g_activeDithering = false;
    FO4HDR_WARP_CHECK(bound(rgba8) == copies[2].Get());
    const auto exact = std::exchange(copies[2], nullptr);
    FO4HDR_WARP_CHECK(bound(rgba8) == g_replacements.operatorConstants.Get());
    copies[2] = exact;
    g_activeDithering = true;
}

// Each settings upload refreshes the dithered copies, which differ from the shared buffer only in
// their lane and the film grain's place; a draw binds the copy for its target, or the shared one
// without it.
void VerifyDitheredConstants(Device& device)
{
    auto& gpu = *device.device.Get();
    const ReplacementShaderSet savedReplacements{g_replacements};
    const auto savedDithering = g_activeDithering;
    g_replacements = {};
    g_replacements.operatorConstants = CreateOperatorBuffer(gpu);
    for (auto& buffer : g_replacements.ditheredOperatorConstants) buffer = CreateOperatorBuffer(gpu);
    g_filmGrain.offset = {3U, 4U};
    g_filmGrain.scale = 0.25F;
    FO4HDR_WARP_CHECK(PublishReplacementSettings(device.context.Get(), HdrSettings{}, 1U));
    const auto plain = ReadOperatorBuffer(device, g_replacements.operatorConstants.Get());
    FO4HDR_WARP_CHECK(plain.ditherTarget == 0U && g_replacements.configurationKey.ditherTarget == 0U);
    for (std::size_t index = 0; index < g_replacements.ditheredOperatorConstants.size(); ++index)
    {
        auto dithered = ReadOperatorBuffer(device, g_replacements.ditheredOperatorConstants[index].Get());
        FO4HDR_WARP_CHECK(dithered.ditherTarget == index + 1U);
        FO4HDR_WARP_CHECK(dithered.filmGrainOffset == g_filmGrain.offset);
        FO4HDR_WARP_CHECK(dithered.filmGrainScale == g_filmGrain.scale);
        dithered.ditherTarget = 0U;
        dithered.filmGrainOffset = {};
        dithered.filmGrainScale = 0.0F;
        FO4HDR_WARP_CHECK(std::memcmp(&dithered, &plain, sizeof(plain)) == 0);
    }
    const auto r11 = TargetView(gpu, DXGI_FORMAT_R11G11B10_FLOAT);
    const auto rgba8 = TargetView(gpu, DXGI_FORMAT_R8G8B8A8_UNORM);
    const auto half = TargetView(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT);
    g_activeDithering = true;
    DrawObservation record{};
    record.currentPass = RenoDxShaderPass::toneMapA;
    const auto bound = [&record](const Texture& view) {
        record.currentPrimaryRtv = view.rtv.Get();
        return OperatorConstantsFor(record);
    };
    FO4HDR_WARP_CHECK(bound(r11) == g_replacements.ditheredOperatorConstants[0].Get());
    FO4HDR_WARP_CHECK(bound(rgba8) == g_replacements.ditheredOperatorConstants[1].Get());
    FO4HDR_WARP_CHECK(bound(half) == g_replacements.operatorConstants.Get());
    VerifySdrTemporalConstants(r11, rgba8);
    g_replacements.ditheredOperatorConstants[1].Reset();
    FO4HDR_WARP_CHECK(bound(rgba8) == g_replacements.operatorConstants.Get());
    g_replacements = savedReplacements;
    g_activeDithering = savedDithering;
    g_filmGrain = {};
}

struct ProgramRow
{
    Device& device;
    ID3D11VertexShader* vertexShader;
    ID3D11SamplerState* sampler;
    // The game's constants for the pass.
    ID3D11Buffer* game;
};

// One program over the sample row at 0% grade without an operator or bloom, into FP32,
// which keeps the dither the program adds.
std::array<Float4, kWidth> DrawProgram(const ProgramRow& row, ID3D11PixelShader* shader,
    std::uint32_t target)
{
    auto& gpu = *row.device.device.Get();
    std::array<Float4, kWidth> pixels{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto step = static_cast<float>(index);
        pixels[index] = {0.05F + 0.11F * step, 0.3F + 0.07F * step, 0.6F - 0.05F * step, 1.0F};
    }
    const auto fp16 = MakeFp16Pixels(pixels);
    const D3D11_SUBRESOURCE_DATA data{fp16.data(), static_cast<UINT>(sizeof(fp16)), 0};
    auto scene = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data);
    auto output = CreateTexture(gpu, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    ToneMapConstants settings{0, 1000, 203, 203, 1, 203, 0, 1};
    settings.vanillaGradeStrength = 0.0F;
    settings.bloomStrength = 0.0F;
    settings.ditherTarget = target;
    const auto constants = CreateConstantBuffer(gpu, settings);
    // A tone map reads the scene at t0 or t1 and bloom at the other.
    std::array<ID3D11ShaderResourceView*, 8> resources{scene.srv.Get(), scene.srv.Get()};
    std::array<ID3D11SamplerState*, 8> samplers{};
    samplers.fill(row.sampler);
    ID3D11RenderTargetView* view = output.rtv.Get();
    auto& context = *row.device.context.Get();
    DrawFullscreen(context, {row.vertexShader, shader, row.game, constants.Get(),
        resources.data(), 8, samplers.data(), 8, &view, 1});
    context.CopyResource(output.staging.Get(), output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map program dither");
    std::array<Float4, kWidth> values{};
    std::memcpy(values.data(), mapped.pData, sizeof(values));
    context.Unmap(output.staging.Get(), 0);
    return values;
}

[[nodiscard]] float ChannelOf(const Float4& pixel, std::size_t channel)
{
    const std::array values{pixel.red, pixel.green, pixel.blue};
    return values[channel];
}

// An 11-bit target adds at most one stored step; zero has no step, so it stays.
[[nodiscard]] bool WithinOneStoredStep(float exact, float dithered, std::uint32_t mantissaBits)
{
    if (!(exact > 0.0F)) return dithered == exact;
    const auto added = static_cast<double>(dithered) - exact;
    return added >= 0.0 && added < SmallFloatStep(exact, mantissaBits) * 1.0001;
}

// Each program adds at most one stored step for an 11-bit target and one code either
// way for an 8-bit one, and an unknown target stays exact.
void VerifyProgramDither(const ProgramRow& row, ID3D11PixelShader* shader, std::string_view name)
{
    const std::array rows{DrawProgram(row, shader, 0U), DrawProgram(row, shader, 1U),
        DrawProgram(row, shader, 2U), DrawProgram(row, shader, 3U)};
    bool eleven{}, eight{};
    for (std::size_t sample = 0; sample < kWidth * 3; ++sample)
    {
        const auto pixel = sample / 3, channel = sample % 3;
        const auto exact = ChannelOf(rows[0][pixel], channel);
        const auto r11 = ChannelOf(rows[1][pixel], channel), r8 = ChannelOf(rows[2][pixel], channel);
        const bool within = WithinOneStoredStep(exact, r11, channel == 2 ? 5U : 6U);
        if (!within) std::cerr << name << " 11-bit dither: pixel=" << pixel << " channel=" << channel
                               << " value=" << exact << " dithered=" << r11 << '\n';
        FO4HDR_WARP_CHECK(within);
        FO4HDR_WARP_CHECK(std::abs(r8 - exact) <= 1.0001F / 255.0F);
        FO4HDR_WARP_CHECK(ChannelOf(rows[3][pixel], channel) == exact);
        eleven = eleven || r11 != exact;
        eight = eight || r8 != exact;
    }
    FO4HDR_WARP_CHECK(eleven && eight);
}

// At an exposure of 1 without a scene filter.
void VerifyToneMapDithers(ProgramRow row)
{
    auto& gpu = *row.device.device.Get();
    ImageSpaceConstantsWithFinalAffine game{};
    game.values[1] = {1.0F, 1.0F, 1.0F, 0.02F};
    game.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
    game.values[4] = {1.0F, 1.0F, 1.0F, 1.0F};
    const auto exposure = CreateConstantBuffer(gpu, game);
    row.game = exposure.Get();
    for (const auto& program : EveryToneMap(gpu)) VerifyProgramDither(row, program.shader.Get(), program.name);
}

}  // namespace

void VerifyStoreDither(Device& device)
{
    auto shaders = CreatePresentationShaders(*device.device.Get());
    shaders.pixel = CreatePixelShader(*device.device.Get(), generated::test::kDitherStorePs);
    const StoreFrame frame{device, shaders};
    VerifyFloat11Truncation(frame);
    VerifyFloat11Store(frame);
    VerifyUnorm8Store(frame);
    VerifyDitherTargetSelection(device);
    VerifyDitheredConstants(device);
    auto& gpu = *device.device.Get();
    const auto vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
    const auto sampler = CreateClampPointSampler(gpu);
    const auto lutConstants = CreateConstantBuffer(gpu, LutConstants{});
    const ProgramRow grade{device, vertexShader.Get(), sampler.Get(), lutConstants.Get()};
    const auto lut = CreatePixelShader(gpu, generated::kCreativeGradeLut);
    const auto contained = CreatePixelShader(gpu, generated::kCreativeGradeLutHostedContained);
    const auto sdr = CreatePixelShader(gpu, generated::kCreativeGradeLutSdr);
    const auto affine = CreatePixelShader(gpu, generated::kAffineGrade);
    VerifyProgramDither(grade, lut.Get(), "CreativeGradeLut");
    VerifyProgramDither(grade, contained.Get(), "CreativeGradeLutHostedContained");
    VerifyProgramDither(grade, sdr.Get(), "CreativeGradeLutSdr");
    VerifyProgramDither(grade, affine.Get(), "AffineGrade");
    VerifyToneMapDithers(grade);
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
