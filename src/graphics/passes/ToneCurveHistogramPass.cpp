// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ToneCurveHistogramPass.hpp"

#include "../FrameTrace.hpp"
#include "../HostedPresentation.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedFullscreenState.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/ComputeImage.hpp"
#include "../resources/PresentationResources.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "../resources/SceneResources.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"
#include "LocalToneMappingPass.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr UINT kBlock{8};
// ToneCurveHistogram.cs.hlsl's columns for red, green and blue, and the picture it makes of them.
constexpr ImageExtent kCountsSize{256U, 3U};
constexpr ImageExtent kGraphSize{256U, 128U};
// HDR's LUT pass finds its input by its place in the picture, so that a small image gets samples of all of it.
constexpr ImageExtent kHdrPicture{512U, 288U};
// SDR's tone map reads other images texel by texel and can only be drawn at full size. This many strips of it are enough.
constexpr UINT kStrips{20};
// The columns are a mean over about this long. Temporal AA shifts every picture by part of a pixel, and the samples of
// one alone would make them tremble.
constexpr double kFollowSeconds{0.2};
// A page leaves the graph out while its section is folded or while its search hides it.
constexpr std::uint32_t kFramesKept{60};

struct HistogramConstants
{
    ImageExtent size{};
    UINT rowStep{1};
    UINT curve{};
    UINT coding{};
    float white{1.0F};
    float top{1.0F};
    float texels{1.0F};
    float blend{1.0F};
    std::array<float, 3> unused{};
};
static_assert(sizeof(HistogramConstants) == 48);

struct HistogramResources
{
    // Set without the rest where the device refused it, which is not tried again.
    ComPtr<ID3D11Device> device;
    ImageExtent size{};
    ComPtr<ID3D11ComputeShader> count;
    ComPtr<ID3D11ComputeShader> paint;
    ComPtr<ID3D11Buffer> operatorConstants;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11RasterizerState> strips;
    ComPtr<ID3D11Texture2D> picture;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
    ComputeImage counts;
    ComputeImage shares;
    ComputeImage graph;
    std::uint64_t ranFrame{};
    // When the shares last moved; 0 lets the next picture replace them.
    std::int64_t counter{};
    bool measured{};
};

HistogramResources g_histogram;
std::uint32_t g_shownCurve{};
std::uint32_t g_framesLeft{};
// Any thread's draws read this.
std::atomic<bool> g_measures{};

[[nodiscard]] bool CreatePicture(ID3D11Device* device, HistogramResources& resources, DXGI_FORMAT format) noexcept
{
    const D3D11_TEXTURE2D_DESC description{.Width = resources.size[0], .Height = resources.size[1], .MipLevels = 1,
        .ArraySize = 1, .Format = format, .SampleDesc = {1, 0}, .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE};
    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &resources.picture)) &&
        SUCCEEDED(device->CreateRenderTargetView(resources.picture.Get(), nullptr, &resources.target)) &&
        SUCCEEDED(device->CreateShaderResourceView(resources.picture.Get(), nullptr, &resources.view));
}

[[nodiscard]] bool CreateColumns(ID3D11Device* device, HistogramResources& resources) noexcept
{
    return CreateComputeImage(device, kCountsSize, DXGI_FORMAT_R32_UINT, resources.counts) &&
        CreateComputeImage(device, {kGraphSize[0], 1U}, DXGI_FORMAT_R32_FLOAT, resources.shares) &&
        CreateComputeImage(device, kGraphSize, DXGI_FORMAT_R8G8B8A8_UNORM, resources.graph);
}

[[nodiscard]] bool CreateStates(ID3D11Device* device, HistogramResources& resources) noexcept
{
    const D3D11_RASTERIZER_DESC strips{.FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE,
        .DepthClipEnable = TRUE, .ScissorEnable = TRUE};
    const auto& count = generated::kToneCurveHistogramCountCs;
    const auto& paint = generated::kToneCurveHistogramPaintCs;
    return SUCCEEDED(device->CreateRasterizerState(&strips, &resources.strips)) &&
        SUCCEEDED(device->CreateComputeShader(count.data(), count.size(), nullptr, &resources.count)) &&
        SUCCEEDED(device->CreateComputeShader(paint.data(), paint.size(), nullptr, &resources.paint));
}

void Create(ID3D11Device* device, const ImageExtent& size, bool sdr) noexcept
{
    ResetToneCurveHistogram();
    HistogramResources resources{.size = size};
    const bool made = CreatePicture(
                          device, resources, sdr ? DXGI_FORMAT_R11G11B10_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT) &&
        CreateColumns(device, resources) &&
        CreateDynamicConstants(device, sizeof(OperatorConstants), resources.operatorConstants) &&
        CreateDynamicConstants(device, sizeof(HistogramConstants), resources.constants) && CreateStates(device, resources);
    if (made) g_histogram = std::move(resources);
    g_histogram.device = device;
    g_histogram.size = size;
}

template <class Constants>
[[nodiscard]] bool Publish(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const Constants& values) noexcept
{
    static_assert(std::is_trivially_copyable_v<Constants>);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

// The draw's own constants without the curve on the graph and what follows it. Red's, green's and blue's curves get what
// the main one makes. SDR's fade, which comes after the curve, stays: it is too short to be worth a program of its own.
[[nodiscard]] OperatorConstants WithoutCurve(ID3D11Buffer* bound, bool sdr) noexcept
{
    auto constants = bound != nullptr && bound == g_replacements.lutProfileConstants.Get() ?
        g_replacements.lutProfileKey : g_replacements.configurationKey;
    auto& curves = constants.toneCurve;
    curves.active &= g_shownCurve == 0U ? 0U : kMainToneCurve;
    curves.fadeToBlack = 0.0F;
    curves.black.fill(curves.black[3]);
    constants.gamutExpansion = 0.0F;
    constants.filmGrainScale = 0.0F;
    constants.ditherTarget = static_cast<std::uint32_t>(sdr ? DitherTarget::r11g11b10Float : DitherTarget::none);
    return constants;
}

// By the time since the shares last moved, whatever the frame rate.
[[nodiscard]] float Blend() noexcept
{
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const auto gone = static_cast<double>(now.QuadPart - std::exchange(g_histogram.counter, now.QuadPart));
    return static_cast<float>(1.0 - std::exp(-gone / (static_cast<double>(frequency.QuadPart) * kFollowSeconds)));
}

[[nodiscard]] HistogramConstants ConstantsFor(const ImageExtent& size, bool sdr) noexcept
{
    const UINT blocks = (size[1] + kBlock - 1U) / kBlock;
    HistogramConstants constants{.size = size, .rowStep = sdr ? std::max(blocks / kStrips, 1U) : 1U,
        .curve = g_shownCurve, .blend = Blend()};
    UINT rows{};
    for (UINT top = 0; top < size[1]; top += kBlock * constants.rowStep) rows += std::min(size[1] - top, kBlock);
    constants.texels = static_cast<float>(size[0]) * static_cast<float>(rows);
    if (sdr) return constants;
    constants.coding = g_hostedHdrActive.load(std::memory_order_acquire) ? 2U : 1U;
    constants.white = g_replacements.configurationKey.uiTransportWhiteNits / static_cast<float>(kSceneReferenceWhiteNits);
    constants.top = static_cast<float>(ToneCurveScale::UpTo(g_activeSettings.displayPeakNits).top);
    return constants;
}

void DrawPicture(ID3D11DeviceContext* context, const HistogramConstants& counted, const DrawInvocation& draw) noexcept
{
    const auto [width, height] = counted.size;
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(width), static_cast<float>(height), 0.0F, 1.0F};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(g_histogram.strips.Get());
    context->OMSetRenderTargets(1, g_histogram.target.GetAddressOf(), nullptr);
    const bool whole = counted.rowStep == 1U;
    for (UINT top = 0; top < height; top += whole ? height : kBlock * counted.rowStep)
    {
        const D3D11_RECT strip{0, static_cast<LONG>(top), static_cast<LONG>(width),
            static_cast<LONG>(whole ? height : std::min(top + kBlock, height))};
        context->RSSetScissorRects(1, &strip);
        draw();
    }
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

void CountPicture(ID3D11DeviceContext* context, const HistogramConstants& counted) noexcept
{
    constexpr std::array<UINT, 4> zero{};
    const auto groups = [](UINT texels, UINT each) { return (texels + each - 1U) / each; };
    context->ClearUnorderedAccessViewUint(g_histogram.counts.uav.Get(), zero.data());
    context->CSSetConstantBuffers(0, 1, g_histogram.constants.GetAddressOf());
    context->CSSetShader(g_histogram.count.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, g_histogram.counts.uav.GetAddressOf(), nullptr);
    context->CSSetShaderResources(0, 1, g_histogram.view.GetAddressOf());
    context->Dispatch(groups(counted.size[0], kBlock), groups(counted.size[1], kBlock * counted.rowStep), 1);
    // The counts can be read once they are no output any more.
    const std::array<ID3D11UnorderedAccessView*, 2> outputs{g_histogram.shares.uav.Get(), g_histogram.graph.uav.Get()};
    context->CSSetUnorderedAccessViews(0, static_cast<UINT>(outputs.size()), outputs.data(), nullptr);
    context->CSSetShaderResources(1, 1, g_histogram.counts.srv.GetAddressOf());
    context->CSSetShader(g_histogram.paint.Get(), nullptr, 0);
    context->Dispatch(kGraphSize[0], 1, 1);
}

// The part of our image that SDR's tone map fills, as it does of its own target; false for a draw that is not the scene's.
[[nodiscard]] bool FindSdrRegion(
    ID3D11DeviceContext* context, const DrawObservation& record, ImageExtent& region) noexcept
{
    if (!DrawsGamePicture(context) || !DrawRegion(context, record, region)) return false;
    return g_histogram.size == ImageExtent{g_presentation.width, g_presentation.height};
}

// Whether the draw is the frame's first that holds the curve, which in HDR the LUT pass does and in SDR the tone map. The
// images belong to Present's thread.
[[nodiscard]] bool IsNext(const DrawObservation& record, bool sdr) noexcept
{
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    if (g_histogram.ranFrame == g_frame) return false;
    return sdr ? IsToneMap(record.currentPass) : record.currentPass == RenoDxShaderPass::lut;
}

// Without the curve, into our image and then into the graph.
void Measure(ID3D11DeviceContext* context, const ImageExtent& region, const DrawInvocation& draw) noexcept
{
    ComPtr<ID3D11Buffer> bound;
    context->PSGetConstantBuffers(kProductionOperatorConstantSlot, 1, &bound);
    const bool sdr = g_sdrModeActive.load(std::memory_order_acquire);
    const auto counted = ConstantsFor(region, sdr);
    if (!Publish(context, g_histogram.operatorConstants.Get(), WithoutCurve(bound.Get(), sdr)) ||
        !Publish(context, g_histogram.constants.Get(), counted))
        return;
    const BorrowedFullscreenState borrowed(
        context, g_rendererDevice.activeContext1.Get(), g_histogram.graph.texture.Get());
    context->PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, g_histogram.operatorConstants.GetAddressOf());
    DrawPicture(context, counted, draw);
    context->PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, bound.GetAddressOf());
    CountPicture(context, counted);
    g_histogram.measured = true;
}

// Whether a page wants the graph and pictures can be measured for it. A frame trace shows the game's own draws.
[[nodiscard]] bool Wanted(ID3D11Device* device) noexcept
{
    const bool asked = g_framesLeft > 0U;
    if (asked) --g_framesLeft;
    const std::array wants{asked, device != nullptr, g_rendererDevice.activeContext1 != nullptr, SettingsShapePicture(),
        !FrameTraceRequested()};
    return std::ranges::find(wants, false) == wants.end();
}

} // namespace

void RequestToneCurveHistogram(std::uint32_t curve) noexcept
{
    if (std::exchange(g_shownCurve, curve) != curve) g_histogram.counter = 0;
    g_framesLeft = kFramesKept;
}

ID3D11ShaderResourceView* ToneCurveHistogram() noexcept
{
    return g_histogram.measured ? g_histogram.graph.srv.Get() : nullptr;
}

bool MeasuresToneCurve() noexcept { return g_measures.load(std::memory_order_acquire); }

void MeasureToneCurveInput(
    ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw, bool replaced) noexcept
{
    if (!replaced || !MeasuresToneCurve()) return;
    const bool sdr = g_sdrModeActive.load(std::memory_order_acquire);
    if (!IsNext(record, sdr)) return;
    auto region = kHdrPicture;
    if (sdr && !FindSdrRegion(context, record, region)) return;
    if (!OwnedWorkSafe(context, record)) return;
    g_histogram.ranFrame = g_frame;
    // Owned calls bypass observation, and the context stays owned until the borrowed state is back.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (presentation.Ready()) Measure(context, region, draw);
}

void CommitToneCurveHistogramAtEndPresent(ID3D11Device* device) noexcept
{
    if (!Wanted(device)) return ResetToneCurveHistogram();
    const bool sdr = g_sdrModeActive.load(std::memory_order_acquire);
    const auto size = sdr ? ImageExtent{g_presentation.width, g_presentation.height} : kHdrPicture;
    if (g_histogram.device.Get() != device || g_histogram.size != size) Create(device, size, sdr);
    g_measures.store(g_histogram.count != nullptr, std::memory_order_release);
}

void ResetToneCurveHistogram() noexcept
{
    g_measures.store(false, std::memory_order_release);
    g_histogram = {};
}

} // namespace fo4hdr
