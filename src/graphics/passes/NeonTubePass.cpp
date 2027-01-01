// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonTubePass.hpp"

#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../ShaderRegistry.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11PixelBindings.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/NeonTubeResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// Where the tube's program reads the depths and the depth program the quarter, and where both read the spans.
constexpr UINT kNeonDepthSlot{8};
constexpr UINT kNeonSpanSlot{9};
constexpr UINT kFrameConstantSlot{12};
// The images hold draws 1 to 255, and 0 is no tube.
constexpr std::uint32_t kLastDraw{255};
// In game units, where the game layer knows no width by name. The game's other tubes are 0.5 to 2 wide.
constexpr float kWidestTube{2.6F};
// The pixels up to which NeonTube.ps.hlsl leaves any tube flat.
constexpr float kFlatPixels{2.5F};
// The pixels of the widest tube from which on one pixel of every four looks for all. In a smaller sign the change of
// the target for that takes longer than it saves.
constexpr float kWidePixels{35.0F};
// The pixels from which on the widest tube's light on surfaces counts in full. From half of that it counts nothing.
constexpr float kLightPixels{1.5F};
// The Neon Brightness below which that light fades out. What lies behind a tube this dim shines through it and would
// count as its light.
constexpr float kDimNeon{0.1F};
// The luminance of the game's blue neon signs, 3.6 times that of its red ones.
constexpr float kBlueNeon{2.64F};

// For this thread's next draw alone.
thread_local EffectDraw t_effect{};

struct NeonTubeMesh
{
    // Which of the game's tube shaders draws it.
    std::size_t shader{};
    // The picture's width in game units at its distance, or 0.
    float viewWidth{};
    float widestTube{};
    bool named{};
    // The part of the picture it lies in, as in EffectDraw.
    std::array<float, 4> area{};
};

// Whether the mesh has one of the game's materials for neon signs. All other neon known by name has a texture or vertex
// colors.
[[nodiscard]] bool IsSign(const NeonTubeMesh& mesh) noexcept { return mesh.named && mesh.shader == 0U; }

// What the settings do with a draw.
struct NeonUse
{
    bool rounds{};
    // Its tubes are wide in the picture, or may be.
    bool wide{};
    // Lights each pixel only once.
    bool hidesOverlaps{};
    // How much of the light it casts on surfaces counts.
    float lightShare{};
    // Neon Brightness as a factor.
    float brightness{1.0F};

    // Whether its pixels are marked in the images.
    [[nodiscard]] bool Marks() const noexcept { return rounds || lightShare > 0.0F; }
    // Whether our program draws it in place of the game's.
    [[nodiscard]] bool Replaces() const noexcept { return rounds || brightness != 1.0F; }
};

// A draw to change, the picture it is drawn to in pixels, and the game's target and depth.
struct NeonWork
{
    NeonTubeMesh mesh;
    std::array<float, 2> picture{};
    NeonUse use;
    // Whether its far side can be drawn as well, to tell solids apart that lie behind each other.
    bool solid{};
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depth;
};

// The size of a single-sample target's first mip, or nothing.
[[nodiscard]] ImageExtent TargetSize(ID3D11RenderTargetView* view) noexcept
{
    if (view == nullptr) return {};
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    view->GetDesc(&description);
    if (description.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || description.Texture2D.MipSlice != 0)
        return {};
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return {};
    D3D11_TEXTURE2D_DESC texels{};
    texture->GetDesc(&texels);
    return texels.SampleDesc.Count == 1 ? ImageExtent{texels.Width, texels.Height} : ImageExtent{};
}

// Which of the game's neon tube shaders is bound, or stood in for by another mod's.
[[nodiscard]] std::optional<std::size_t> TubeShader(
    ID3D11DeviceContext* context, DrawObservation& record, const EffectDraw& effect) noexcept
{
    if (record.expectedBoundShader == nullptr) return std::nullopt;
    if (record.neonShader != record.expectedBoundShader)
    {
        record.neonShader = record.expectedBoundShader;
        record.neonTube = FindNeonTubeShader(record.neonShader);
    }
    if (record.neonTube || !effect.neonShader) return record.neonTube;
    // The record holds no reference, so a shader that is no longer bound may be gone.
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    // The game binds a shader for one technique, so the answer holds for the draws that follow under this bind.
    if (bound.Get() == record.neonShader && FitsNeonProgram(bound.Get(), *effect.neonShader))
        record.neonTube = effect.neonShader;
    return record.neonTube;
}

// What to draw round, or nothing. Flames, lamp glow and screens have the textured shaders, too, so there only a name
// tells neon.
[[nodiscard]] std::optional<NeonTubeMesh> FindNeon(
    ID3D11DeviceContext* context, DrawObservation& record, const EffectDraw& effect) noexcept
{
    const auto shader = TubeShader(context, record, effect);
    if (!shader) return std::nullopt;
    const bool named = effect.widestTube > 0.0F;
    if (*shader >= kTexturedNeonShader && !named) return std::nullopt;
    return NeonTubeMesh{*shader, effect.viewWidth, named ? effect.widestTube : kWidestTube, named, effect.area};
}

// Whether a draw with that shader may be ours.
[[nodiscard]] bool MayChange(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    // Present's thread owns the resources, so nothing else is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    if (!g_neonTubes.ready) return false;
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    return bound.Get() == record.expectedBoundShader && OwnedWorkSafe(context, record);
}

// Whether the images have the target's size. Present makes them for the frame's largest target, so that a
// reflection with neon in it does not take the scene's away.
[[nodiscard]] bool ImagesFit(ImageExtent target) noexcept
{
    auto& requested = g_neonTubes.requested;
    if (Texels(target) > Texels(requested)) requested = target;
    return target != ImageExtent{} && target == g_neonTubes.size;
}

// The size of the drawn picture, or nothing below one pixel.
[[nodiscard]] std::optional<std::array<float, 2>> PictureSize(ID3D11DeviceContext* context) noexcept
{
    D3D11_VIEWPORT viewport{};
    UINT count = 1;
    context->RSGetViewports(&count, &viewport);
    if (!(std::min(viewport.Width, viewport.Height) >= 1.0F)) return std::nullopt;
    return std::array{viewport.TopLeftX + viewport.Width, viewport.TopLeftY + viewport.Height};
}

// How many pixels of the picture its widest tube takes.
[[nodiscard]] float WidestPixels(const NeonTubeMesh& mesh, float pictureWidth) noexcept
{
    return mesh.viewWidth > 0.0F ? mesh.widestTube * pictureWidth / mesh.viewWidth :
        std::numeric_limits<float>::infinity();
}

// Far away even the widest tube is too thin in the picture to be rounded, and farther still to light a surface. A mesh
// with vertex colors keeps all its parts, because one that fades to black can lie before a bright one, as on the Sentry
// Bot. No sign has them but Fiddler's Green, whose parts do not overlap. Only a name tells neon from other lamps, so
// that nothing else gets brighter with it, but at any distance.
[[nodiscard]] NeonUse UseOf(const NeonTubeMesh& mesh, float pictureWidth) noexcept
{
    const auto& lighting = g_activeSettings.lighting;
    const bool vertexColors = mesh.shader % kTexturedNeonShader == 1U;
    const float pixels = WidestPixels(mesh, pictureWidth);
    NeonUse use{.rounds = lighting.neonRoundnessPercent > 0.0 && pixels > kFlatPixels};
    use.wide = use.rounds && pixels >= kWidePixels;
    use.hidesOverlaps = use.rounds && lighting.neonHidesOverlaps && !vertexColors;
    if (lighting.neonSurfaceLightPercent > 0.0)
        use.lightShare = std::clamp(2.0F * pixels / kLightPixels - 1.0F, 0.0F, 1.0F);
    if (mesh.named) use.brightness = static_cast<float>(lighting.neonBrightnessPercent / 100.0);
    use.lightShare *= std::min(use.brightness / kDimNeon, 1.0F);
    return use;
}

// Whether to tell the solids of a mesh apart, which takes its far side. Only the strokes of signs are tubes each by
// itself: many lamps are a cap before a rim, and the edge between the two would show. Our state for both sides has to
// draw everything else as the game does.
[[nodiscard]] bool IsSolid(ID3D11DeviceContext* context, const NeonTubeMesh& mesh) noexcept
{
    ComPtr<ID3D11RasterizerState> bound;
    context->RSGetState(&bound);
    if (!IsSign(mesh) || !bound) return false;
    D3D11_RASTERIZER_DESC game{}, both{};
    bound->GetDesc(&game);
    g_neonTubes.bothSides->GetDesc(&both);
    both.CullMode = D3D11_CULL_BACK;
    // Without a bias its limit says nothing.
    both.DepthBiasClamp = game.DepthBiasClamp;
    return std::memcmp(&game, &both, sizeof(game)) == 0;
}

// What to do with a draw, or nothing.
[[nodiscard]] std::optional<NeonWork> PlanWork(
    ID3D11DeviceContext* context, const DrawObservation& record, const NeonTubeMesh& mesh) noexcept
{
    if (!MayChange(context, record)) return std::nullopt;
    NeonWork work{.mesh = mesh};
    context->OMGetRenderTargets(1, &work.target, &work.depth);
    const auto picture = PictureSize(context);
    if (!picture) return std::nullopt;
    work.picture = *picture;
    work.use = UseOf(mesh, picture->front());
    // Neon too far away to be marked asks for the images as well, so that they are there once it is near.
    const bool marked = NeonMarked(g_activeSettings) && ImagesFit(TargetSize(work.target.Get()));
    if (!marked) work.use = {.brightness = work.use.brightness};
    if (!work.use.Marks() && !work.use.Replaces()) return std::nullopt;
    work.solid = work.use.rounds && IsSolid(context, mesh);
    return work;
}

// Notes how much of this draw's light counts, and where it is.
// shortcut: with more than 255 such draws in a frame, as only a settlement full of neon letters has, the images start
// again and the first ones cast no light. The images would need larger numbers for that.
void NoteLight(const NeonWork& work) noexcept
{
    auto& tubes = g_neonTubes;
    const auto& area = work.mesh.area;
    if (work.use.lightShare <= 0.0F) return;
    if (!tubes.LitNow()) tubes.area = area;
    tubes.litFrame = g_frame;
    tubes.litGeneration = g_evidence.resourceGeneration.load(std::memory_order_acquire);
    for (std::size_t axis = 0; axis < work.picture.size(); ++axis)
    {
        tubes.area[axis] = std::min(tubes.area[axis], area[axis]);
        tubes.area[axis + 2] = std::max(tubes.area[axis + 2], area[axis + 2]);
    }
    tubes.scene = work.target;
    tubes.picture = work.picture;
    tubes.shares[tubes.draw] = work.mesh.named ? -work.use.lightShare : work.use.lightShare;
}

// Gives the draw its number in the images. They start again with each frame that has light to cast, because only its
// own tubes may cast it.
void NumberDraw(const NeonUse& use) noexcept
{
    auto& tubes = g_neonTubes;
    const bool startsAgain = use.lightShare > 0.0F && !tubes.LitNow();
    if (use.Marks()) tubes.draw = startsAgain ? 1U : tubes.draw % kLastDraw + 1U;
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, const NeonWork& work) noexcept
{
    const auto& tubes = g_neonTubes;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(tubes.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    NumberDraw(work.use);
    const auto& lighting = g_activeSettings.lighting;
    const NeonTubeConstants values{.draw = tubes.draw,
        .roundness = work.use.rounds ? static_cast<float>(lighting.neonRoundnessPercent / 100.0) : 0.0F,
        .picture = work.picture,
        .widestTube = work.mesh.widestTube,
        .hidesOverlaps = work.use.hidesOverlaps ? 1U : 0U,
        .smoothsBends = lighting.neonSmoothsBends ? 1U : 0U,
        .solid = work.solid ? 1U : 0U,
        .brightness = work.use.brightness,
        // Light Effects Brightness has changed the blue neon, too.
        .brightest = kBlueNeon * static_cast<float>(lighting.lightEffectsPercent / 100.0)};
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(tubes.constants.Get(), 0);
    return true;
}

// The game's targets, blend and depth states, put back at the end. Views for unordered writes beside the
// targets stay bound throughout.
class ScopedOutputs
{
public:
    explicit ScopedOutputs(ID3D11DeviceContext* context) noexcept : context_(context)
    {
        context->OMGetRenderTargets(static_cast<UINT>(targets_.size()), targets_.data(), &depth_);
        context->OMGetBlendState(&blend_, blendFactor_.data(), &sampleMask_);
        context->OMGetDepthStencilState(&depthState_, &stencilReference_);
    }

    ~ScopedOutputs() noexcept
    {
        // Targets and unordered views share their slots, so an empty one must not take a view's.
        const auto last = std::ranges::find_if(targets_.rbegin(), targets_.rend(),
            [](const auto* target) { return target != nullptr; });
        Set({targets_.data(), static_cast<std::size_t>(targets_.rend() - last)}, depth_.Get());
        context_->OMSetBlendState(blend_.Get(), blendFactor_.data(), sampleMask_);
        context_->OMSetDepthStencilState(depthState_.Get(), stencilReference_);
        for (auto* target : targets_)
            if (target != nullptr) target->Release();
    }

    ScopedOutputs(const ScopedOutputs&) = delete;
    ScopedOutputs& operator=(const ScopedOutputs&) = delete;

    void Set(std::span<ID3D11RenderTargetView* const> targets, ID3D11DepthStencilView* depth) const noexcept
    {
        context_->OMSetRenderTargetsAndUnorderedAccessViews(static_cast<UINT>(targets.size()), targets.data(), depth,
            0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    }

private:
    ID3D11DeviceContext* context_;
    std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets_{};
    ComPtr<ID3D11DepthStencilView> depth_;
    ComPtr<ID3D11BlendState> blend_;
    std::array<FLOAT, 4> blendFactor_{};
    UINT sampleMask_{};
    ComPtr<ID3D11DepthStencilState> depthState_;
    UINT stencilReference_{};
};

// Repeats the draw for its spans, with the far side where that can be told.
void DrawSpans(ID3D11DeviceContext* context, bool solid, const DrawInvocation& draw) noexcept
{
    if (!solid) return draw();
    ComPtr<ID3D11RasterizerState> front;
    context->RSGetState(&front);
    context->RSSetState(g_neonTubes.bothSides.Get());
    draw();
    context->RSSetState(front.Get());
}

// Repeats the draw at half the width and height.
void DrawQuarter(ID3D11DeviceContext* context, const DrawInvocation& draw) noexcept
{
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> game{};
    auto count = static_cast<UINT>(game.size());
    context->RSGetViewports(&count, game.data());
    auto half = game.front();
    for (auto* value : {&half.TopLeftX, &half.TopLeftY, &half.Width, &half.Height}) *value *= 0.5F;
    context->RSSetViewports(1, &half);
    draw();
    context->RSSetViewports(count, game.data());
}

// Repeats the draw into images of our own: its pixels with their spans, then, to round it, how deep each lies in the
// shape of its solid. In wide tubes one pixel of every four looks for that, which takes about half the time.
void DrawShape(ID3D11DeviceContext* context, const NeonWork& work, const DrawInvocation& draw) noexcept
{
    const auto& tubes = g_neonTubes;
    const auto shader = work.mesh.shader;
    auto* const depth = work.depth.Get();
    const bool textured = shader >= kTexturedNeonShader;
    constexpr std::array<FLOAT, 4> kNoTube{};
    if (tubes.draw == 1U)
        for (const auto* image : {&tubes.spans, &tubes.depth, &tubes.quarter})
            context->ClearRenderTargetView(image->target.Get(), kNoTube.data());
    const ScopedOutputs outputs(context);
    context->OMSetBlendState(tubes.marking.Get(), nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    context->OMSetDepthStencilState(tubes.depthTest.Get(), 0);
    outputs.Set({tubes.spans.target.GetAddressOf(), 1}, depth);
    BindOriginalPixelShader(context, tubes.maskPrograms[textured].Get());
    DrawSpans(context, work.solid, draw);
    if (!work.use.rounds) return;
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    const auto program = work.solid ? kSolidDepthProgram : std::min(shader, kTexturedNeonShader);
    // Each image can be read once it is no target any more.
    if (work.use.wide)
    {
        outputs.Set({tubes.quarter.target.GetAddressOf(), 1}, nullptr);
        context->PSSetShaderResources(kNeonSpanSlot, 1, tubes.spans.view.GetAddressOf());
        const std::size_t first = work.solid ? 2U : std::min<std::size_t>(shader, 1U);
        BindOriginalPixelShader(context, tubes.quarterPrograms[first].Get());
        DrawQuarter(context, draw);
    }
    outputs.Set({tubes.depth.target.GetAddressOf(), 1}, depth);
    const std::array views{tubes.quarter.view.Get(), tubes.spans.view.Get()};
    context->PSSetShaderResources(kNeonDepthSlot, static_cast<UINT>(views.size()), views.data());
    const auto& programs = work.use.wide ? tubes.wideDepthPrograms : tubes.depthPrograms;
    BindOriginalPixelShader(context, programs[program].Get());
    draw();
}

// Our program, the depths and the frame's constants take the game's place at the pixel stage for one draw.
class ScopedNeonTubeDraw
{
public:
    ScopedNeonTubeDraw(ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw,
        const NeonTubeMesh& mesh) noexcept
    {
        const auto work = PlanWork(context, record, mesh);
        if (!work) return;
        const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
        if (!presentation.Ready() || !Borrow(context, record, *work)) return;
        if (work->use.Marks())
        {
            NoteLight(*work);
            DrawShape(context, *work, draw);
        }
        replaces_ = work->use.Replaces();
        if (!replaces_) return;
        if (work->use.rounds)
            context->PSSetShaderResources(kNeonDepthSlot, 1, g_neonTubes.depth.view.GetAddressOf());
        BindOriginalPixelShader(context, g_neonTubes.programs[mesh.shader].Get());
    }

    ~ScopedNeonTubeDraw() noexcept
    {
        if (context_ == nullptr) return;
        BindOriginalPixelShader(context_, game_.Get());
        context_->PSSetShaderResources(kNeonSpanSlot, 1, gameView_.GetAddressOf());
        PixelFrameConstants().Set(frame_.GetAddressOf(), &firstConstant_, &constantCount_);
    }

    ScopedNeonTubeDraw(const ScopedNeonTubeDraw&) = delete;
    ScopedNeonTubeDraw& operator=(const ScopedNeonTubeDraw&) = delete;

    // Whether our program is bound to draw it.
    [[nodiscard]] bool Replaces() const noexcept { return replaces_; }

private:
    [[nodiscard]] static ConstantBufferRangeSlot PixelFrameConstants() noexcept
    {
        return {g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, kFrameConstantSlot};
    }

    [[nodiscard]] bool Borrow(
        ID3D11DeviceContext* context, const DrawObservation& record, const NeonWork& work) noexcept
    {
        auto* const context1 = g_rendererDevice.activeContext1.Get();
        // The game binds the frame's constants for its vertex shader; its own pixel shader needs none.
        ComPtr<ID3D11Buffer> frame;
        UINT first{}, count{};
        const ConstantBufferRangeSlot vertex(context1, ConstantBufferStage::vertex, kFrameConstantSlot);
        vertex.Get(&frame, &first, &count);
        if (!frame || !PublishConstants(context, work)) return false;
        if (!bindings_.Bind(context, context1,
                {.constantBufferSlot = kProductionOperatorConstantSlot,
                .constantBuffer = g_neonTubes.constants.Get(),
                .extraShaderResourceSlot = kNeonDepthSlot, .extraShaderResource = g_neonTubes.depth.view.Get(),
                .rejectExtraShaderResourceCollision = false}))
            return false;
        PixelFrameConstants().Get(&frame_, &firstConstant_, &constantCount_);
        PixelFrameConstants().Set(frame.GetAddressOf(), &first, &count);
        context->PSGetShaderResources(kNeonSpanSlot, 1, &gameView_);
        game_ = record.expectedBoundShader;
        context_ = context;
        return true;
    }

    bool replaces_{};
    // Set while the game's shader and constants are away.
    ID3D11DeviceContext* context_{};
    ComPtr<ID3D11PixelShader> game_;
    ComPtr<ID3D11ShaderResourceView> gameView_;
    ComPtr<ID3D11Buffer> frame_;
    UINT firstConstant_{}, constantCount_{};
    ScopedD3D11PixelBindings bindings_;
};

} // namespace

void SetEffectDraw(const EffectDraw& effect) noexcept { t_effect = effect; }

void DrawNeonTube(ID3D11DeviceContext* context, DrawObservation& record, const DrawInvocation& draw) noexcept
{
    const auto neon = FindNeon(context, record, std::exchange(t_effect, {}));
    if (neon)
    {
        const ScopedNeonTubeDraw tube(context, record, draw, *neon);
        if (tube.Replaces()) return draw();
    }
    draw();
}

} // namespace fo4hdr
