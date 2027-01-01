// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include "reference/ShaderPixels.hpp"
#include "reference/ImageControlChain.hpp"
#include "FO4Isotope/output/PerHue.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/Dcf.hpp"
#include "FO4Isotope/tonemap/Flim.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace fo4hdr::tests::gpu {

using Microsoft::WRL::ComPtr;

void CheckHresult(HRESULT result, std::string_view operation);

struct Device
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
};

struct Texture
{
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    ComPtr<ID3D11Texture2D> staging;
};

struct Texture3D
{
    ComPtr<ID3D11Texture3D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
};

struct TextureSpec
{
    UINT width;
    UINT height;
    DXGI_FORMAT format;
    UINT bindFlags;
    const D3D11_SUBRESOURCE_DATA* initialData{};
};

struct FullscreenDraw
{
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* pixelShader;
    ID3D11Buffer* cb2;
    ID3D11Buffer* toneMapConstants;
    ID3D11ShaderResourceView* const* resources;
    UINT resourceCount;
    ID3D11SamplerState* const* samplers;
    UINT samplerCount;
    ID3D11RenderTargetView* const* targets;
    UINT targetCount;
    UINT width{kWidth};
    UINT height{kHeight};
};

struct ComputeDispatch
{
    ID3D11ComputeShader* shader;
    ID3D11Buffer* constants;
    ID3D11ShaderResourceView* const* resources;
    UINT resourceCount;
    ID3D11UnorderedAccessView* output;
};

template <typename Constants>
[[nodiscard]] ComPtr<ID3D11Buffer> CreateConstantBuffer(
    ID3D11Device& device,
    const Constants& constants)
{
    static_assert(sizeof(Constants) % 16U == 0U);
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = static_cast<UINT>(sizeof(Constants));
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA data{&constants, 0, 0};
    ComPtr<ID3D11Buffer> buffer;
    CheckHresult(
        device.CreateBuffer(&description, &data, &buffer),
        "ID3D11Device::CreateBuffer(constants)");
    return buffer;
}

template <class Shader, std::size_t Size, class Factory>
[[nodiscard]] ComPtr<Shader> CreateTypedShader(ID3D11Device& device,
    const std::array<std::byte, Size>& bytecode, Factory factory, std::string_view operation)
{
    ComPtr<Shader> shader;
    CheckHresult((device.*factory)(bytecode.data(), bytecode.size(), nullptr,
        shader.GetAddressOf()), operation);
    return shader;
}

template <std::size_t Size>
[[nodiscard]] ComPtr<ID3D11ComputeShader> CreateShader(ID3D11Device& device,
    const std::array<std::byte, Size>& bytecode)
{
    return CreateTypedShader<ID3D11ComputeShader>(device, bytecode,
        &ID3D11Device::CreateComputeShader, "ID3D11Device::CreateComputeShader(shipping bytecode)");
}

template <std::size_t Size>
[[nodiscard]] ComPtr<ID3D11PixelShader> CreatePixelShader(ID3D11Device& device,
    const std::array<std::byte, Size>& bytecode)
{
    return CreateTypedShader<ID3D11PixelShader>(device, bytecode,
        &ID3D11Device::CreatePixelShader, "ID3D11Device::CreatePixelShader(shipping bytecode)");
}

template <std::size_t Size>
[[nodiscard]] ComPtr<ID3D11VertexShader> CreateVertexShader(ID3D11Device& device,
    const std::array<std::byte, Size>& bytecode)
{
    return CreateTypedShader<ID3D11VertexShader>(device, bytecode,
        &ID3D11Device::CreateVertexShader, "ID3D11Device::CreateVertexShader(test bytecode)");
}

void CheckDebugMessages(Device& device);

// adapter picks a DXGI adapter by enumeration index; none takes the driver's default.
[[nodiscard]] Device CreateDevice(
    bool hardware, bool debug = false, std::optional<unsigned> adapter = {});

[[nodiscard]] Texture CreateSizedTexture(ID3D11Device& device, const TextureSpec& spec);

[[nodiscard]] Texture CreateTexture(
    ID3D11Device& device,
    DXGI_FORMAT format,
    UINT bindFlags,
    const D3D11_SUBRESOURCE_DATA* initialData = nullptr);

template <class Pixel>
[[nodiscard]] std::vector<Pixel> ReadTexturePixels(Device& device, Texture& image)
{
    D3D11_TEXTURE2D_DESC description{};
    image.texture->GetDesc(&description);
    device.context->CopyResource(image.staging.Get(), image.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(image.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Read texture pixels");
    std::vector<Pixel> result(static_cast<std::size_t>(description.Width) * description.Height);
    for (UINT y = 0; y < description.Height; ++y)
    {
        const auto* row = reinterpret_cast<const Pixel*>(
            static_cast<const std::byte*>(mapped.pData) + y * mapped.RowPitch);
        std::copy_n(row, description.Width, result.begin() + y * description.Width);
    }
    device.context->Unmap(image.staging.Get(), 0);
    return result;
}

// The red codes of an 8-bit image.
[[nodiscard]] std::vector<std::uint8_t> ReadRedCodes(Device& device, Texture& image);

// What a buffer of this size holds.
template <class Content>
[[nodiscard]] Content ReadBuffer(Device& device, ID3D11Buffer* buffer)
{
    const CD3D11_BUFFER_DESC description(sizeof(Content), 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    ComPtr<ID3D11Buffer> staging;
    CheckHresult(device.device->CreateBuffer(&description, nullptr, &staging), "Create a buffer's readback");
    device.context->CopyResource(staging.Get(), buffer);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read a buffer");
    const auto content = *static_cast<const Content*>(mapped.pData);
    device.context->Unmap(staging.Get(), 0);
    return content;
}

[[nodiscard]] Texture3D CreateIdentityLut(ID3D11Device& device);

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampSampler(
    ID3D11Device& device, D3D11_FILTER filter, std::string_view operation);

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampPointSampler(ID3D11Device& device);

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampLinearSampler(ID3D11Device& device);

void DrawFullscreen(ID3D11DeviceContext& context, const FullscreenDraw& draw);

void Dispatch(ID3D11DeviceContext& context, const ComputeDispatch& dispatch);
[[nodiscard]] Texture3D CreateOperatorLut(
    ID3D11Device& device,
    const fo4hdr::OperatorLutData& lut);
[[nodiscard]] Texture3D CreateOperatorLut(
    ID3D11Device& device,
    fo4hdr::ProductionToneMapperAlgorithm algorithm,
    float displayPeakNits);

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

struct CompositionConstants
{
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t mode;
    float uiPaperWhiteNits;
    float sceneReferenceWhiteNits;
    float displayPeakNits;
    std::uint32_t dithering{};
    std::uint32_t reserved1{};
    std::uint32_t reserved2{};
    std::uint32_t sharedUiEncoded{};
    std::uint32_t assumedContent{};
    float armorPeakUiRelative{};
};
static_assert(sizeof(CompositionConstants) == 48);
static_assert(offsetof(CompositionConstants, dithering) == 24);
static_assert(offsetof(CompositionConstants, reserved1) == 28);
static_assert(offsetof(CompositionConstants, reserved2) == 32);
static_assert(offsetof(CompositionConstants, sharedUiEncoded) == 36);
static_assert(offsetof(CompositionConstants, armorPeakUiRelative) == 44);

struct OutputConstants
{
    std::uint32_t width;
    std::uint32_t height;
    float relativeWhiteNits;
    std::uint32_t mode;
};

struct ToneMapConstants
{
    std::uint32_t productionMode;
    float displayPeakNits;
    float sceneReferenceWhiteNits;
    float uiTransportWhiteNits;
    float sceneExposureMultiplier;
    float videoWhiteNits;
    float operatorShaperAngleGain;
    float operatorShaperBias;
    float bloomStrength{1.0F};
    float vanillaGradeStrength{1.0F};
    float contrastSlope{1.0F};
    float highlightsEv{};
    float shadowsEv{};
    float saturation{1.0F};
    std::uint32_t liveSettingsReserved{};
    float blacksStrength{};
    // The first alpha carries Film Saturation and the second Neon Colors, 0 to 1.
    Float4 colorAdaptationRow0{1.0F, 0.0F, 0.0F, 0.0F};
    Float4 colorAdaptationRow1{0.0F, 1.0F, 0.0F, 0.0F};
    Float4 colorAdaptationRow2{0.0F, 0.0F, 1.0F, 0.0F};
    std::uint32_t perHueActive{};
    std::uint32_t colorGradingCurve{};
    std::array<float, 2> operatorShaperParameters{};
    std::array<Float4, 7> perHueRegions{};
    Float4 perHuePlaneA{};
    Float4 perHuePlaneB{};
    Float4 lutProfileLuminanceRemoval{};
    Float4 lutProfileColorRemoval{};
    std::uint32_t lutProfilesActive{};
    float highlightSaturation{1.0F};
    float gradeLuminanceRemoval{};
    float gradeColorRemoval{};
    float contrastPivot{0.18F};
    float shadowContrastSlope{1.0F};
    float highlightContrastSlope{1.0F};
    std::uint32_t saturationMethod{};
    float colorBoost{};
    float densityExponent{1.0F};
    float densityRange{};
    float splitTonePivot{0.18F};
    Float4 splitToneShadowGain{1.0F, 1.0F, 1.0F, 0.0F};
    // alpha carries Preserve Luminance, 1 when on.
    Float4 splitToneHighlightGain{1.0F, 1.0F, 1.0F, 0.0F};
    // The alphas carry Shadow Saturation - 1, zero for 100%, Contrast per channel, 1
    // while Preserve Color is off, and Density's Preserve Luminance, 1 when on.
    Float4 colorBalanceSlope{1.0F, 1.0F, 1.0F, 0.0F};
    Float4 colorBalanceOffset{};
    Float4 colorBalancePower{1.0F, 1.0F, 1.0F, 0.0F};
    float perHuePolarSmoothness{5.0F};
    float perHueSaturationMask{};
    float perHueValueMask{};
    std::uint32_t ditherTarget{};
    // Sigmoid's curve and matrix rows while it is the operator (mode 6).
    Float4 sigmoidCurve0{};
    Float4 sigmoidCurve1{};
    std::array<Float4, 3> sigmoidBaseToRendering{{
        {1.0F, 0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F, 0.0F}}};
    std::array<Float4, 3> sigmoidRenderingToBase{{
        {1.0F, 0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F, 0.0F}}};
    // flim's constants and HDR gain table while it is the operator (mode 7).
    fo4hdr::FlimShaderConstants flim{};
    // 3DCF's while it is the operator (mode 11).
    fo4hdr::DcfShaderConstants dcf{};
    // The base curve workflows' (modes 8-10).
    fo4hdr::BasecurveShaderConstants basecurve{};
    // Color Processing's method, its Amount, Path to White's exponent and its off switch (c212).
    std::uint32_t colorProcessingMethod{};
    float colorProcessingAmount{1.0F};
    float colorProcessingCrosstalk{1.0F};
    std::uint32_t colorProcessingPathToWhiteOff{};
    // MaxRGB's Cross Saturation and LPM's crosstalk (c213).
    float colorProcessingCrossSaturation{1.0F};
    std::array<float, 3> colorProcessingLpmCrosstalk{1.0F, 0.5F, 1.0F / 32.0F};
    // Distance Blur Strength less 100%, as a fraction, the image controls at their neutral
    // values, one bit each, Gamut Expansion and TAA2's thin-line threshold (c214).
    // CreateConstantBuffer fills the second and the last.
    float distanceBlurChange{};
    std::uint32_t neutralImageControls{};
    float gamutExpansion{};
    float thinLineThreshold{0.2F};
    // GT7's prepared curve and color volume while it is the operator (mode 3, c215-c217).
    fo4hdr::Gt7ShaderConstants gt7{};
    // Split Tone's midtone gain, whose alpha carries Colorize, 1 when on, and how its tints
    // fade by stops from the pivot (c218-c219).
    Float4 splitToneMidtoneGain{1.0F, 1.0F, 1.0F, 0.0F};
    Float4 splitToneFades{0.5F, 0.5F, 0.5F, 0.25F};
    // Where film grain's tile starts and its scale, for temporal AA's grain programs, then what the
    // tone maps read the game's surface textures for (c220).
    std::array<std::uint32_t, 2> filmGrainOffset{};
    float filmGrainScale{};
    std::uint32_t surfaceControls{};
    // What Halation's film layers see of a color and the light each returns (c221-c224).
    Float4 halationRedLayer{};
    Float4 halationGreenLayer{};
    Float4 halationRedReturn{};
    Float4 halationGreenReturn{};
    // The Lighting page's controls as changes from the game's (c225).
    float lampBrightnessChange{};
    float highlightStrengthChange{};
    float lightContrast{};
    float pipBoyBrightnessChange{};
    // Dark Places and Bright Places, then Bloom Threshold and Bloom Saturation, as changes from the game's (c226).
    std::array<float, 2> autoExposurePlaces{};
    float bloomThresholdChange{};
    float bloomSaturationChange{};
    // The stops that Split Tone's tints add, shadows first (c227).
    Float4 splitToneBrightness{};
    // The Tone Curve (c228-c309).
    fo4hdr::ToneCurveShaderConstants toneCurve{};
};
static_assert(sizeof(ToneMapConstants) == 4960);
static_assert(offsetof(ToneMapConstants, toneCurve) == 3648);
static_assert(offsetof(ToneMapConstants, splitToneBrightness) == 3632);
static_assert(offsetof(ToneMapConstants, autoExposurePlaces) == 3616);
static_assert(offsetof(ToneMapConstants, bloomThresholdChange) == 3624);
static_assert(offsetof(ToneMapConstants, bloomSaturationChange) == 3628);
static_assert(offsetof(ToneMapConstants, surfaceControls) == 3532);
static_assert(offsetof(ToneMapConstants, lampBrightnessChange) == 3600);
static_assert(offsetof(ToneMapConstants, pipBoyBrightnessChange) == 3612);
static_assert(offsetof(ToneMapConstants, halationRedLayer) == 3536);
static_assert(offsetof(ToneMapConstants, filmGrainOffset) == 3520);
static_assert(offsetof(ToneMapConstants, splitToneMidtoneGain) == 3488);
static_assert(offsetof(ToneMapConstants, splitToneFades) == 3504);
static_assert(offsetof(ToneMapConstants, gt7) == 3440);
static_assert(offsetof(ToneMapConstants, colorProcessingMethod) == 3392);
static_assert(offsetof(ToneMapConstants, colorProcessingCrossSaturation) == 3408);
static_assert(offsetof(ToneMapConstants, distanceBlurChange) == 3424);
static_assert(offsetof(ToneMapConstants, neutralImageControls) == 3428);
static_assert(offsetof(ToneMapConstants, gamutExpansion) == 3432);
static_assert(offsetof(ToneMapConstants, thinLineThreshold) == 3436);
static_assert(offsetof(ToneMapConstants, dcf) == 1856);
static_assert(offsetof(ToneMapConstants, basecurve) == 1984);
static_assert(offsetof(ToneMapConstants, sigmoidCurve0) == 448);
static_assert(offsetof(ToneMapConstants, flim) == 576);
static_assert(offsetof(ToneMapConstants, perHuePolarSmoothness) == 432);
static_assert(offsetof(ToneMapConstants, perHueSaturationMask) == 436);
static_assert(offsetof(ToneMapConstants, perHueValueMask) == 440);
static_assert(offsetof(ToneMapConstants, contrastPivot) == 320);
static_assert(offsetof(ToneMapConstants, shadowContrastSlope) == 324);
static_assert(offsetof(ToneMapConstants, highlightContrastSlope) == 328);
static_assert(offsetof(ToneMapConstants, saturationMethod) == 332);
static_assert(offsetof(ToneMapConstants, colorBoost) == 336);
static_assert(offsetof(ToneMapConstants, densityExponent) == 340);
static_assert(offsetof(ToneMapConstants, densityRange) == 344);
static_assert(offsetof(ToneMapConstants, splitTonePivot) == 348);
static_assert(offsetof(ToneMapConstants, splitToneShadowGain) == 352);
static_assert(offsetof(ToneMapConstants, splitToneHighlightGain) == 368);
static_assert(offsetof(ToneMapConstants, colorBalanceSlope) == 384);
static_assert(offsetof(ToneMapConstants, colorBalanceOffset) == 400);
static_assert(offsetof(ToneMapConstants, colorBalancePower) == 416);
static_assert(offsetof(ToneMapConstants, gradeLuminanceRemoval) == 312);
static_assert(offsetof(ToneMapConstants, gradeColorRemoval) == 316);
static_assert(offsetof(ToneMapConstants, blacksStrength) == 60);
static_assert(offsetof(ToneMapConstants, colorGradingCurve) == 116);
static_assert(offsetof(ToneMapConstants, perHuePlaneA) == 240);
static_assert(offsetof(ToneMapConstants, perHuePlaneA) +
    offsetof(Float4, alpha) == 252);
static_assert(offsetof(ToneMapConstants, perHuePlaneB) == 256);
static_assert(offsetof(ToneMapConstants, perHuePlaneB) +
    offsetof(Float4, alpha) == 268);
static_assert(offsetof(ToneMapConstants, lutProfileLuminanceRemoval) == 272);
static_assert(offsetof(ToneMapConstants, lutProfileColorRemoval) == 288);
static_assert(offsetof(ToneMapConstants, lutProfilesActive) == 304);
static_assert(offsetof(ToneMapConstants, highlightSaturation) == 308);

// Per Hue's lanes as the renderer fills them from a preparation.
void SetPerHueLanes(ToneMapConstants& settings, const fo4hdr::PerHuePrepared& prepared) noexcept;

// The lanes of a chain of image controls the reference model runs.
void SetImageControlLanes(ToneMapConstants& settings, const ImageControlChain& chain) noexcept;

// Sigmoid's per-pixel lanes as the renderer fills them.
void SetSigmoidLanes(ToneMapConstants& settings, const fo4hdr::SigmoidShaderConstants& sigmoid) noexcept;

[[nodiscard]] ComPtr<ID3D11Buffer> CreateConstantBuffer(
    ID3D11Device& device, ToneMapConstants constants);

struct ImageSpaceConstants
{
    std::array<Float4, 5> values;
};
static_assert(sizeof(ImageSpaceConstants) == 80);

struct ImageSpaceConstantsWithFinalAffine
{
    std::array<Float4, 6> values;
};
static_assert(sizeof(ImageSpaceConstantsWithFinalAffine) == 96);

struct FxaaConstants
{
    Float4 texelSize;
};

struct LutConstants
{
    std::array<Float4, 2> values;
};
static_assert(sizeof(LutConstants) == 32);

struct TemporalConstants
{
    std::array<Float4, 6> values;
};
static_assert(sizeof(TemporalConstants) == 96);

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

[[nodiscard]] Texture3D CreateNativeGrade(ID3D11Device& device, unsigned grade);

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

extern int g_failures;
extern int g_skips;

void Check(bool condition, std::string_view expression,
    std::string_view file, int line);

struct PresentationDispatch
{
    ID3D11ComputeShader* shader;
    ID3D11Buffer* constants;
    std::array<ID3D11ShaderResourceView*, 4> inputs;
    ID3D11UnorderedAccessView* output;
    UINT width, height;
};

void DispatchPresentation(Device& device, const PresentationDispatch& request);

struct PresentationShaders
{
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11BlendState> blend;
};

PresentationShaders CreatePresentationShaders(ID3D11Device& device);

struct PresentationDraw
{
    const PresentationShaders* shaders;
    ID3D11Buffer* constants;
    std::array<ID3D11ShaderResourceView*, 4> inputs;
    ID3D11RenderTargetView* output;
    UINT width, height;
};

void DrawPresentation(Device& device, const PresentationDraw& request);

struct PresentationWindow
{
    HWND handle;
    PresentationWindow();
    ~PresentationWindow();
};

ComPtr<IDXGISwapChain1> CreatePresentationChain(Device& device, HWND window,
    UINT width, UINT height);

Texture GetPresentationBuffer(Device& device, IDXGISwapChain1& chain);

}  // namespace fo4hdr::tests::gpu

#define FO4HDR_WARP_CHECK(expression) \
    ::fo4hdr::tests::gpu::Check(static_cast<bool>(expression), #expression, __FILE__, __LINE__)
