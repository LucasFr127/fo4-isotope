// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingResources.hpp"
#include "../LiveSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

[[nodiscard]] constexpr std::uint32_t Halved(std::uint32_t size) noexcept
{
    return (size + 1U) / 2U;
}

[[nodiscard]] bool AllOf(const auto& conditions) noexcept
{
    return std::ranges::all_of(conditions, [](bool value) { return value; });
}

[[nodiscard]] constexpr LocalToneMappingExtent Divided(LocalToneMappingExtent size, std::uint32_t by) noexcept
{
    return {(size[0] + by - 1U) / by, (size[1] + by - 1U) / by};
}

[[nodiscard]] bool CreateImages(LocalToneMappingResources& resources) noexcept
{
    auto* device = resources.device.Get();
    const auto base = Divided(resources.region, resources.block);
    const auto tiles = Divided(base, kLocalToneMappingTileTexels);
    constexpr auto levels = kLocalToneMappingMaximumLevels + 1U;
    resources.exposures.resize(levels);
    resources.weights.resize(levels);
    resources.fused.resize(levels);
    resources.sizes.resize(levels);
    auto size = base;
    for (std::uint32_t level = 0; level < levels; ++level)
    {
        resources.sizes[level] = size;
        const std::array created{
            CreateComputeImage(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, resources.exposures[level]),
            CreateComputeImage(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, resources.weights[level]),
            CreateComputeImage(device, size, DXGI_FORMAT_R32_FLOAT, resources.fused[level])};
        if (!AllOf(created)) return false;
        size = {Halved(size[0]), Halved(size[1])};
    }
    const auto atBase = [&](DXGI_FORMAT format, LocalToneMappingImage& image) {
        return CreateComputeImage(device, base, format, image);
    };
    // The tone map places a pixel in blocks over the whole scene, so the coefficients cover it.
    return atBase(DXGI_FORMAT_R32_FLOAT, resources.base) &&
        atBase(DXGI_FORMAT_R32_FLOAT, resources.logGain) &&
        CreateComputeImage(device, Divided(resources.scene, resources.block), DXGI_FORMAT_R32G32_FLOAT,
            resources.coefficients) &&
        CreateComputeImage(device, {kLocalToneMappingBins, 2U}, DXGI_FORMAT_R32_UINT, resources.statistics) &&
        CreateComputeImage(device, tiles, DXGI_FORMAT_R32_UINT, resources.tiles) &&
        CreateComputeImage(
            device, {tiles[0], tiles[1] + kLocalToneMappingFrameRows}, DXGI_FORMAT_R32_FLOAT, resources.brackets);
}

[[nodiscard]] bool CreateShader(LocalToneMappingResources& resources, std::span<const std::byte> bytecode,
    ComPtr<ID3D11ComputeShader>& shader) noexcept
{
    const auto made = std::ranges::find_if(
        resources.programs, [&](const auto& program) { return program.first == bytecode.data(); });
    if (made != resources.programs.end())
    {
        shader = made->second;
        return true;
    }
    if (FAILED(resources.device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader))) return false;
    resources.programs.emplace_back(bytecode.data(), shader);
    return true;
}

// A compute pass from its build-time bytecode.
struct LocalShader
{
    std::span<const std::byte> bytecode;
    ComPtr<ID3D11ComputeShader> LocalToneMappingResources::*destination;
};

// The guide pass per block side, from 1 pixel.
constexpr std::array<std::span<const std::byte>, kLocalToneMappingMaximumBlock> kPrepareShaders{
    generated::kLocalToneMappingPrepareBlock1Cs, generated::kLocalToneMappingPrepareBlock2Cs,
    generated::kLocalToneMappingPrepareBlock3Cs, generated::kLocalToneMappingPrepareBlock4Cs,
    generated::kLocalToneMappingPrepareBlock5Cs, generated::kLocalToneMappingPrepareBlock6Cs,
    generated::kLocalToneMappingPrepareBlock7Cs, generated::kLocalToneMappingPrepareBlock8Cs};

constexpr LocalShader kShaders[]{
    {generated::kLocalToneMappingDownsampleCs, &LocalToneMappingResources::downsample},
    {generated::kLocalToneMappingBlendCs, &LocalToneMappingResources::blend},
    {generated::kLocalToneMappingLaplacianCs, &LocalToneMappingResources::laplacian},
    {generated::kLocalToneMappingLaplacianShareCs, &LocalToneMappingResources::laplacianShare},
    {generated::kLocalToneMappingGainCs, &LocalToneMappingResources::gain},
    {generated::kLocalToneMappingCoefficientsCs, &LocalToneMappingResources::fit},
    {generated::kLocalToneMappingMeasureCs, &LocalToneMappingResources::measure}};

[[nodiscard]] bool CreatePipeline(LocalToneMappingResources& resources) noexcept
{
    auto* device = resources.device.Get();
    const auto create = [&](const LocalShader& shader) {
        return CreateShader(resources, shader.bytecode, resources.*shader.destination);
    };
    const LocalShader prepare{kPrepareShaders[resources.block - 1U], &LocalToneMappingResources::prepare};
    // Without them the guide reads the scene's pixels.
    if (resources.block == kSceneAverageBlock)
        (void)create({generated::kLocalToneMappingPrepareAverageCs, &LocalToneMappingResources::prepareAverage});
    if (resources.block == 2U * kSceneAverageBlock)
        (void)create({generated::kLocalToneMappingPrepareAverageBlock8Cs, &LocalToneMappingResources::prepareAverage});
    return create(prepare) && std::ranges::all_of(kShaders, create) &&
        CreateDynamicConstants(device, sizeof(LocalToneMappingConstants), resources.constants) &&
        CreateLinearClampSampler(device, resources.sampler);
}

// The guide pass that also collects Halation's light, per block side, from 1 pixel.
constexpr std::array<std::span<const std::byte>, kLocalToneMappingMaximumBlock> kHalationGuideShaders{
    generated::kLocalToneMappingPrepareHalationBlock1Cs, generated::kLocalToneMappingPrepareHalationBlock2Cs,
    generated::kLocalToneMappingPrepareHalationBlock3Cs, generated::kLocalToneMappingPrepareHalationBlock4Cs,
    generated::kLocalToneMappingPrepareHalationBlock5Cs, generated::kLocalToneMappingPrepareHalationBlock6Cs,
    generated::kLocalToneMappingPrepareHalationBlock7Cs, generated::kLocalToneMappingPrepareHalationBlock8Cs};

[[nodiscard]] bool CreateHalation(LocalToneMappingResources& stage, HalationResources& halation) noexcept
{
    auto* device = stage.device.Get();
    const auto blocks = Divided(stage.scene, stage.block);
    const LocalToneMappingExtent points{blocks[0] + 1U, blocks[1] + 1U};
    const std::array created{
        CreateComputeImage(device, stage.sizes[0], DXGI_FORMAT_R16G16B16A16_FLOAT, halation.upper),
        CreateComputeImage(device, stage.sizes[0], DXGI_FORMAT_R16G16B16A16_FLOAT, halation.lower),
        CreateComputeImage(device, stage.sizes[0], DXGI_FORMAT_R16G16_FLOAT, halation.source),
        CreateComputeImage(device, points, DXGI_FORMAT_R16G16_FLOAT, halation.light),
        CreateComputeImage(device, points, DXGI_FORMAT_R16G16_FLOAT, halation.rows),
        CreateShader(stage, kHalationGuideShaders[stage.block - 1U], halation.guide),
        CreateShader(stage, generated::kHalationGatherCs, halation.gather),
        CreateShader(stage, generated::kHalationBlurRowsCs, halation.blurRows),
        CreateShader(stage, generated::kHalationBlurColumnsCs, halation.blurColumns)};
    return AllOf(created);
}

template <std::size_t Size>
void Name(ID3D11DeviceChild* object, const char (&name)[Size]) noexcept
{
    (void)object->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(Size - 1), name);
}

[[nodiscard]] bool Create(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region,
    std::uint32_t block) noexcept
{
    LocalToneMappingResources candidate;
    candidate.device = device;
    if (g_localToneMapping.device.Get() == device) candidate.programs = g_localToneMapping.programs;
    candidate.scene = scene;
    candidate.region = region;
    candidate.block = block;
    if (!CreateImages(candidate) || !CreatePipeline(candidate)) return false;
    Name(candidate.base.texture.Get(), "FO4Isotope Local Tone Mapping base");
    Name(candidate.coefficients.texture.Get(), "FO4Isotope Local Tone Mapping coefficients");
    g_localToneMapping = std::move(candidate);
    return true;
}

// The stage or Halation is on, with a device and a presentation to size its images from.
[[nodiscard]] bool Wanted(const ID3D11Device* device, const HdrSettings& active, LocalToneMappingExtent scene) noexcept
{
    const bool on = LocalToneMappingActive(active.localToneMapping) || OnByDayOrNight(active, HalationActive);
    const std::array wanted{device != nullptr, on, scene[0] != 0U, scene[1] != 0U};
    return AllOf(wanted);
}

// The region the tone map last drew while it fits the scene, otherwise the whole scene.
[[nodiscard]] LocalToneMappingExtent WantedRegion(LocalToneMappingExtent scene) noexcept
{
    const auto& requested = g_localToneMapping.requested;
    const std::array fits{requested[0] != 0U, requested[1] != 0U, requested[0] <= scene[0], requested[1] <= scene[1]};
    return AllOf(fits) ? requested : scene;
}

// The game's average is of the whole scene and holds only whole blocks of it, and Halation needs the pixels themselves.
[[nodiscard]] std::uint32_t WantedBlock(
    const HdrSettings& active, LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    const std::array averaged{region == scene, scene[0] % kSceneAverageBlock == 0U,
        scene[1] % kSceneAverageBlock == 0U, !OnByDayOrNight(active, HalationActive)};
    return AllOf(averaged) ? LocalToneMappingAveragedBlock(region[1]) : LocalToneMappingBlock(region[1]);
}

[[nodiscard]] bool Refused(
    LocalToneMappingExtent scene, LocalToneMappingExtent region, std::uint32_t block) noexcept
{
    const auto& resources = g_localToneMapping;
    return scene == resources.failed && region == resources.failedRegion && block == resources.failedBlock;
}

// Whether the images at hand can run at this size, whatever their guide block.
[[nodiscard]] bool Fits(
    ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    return LocalToneMappingResourcesMatch(device, scene) && g_localToneMapping.region == region;
}

// Makes the stage's images at this size. A refusal is remembered. Where only the guide block was to change,
// the images at hand keep running; otherwise the refusal is shown.
[[nodiscard]] bool Resize(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region,
    std::uint32_t block) noexcept
{
    const bool created = Create(device, scene, region, block);
    if (!created && !Fits(device, scene, region))
    {
        ResetLocalToneMappingResources();
        g_localToneMappingStatus = kLocalToneMappingFailedStatus;
    }
    // The request outlives the images it sized, so the next commit does not fall back to the
    // whole scene and trade the images back and forth every frame.
    g_localToneMapping.requested = region;
    if (created) return true;
    g_localToneMapping.failed = scene;
    g_localToneMapping.failedRegion = region;
    g_localToneMapping.failedBlock = block;
    return false;
}

// Whether the images of this size and guide block stand, made now unless they have been refused before.
[[nodiscard]] bool Prepared(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region,
    std::uint32_t block) noexcept
{
    if (Refused(scene, region, block)) return false;
    const bool standing = Fits(device, scene, region) && g_localToneMapping.block == block;
    return standing || Resize(device, scene, region, block);
}

// Halation's part comes and goes by itself, so that its switch does not restart the fusion where both take the
// same guide block.
void CommitHalation(const HdrSettings& active) noexcept
{
    auto& halation = g_localToneMapping.halation;
    const bool wanted = OnByDayOrNight(active, HalationActive);
    if (halation.wanted == wanted) return;
    halation = {};
    HalationResources candidate;
    if (wanted && CreateHalation(g_localToneMapping, candidate))
    {
        Name(candidate.light.texture.Get(), "FO4Isotope Halation light");
        halation = std::move(candidate);
    }
    halation.wanted = wanted;
}
} // namespace

LocalToneMappingResources g_localToneMapping;
StatusMessage g_localToneMappingStatus = kLocalToneMappingWaitingStatus;

bool LocalToneMappingResourcesMatch(ID3D11Device* device, LocalToneMappingExtent scene) noexcept
{
    const auto& resources = g_localToneMapping;
    const std::array matches{
        device != nullptr, resources.device.Get() == device, resources.sampler != nullptr, resources.scene == scene};
    return AllOf(matches);
}

void SetLocalToneMappingStatus(const StatusMessage& status, std::uint64_t frame) noexcept
{
    g_localToneMappingStatus = status;
    g_localToneMapping.statusFrame = frame;
}

void CommitLocalToneMappingAtEndPresent(
    ID3D11Device* device, const HdrSettings& active, LocalToneMappingExtent scene, std::uint64_t frame) noexcept
{
    auto& resources = g_localToneMapping;
    // The game gets its textures back.
    resources.average = {};
    // Off, everything goes, a refused size included.
    if (!Wanted(device, active, scene))
    {
        ResetLocalToneMappingResources();
        return;
    }
    const auto region = WantedRegion(scene);
    const auto block = WantedBlock(active, scene, region);
    const bool failed = Refused(scene, region, block) && !Fits(device, scene, region);
    if (resources.statusFrame != frame)
        g_localToneMappingStatus = failed ? kLocalToneMappingFailedStatus : kLocalToneMappingWaitingStatus;
    if (Prepared(device, scene, region, block)) resources.failed = {};
    // Where the wanted guide block was refused, Halation runs in the one that stands.
    if (Fits(device, scene, region)) CommitHalation(active);
    // While Halation keeps the images, a fusion switched off still starts again from the full reach.
    if (!LocalToneMappingActive(active.localToneMapping)) resources.measured = resources.reachFollows = false;
}

bool ResizeLocalToneMapping(const HdrSettings& active, LocalToneMappingExtent region) noexcept
{
    const auto device = g_localToneMapping.device;
    const auto scene = g_localToneMapping.scene;
    if (!Prepared(device.Get(), scene, region, WantedBlock(active, scene, region))) return false;
    CommitHalation(active);
    return true;
}

void ResetLocalToneMappingResources() noexcept
{
    g_localToneMapping = {};
    g_localToneMappingStatus = kLocalToneMappingWaitingStatus;
}

void RestartLocalToneMappingReach() noexcept
{
    g_localToneMapping.reachFollows = false;
}

float LocalToneMappingHighlightWeight(bool sdrMode, double displayPeakNits) noexcept
{
    // Headroom over the reference white, in stops, where pull-downs start and stop fading.
    constexpr double kFadeStartStops = 1.0;
    if (sdrMode || !(displayPeakNits > 0.0)) return 1.0F;
    const double headroom = std::log2(displayPeakNits / kSceneReferenceWhiteNits);
    const double fadeEnd = std::log2(kLocalToneMappingHighlightEndNits / kSceneReferenceWhiteNits);
    const double faded = std::clamp((headroom - kFadeStartStops) / (fadeEnd - kFadeStartStops), 0.0, 1.0);
    return static_cast<float>(1.0 - faded);
}

} // namespace fo4hdr
