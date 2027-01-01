// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "InPlaceGradePass.hpp"

#include "../FrameTrace.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../ShaderRegistry.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/LocalToneMappingResources.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "../resources/SceneResources.hpp"
#include "ToneCurveHistogramPass.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <utility>

namespace fo4hdr {

std::atomic<bool> g_sceneCopyHeld{};

namespace {

using Microsoft::WRL::ComPtr;

// CreativeGradeLut.ps.hlsl's slots: the game's four looks and the operator table, each with its sampler, and the
// constants of the game's weights and of the operator.
constexpr UINT kFirstLook{3};
constexpr std::size_t kLooks{5};
constexpr std::array<UINT, 2> kConstantSlots{2, kProductionOperatorConstantSlot};
constexpr UINT kGroupSize{8};

// On Present's thread.
struct HeldCopy
{
    // The game's own view of the source.
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11Texture2D> source;
    ComPtr<ID3D11Texture2D> target;
    LocalToneMappingExtent region{};
};
HeldCopy g_held;

[[nodiscard]] bool AllOf(const auto& conditions) noexcept
{
    return std::ranges::all_of(conditions, [](bool value) { return value; });
}

// The one-level FP16 texture that a view shows, or null.
[[nodiscard]] ComPtr<ID3D11Texture2D> Fp16Texture(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    if (view != nullptr) view->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture))) return nullptr;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    const std::array plain{description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT, description.MipLevels == 1U,
        description.ArraySize == 1U, description.SampleDesc.Count == 1U};
    return AllOf(plain) ? texture : nullptr;
}

[[nodiscard]] ComPtr<ID3D11ShaderResourceView> SceneInput(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11ShaderResourceView> input;
    context->PSGetShaderResources(0, 1, &input);
    return input;
}

[[nodiscard]] bool WritesEveryChannel(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11BlendState> blend;
    std::array<FLOAT, 4> factors{};
    UINT sampleMask{};
    context->OMGetBlendState(&blend, factors.data(), &sampleMask);
    D3D11_BLEND_DESC description{};
    auto& target = description.RenderTarget[0];
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (blend) blend->GetDesc(&description);
    const std::array all{(sampleMask & 1U) != 0U, description.AlphaToCoverageEnable == FALSE,
        target.BlendEnable == FALSE, target.RenderTargetWriteMask == D3D11_COLOR_WRITE_ENABLE_ALL};
    return AllOf(all);
}

[[nodiscard]] bool Scissored(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11RasterizerState> rasterizer;
    context->RSGetState(&rasterizer);
    D3D11_RASTERIZER_DESC description{};
    if (rasterizer) rasterizer->GetDesc(&description);
    return description.ScissorEnable != FALSE;
}

[[nodiscard]] bool PassesDepthTest(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11DepthStencilView> depth;
    context->OMGetRenderTargets(0, nullptr, &depth);
    if (!depth) return true;
    ComPtr<ID3D11DepthStencilState> state;
    UINT reference{};
    context->OMGetDepthStencilState(&state, &reference);
    if (!state) return false;
    D3D11_DEPTH_STENCIL_DESC description{};
    state->GetDesc(&description);
    return !description.DepthEnable && !description.StencilEnable;
}

// A draw that fills the region of the scene's only target, from which nothing of its input is left out.
[[nodiscard]] bool FillsTarget(
    ID3D11DeviceContext* context, const DrawObservation& record, LocalToneMappingExtent& region) noexcept
{
    const std::array fills{record.currentSecondaryRtv == nullptr, DrawRegion(context, record, region),
        WritesEveryChannel(context), !Scissored(context), PassesDepthTest(context)};
    return AllOf(fills);
}

// Whether FO4Isotope's LUT pass, with the grading method that needs no program of its own, is what comes next. The
// hooks for copies and clears, which would need the copy that waits, are there only in production. A frame trace shows
// the game's own draws, and the Tone Curve's histogram repeats the draw that reads the copy.
[[nodiscard]] bool AwaitsOwnLut() noexcept
{
    const std::array awaits{g_configuration.productionRequested, !FrameTraceRequested(), !MeasuresToneCurve(),
        g_replacements.lutInPlace != nullptr,
        g_activeSettings.colorGradingMethod == ColorGradingMethod::rgbRatio, SettingsShapePicture(),
        ReplacementSetMatchesConfiguration(), SceneAwaitsLut(g_heartbeat.Evaluate(
            g_evidence.resourceGeneration.load(std::memory_order_acquire), g_frame))};
    return AllOf(awaits);
}

// Whether the copy can wait: it fills what the tone map drew of its target with a texture of the same size, which the
// game made for unordered writes too, as the LUT pass needs. The game scales other copies with the same pixel shader,
// and one that enlarged the picture would cover more than the tone map did.
[[nodiscard]] bool CanWait(ID3D11DeviceContext* context, const DrawObservation& record, HeldCopy& copy) noexcept
{
    if (!copy.source || !copy.target) return false;
    D3D11_TEXTURE2D_DESC source{}, target{};
    copy.source->GetDesc(&source);
    copy.target->GetDesc(&target);
    const std::array fits{OwnedWorkSafe(context, record), FillsTarget(context, record, copy.region),
        copy.region == g_scene.toneMapRegion, source.Width == target.Width, source.Height == target.Height,
        (source.BindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0U};
    return AllOf(fits);
}

// Whether the draw is FO4Isotope's LUT pass and reads the copy that waits.
[[nodiscard]] bool ReadsHeldCopy(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const std::array reads{record.expectedBoundShader == g_replacements.lut.Get(), OwnedWorkSafe(context, record),
        SameResourceObjects(Fp16Texture(SceneInput(context).Get()).Get(), g_held.target.Get())};
    return AllOf(reads);
}

// Whether that pass writes over what the copy takes, so that both are one texture for it.
[[nodiscard]] bool WritesHeldSource(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    LocalToneMappingExtent region{};
    const std::array writes{FillsTarget(context, record, region), region == g_held.region,
        RenderTargetMatchesResource(record.currentPrimaryRtv, g_held.source.Get())};
    return AllOf(writes);
}

// Whether that pass writes the same part of another image, so that it can read what the copy takes.
[[nodiscard]] bool WritesElsewhere(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    LocalToneMappingExtent region{};
    const std::array writes{DrawRegion(context, record, region), region == g_held.region,
        !RenderTargetMatchesResource(record.currentPrimaryRtv, g_held.source.Get())};
    return AllOf(writes);
}

// The pixel stage's looks, table, samplers and constants at the compute stage, whose own come back at the end.
class BorrowedGradeInputs
{
public:
    explicit BorrowedGradeInputs(ID3D11DeviceContext* context) noexcept : context_(context)
    {
        auto* const context1 = g_rendererDevice.activeContext1.Get();
        context->CSGetShaderResources(kFirstLook, kLooks, views_.data());
        context->CSGetSamplers(kFirstLook, kLooks, samplers_.data());
        for (std::size_t index = 0; index < constants_.size(); ++index)
            constants_[index].Capture(context, context1, kConstantSlots[index]);

        std::array<ID3D11ShaderResourceView*, kLooks> views{};
        std::array<ID3D11SamplerState*, kLooks> samplers{};
        context->PSGetShaderResources(kFirstLook, kLooks, views.data());
        context->PSGetSamplers(kFirstLook, kLooks, samplers.data());
        context->CSSetShaderResources(kFirstLook, kLooks, views.data());
        context->CSSetSamplers(kFirstLook, kLooks, samplers.data());
        Release(views);
        Release(samplers);
        for (const auto slot : kConstantSlots)
        {
            ComPtr<ID3D11Buffer> buffer;
            UINT first{}, count{};
            ConstantBufferRangeSlot(context1, ConstantBufferStage::pixel, slot).Get(&buffer, &first, &count);
            ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, slot)
                .Set(buffer.GetAddressOf(), &first, &count);
        }
    }

    ~BorrowedGradeInputs() noexcept
    {
        context_->CSSetShaderResources(kFirstLook, kLooks, views_.data());
        context_->CSSetSamplers(kFirstLook, kLooks, samplers_.data());
        Release(views_);
        Release(samplers_);
        for (auto& constants : constants_) constants.Restore();
    }

    BorrowedGradeInputs(const BorrowedGradeInputs&) = delete;
    BorrowedGradeInputs& operator=(const BorrowedGradeInputs&) = delete;

private:
    template <class Bindings>
    static void Release(const Bindings& bindings) noexcept
    {
        for (auto* binding : bindings)
            if (binding != nullptr) binding->Release();
    }

    ID3D11DeviceContext* context_;
    std::array<ID3D11ShaderResourceView*, kLooks> views_{};
    std::array<ID3D11SamplerState*, kLooks> samplers_{};
    std::array<ScopedD3D11ComputeConstantBuffer, kConstantSlots.size()> constants_;
};

[[nodiscard]] bool PublishRegion(ID3D11DeviceContext* context, const LocalToneMappingExtent& region) noexcept
{
    auto* const buffer = g_replacements.lutInPlaceConstants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    const std::array<UINT, 4> values{region[0], region[1]};
    std::memcpy(mapped.pData, values.data(), sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

} // namespace

bool HoldSceneCopy(ID3D11DeviceContext* context, const DrawObservation& record, bool indexedTriangle) noexcept
{
    if (!indexedTriangle || !IsCopyShader(record.expectedBoundShader)) return false;
    // Present's thread owns the settings and programs, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    if (!AwaitsOwnLut()) return false;
    HeldCopy copy{SceneInput(context), nullptr, Fp16Texture(record.currentPrimaryRtv)};
    copy.source = Fp16Texture(copy.view.Get());
    if (!CanWait(context, record, copy)) return false;
    g_held = std::move(copy);
    g_sceneCopyHeld.store(true, std::memory_order_relaxed);
    return true;
}

bool GradeSceneInPlace(ID3D11DeviceContext* context, const DrawObservation& record, bool production) noexcept
{
    if (!production || !g_sceneCopyHeld.load(std::memory_order_relaxed)) return false;
    if (!ReadsHeldCopy(context, record) || !WritesHeldSource(context, record)) return false;
    auto* const scene = AcquireSceneStore(record.currentPrimaryRtv);
    if (scene == nullptr) return false;
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    const auto region = g_held.region;
    if (!presentation.Ready() || !PublishRegion(context, region)) return false;
    ForgetHeldSceneCopy();
    const BorrowedComputeState borrowed(context, g_rendererDevice.activeContext1.Get());
    const BorrowedGradeInputs inputs(context);
    context->CSSetConstantBuffers(0, 1, g_replacements.lutInPlaceConstants.GetAddressOf());
    context->CSSetShader(g_replacements.lutInPlace.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, &scene, nullptr);
    context->Dispatch((region[0] + kGroupSize - 1U) / kGroupSize, (region[1] + kGroupSize - 1U) / kGroupSize, 1);
    return true;
}

ScopedHeldSceneRead::ScopedHeldSceneRead(
    ID3D11DeviceContext* context, const DrawObservation& record, bool production) noexcept
{
    if (!production || !g_sceneCopyHeld.load(std::memory_order_relaxed)) return;
    if (!ReadsHeldCopy(context, record) || !WritesElsewhere(context, record)) return;
    game_ = SceneInput(context);
    context->PSSetShaderResources(0, 1, g_held.view.GetAddressOf());
    // Direct3D takes the view away again where the scene is bound as an output too. The pass then needs the copy.
    if (SceneInput(context) != g_held.view)
    {
        context->PSSetShaderResources(0, 1, game_.GetAddressOf());
        return;
    }
    ForgetHeldSceneCopy();
    context_ = context;
}

ScopedHeldSceneRead::~ScopedHeldSceneRead() noexcept
{
    if (context_ != nullptr) context_->PSSetShaderResources(0, 1, game_.GetAddressOf());
}

void MakeHeldSceneCopy(ID3D11DeviceContext* context) noexcept
{
    // What a deferred context records runs later, through the immediate one.
    if (context != g_rendererDevice.activeContext) return;
    const auto copy = std::exchange(g_held, {});
    ForgetHeldSceneCopy();
    const ScopedPresentationContext presentation(context, PresentationScope::finalOutput);
    // The game's draw had no predicate.
    ComPtr<ID3D11Predicate> predicate;
    BOOL value{};
    context->GetPredication(&predicate, &value);
    if (predicate) context->SetPredication(nullptr, FALSE);
    const D3D11_BOX region{0, 0, 0, copy.region[0], copy.region[1], 1};
    context->CopySubresourceRegion(copy.target.Get(), 0, 0, 0, 0, copy.source.Get(), 0, &region);
    if (predicate) context->SetPredication(predicate.Get(), value);
}

void ForgetHeldSceneCopy() noexcept
{
    g_held = {};
    g_sceneCopyHeld.store(false, std::memory_order_relaxed);
}

} // namespace fo4hdr
