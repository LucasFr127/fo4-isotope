// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderPixels.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kSize = 64;
constexpr std::size_t kPixels = std::size_t{kSize} * kSize;
// D3D11 FLOAT to UNORM may land 0.6 code from the exact value, and the CPU and GPU PQ
// encodes differ by up to 0.025 code.
constexpr double kStoreTolerance = D3D11_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP + 0.025;

using Codes = std::vector<std::array<std::uint32_t, 3>>;

struct DitherFrame
{
    Device& device;
    const PresentationShaders& shaders;
    Texture& output;
};

// One 64x64 frame of a single light value, read back as 10-bit codes.
Codes DrawCodes(const DitherFrame& frame, const Float4& light, const CompositionConstants& constants)
{
    auto& device = frame.device;
    const std::vector<Float4> pixels(kPixels, light);
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), kSize * sizeof(Float4), 0};
    auto source = CreateSizedTexture(*device.device.Get(), {kSize, kSize,
        DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    const auto buffer = CreateConstantBuffer(*device.device.Get(), constants);
    DrawPresentation(device, {&frame.shaders, buffer.Get(), {source.srv.Get(), nullptr, nullptr, nullptr},
        frame.output.rtv.Get(), kSize, kSize});
    device.context->CopyResource(frame.output.staging.Get(), frame.output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(frame.output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map output dither codes");
    Codes codes(kPixels);
    for (UINT y = 0; y < kSize; ++y)
    {
        const auto* row = reinterpret_cast<const std::uint32_t*>(
            static_cast<const std::byte*>(mapped.pData) + y * mapped.RowPitch);
        for (UINT x = 0; x < kSize; ++x)
            codes[y * kSize + x] = {row[x] & 1023U, (row[x] >> 10U) & 1023U, (row[x] >> 20U) & 1023U};
    }
    device.context->Unmap(frame.output.staging.Get(), 0);
    return codes;
}

CompositionConstants SceneConstants(UINT mode, bool dithering)
{
    // White 1 reads the source as nits in both scene modes.
    return {kSize, kSize, mode, 1.0F, 1.0F, 1000.0F, dithering ? 1U : 0U};
}

struct ChannelErrors
{
    double meanError{};
    double correlation{-1.0};
    double blockError{};
};

// Within 1/256 code of black or the top the dither adds no noise.
[[nodiscard]] bool ExactEnd(double exact) { return std::min(exact, 1023.0 - exact) <= 1.0 / 256.0; }

// The undithered frame is one code; the dithered one stays within a code of the exact
// value, keeps black and peak exact, and averages to it.
double CheckChannel(const Codes& off, const Codes& on, std::size_t channel, double exact)
{
    double sum{};
    for (std::size_t index = 0; index < kPixels; ++index)
    {
        const auto code = on[index][channel];
        FO4HDR_WARP_CHECK(off[index][channel] == off[0][channel]);
        FO4HDR_WARP_CHECK(std::abs(off[index][channel] - exact) <= kStoreTolerance);
        FO4HDR_WARP_CHECK(std::abs(code - exact) <= 1.0 + kStoreTolerance);
        if (ExactEnd(exact)) FO4HDR_WARP_CHECK(code == std::round(exact));
        sum += code;
    }
    const auto meanError = std::abs(sum / kPixels - exact);
    // Every code averages to the exact value, a code from either end too: the noise plus
    // rounding has a variance of at most 1/4 code², and five standard errors of the tile
    // mean bound a static pattern.
    FO4HDR_WARP_CHECK(meanError <= 5.0 * std::sqrt(0.25 / kPixels) + kStoreTolerance - 0.5);
    return meanError;
}

// The red and green errors of a neutral frame, which oppose each other, so that most of the
// brightness they add cancels.
double ChannelCorrelation(const Codes& on, double exact)
{
    double red{}, green{}, product{};
    for (const auto& code : on)
    {
        const auto r = code[0] - exact, g = code[1] - exact;
        red += r * r;
        green += g * g;
        product += r * g;
    }
    return red > 0.0 && green > 0.0 ? product / std::sqrt(red * green) : 0.0;
}

// How far 8x8 blocks stray from the exact code. White noise leaves 1/16 of a code, noise whose
// energy lies in its finest detail, where the eye is weak, far less.
double BlockError(const Codes& on, double exact)
{
    constexpr std::size_t kBlock = 8, kBlocks = kSize / kBlock;
    std::array<double, kBlocks * kBlocks> sums{};
    for (std::size_t index = 0; index < kPixels; ++index)
        sums[index / kSize / kBlock * kBlocks + index % kSize / kBlock] += on[index][0];
    double square{};
    for (const auto sum : sums) square += std::pow(sum / (kBlock * kBlock) - exact, 2.0);
    return std::sqrt(square / sums.size());
}

ChannelErrors VerifySceneDither(const DitherFrame& frame, UINT mode, float nits, bool neutral)
{
    const Float4 light{nits, nits, neutral ? nits : 0.0F, 1.0F};
    const auto off = DrawCodes(frame, light, SceneConstants(mode, false));
    const auto on = DrawCodes(frame, light, SceneConstants(mode, true));
    // No frame index feeds the noise, so the pattern is static.
    FO4HDR_WARP_CHECK(DrawCodes(frame, light, SceneConstants(mode, true)) == on);
    const auto exact = 1023.0 * EncodeSt2084Pq(static_cast<double>(nits));
    const auto exactBlue = neutral ? exact : 1023.0 * EncodeSt2084Pq(0.0);
    ChannelErrors errors;
    for (std::size_t channel = 0; channel < 3; ++channel)
        errors.meanError = std::max(errors.meanError,
            CheckChannel(off, on, channel, channel == 2 ? exactBlue : exact));
    // At black and the top every error is the same, so only a dithered neutral code has a
    // correlation.
    if (!neutral || ExactEnd(exact)) return errors;
    errors.correlation = ChannelCorrelation(on, exact);
    FO4HDR_WARP_CHECK(errors.correlation <= -0.3);
    FO4HDR_WARP_CHECK(std::ranges::all_of(on, [](const auto& code) { return code[0] == code[2]; }));
    errors.blockError = BlockError(on, exact);
    FO4HDR_WARP_CHECK(errors.blockError <= 0.04);
    return errors;
}

void VerifyScenesDither(const DitherFrame& frame)
{
    // 4e-6 nits is about a quarter code over black, where the noise is uniform.
    constexpr std::array nits{0.0F, 4e-6F, 0.0001F, 0.001F, 0.01F, 0.1F, 1.0F, 203.0F, 400.0F,
        430.0F, 1000.0F, 2000.0F, 10000.0F, -1.0F, std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()};
    ChannelErrors worst;
    for (const UINT mode : {1U, 3U})
    for (const bool neutral : {true, false})
    {
        // Mode 1 widens BT.709 primaries, which keeps only a neutral value per channel.
        if (mode == 1U && !neutral) continue;
        for (const auto level : nits)
        {
            const auto errors = VerifySceneDither(frame, mode, level, neutral);
            worst.meanError = std::max(worst.meanError, errors.meanError);
            worst.correlation = std::max(worst.correlation, errors.correlation);
            worst.blockError = std::max(worst.blockError, errors.blockError);
        }
    }
    std::cout << "HDR10 output dither: worst tile-mean error " << worst.meanError
              << " codes, 8x8 blocks " << worst.blockError << ", weakest red-green correlation "
              << worst.correlation << '\n';
}

// The ramp, the SDR encodes and the calibration patterns never dither.
void VerifyUnditheredModes(const DitherFrame& frame)
{
    for (const UINT mode : {0U, 2U, 4U, 5U, 10U, 11U, 12U, 13U, 14U})
    {
        const Float4 light{0.37F, 0.52F, 0.81F, 1.0F};
        const CompositionConstants off{kSize, kSize, mode, 203.0F, 203.0F, 1000.0F, 0U};
        auto on = off;
        on.dithering = 1U;
        FO4HDR_WARP_CHECK(DrawCodes(frame, light, off) == DrawCodes(frame, light, on));
    }
}

// The shared UI image at its own size takes a path of its own, with the codes every other frame's path gives it.
// An armor peak over all of its light leads there and changes nothing.
void VerifyOrdinaryFrame(const DitherFrame& frame)
{
    constexpr std::array lights{Float4{0.0F, 0.0F, 0.0F, 1.0F}, Float4{0.02F, 0.3F, 0.9F, 1.0F},
        Float4{1.0F, 1.0F, 1.0F, 1.0F}, Float4{2.1F, 1.4F, 0.6F, 1.0F}, Float4{-0.2F, 0.7F, 0.1F, 1.0F},
        Float4{std::numeric_limits<float>::quiet_NaN(), 0.5F, 0.5F, 1.0F}};
    for (const auto& light : lights)
    {
        auto ordinary = SceneConstants(3U, true);
        ordinary.uiPaperWhiteNits = 203.0F;
        ordinary.sharedUiEncoded = 1U;
        auto other = ordinary;
        other.armorPeakUiRelative = 1.0e6F;
        FO4HDR_WARP_CHECK(DrawCodes(frame, light, ordinary) == DrawCodes(frame, light, other));
    }
}

}  // namespace

void VerifyOutputDither(Device& device)
{
    const auto shaders = CreatePresentationShaders(*device.device.Get());
    auto output = CreateSizedTexture(*device.device.Get(), {kSize, kSize,
        DXGI_FORMAT_R10G10B10A2_UNORM, D3D11_BIND_RENDER_TARGET});
    const DitherFrame frame{device, shaders, output};
    VerifyScenesDither(frame);
    VerifyUnditheredModes(frame);
    VerifyOrdinaryFrame(frame);
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
