// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingPass.hpp"
#include "NeonLightPass.hpp"
#include "SceneLightPass.hpp"
#include "SoftGlowPass.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../LiveSettings.hpp"
#include "../RendererLifetime.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/ConstantBufferRanges.hpp"
#include "../d3d11/ScopedD3D11ComputeConstantBuffer.hpp"
#include "../hooks/ContextHooks.hpp"
#include "../resources/DeveloperExposureResources.hpp"
#include "../resources/LocalToneMappingResources.hpp"
#include "../resources/NeonLightResources.hpp"
#include "../resources/NeonTubeResources.hpp"
#include "../resources/PresentationResources.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "../resources/SceneLightResources.hpp"
#include "../resources/SceneResources.hpp"
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

// LocalToneMapping*.cs.hlsl's thread groups.
constexpr UINT kGroup = 8;
// Where the guide pass reads the game's average.
constexpr UINT kSceneAverageSlot = 4;
// Seconds over which the reach follows its measurements, as auto-exposure adapts: a flash
// of a frame or two barely moves it, and a lasting change settles in about half a second.
// The held stops go in step with the exposure instead.
constexpr double kReachSeconds = 0.25;

constexpr StatusMessage kActiveStatus{"Active."};
constexpr StatusMessage kLockedStatus{
    "The developer exposure lock holds the exposure, so Local Tone Mapping is paused.", StatusSeverity::warning};
constexpr StatusMessage kResolutionStatus{
    "The scene is not drawn at the screen's size, so Local Tone Mapping is paused.", StatusSeverity::warning};
constexpr StatusMessage kInputsStatus{
    "This tone map's inputs are not the game's usual ones, so Local Tone Mapping is paused.",
    StatusSeverity::warning};

[[nodiscard]] bool AllOf(const auto& conditions) noexcept
{
    return std::ranges::all_of(conditions, [](bool value) { return value; });
}

// A tone-map program this renderer owns in HDR and hosted presentation or in SDR, with
// the pixel slot its scene arrives in. Its bloom takes the other of the first two.
struct ToneMapProgram
{
    RenoDxShaderPass pass;
    ComPtr<ID3D11PixelShader> ReplacementShaderSet::*hdr;
    ComPtr<ID3D11PixelShader> ReplacementShaderSet::*sdr;
    UINT sceneSlot;
    [[nodiscard]] constexpr UINT BloomSlot() const noexcept { return 1U - sceneSlot; }
};

constexpr ToneMapProgram kToneMapPrograms[]{
    {RenoDxShaderPass::toneMapA, &ReplacementShaderSet::toneMapA, &ReplacementShaderSet::toneMapASdr, 1},
    {RenoDxShaderPass::toneMapB, &ReplacementShaderSet::toneMapB, &ReplacementShaderSet::toneMapBSdr, 1},
    {RenoDxShaderPass::toneMapNewA, &ReplacementShaderSet::toneMapNewA, &ReplacementShaderSet::toneMapNewASdr, 0},
    {RenoDxShaderPass::toneMapNewB, &ReplacementShaderSet::toneMapNewB, &ReplacementShaderSet::toneMapNewBSdr, 0}};

// The bound program, when it is one of ours for this pass; otherwise none, and the draw
// never reads t10.
[[nodiscard]] const ToneMapProgram* BoundToneMap(ID3D11DeviceContext* context, RenoDxShaderPass pass) noexcept
{
    const auto* program = std::ranges::find(kToneMapPrograms, pass, &ToneMapProgram::pass);
    if (program == std::end(kToneMapPrograms)) return nullptr;
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    if (!bound) return nullptr;
    const bool owned =
        bound.Get() == (g_replacements.*program->hdr).Get() || bound.Get() == (g_replacements.*program->sdr).Get();
    return owned ? program : nullptr;
}

// The single-sample 2D texture behind a view of its first mip.
[[nodiscard]] bool ViewTexture(ID3D11ShaderResourceView* view, D3D11_TEXTURE2D_DESC& description) noexcept
{
    if (view == nullptr) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC viewDescription{};
    view->GetDesc(&viewDescription);
    if (viewDescription.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D ||
        viewDescription.Texture2D.MostDetailedMip != 0)
        return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (!resource || FAILED(resource.As(&texture))) return false;
    texture->GetDesc(&description);
    return description.SampleDesc.Count == 1;
}

// The tone map's own inputs: the pixels it draws, its scene, the 1x1 measured exposure, the
// tag mask and the ImageSpace constants' range, as the program reads them.
struct GameInputs
{
    LocalToneMappingExtent region{};
    ComPtr<ID3D11ShaderResourceView> scene;
    ComPtr<ID3D11ShaderResourceView> exposure;
    ComPtr<ID3D11ShaderResourceView> tag;
    ComPtr<ID3D11Buffer> constants;
    UINT first{};
    UINT count{};
};

[[nodiscard]] bool ValidConstantRange(const GameInputs& inputs) noexcept
{
    if (!inputs.constants || inputs.count < 2) return false;
    D3D11_BUFFER_DESC description{};
    inputs.constants->GetDesc(&description);
    return inputs.first <= description.ByteWidth / 16 && description.ByteWidth - inputs.first * 16 >= 32;
}

[[nodiscard]] bool ReadGameInputs(ID3D11DeviceContext* context, UINT sceneSlot, GameInputs& inputs) noexcept
{
    context->PSGetShaderResources(sceneSlot, 1, &inputs.scene);
    context->PSGetShaderResources(2, 1, &inputs.exposure);
    context->PSGetShaderResources(3, 1, &inputs.tag);
    ID3D11Buffer* constants{};
    ConstantBufferRangeSlot(g_rendererDevice.activeContext1.Get(), ConstantBufferStage::pixel, 2)
        .Get(&constants, &inputs.first, &inputs.count);
    inputs.constants.Attach(constants);
    D3D11_TEXTURE2D_DESC scene{};
    D3D11_TEXTURE2D_DESC exposure{};
    D3D11_TEXTURE2D_DESC tag{};
    const std::array views{ViewTexture(inputs.scene.Get(), scene), ViewTexture(inputs.exposure.Get(), exposure),
        ViewTexture(inputs.tag.Get(), tag)};
    if (!AllOf(views)) return false;
    const std::array valid{scene.Width == g_presentation.width, scene.Height == g_presentation.height,
        exposure.Width == 1U, exposure.Height == 1U, ValidConstantRange(inputs)};
    return AllOf(valid);
}

[[nodiscard]] std::int64_t Counter() noexcept
{
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return counter.QuadPart;
}

// How far this frame's measurement moves the reach the next frame uses: all the way after
// a restart, otherwise by the time since the last measurement, whatever the frame rate.
[[nodiscard]] float ReachBlend(std::int64_t now) noexcept
{
    const auto& resources = g_localToneMapping;
    if (!resources.reachFollows) return 1.0F;
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const double seconds =
        static_cast<double>(now - resources.measuredCounter) / static_cast<double>(frequency.QuadPart);
    if (!(seconds > 0.0)) return 1.0F;
    return static_cast<float>(1.0 - std::exp(-seconds / kReachSeconds));
}

// The stages before a tone map's draw. They share the guide pass, so the scene is read once.
struct Stages
{
    bool fusion{};
    bool halation{};
    [[nodiscard]] bool Any() const noexcept { return fusion || halation; }
};

// The film the published b13 holds, and its blur at the size the tone map draws.
void SetHalationConstants(LocalToneMappingConstants& values) noexcept
{
    const auto& film = g_replacements.configurationKey.halation;
    std::copy_n(film.redLayer.begin(), values.halationRedLayer.size(), values.halationRedLayer.begin());
    std::copy_n(film.greenLayer.begin(), values.halationGreenLayer.size(), values.halationGreenLayer.begin());
    values.halationBlock = g_localToneMapping.block;
    values.halationReadings =
        ComputeHalationBlur(g_activeSettings, {g_localToneMapping.region[0], g_localToneMapping.block});
    values.halationLastPoint = g_localToneMapping.sizes[0];
}

[[nodiscard]] bool PublishConstants(ID3D11DeviceContext* context, std::int64_t now, Stages stages) noexcept
{
    const auto& settings = g_activeSettings.localToneMapping;
    const auto depth = LocalToneMappingDepth(settings.regionalContrastPercent);
    LocalToneMappingConstants values{
        .sceneExposure = g_replacements.configurationKey.sceneExposureMultiplier,
        .highlightExposureEv = static_cast<float>(settings.highlightExposureEv),
        .shadowExposureEv = static_cast<float>(settings.shadowExposureEv),
        .middleGrayScale = static_cast<float>(std::exp2(settings.middleGrayEv)),
        .reachBlend = ReachBlend(now),
        .highlightWeight = LocalToneMappingHighlightWeight(
            g_sdrModeActive.load(std::memory_order_acquire), g_activeSettings.displayPeakNits),
        .shadowThresholdEv = static_cast<float>(settings.shadowThresholdEv),
        .highlightThresholdEv = static_cast<float>(settings.highlightThresholdEv),
        .regionalShare = depth.share,
        .contrastBoost = depth.boost,
        .region = g_localToneMapping.region,
        .pipBoyBrightness = 1.0F + g_replacements.configurationKey.pipBoyBrightnessChange,
        .autoExposurePlaces = g_replacements.configurationKey.autoExposurePlaces};
    if (stages.halation) SetHalationConstants(values);
    auto* buffer = g_localToneMapping.constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    context->Unmap(buffer, 0);
    return true;
}

struct Pass
{
    ID3D11ComputeShader* shader;
    std::array<ID3D11ShaderResourceView*, 4> inputs;
    std::array<ID3D11UnorderedAccessView*, 8> outputs;
    LocalToneMappingExtent size;
};

// Outputs first, so no input is still bound for writing, then inputs.
void Run(ID3D11DeviceContext* context, const Pass& pass) noexcept
{
    context->CSSetUnorderedAccessViews(0, static_cast<UINT>(pass.outputs.size()), pass.outputs.data(), nullptr);
    context->CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
    context->CSSetShader(pass.shader, nullptr, 0);
    context->Dispatch((pass.size[0] + kGroup - 1) / kGroup, (pass.size[1] + kGroup - 1) / kGroup, 1);
}

// Until the first measurement, each exposure reaches as far as the settings allow: every
// texel holds the larger maximum, which the settings cap. The guide pass then records this
// frame's regions and tiles from zero.
void PrepareBrackets(ID3D11DeviceContext* context, LocalToneMappingResources& resources) noexcept
{
    if (!resources.measured)
    {
        constexpr auto kFull = static_cast<FLOAT>(
            std::max(kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv));
        constexpr std::array<FLOAT, 4> full{kFull, kFull, kFull, kFull};
        context->ClearUnorderedAccessViewFloat(resources.brackets.uav.Get(), full.data());
    }
    constexpr std::array<UINT, 4> zero{};
    context->ClearUnorderedAccessViewUint(resources.statistics.uav.Get(), zero.data());
    context->ClearUnorderedAccessViewUint(resources.tiles.uav.Get(), zero.data());
}

// The coarsest level's Laplacian takes only its share where the depth is fractional.
void DispatchPyramid(ID3D11DeviceContext* context, const LocalToneMappingResources& resources) noexcept
{
    const auto depth = LocalToneMappingDepth(g_activeSettings.localToneMapping.regionalContrastPercent);
    const auto levels = std::min<std::size_t>(depth.levels, resources.exposures.size() - 1);
    const auto& sizes = resources.sizes;
    const auto& exposures = resources.exposures;
    const auto& weights = resources.weights;
    for (std::size_t level = 1; level <= levels; ++level)
        Run(context, {resources.downsample.Get(), {exposures[level - 1].srv.Get(), weights[level - 1].srv.Get()},
            {exposures[level].uav.Get(), weights[level].uav.Get()}, sizes[level]});
    Run(context, {resources.blend.Get(), {exposures[levels].srv.Get(), weights[levels].srv.Get()},
        {resources.fused[levels].uav.Get()}, sizes[levels]});
    for (std::size_t level = levels; level > 0; --level)
    {
        const bool share = level == levels && depth.share < 1.0F;
        Run(context, {share ? resources.laplacianShare.Get() : resources.laplacian.Get(),
            {resources.fused[level].srv.Get(), exposures[level - 1].srv.Get(), exposures[level].srv.Get(),
                weights[level - 1].srv.Get()},
            {resources.fused[level - 1].uav.Get()}, sizes[level - 1]});
    }
}

[[nodiscard]] ComPtr<ID3D11Resource> ResourceOf(ID3D11View* view) noexcept
{
    ComPtr<ID3D11Resource> resource;
    if (view != nullptr) view->GetResource(&resource);
    return resource;
}

// The game's average of this very scene in this frame, or null. The game's own 11-bit format is fine enough: it moves
// the gain by less than a hundredth of a stop in 99% of the pixels.
[[nodiscard]] ID3D11ShaderResourceView* BlockAverages(const GameInputs& inputs) noexcept
{
    const auto& resources = g_localToneMapping;
    const auto& average = resources.average;
    D3D11_TEXTURE2D_DESC image{};
    if (!resources.prepareAverage || !ViewTexture(average.view.Get(), image)) return nullptr;
    constexpr std::array formats{DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT};
    const std::array fits{average.frame == g_frame,
        average.generation == g_evidence.resourceGeneration.load(std::memory_order_acquire),
        SameResourceObjects(average.scene.Get(), ResourceOf(inputs.scene.Get()).Get()),
        inputs.region == resources.scene, std::ranges::find(formats, image.Format) != formats.end(),
        image.Width * kSceneAverageBlock == resources.scene[0],
        image.Height * kSceneAverageBlock == resources.scene[1]};
    return AllOf(fits) ? average.view.Get() : nullptr;
}

// Halation's build of the guide pass writes the same guide.
void DispatchGuide(ID3D11DeviceContext* context, const GameInputs& inputs, Stages stages) noexcept
{
    auto& resources = g_localToneMapping;
    const auto& halation = resources.halation;
    auto* const averages = stages.halation ? nullptr : BlockAverages(inputs);
    auto* const plain = averages ? resources.prepareAverage.Get() : resources.prepare.Get();
    Pass guide{stages.halation ? halation.guide.Get() : plain,
        {inputs.scene.Get(), inputs.exposure.Get(), inputs.tag.Get(), resources.brackets.srv.Get()}, {},
        resources.sizes[0]};
    if (stages.fusion)
    {
        PrepareBrackets(context, resources);
        guide.outputs = {resources.base.uav.Get(), resources.exposures[0].uav.Get(),
            resources.weights[0].uav.Get(), resources.statistics.uav.Get(), resources.tiles.uav.Get()};
    }
    if (stages.halation)
    {
        guide.outputs[5] = halation.upper.uav.Get();
        guide.outputs[6] = halation.lower.uav.Get();
        guide.outputs[7] = halation.source.uav.Get();
    }
    // The general guard does not restore t4.
    ComPtr<ID3D11ShaderResourceView> gameView;
    context->CSGetShaderResources(kSceneAverageSlot, 1, &gameView);
    context->CSSetShaderResources(kSceneAverageSlot, 1, &averages);
    Run(context, guide);
    context->CSSetShaderResources(kSceneAverageSlot, 1, gameView.GetAddressOf());
}

void DispatchFusion(ID3D11DeviceContext* context, const GameInputs& inputs) noexcept
{
    auto& resources = g_localToneMapping;
    const auto& sizes = resources.sizes;
    DispatchPyramid(context, resources);
    Run(context, {resources.gain.Get(),
        {resources.fused[0].srv.Get(), resources.base.srv.Get(), inputs.exposure.Get(), resources.brackets.srv.Get()},
        {resources.logGain.uav.Get()}, sizes[0]});
    // Past a region short of the scene, the fit repeats the base's edge one texel further,
    // where the tone map's filtering of the region's last pixels reaches.
    D3D11_TEXTURE2D_DESC coefficients{};
    resources.coefficients.texture->GetDesc(&coefficients);
    Run(context, {resources.fit.Get(), {resources.logGain.srv.Get(), resources.base.srv.Get()},
        {resources.coefficients.uav.Get()},
        {std::min(sizes[0][0] + 1U, coefficients.Width), std::min(sizes[0][1] + 1U, coefficients.Height)}});
    D3D11_TEXTURE2D_DESC brackets{};
    resources.brackets.texture->GetDesc(&brackets);
    // The thread at the first of the frame's rows writes them all.
    Run(context, {resources.measure.Get(),
        {resources.statistics.srv.Get(), resources.tiles.srv.Get(), inputs.exposure.Get()},
        {resources.brackets.uav.Get()}, {brackets.Width, brackets.Height - kLocalToneMappingFrameRows + 1U}});
}

// The light the film sends back. Its gain comes from the fusion, so it runs after that.
void DispatchHalation(ID3D11DeviceContext* context, Stages stages) noexcept
{
    const auto& resources = g_localToneMapping;
    const auto& halation = resources.halation;
    const LocalToneMappingExtent points{resources.sizes[0][0] + 1U, resources.sizes[0][1] + 1U};
    auto* fit = stages.fusion ? resources.coefficients.srv.Get() : nullptr;
    Run(context, {halation.gather.Get(),
        {halation.upper.srv.Get(), halation.lower.srv.Get(), fit, halation.source.srv.Get()},
        {halation.light.uav.Get()}, points});
    Run(context, {halation.blurRows.Get(), {halation.light.srv.Get()}, {halation.rows.uav.Get()}, points});
    Run(context, {halation.blurColumns.Get(), {halation.rows.srv.Get()}, {halation.light.uav.Get()}, points});
}

// Runs the stages on this draw's scene; false leaves the draw without them.
[[nodiscard]] bool RunStages(ID3D11DeviceContext* context, const GameInputs& inputs, Stages stages) noexcept
{
    // Owned calls bypass observation, so they rewrite neither this draw's record nor its
    // targets; the context stays owned until the borrowed state is restored.
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!presentation.Ready()) return false;
    auto* context1 = g_rendererDevice.activeContext1.Get();
    // The general guard restores b0 only, so the game's b2 range has its own, which
    // restores after it.
    ScopedD3D11ComputeConstantBuffer gameConstants;
    gameConstants.Capture(context, context1, 2);
    const BorrowedComputeState borrowed(context, context1);
    const auto now = Counter();
    if (!PublishConstants(context, now, stages)) return false;
    auto* constants = g_localToneMapping.constants.Get();
    context->CSSetConstantBuffers(0, 1, &constants);
    auto* game = inputs.constants.Get();
    ConstantBufferRangeSlot(context1, ConstantBufferStage::compute, 2).Set(&game, &inputs.first, &inputs.count);
    auto& resources = g_localToneMapping;
    // The guide gathers the tags at s0, which the guards above do not restore.
    ComPtr<ID3D11SamplerState> gameSampler;
    context->CSGetSamplers(0, 1, &gameSampler);
    context->CSSetSamplers(0, 1, resources.sampler.GetAddressOf());
    DispatchGuide(context, inputs, stages);
    if (stages.fusion) DispatchFusion(context, inputs);
    if (stages.halation) DispatchHalation(context, stages);
    context->CSSetSamplers(0, 1, gameSampler.GetAddressOf());
    if (!stages.fusion) return true;
    resources.measured = true;
    resources.reachFollows = true;
    resources.measuredCounter = now;
    return true;
}

// The status line is Local Tone Mapping's, so it stays as it is while that is off.
void SetStatus(Stages stages, const StatusMessage& status) noexcept
{
    if (stages.fusion) SetLocalToneMappingStatus(status, g_frame);
}

// The stages whose images Present has made, when neither has run this frame and owned work is safe
// on this draw. Halation may wait among them for the other half of the day. Nothing here sets the
// status.
[[nodiscard]] Stages EligibleStages(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    // Present's thread owns the settings and images, so nothing is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return {};
    const auto& resources = g_localToneMapping;
    // The main menu and loading screens have no halation. HDR and hosted presentation draw none of
    // these programs there, but SDR does.
    const bool halation =
        resources.halation.light.srv != nullptr && g_gameplayReadyApplied.load(std::memory_order_acquire);
    const Stages stages{LocalToneMappingActive(g_activeSettings.localToneMapping), halation};
    if (!stages.Any() || !g_replacements.configurationReady) return {};
    const auto generation = g_evidence.resourceGeneration.load(std::memory_order_acquire);
    const std::array eligible{resources.ranFrame != g_frame || resources.ranGeneration != generation,
        LocalToneMappingResourcesMatch(g_rendererDevice.activeDevice, {g_presentation.width, g_presentation.height}),
        OwnedWorkSafe(context, record)};
    return AllOf(eligible) ? stages : Stages{};
}

// Why this tone map goes without the stages, or null with its inputs read.
[[nodiscard]] const StatusMessage* Paused(ID3D11DeviceContext* context, const DrawObservation& record,
    const ToneMapProgram& program, GameInputs& inputs) noexcept
{
    if (!DrawRegion(context, record, inputs.region)) return &kResolutionStatus;
    return ReadGameInputs(context, program.sceneSlot, inputs) ? nullptr : &kInputsStatus;
}

// The developer lock replaces the exposure the shader applies, so the fusion's guide would not
// match. Halation's light holds an exposure only for the Pip-Boy's screen and past its limit.
void PauseWhileLocked(Stages& stages) noexcept
{
    if (!g_developerExposure.state.Active()) return;
    SetStatus(stages, kLockedStatus);
    stages.fusion = false;
}

// What the lift of the shadows followed up to the last frame, and when that was.
struct ShadowReach
{
    ComPtr<ID3D11Texture2D> brackets;
    bool follows{};
    std::int64_t counter{};
};

[[nodiscard]] UINT FirstFrameRow(ID3D11Texture2D* brackets) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    brackets->GetDesc(&description);
    return description.Height - kLocalToneMappingFrameRows;
}

// Lets the lift of the shadows go on in images of another region. Measured anew while the game's exposure still adapts,
// the held stops would be at their end at once, and the lift gone before the exposure has come. The reach of the
// highlights is per tile, so it starts again.
void KeepShadowReach(ID3D11DeviceContext* context, const ShadowReach& last) noexcept
{
    const ScopedPresentationContext presentation(context, PresentationScope::midFrame);
    if (!last.follows || !presentation.Ready()) return;
    auto& resources = g_localToneMapping;
    const UINT row = FirstFrameRow(last.brackets.Get());
    const D3D11_BOX rows{0, row, 0, 1, row + kLocalToneMappingFrameRows, 1};
    context->CopySubresourceRegion(resources.brackets.texture.Get(), 0, 0,
        FirstFrameRow(resources.brackets.texture.Get()), 0, last.brackets.Get(), 0, &rows);
    resources.measuredCounter = last.counter;
}

// Makes the images again where this draw has another region, and measures the reach that they lack in a run of its own.
// Present does not, since each menu that pauses an upscaler changes the region, and one frame without the stages would
// show as a blink. False where no stage can run.
[[nodiscard]] bool FollowRegion(ID3D11DeviceContext* context, const GameInputs& inputs, Stages& stages) noexcept
{
    auto& resources = g_localToneMapping;
    if (inputs.region == resources.region) return true;
    const ShadowReach last{resources.brackets.texture, resources.reachFollows, resources.measuredCounter};
    if (!ResizeLocalToneMapping(g_activeSettings, inputs.region)) return false;
    stages.halation = stages.halation && resources.halation.light.srv;
    if (!stages.fusion) return stages.halation;
    if (!RunStages(context, inputs, {.fusion = true})) return false;
    KeepShadowReach(context, last);
    return true;
}

// The stages that ran for the frame's first eligible tone map.
[[nodiscard]] Stages PrepareToneMap(
    ID3D11DeviceContext* context, const DrawObservation& record, const ToneMapProgram& program) noexcept
{
    auto stages = EligibleStages(context, record);
    if (!stages.Any()) return {};
    GameInputs inputs;
    if (const auto* paused = Paused(context, record, program, inputs))
    {
        SetStatus(stages, *paused);
        return {};
    }
    PauseWhileLocked(stages);
    stages.halation = stages.halation && HalationActive(g_activeSettings);
    auto& resources = g_localToneMapping;
    // Present sizes what only the other half of the day needs.
    resources.requested = inputs.region;
    if (!stages.Any() || !FollowRegion(context, inputs, stages)) return {};
    if (!RunStages(context, inputs, stages)) return {};
    resources.ranFrame = g_frame;
    resources.ranGeneration = g_evidence.resourceGeneration.load(std::memory_order_acquire);
    SetStatus(stages, kActiveStatus);
    return stages;
}

// Whether an earlier tone map of this frame had the light.
[[nodiscard]] bool SceneLightTaken() noexcept
{
    return g_sceneLight.ranFrame == g_frame &&
        g_sceneLight.ranGeneration == g_evidence.resourceGeneration.load(std::memory_order_acquire);
}

// The main menu and loading screens have no surfaces, so only a gameplay picture without them is worth a note, and for
// the light of neon alone only one with neon whose light has not come.
void SetSceneLightStatus(bool found, std::uint32_t controls) noexcept
{
    const bool waits = g_neonTubes.LitNow() && g_neonLight.ranFrame != g_frame;
    const bool spared = controls == kSurfaceNeonLight && !waits;
    if (g_gameplayReadyApplied.load(std::memory_order_acquire))
        g_sceneLightStatus = found || spared ? StatusMessage{} : kSceneLightMissingStatus;
}


// Whether the frame's surfaces and the light measured on them are ready for this draw.
[[nodiscard]] bool PrepareSceneLight(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    // Present's thread owns the settings and the surfaces, so nothing is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    const auto controls = SurfaceControls(g_activeSettings);
    if (controls == 0U) return false;
    // A frame's later tone maps go without the light, which says nothing about the first.
    const std::array waits{g_sceneLight.measure != nullptr, !SceneLightTaken(), DrawsGamePicture(context)};
    if (!AllOf(waits)) return false;
    LocalToneMappingExtent region{};
    const bool found = g_sceneLight.surfaces.Complete() && DrawRegion(context, record, region);
    SetSceneLightStatus(found, controls);
    // The light of neon needs the surfaces alone.
    return found && controls != kSurfaceNeonLight && OwnedWorkSafe(context, record) &&
        MeasureSceneLight(context, region);
}

// Neon Surface Light changes the scene itself, before anything here reads it, unless LightNeonSurfaces did already.
void PrepareNeonLight(
    ID3D11DeviceContext* context, const DrawObservation& record, const ToneMapProgram& program) noexcept
{
    // Present's thread owns the settings and the surfaces, so nothing is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    const std::array waits{NeonLightActive(g_activeSettings), g_neonTubes.LitNow()};
    if (!AllOf(waits) || !DrawsGamePicture(context)) return;
    ComPtr<ID3D11ShaderResourceView> scene;
    context->PSGetShaderResources(program.sceneSlot, 1, &scene);
    LocalToneMappingExtent region{};
    if (!DrawRegion(context, record, region) || !OwnedWorkSafe(context, record)) return;
    // With the fraction of a pixel that the neon's own picture has, too.
    D3D11_VIEWPORT viewport{};
    UINT count = 1;
    context->RSGetViewports(&count, &viewport);
    if (!AddNeonLight(context, {scene.Get(), {viewport.Width, viewport.Height}})) return;
    // The game took its average of the scene, and its picture for a menu, without this light.
    g_localToneMapping.average = {};
    g_keptNeonLightPercent = 0.0;
}

// What the frame's surfaces are for: first the light of neon on them, then the tone map's own controls. Whether the
// light measured on them is ready for this draw.
[[nodiscard]] bool PrepareSurfaces(
    ID3D11DeviceContext* context, const DrawObservation& record, const ToneMapProgram& program) noexcept
{
    PrepareNeonLight(context, record, program);
    return PrepareSceneLight(context, record);
}

// Whether Soft Glow is on by day or at night and may run for this draw. Present's thread owns the settings and the
// images.
[[nodiscard]] bool SoftGlowSafe(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return false;
    return OnByDayOrNight(g_activeSettings, SoftGlowActive) && DrawsGamePicture(context) &&
        OwnedWorkSafe(context, record);
}

// The game's bloom for a tone map, as Soft Glow reads it.
[[nodiscard]] bool ReadBloom(
    ID3D11DeviceContext* context, const ToneMapProgram& program, SoftGlowInput& input) noexcept
{
    context->PSGetShaderResources(program.BloomSlot(), 1, &input.bloom);
    D3D11_TEXTURE2D_DESC description{};
    const bool valid = ViewTexture(input.bloom.Get(), description);
    input.size.bloom = {description.Width, description.Height};
    return valid;
}

// The bloom that takes the game's place in this draw; null keeps the game's.
[[nodiscard]] ID3D11ShaderResourceView* PrepareSoftGlow(
    ID3D11DeviceContext* context, const DrawObservation& record, const ToneMapProgram& program) noexcept
{
    if (!SoftGlowSafe(context, record)) return nullptr;
    SoftGlowInput input;
    ImageExtent region{};
    if (!DrawRegion(context, record, region) || !ReadBloom(context, program, input)) return nullptr;
    // Not the region, so that an upscaler's pause for a menu keeps the images.
    input.size.picture = {g_presentation.width, g_presentation.height};
    if (SoftGlowActive(g_activeSettings)) return RunSoftGlow(context, input);
    // Present makes the images for the other half of the day.
    g_softGlow.requested = input.size;
    return nullptr;
}

using StageViews = std::array<ID3D11ShaderResourceView*, kToneMapStageSlots + kTiledLightSlots>;

void BindStageViews(ID3D11DeviceContext* context, const StageViews& views) noexcept
{
    context->PSSetShaderResources(kSceneLightSlot, kToneMapStageSlots, views.data());
    context->PSSetShaderResources(kTiledLightSlot, kTiledLightSlots, views.data() + kToneMapStageSlots);
}

// The views in slot order, null for each stage that did not run.
[[nodiscard]] StageViews ViewsFor(const Stages& ran, bool sceneLight) noexcept
{
    const auto& resources = g_localToneMapping;
    const auto surface = [sceneLight](SceneSurface which) {
        return sceneLight ? g_sceneLight.surfaces.View(which) : nullptr;
    };
    return {sceneLight ? g_sceneLight.srv.Get() : nullptr, surface(SceneSurface::depth),
        ran.fusion ? resources.coefficients.srv.Get() : nullptr,
        ran.halation ? resources.halation.light.srv.Get() : nullptr, surface(SceneSurface::albedo),
        surface(SceneSurface::diffuse), surface(SceneSurface::specular), surface(SceneSurface::emissive),
        surface(SceneSurface::tiledDiffuse), surface(SceneSurface::tiledSpecular)};
}
} // namespace

bool DrawsGamePicture(ID3D11DeviceContext* context) noexcept
{
    ComPtr<ID3D11ShaderResourceView> mask;
    context->PSGetShaderResources(3, 1, &mask);
    return mask != nullptr;
}

ScopedLocalToneMappingDraw::ScopedLocalToneMappingDraw(
    ID3D11DeviceContext* context, const DrawObservation& record, bool replacementDraws) noexcept
{
    if (context == nullptr) return;
    const auto* program = BoundToneMap(context, record.currentPass);
    if (program == nullptr) return;
    context_ = context;
    context_->PSGetShaderResources(kSceneLightSlot, kToneMapStageSlots, previousViews_.data());
    context_->PSGetShaderResources(kTiledLightSlot, kTiledLightSlots, previousViews_.data() + kToneMapStageSlots);
    context_->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &previousSampler_);
    // Our programs read t10 and t11 on every draw, bypass settings included, so a draw a stage
    // does not run for binds nothing there rather than whatever the game left.
    const bool sceneLight = replacementDraws && PrepareSurfaces(context, record, *program);
    const auto ran = replacementDraws ? PrepareToneMap(context, record, *program) : Stages{};
    BindStageViews(context_, ViewsFor(ran, sceneLight));
    auto* sampler = ran.Any() ? g_localToneMapping.sampler.Get() : nullptr;
    context_->PSSetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
    if (auto* glow = replacementDraws ? PrepareSoftGlow(context, record, *program) : nullptr)
    {
        bloomSlot_ = program->BloomSlot();
        context_->PSGetShaderResources(bloomSlot_, 1, &previousBloom_);
        context_->PSSetShaderResources(bloomSlot_, 1, &glow);
    }
}

void ObserveSceneAverage(ID3D11DeviceContext* context, const DrawObservation& record) noexcept
{
    const bool read = record.currentPassKnown && record.currentPass == RenoDxShaderPass::bloomBright;
    if (!read && !record.averagesScene) return;
    // Present's thread owns the images, so nothing is read before this check.
    if (GetCurrentThreadId() != g_observedPresentThread.load(std::memory_order_acquire)) return;
    if (!g_localToneMapping.prepareAverage) return;
    ComPtr<ID3D11ShaderResourceView> input;
    context->PSGetShaderResources(0, 1, &input);
    const auto source = ResourceOf(input.Get());
    auto& average = g_localToneMapping.average;
    if (!read)
        average = {source, ResourceOf(record.currentPrimaryRtv), nullptr, g_frame,
            g_evidence.resourceGeneration.load(std::memory_order_acquire)};
    else if (SameResourceObjects(source.Get(), average.image.Get()))
        average.view = input;
}

ScopedLocalToneMappingDraw::~ScopedLocalToneMappingDraw() noexcept
{
    if (context_ == nullptr) return;
    BindStageViews(context_, previousViews_);
    context_->PSSetSamplers(kLocalToneMappingSamplerSlot, 1, &previousSampler_);
    if (previousBloom_) context_->PSSetShaderResources(bloomSlot_, 1, previousBloom_.GetAddressOf());
    for (auto* view : previousViews_)
        if (view != nullptr) view->Release();
    if (previousSampler_ != nullptr) previousSampler_->Release();
}

} // namespace fo4hdr
