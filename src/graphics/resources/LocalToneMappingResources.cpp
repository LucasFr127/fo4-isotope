// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingResources.hpp"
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

[[nodiscard]] bool CreateImage(
    ID3D11Device* device, LocalToneMappingExtent size, DXGI_FORMAT format, LocalToneMappingImage& image) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = size[0];
    description.Height = size[1];
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &image.texture)) &&
        SUCCEEDED(device->CreateShaderResourceView(image.texture.Get(), nullptr, &image.srv)) &&
        SUCCEEDED(device->CreateUnorderedAccessView(image.texture.Get(), nullptr, &image.uav));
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
            CreateImage(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, resources.exposures[level]),
            CreateImage(device, size, DXGI_FORMAT_R16G16B16A16_FLOAT, resources.weights[level]),
            CreateImage(device, size, DXGI_FORMAT_R32_FLOAT, resources.fused[level])};
        if (!AllOf(created)) return false;
        size = {Halved(size[0]), Halved(size[1])};
    }
    const auto atBase = [&](DXGI_FORMAT format, LocalToneMappingImage& image) {
        return CreateImage(device, base, format, image);
    };
    // The tone map places a pixel in blocks over the whole scene, so the coefficients cover it.
    return atBase(DXGI_FORMAT_R32_FLOAT, resources.base) &&
        atBase(DXGI_FORMAT_R32_FLOAT, resources.logGain) &&
        CreateImage(device, Divided(resources.scene, resources.block), DXGI_FORMAT_R32G32_FLOAT,
            resources.coefficients) &&
        CreateImage(device, {kLocalToneMappingBins, 2U}, DXGI_FORMAT_R32_UINT, resources.statistics) &&
        CreateImage(device, tiles, DXGI_FORMAT_R32_UINT, resources.tiles) &&
        CreateImage(device, {tiles[0], tiles[1] + 1U}, DXGI_FORMAT_R32_FLOAT, resources.brackets);
}

[[nodiscard]] bool CreateShader(
    ID3D11Device* device, std::span<const std::byte> bytecode, ComPtr<ID3D11ComputeShader>& shader) noexcept
{
    return SUCCEEDED(device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader));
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
        return CreateShader(device, shader.bytecode, resources.*shader.destination);
    };
    const LocalShader prepare{kPrepareShaders[resources.block - 1U], &LocalToneMappingResources::prepare};
    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(LocalToneMappingConstants);
    constants.Usage = D3D11_USAGE_DYNAMIC;
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constants.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    return create(prepare) && std::ranges::all_of(kShaders, create) &&
        SUCCEEDED(device->CreateBuffer(&constants, nullptr, &resources.constants)) &&
        SUCCEEDED(device->CreateSamplerState(&sampler, &resources.sampler));
}

// The guide pass that also collects Halation's light, per block side, from 1 pixel.
constexpr std::array<std::span<const std::byte>, kLocalToneMappingMaximumBlock> kHalationGuideShaders{
    generated::kLocalToneMappingPrepareHalationBlock1Cs, generated::kLocalToneMappingPrepareHalationBlock2Cs,
    generated::kLocalToneMappingPrepareHalationBlock3Cs, generated::kLocalToneMappingPrepareHalationBlock4Cs,
    generated::kLocalToneMappingPrepareHalationBlock5Cs, generated::kLocalToneMappingPrepareHalationBlock6Cs,
    generated::kLocalToneMappingPrepareHalationBlock7Cs, generated::kLocalToneMappingPrepareHalationBlock8Cs};

[[nodiscard]] bool CreateHalation(const LocalToneMappingResources& stage, HalationResources& halation) noexcept
{
    auto* device = stage.device.Get();
    const auto blocks = Divided(stage.scene, stage.block);
    const LocalToneMappingExtent points{blocks[0] + 1U, blocks[1] + 1U};
    const std::array created{
        CreateImage(device, stage.sizes[0], DXGI_FORMAT_R16G16B16A16_FLOAT, halation.upper),
        CreateImage(device, stage.sizes[0], DXGI_FORMAT_R16G16B16A16_FLOAT, halation.lower),
        CreateImage(device, stage.sizes[0], DXGI_FORMAT_R16G16_FLOAT, halation.source),
        CreateImage(device, points, DXGI_FORMAT_R16G16_FLOAT, halation.light),
        CreateImage(device, points, DXGI_FORMAT_R16G16_FLOAT, halation.rows),
        CreateShader(device, kHalationGuideShaders[stage.block - 1U], halation.guide),
        CreateShader(device, generated::kHalationGatherCs, halation.gather),
        CreateShader(device, generated::kHalationBlurRowsCs, halation.blurRows),
        CreateShader(device, generated::kHalationBlurColumnsCs, halation.blurColumns)};
    return AllOf(created);
}

template <std::size_t Size>
void Name(ID3D11DeviceChild* object, const char (&name)[Size]) noexcept
{
    (void)object->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(Size - 1), name);
}

[[nodiscard]] bool Create(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    LocalToneMappingResources candidate;
    candidate.device = device;
    candidate.scene = scene;
    candidate.region = region;
    candidate.block = LocalToneMappingBlock(region[1]);
    if (!CreateImages(candidate) || !CreatePipeline(candidate)) return false;
    Name(candidate.base.texture.Get(), "FO4Isotope Local Tone Mapping base");
    Name(candidate.coefficients.texture.Get(), "FO4Isotope Local Tone Mapping coefficients");
    g_localToneMapping = std::move(candidate);
    return true;
}

// The stage or Halation is on, with a device and a presentation to size its images from.
[[nodiscard]] bool Wanted(const ID3D11Device* device, const HdrSettings& active, LocalToneMappingExtent scene) noexcept
{
    const bool on = LocalToneMappingActive(active.localToneMapping) || HalationActive(active);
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

[[nodiscard]] bool Refused(LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    return scene == g_localToneMapping.failed && region == g_localToneMapping.failedRegion;
}

[[nodiscard]] bool Sized(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    return LocalToneMappingResourcesMatch(device, scene) && g_localToneMapping.region == region;
}

// Makes the stage's images at this size. A refusal is remembered and shown.
[[nodiscard]] bool Resize(ID3D11Device* device, LocalToneMappingExtent scene, LocalToneMappingExtent region) noexcept
{
    const bool created = Create(device, scene, region);
    if (!created) ResetLocalToneMappingResources();
    // The request outlives the images it sized, so the next commit does not fall back to the
    // whole scene and trade the images back and forth every frame.
    g_localToneMapping.requested = region;
    if (created) return true;
    g_localToneMapping.failed = scene;
    g_localToneMapping.failedRegion = region;
    g_localToneMappingStatus = kLocalToneMappingFailedStatus;
    return false;
}

// Halation's part comes and goes by itself, so that its switch does not restart the fusion.
void CommitHalation(const HdrSettings& active) noexcept
{
    auto& halation = g_localToneMapping.halation;
    const bool wanted = HalationActive(active);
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
    // Off, everything goes, a refused size included.
    if (!Wanted(device, active, scene))
    {
        ResetLocalToneMappingResources();
        return;
    }
    const auto region = WantedRegion(scene);
    const bool refused = Refused(scene, region);
    if (resources.statusFrame != frame)
        g_localToneMappingStatus = refused ? kLocalToneMappingFailedStatus : kLocalToneMappingWaitingStatus;
    if (refused) return;
    if (Sized(device, scene, region) || Resize(device, scene, region)) CommitHalation(active);
    // While Halation keeps the images, a fusion switched off still starts again from the full reach.
    if (!LocalToneMappingActive(active.localToneMapping)) resources.measured = resources.reachFollows = false;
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
    constexpr double kFadeEndNits = 1000.0;
    if (sdrMode || !(displayPeakNits > 0.0)) return 1.0F;
    const double headroom = std::log2(displayPeakNits / kSceneReferenceWhiteNits);
    const double fadeEnd = std::log2(kFadeEndNits / kSceneReferenceWhiteNits);
    const double faded = std::clamp((headroom - kFadeStartStops) / (fadeEnd - kFadeStartStops), 0.0, 1.0);
    return static_cast<float>(1.0 - faded);
}

} // namespace fo4hdr
