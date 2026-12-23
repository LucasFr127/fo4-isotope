// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "d3d11/GpuHarness.hpp"
#include "reference/NativeGradeReference.hpp"
#include <array>
#include <cstddef>
#include <string_view>

namespace fo4hdr::tests::gpu {

void VerifyVideoPixelShader(
    Device& device,
    ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sampler);

void VerifyBloomStrengthPixelShader(
    Device& device,
    ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sampler);

void VerifyFxaaWideGamutPixelShader(
    Device& device,
    ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sampler);

void VerifyCreativeGradeLutPixelShader(
    Device& device,
    ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler);

void VerifySdrPixelShaders(Device& device,
    ID3D11VertexShader* vertexShader, ID3D11SamplerState* sampler);

void VerifyDeveloperExposureLock(Device& device,
    ID3D11VertexShader* vertexShader, ID3D11SamplerState* sampler);

void VerifyHdrGradeTransfer(Device& device,
    ID3D11VertexShader* vertexShader, ID3D11SamplerState* sceneSampler);

void VerifyImageControls(Device &device, ID3D11VertexShader *vertexShader, ID3D11SamplerState *sceneSampler);

void VerifyRangeContrast(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler);

void VerifyColorControls(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler);

// A grade pass and the FP32 target a row of FP16 pixels is drawn into.
struct ColorTarget
{
    Device& device;
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* shader;
    ID3D11SamplerState* sampler;
    Texture& output;
};

struct ColorRow
{
    std::array<NativeGradeRgb, kWidth> source{};
    std::array<NativeGradeRgb, kWidth> actual{};
};

// The HDR grade pass at 0% grade and without an operator applies only the image controls.
[[nodiscard]] ToneMapConstants ImageOnlySettings() noexcept;
[[nodiscard]] ColorRow RenderColorRow(const ColorTarget& target,
    const std::array<Float4, kWidth>& pixels, const ToneMapConstants& settings);

// Which check and pixel a failure report names.
struct PixelLabel
{
    std::string_view check;
    std::size_t pixel;
};

// Every channel finite, contained and within a relative tolerance of the expectation.
void CheckPixelNear(PixelLabel label, const NativeGradeRgb& actual,
    const NativeGradeRgb& expected, double relative);

// Split Tone, among the color controls.
void VerifySplitTone(const ColorTarget& target);

void VerifyRgbRatioVanillaGradeRemoval(Device &device, ID3D11VertexShader *vertexShader, ID3D11SamplerState *sceneSampler);

void VerifyLutProfileGradeRemoval(Device &device, ID3D11VertexShader *vertexShader, ID3D11SamplerState *sceneSampler);

void VerifyNativeGradeColorChain(Device& device,
    ID3D11VertexShader* vertexShader, ID3D11SamplerState* sceneSampler);

void VerifyAffineGrade(Device& device,
    ID3D11VertexShader* vertexShader, ID3D11SamplerState* sceneSampler);

struct TemporalVariant
{
    ID3D11VertexShader* vertexShader;
    ID3D11SamplerState* sampler;
    ID3D11PixelShader* shader;
    bool secondVariant;
    std::string_view variantName;
};

void VerifyTemporalWideGamutPixelShader(Device& device, TemporalVariant variant);

}  // namespace fo4hdr::tests::gpu
