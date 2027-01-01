// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "GpuHarness.hpp"
#include "OperatorConstants.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include <d3d11sdklayers.h>
#include <dxgi1_2.h>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "reference/NativeGradeReference.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"

namespace fo4hdr::tests::gpu {

[[nodiscard]] std::string HresultText(HRESULT value)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result(8, '0');
    const auto bits = static_cast<std::uint32_t>(value);
    for (std::size_t index = 0; index < result.size(); ++index) {
        const auto shift =
            static_cast<unsigned>((result.size() - index - 1) * 4);
        result[index] = digits[(bits >> shift) & 0xFU];
    }
    return result;
}

void CheckHresult(HRESULT result, std::string_view operation)
{
    if (SUCCEEDED(result)) return;
    throw std::runtime_error(
        std::string(operation) + " failed with HRESULT 0x" +
        HresultText(result));
}

void CheckDebugMessages(Device& device)
{
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device.device.As(&queue))) return;
    const auto count = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 index = 0; index < count; ++index) {
        SIZE_T size{};
        CheckHresult(queue->GetMessage(index, nullptr, &size), "Size D3D11 diagnostic");
        std::vector<std::byte> storage(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.data());
        CheckHresult(queue->GetMessage(index, message, &size), "Read D3D11 diagnostic");
        if (message->Severity == D3D11_MESSAGE_SEVERITY_ERROR ||
            message->Severity == D3D11_MESSAGE_SEVERITY_CORRUPTION) {
            ++g_failures;
            std::cerr << "D3D11 diagnostic " << message->ID << ": " << message->pDescription << '\n';
        }
    }
    queue->ClearStoredMessages();
}

namespace {

// The adapter at a DXGI enumeration index, or none for the driver's default.
[[nodiscard]] ComPtr<IDXGIAdapter1> EnumeratedAdapter(std::optional<unsigned> index)
{
    ComPtr<IDXGIAdapter1> adapter;
    if (!index) return adapter;
    ComPtr<IDXGIFactory1> factory;
    CheckHresult(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    CheckHresult(factory->EnumAdapters1(*index, &adapter), "IDXGIFactory1::EnumAdapters1");
    return adapter;
}

[[nodiscard]] D3D_DRIVER_TYPE DriverType(bool hardware, const IDXGIAdapter1* adapter) noexcept
{
    // An explicit adapter takes the unknown driver type.
    if (adapter != nullptr) return D3D_DRIVER_TYPE_UNKNOWN;
    return hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
}

}  // namespace

[[nodiscard]] Device CreateDevice(bool hardware, bool debug, std::optional<unsigned> adapterIndex)
{
    Device result;
    D3D_FEATURE_LEVEL selected{};
    constexpr std::array requested{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    const auto chosen = EnumeratedAdapter(adapterIndex);
    const auto driver = DriverType(hardware, chosen.Get());
    const UINT flags = debug ? D3D11_CREATE_DEVICE_DEBUG : 0;
    auto status = D3D11CreateDevice(
        chosen.Get(),
        driver,
        nullptr,
        flags,
        requested.data(),
        static_cast<UINT>(requested.size()),
        D3D11_SDK_VERSION,
        &result.device,
        &selected,
        &result.context);
    if (status == E_INVALIDARG) {
        constexpr D3D_FEATURE_LEVEL fallback = D3D_FEATURE_LEVEL_11_0;
        status = D3D11CreateDevice(
            chosen.Get(),
            driver,
            nullptr,
            flags,
            &fallback,
            1,
            D3D11_SDK_VERSION,
            &result.device,
            &selected,
            &result.context);
    }
    CheckHresult(status, hardware ? "D3D11CreateDevice(HARDWARE)" :
        "D3D11CreateDevice(WARP)");
    if (selected < D3D_FEATURE_LEVEL_11_0) {
        throw std::runtime_error(
            "Selected D3D11 adapter did not provide feature level 11_0");
    }
    if (hardware) {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC description{};
        CheckHresult(result.device.As(&dxgi), "QueryInterface(IDXGIDevice)");
        CheckHresult(dxgi->GetAdapter(&adapter), "IDXGIDevice::GetAdapter");
        CheckHresult(adapter->GetDesc(&description), "IDXGIAdapter::GetDesc");
        std::wcout << L"hardware adapter: " << description.Description
                   << L" (vendor=0x" << std::hex << description.VendorId
                   << L", device=0x" << description.DeviceId << std::dec
                   << L")\n";
    }
    return result;
}

[[nodiscard]] Texture CreateSizedTexture(ID3D11Device& device, const TextureSpec& spec)
{
    const auto& [width, height, format, bindFlags, initialData] = spec;
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = bindFlags;
    Texture result;
    CheckHresult(device.CreateTexture2D(
        &description, initialData, &result.texture),
        "ID3D11Device::CreateTexture2D(sized)");
    if ((bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0U)
        CheckHresult(device.CreateShaderResourceView(
            result.texture.Get(), nullptr, &result.srv),
            "ID3D11Device::CreateShaderResourceView(sized)");
    if ((bindFlags & D3D11_BIND_RENDER_TARGET) != 0U)
        CheckHresult(device.CreateRenderTargetView(
            result.texture.Get(), nullptr, &result.rtv),
            "ID3D11Device::CreateRenderTargetView(sized)");
    if ((bindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0U)
        CheckHresult(device.CreateUnorderedAccessView(
            result.texture.Get(), nullptr, &result.uav),
            "ID3D11Device::CreateUnorderedAccessView(sized)");
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CheckHresult(device.CreateTexture2D(
        &description, nullptr, &result.staging),
        "ID3D11Device::CreateTexture2D(sized staging)");
    return result;
}

[[nodiscard]] Texture CreateTexture(
    ID3D11Device& device,
    DXGI_FORMAT format,
    UINT bindFlags,
    const D3D11_SUBRESOURCE_DATA* initialData)
{
    return CreateSizedTexture(
        device, {kWidth, kHeight, format, bindFlags, initialData});
}

[[nodiscard]] std::vector<std::uint8_t> ReadRedCodes(Device& device, Texture& image)
{
    const auto pixels = ReadTexturePixels<std::array<std::uint8_t, 4>>(device, image);
    std::vector<std::uint8_t> codes(pixels.size());
    std::ranges::transform(pixels, codes.begin(), [](const auto& pixel) { return pixel[0]; });
    return codes;
}

[[nodiscard]] Texture3D CreateIdentityLut(ID3D11Device& device)
{
    constexpr UINT size = 16;
    std::array<Float4, size * size * size> texels{};
    for (UINT blue = 0; blue < size; ++blue) {
        for (UINT green = 0; green < size; ++green) {
            for (UINT red = 0; red < size; ++red) {
                texels[(blue * size + green) * size + red] = {
                    static_cast<float>(red) / static_cast<float>(size - 1),
                    static_cast<float>(green) / static_cast<float>(size - 1),
                    static_cast<float>(blue) / static_cast<float>(size - 1),
                    1.0F};
            }
        }
    }

    D3D11_TEXTURE3D_DESC description{};
    description.Width = size;
    description.Height = size;
    description.Depth = size;
    description.MipLevels = 1;
    description.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{
        texels.data(),
        static_cast<UINT>(size * sizeof(Float4)),
        static_cast<UINT>(size * size * sizeof(Float4))};
    Texture3D result;
    CheckHresult(
        device.CreateTexture3D(&description, &data, &result.texture),
        "ID3D11Device::CreateTexture3D(identity LUT)");
    CheckHresult(
        device.CreateShaderResourceView(
            result.texture.Get(), nullptr, &result.srv),
        "ID3D11Device::CreateShaderResourceView(identity LUT)");
    return result;
}

[[nodiscard]] Texture3D CreateOperatorLut(
    ID3D11Device& device,
    const fo4hdr::OperatorLutData& lut)
{
    if (!lut.IsValid())
        throw std::runtime_error("CPU operator LUT generation failed");

    D3D11_TEXTURE3D_DESC description{};
    description.Width = lut.textureEdge;
    description.Height = lut.textureEdge;
    description.Depth = lut.textureEdge;
    description.MipLevels = 1;
    description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{
        lut.rgba16.data(),
        static_cast<UINT>(lut.textureEdge * 4U * sizeof(std::uint16_t)),
        static_cast<UINT>(
            lut.textureEdge * lut.textureEdge * 4U * sizeof(std::uint16_t))};

    Texture3D result;
    CheckHresult(
        device.CreateTexture3D(&description, &data, &result.texture),
        "ID3D11Device::CreateTexture3D(operator LUT)");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = description.Format;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
    view.Texture3D.MipLevels = 1;
    CheckHresult(
        device.CreateShaderResourceView(
            result.texture.Get(), &view, &result.srv),
        "ID3D11Device::CreateShaderResourceView(operator LUT)");
    return result;
}

[[nodiscard]] Texture3D CreateOperatorLut(
    ID3D11Device& device,
    fo4hdr::ProductionToneMapperAlgorithm algorithm,
    float displayPeakNits)
{
    if (fo4hdr::OperatorLutEdge(algorithm) == 0U) return {};
    return CreateOperatorLut(
        device, fo4hdr::BuildOperatorLut(algorithm, displayPeakNits));
}

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampSampler(
    ID3D11Device& device, D3D11_FILTER filter, std::string_view operation)
{
    D3D11_SAMPLER_DESC description{};
    description.Filter = filter;
    description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.MaxAnisotropy = 1;
    description.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    description.MinLOD = 0.0F;
    description.MaxLOD = D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sampler;
    CheckHresult(
        device.CreateSamplerState(&description, &sampler),
        operation);
    return sampler;
}

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampPointSampler(ID3D11Device& device)
{
    return CreateClampSampler(device, D3D11_FILTER_MIN_MAG_MIP_POINT,
        "ID3D11Device::CreateSamplerState(point clamp)");
}

[[nodiscard]] ComPtr<ID3D11SamplerState> CreateClampLinearSampler(ID3D11Device& device)
{
    return CreateClampSampler(device, D3D11_FILTER_MIN_MAG_MIP_LINEAR,
        "ID3D11Device::CreateSamplerState(linear clamp)");
}

void DrawFullscreen(ID3D11DeviceContext& context, const FullscreenDraw& draw)
{
    const auto& [vertexShader, pixelShader, cb2, toneMapConstants, resources,
        resourceCount, samplers, samplerCount, targets, targetCount, width, height] = draw;
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(width);
    viewport.Height = static_cast<float>(height);
    viewport.MinDepth = 0.0F;
    viewport.MaxDepth = 1.0F;

    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.RSSetViewports(1, &viewport);
    context.VSSetShader(vertexShader, nullptr, 0);
    context.PSSetShader(pixelShader, nullptr, 0);
    if (cb2 != nullptr) context.PSSetConstantBuffers(2, 1, &cb2);
    if (toneMapConstants != nullptr)
        context.PSSetConstantBuffers(13, 1, &toneMapConstants);
    context.PSSetShaderResources(0, resourceCount, resources);
    context.PSSetSamplers(0, samplerCount, samplers);
    context.OMSetRenderTargets(targetCount, targets, nullptr);
    context.Draw(3, 0);

    context.OMSetRenderTargets(0, nullptr, nullptr);
    std::array<ID3D11ShaderResourceView*, 8> nullResources{};
    std::array<ID3D11SamplerState*, 8> nullSamplers{};
    ID3D11Buffer* nullBuffer = nullptr;
    context.PSSetShaderResources(
        0, static_cast<UINT>(nullResources.size()), nullResources.data());
    context.PSSetSamplers(
        0, static_cast<UINT>(nullSamplers.size()), nullSamplers.data());
    context.PSSetConstantBuffers(2, 1, &nullBuffer);
    context.PSSetConstantBuffers(13, 1, &nullBuffer);
    context.PSSetShader(nullptr, nullptr, 0);
    context.VSSetShader(nullptr, nullptr, 0);
}

void Dispatch(ID3D11DeviceContext& context, const ComputeDispatch& dispatch)
{
    const auto& [shader, constants, resources, resourceCount, output] = dispatch;
    context.CSSetShader(shader, nullptr, 0);
    context.CSSetConstantBuffers(0, 1, &constants);
    context.CSSetShaderResources(0, resourceCount, resources);
    context.CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    context.Dispatch(1, 1, 1);

    ID3D11UnorderedAccessView* nullUav = nullptr;
    std::array<ID3D11ShaderResourceView*, 4> nullSrvs{};
    ID3D11Buffer* nullBuffer = nullptr;
    context.CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
    context.CSSetShaderResources(
        0, static_cast<UINT>(nullSrvs.size()), nullSrvs.data());
    context.CSSetConstantBuffers(0, 1, &nullBuffer);
    context.CSSetShader(nullptr, nullptr, 0);
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

void SetPerHueLanes(ToneMapConstants& settings, const fo4hdr::PerHuePrepared& prepared) noexcept
{
    const auto lane = [](const std::array<double, 3>& value, float w = 0.0F) {
        return Float4{static_cast<float>(value[0]), static_cast<float>(value[1]),
            static_cast<float>(value[2]), w};
    };
    settings.perHueActive = prepared.effectiveActive ? 1U : 0U;
    for (std::size_t index = 0; index < prepared.regions.size(); ++index)
        settings.perHueRegions[index] = lane(prepared.regions[index]);
    // The planes' w lanes keep the Fallback Grade removals already set.
    settings.perHuePlaneA = lane(prepared.planeA, settings.perHuePlaneA.alpha);
    settings.perHuePlaneB = lane(prepared.planeB, settings.perHuePlaneB.alpha);
    settings.perHuePolarSmoothness = static_cast<float>(prepared.polarSmoothness);
    settings.perHueSaturationMask = static_cast<float>(prepared.saturationMask);
    settings.perHueValueMask = static_cast<float>(prepared.valueMask);
}

void SetImageControlLanes(ToneMapConstants& settings, const ImageControlChain& chain) noexcept
{
    const auto lane = [](const NativeGradeRgb& value) {
        return Float4{static_cast<float>(value[0]), static_cast<float>(value[1]),
            static_cast<float>(value[2]), 0.0F};
    };
    settings.colorAdaptationRow0 = lane(chain.colorAdaptation[0]);
    settings.colorAdaptationRow0.alpha = static_cast<float>(chain.filmSaturation);
    settings.colorAdaptationRow1 = lane(chain.colorAdaptation[1]);
    settings.colorAdaptationRow1.alpha = static_cast<float>(chain.neonColors);
    settings.colorAdaptationRow2 = lane(chain.colorAdaptation[2]);
    settings.colorBalanceSlope = lane(chain.slope);
    settings.colorBalanceSlope.alpha = static_cast<float>(chain.shadowSaturation - 1.0);
    settings.colorBalanceOffset = lane(chain.offset);
    settings.colorBalanceOffset.alpha = chain.contrastPerChannel ? 1.0F : 0.0F;
    settings.colorBalancePower = lane(chain.power);
    settings.colorBalancePower.alpha = chain.densityPreserveLuminance ? 1.0F : 0.0F;
    settings.contrastPivot = static_cast<float>(chain.pivot);
    settings.shadowContrastSlope = static_cast<float>(chain.shadowContrastSlope);
    settings.highlightContrastSlope = static_cast<float>(chain.highlightContrastSlope);
    settings.contrastSlope = static_cast<float>(chain.contrastSlope);
    settings.saturation = static_cast<float>(chain.saturation);
    settings.densityExponent = static_cast<float>(chain.densityExponent);
    settings.splitTonePivot = static_cast<float>(chain.splitTonePivot);
    settings.splitToneShadowGain = lane(chain.splitToneShadowGain);
    settings.splitToneHighlightGain = lane(chain.splitToneHighlightGain);
    settings.splitToneHighlightGain.alpha = chain.splitTonePreserveLuminance ? 1.0F : 0.0F;
    settings.splitToneMidtoneGain = lane(chain.splitToneMidtoneGain);
    settings.splitToneMidtoneGain.alpha = chain.splitToneColorize ? 1.0F : 0.0F;
    const double crossover = 4.0 * std::exp2(chain.splitToneSmoothness);
    settings.splitToneFades = lane({0.5 + chain.splitToneReach[0] / crossover, 1.0 / chain.splitToneReach[1],
        0.5 + chain.splitToneReach[2] / crossover});
    settings.splitToneFades.alpha = static_cast<float>(1.0 / crossover);
    settings.splitToneBrightness = lane(chain.splitToneBrightness);
}

void SetSigmoidLanes(ToneMapConstants& settings, const fo4hdr::SigmoidShaderConstants& sigmoid) noexcept
{
    const auto lane = [](const std::array<float, 4>& value) noexcept {
        return Float4{value[0], value[1], value[2], value[3]};
    };
    settings.sigmoidCurve0 = lane(sigmoid.curve0);
    settings.sigmoidCurve1 = lane(sigmoid.curve1);
    for (std::size_t row = 0; row < 3; ++row)
    {
        settings.sigmoidBaseToRendering[row] = lane(sigmoid.baseToRendering[row]);
        settings.sigmoidRenderingToBase[row] = lane(sigmoid.renderingToBase[row]);
    }
}

namespace {

// The per-pixel operators' default constants: SDR's while the peak lane carries the
// 203-nit white, else the peak's.
[[nodiscard]] bool SdrPeakLane(const ToneMapConstants& constants) noexcept
{
    return constants.displayPeakNits <= fo4hdr::kSceneReferenceWhiteNits;
}

void SetDefaultSigmoidLanes(ToneMapConstants& constants) noexcept
{
    const auto sigmoid = SdrPeakLane(constants) ?
        fo4hdr::ComputeSdrSigmoidShaderConstants(fo4hdr::kDefaultSdrToneMapperParameters) :
        fo4hdr::ComputeSigmoidShaderConstants(constants.displayPeakNits, fo4hdr::ToneMapperParameters{});
    if (sigmoid) SetSigmoidLanes(constants, *sigmoid);
}

void SetDefaultFlimLanes(ToneMapConstants& constants) noexcept
{
    const auto flim = SdrPeakLane(constants) ?
        fo4hdr::ComputeSdrFlimShaderConstants(fo4hdr::kDefaultSdrToneMapperParameters) :
        fo4hdr::ComputeFlimShaderConstants(constants.displayPeakNits, fo4hdr::ToneMapperParameters{});
    if (flim) constants.flim = *flim;
}

void SetDefaultBasecurveLanes(ToneMapConstants& constants, fo4hdr::ProductionToneMapperAlgorithm algorithm) noexcept
{
    const auto basecurve = SdrPeakLane(constants) ?
        fo4hdr::ComputeSdrBasecurveShaderConstants(algorithm, fo4hdr::kDefaultSdrToneMapperParameters) :
        fo4hdr::ComputeBasecurveShaderConstants(algorithm, constants.displayPeakNits, fo4hdr::ToneMapperParameters{});
    if (basecurve) constants.basecurve = *basecurve;
}

void SetDefaultDcfLanes(ToneMapConstants& constants) noexcept
{
    const auto dcf = SdrPeakLane(constants) ?
        fo4hdr::ComputeSdrDcfShaderConstants(fo4hdr::kDefaultSdrToneMapperParameters) :
        fo4hdr::ComputeDcfShaderConstants(constants.displayPeakNits, fo4hdr::ToneMapperParameters{});
    if (dcf) constants.dcf = *dcf;
}

void SetDefaultGt7Lanes(ToneMapConstants& constants) noexcept
{
    const auto gt7 = SdrPeakLane(constants) ?
        fo4hdr::ComputeSdrGt7ShaderConstants(fo4hdr::kDefaultSdrToneMapperParameters) :
        fo4hdr::ComputeGt7ShaderConstants(
            constants.displayPeakNits, fo4hdr::ToneMapperParameters{});
    if (gt7) constants.gt7 = *gt7;
}

// The per-pixel operators' default lanes, by production mode.
void SetDefaultPerPixelLanes(ToneMapConstants& constants) noexcept
{
    using Setter = void (*)(ToneMapConstants&) noexcept;
    constexpr std::array<std::pair<std::uint32_t, Setter>, 4> setters{{{3U, SetDefaultGt7Lanes},
        {6U, SetDefaultSigmoidLanes}, {7U, SetDefaultFlimLanes}, {11U, SetDefaultDcfLanes}}};
    for (const auto& [mode, setter] : setters)
        if (constants.productionMode == mode) setter(constants);
    using enum fo4hdr::ProductionToneMapperAlgorithm;
    constexpr std::array basecurveOperators{kinematic, dynamic, cinematicDrt};
    if (constants.productionMode >= 8U && constants.productionMode <= 10U)
        SetDefaultBasecurveLanes(constants, basecurveOperators[constants.productionMode - 8U]);
}

}  // namespace

[[nodiscard]] ComPtr<ID3D11Buffer> CreateConstantBuffer(
    ID3D11Device& device, ToneMapConstants constants)
{
    // Modes 1-5's operators, mode 1 first; GT7, mode 3, runs per pixel and reads no shaper.
    using enum fo4hdr::ProductionToneMapperAlgorithm;
    constexpr std::array modeOperators{aces2, agX, gt7, openDrt, spektrafilm};
    if (constants.productionMode >= 1U && constants.productionMode <= modeOperators.size())
    {
        const auto shaper = fo4hdr::OperatorLutShaperParameters(
            modeOperators[constants.productionMode - 1U], constants.displayPeakNits);
        constants.operatorShaperAngleGain = shaper[0];
        constants.operatorShaperBias = shaper[1];
        constants.operatorShaperParameters = {shaper[2], shaper[3]};
    }
    SetDefaultPerPixelLanes(constants);
    constants.neutralImageControls =
        fo4hdr::NeutralImageControls(std::bit_cast<fo4hdr::OperatorConstants>(constants));
    constants.thinLineThreshold = static_cast<float>(fo4hdr::TemporalThinLineThreshold(constants.displayPeakNits));
    return CreateConstantBuffer<ToneMapConstants>(device, constants);
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

[[nodiscard]] Texture3D CreateNativeGrade(ID3D11Device& device, unsigned grade)
{
    constexpr UINT size = 16;
    std::array<Float4, size * size * size> pixels{};
    for (UINT b = 0; b < size; ++b)
        for (UINT g = 0; g < size; ++g)
            for (UINT r = 0; r < size; ++r) {
                const auto v = SyntheticNativeGrade({r / 15.0, g / 15.0, b / 15.0}, grade);
                pixels[(b * size + g) * size + r] = {
                    static_cast<float>(v[0]), static_cast<float>(v[1]),
                    static_cast<float>(v[2]), 1.0F};
            }
    D3D11_TEXTURE3D_DESC desc{};
    desc.Width = desc.Height = desc.Depth = size;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels.data(), size * sizeof(Float4),
        size * size * sizeof(Float4)};
    Texture3D result;
    CheckHresult(device.CreateTexture3D(&desc, &data, &result.texture), "Native grading grade texture");
    CheckHresult(device.CreateShaderResourceView(result.texture.Get(), nullptr,
        &result.srv), "Native grading grade SRV");
    return result;
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {

int g_failures = 0;
int g_skips = 0;

void Check(bool condition, std::string_view expression,
    std::string_view file, int line)
{
    if (condition) return;
    ++g_failures;
    std::cerr << file << ':' << line << ": FAIL: " << expression << '\n';
}

void DispatchPresentation(Device& device, const PresentationDispatch& request)
{
    auto& context = *device.context.Get();
    context.CSSetShader(request.shader, nullptr, 0);
    context.CSSetConstantBuffers(0, 1, &request.constants);
    context.CSSetShaderResources(0, 4, request.inputs.data());
    context.CSSetUnorderedAccessViews(0, 1, &request.output, nullptr);
    context.Dispatch((request.width + 7) / 8, (request.height + 7) / 8, 1);
    ID3D11UnorderedAccessView* noOutput{};
    const std::array<ID3D11ShaderResourceView*, 4> noInputs{};
    context.CSSetUnorderedAccessViews(0, 1, &noOutput, nullptr);
    context.CSSetShaderResources(0, 4, noInputs.data());
}

PresentationShaders CreatePresentationShaders(ID3D11Device& device)
{
    PresentationShaders result;
    result.vertex = CreateVertexShader(device, generated::kPresentFullscreenVs);
    result.pixel = CreatePixelShader(device, generated::kPresentPixelsPs);
    D3D11_RASTERIZER_DESC rasterizer{};
    rasterizer.FillMode = D3D11_FILL_SOLID;
    rasterizer.CullMode = D3D11_CULL_NONE;
    rasterizer.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    CheckHresult(device.CreateRasterizerState(&rasterizer, &result.rasterizer),
        "Create presentation rasterizer");
    CheckHresult(device.CreateDepthStencilState(&depth, &result.depth), "Create presentation depth state");
    CheckHresult(device.CreateBlendState(&blend, &result.blend), "Create presentation blend state");
    return result;
}

void DrawPresentation(Device& device, const PresentationDraw& request)
{
    auto& context = *device.context.Get();
    const auto& shaders = *request.shaders;
    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(request.width),
        static_cast<float>(request.height), 0, 1};
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(shaders.vertex.Get(), nullptr, 0);
    context.HSSetShader(nullptr, nullptr, 0);
    context.DSSetShader(nullptr, nullptr, 0);
    context.GSSetShader(nullptr, nullptr, 0);
    context.PSSetShader(shaders.pixel.Get(), nullptr, 0);
    context.PSSetConstantBuffers(0, 1, &request.constants);
    context.PSSetShaderResources(0, 4, request.inputs.data());
    context.RSSetState(shaders.rasterizer.Get());
    context.RSSetViewports(1, &viewport);
    context.OMSetBlendState(shaders.blend.Get(), nullptr, UINT(-1));
    context.OMSetDepthStencilState(shaders.depth.Get(), 0);
    context.OMSetRenderTargets(1, &request.output, nullptr);
    context.Draw(3, 0);
    context.OMSetRenderTargets(0, nullptr, nullptr);
    const std::array<ID3D11ShaderResourceView*, 4> noInputs{};
    context.PSSetShaderResources(0, 4, noInputs.data());
}

PresentationWindow::PresentationWindow()
    : handle(CreateWindowExW(0, L"STATIC", L"FO4Isotope presentation test",
        WS_OVERLAPPEDWINDOW, 0, 0, 128, 128, nullptr, nullptr,
        GetModuleHandleW(nullptr), nullptr))
{}

PresentationWindow::~PresentationWindow() { if (handle) DestroyWindow(handle); }

ComPtr<IDXGISwapChain1> CreatePresentationChain(Device& device, HWND window,
    UINT width, UINT height)
{
    if (!window) throw std::runtime_error("Create presentation HWND failed");
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    CheckHresult(device.device.As(&dxgi), "Get presentation DXGI device");
    CheckHresult(dxgi->GetAdapter(&adapter), "Get presentation adapter");
    CheckHresult(adapter->GetParent(IID_PPV_ARGS(&factory)), "Get presentation factory");
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = width;
    description.Height = height;
    description.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 2;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> chain;
    CheckHresult(factory->CreateSwapChainForHwnd(device.device.Get(), window,
        &description, nullptr, nullptr, &chain), "Create R10 flip-discard RTV chain");
    return chain;
}

Texture GetPresentationBuffer(Device& device, IDXGISwapChain1& chain)
{
    Texture result;
    CheckHresult(chain.GetBuffer(0, IID_PPV_ARGS(&result.texture)), "Get flip buffer zero");
    CheckHresult(device.device->CreateRenderTargetView(result.texture.Get(),
        nullptr, &result.rtv), "Create real flip-buffer RTV");
    D3D11_TEXTURE2D_DESC description{};
    result.texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CheckHresult(device.device->CreateTexture2D(&description, nullptr,
        &result.staging), "Create flip-buffer readback");
    return result;
}

}  // namespace fo4hdr::tests::gpu
