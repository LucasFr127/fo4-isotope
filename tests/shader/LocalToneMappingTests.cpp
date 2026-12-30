// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "PairedGpuTiming.hpp"
#include "ShaderTestSuite.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <vector>

namespace fo4hdr::tests::gpu {

double LargestMove(const LocalToneMappingPlane& logGain)
{
    double largest = 0.0;
    for (const double gain : logGain.values) largest = std::max(largest, std::abs(gain));
    return largest;
}

double LargestChange(const std::vector<double>& before, const std::vector<double>& after)
{
    double largest = 0.0;
    for (std::size_t index = 0; index < after.size(); ++index)
        largest = std::max(largest, std::abs(after[index] - before[index]));
    return largest;
}

LocalToneMappingGameExposure SceneGame(float sceneExposure, float measured)
{
    return {measured, kExposureBounds.blue, kExposureBounds.green, kExposureBounds.red, sceneExposure};
}

LocalToneMappingBrackets MeasuredReach(
    const LocalToneMappingPlane& base, const CpuSettings& settings, const LocalToneMappingGameExposure* game)
{
    LocalToneMappingBracketConstants constants;
    constants.midGrey = game ? LocalToneMappingMidGrey(*game, settings.middleGrayEv)
                             : constants.midGrey * std::exp2(settings.middleGrayEv);
    const auto regions = LocalToneMappingRecordRegions(base, constants);
    const auto hold = game ? LocalToneMappingHoldOf(regions, *game, constants) : LocalToneMappingHold{};
    return LocalToneMappingMeasure(regions, settings, constants, hold);
}

CpuSettings AtGameKey(const CpuSettings& settings, const LocalToneMappingGameExposure& game)
{
    auto model = settings;
    model.middleGrayEv = std::log2(LocalToneMappingMidGrey(game, settings.middleGrayEv) / 0.18);
    return model;
}

LocalToneMappingBrackets FullReach(const LocalToneMappingPlane& base)
{
    return LocalToneMappingUniformReach(base.Size(), kMaximumLocalToneMappingShadowExposureEv,
        kMaximumLocalToneMappingHighlightExposureEv, LocalToneMappingBracketConstants{});
}

LocalToneMappingFrame AtReach(
    const LocalToneMappingPlane& base, const CpuSettings& settings, const LocalToneMappingBrackets& reach)
{
    return EvaluateLocalToneMappingAtReach(base, settings, reach, CpuConstants{});
}

double GameExposure(const LocalToneMappingGameExposure& game)
{
    // HLSL's clamp: the Max wins over a larger Min.
    const float unbounded =
        static_cast<float>(game.middleGrey) / (0.00100000005F + static_cast<float>(game.measured));
    const float exposure =
        std::fmin(std::fmax(unbounded, static_cast<float>(game.minimum)), static_cast<float>(game.maximum));
    auto own = game;
    own.darkPlaces = own.brightPlaces = 1.0;
    return static_cast<double>(exposure * static_cast<float>(game.sceneExposure)) *
        (ToneMapExposure(game) / ToneMapExposure(own));
}

double GameExposure(float sceneExposure, float measured)
{
    return GameExposure(SceneGame(sceneExposure, measured));
}

Texture CreatePixels(ID3D11Device& device, const Pixels& pixels)
{
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), static_cast<UINT>(sizeof(pixels)), 0};
    return CreateTexture(device, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data);
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

// Neither side divides by 3 or 4, so the last guide blocks and regions hold part of a block.
constexpr UINT kSceneWidth = 250;
constexpr UINT kSceneHeight = 186;
constexpr UINT kComputeBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

using Half4 = std::array<std::uint16_t, 4>;

// Test-owned images in the renderer's formats, each with a staging copy, and whether the
// brackets hold a measured reach yet.
struct FusionImages
{
    Texture base;
    std::vector<Extent> sizes;
    std::vector<Texture> exposures, weights, fused;
    Texture logGain, coefficients, statistics, tiles, brackets;
    // The tiles of base texels the brackets' highlight reach has one texel for.
    Extent tileCount{};
    bool measured{};
};

// The guide pass per block side, from 1 pixel.
constexpr std::array<std::span<const std::byte>, fo4hdr::kLocalToneMappingMaximumBlock> kPrepareShaders{
    generated::kLocalToneMappingPrepareBlock1Cs, generated::kLocalToneMappingPrepareBlock2Cs,
    generated::kLocalToneMappingPrepareBlock3Cs, generated::kLocalToneMappingPrepareBlock4Cs,
    generated::kLocalToneMappingPrepareBlock5Cs, generated::kLocalToneMappingPrepareBlock6Cs,
    generated::kLocalToneMappingPrepareBlock7Cs, generated::kLocalToneMappingPrepareBlock8Cs};

[[nodiscard]] FusionImages CreateFusionImages(ID3D11Device& device, UINT width, UINT height, UINT block = 4)
{
    FusionImages images;
    Extent size{(width + block - 1) / block, (height + block - 1) / block};
    constexpr UINT kTile = fo4hdr::kLocalToneMappingTileTexels;
    images.tileCount = {(size[0] + kTile - 1) / kTile, (size[1] + kTile - 1) / kTile};
    const auto create = [&](Extent extent, DXGI_FORMAT format) {
        return CreateSizedTexture(device, {extent[0], extent[1], format, kComputeBind});
    };
    images.base = create(size, DXGI_FORMAT_R32_FLOAT);
    images.logGain = create(size, DXGI_FORMAT_R32_FLOAT);
    images.coefficients = create(size, DXGI_FORMAT_R32G32_FLOAT);
    images.statistics = create({fo4hdr::kLocalToneMappingBins, 2U}, DXGI_FORMAT_R32_UINT);
    images.tiles = create(images.tileCount, DXGI_FORMAT_R32_UINT);
    images.brackets = create(
        {images.tileCount[0], images.tileCount[1] + fo4hdr::kLocalToneMappingFrameRows}, DXGI_FORMAT_R32_FLOAT);
    const auto levels = fo4hdr::kLocalToneMappingMaximumLevels + 1U;
    for (std::uint32_t level = 0; level < levels; ++level)
    {
        images.sizes.push_back(size);
        images.exposures.push_back(create(size, DXGI_FORMAT_R16G16B16A16_FLOAT));
        images.weights.push_back(create(size, DXGI_FORMAT_R16G16B16A16_FLOAT));
        images.fused.push_back(create(size, DXGI_FORMAT_R32_FLOAT));
        size = {(size[0] + 1) / 2, (size[1] + 1) / 2};
    }
    return images;
}

[[nodiscard]] ComPtr<ID3D11ComputeShader> CreatePrepareShader(ID3D11Device& device, UINT block)
{
    const auto bytecode = kPrepareShaders[block - 1U];
    ComPtr<ID3D11ComputeShader> shader;
    CheckHresult(device.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader),
        "Create Local Tone Mapping guide pass");
    return shader;
}

struct FusionShaders
{
    ComPtr<ID3D11ComputeShader> prepare, downsample, blend, laplacian, laplacianShare, gain, fit, measure;
    ComPtr<ID3D11SamplerState> tagSampler;

    explicit FusionShaders(ID3D11Device& device, UINT block = 4) :
        prepare(CreatePrepareShader(device, block)),
        downsample(CreateShader(device, generated::kLocalToneMappingDownsampleCs)),
        blend(CreateShader(device, generated::kLocalToneMappingBlendCs)),
        laplacian(CreateShader(device, generated::kLocalToneMappingLaplacianCs)),
        laplacianShare(CreateShader(device, generated::kLocalToneMappingLaplacianShareCs)),
        gain(CreateShader(device, generated::kLocalToneMappingGainCs)),
        fit(CreateShader(device, generated::kLocalToneMappingCoefficientsCs)),
        measure(CreateShader(device, generated::kLocalToneMappingMeasureCs)),
        tagSampler(CreateClampPointSampler(device))
    {
    }
};

// The game's inputs and the pass constants, with the Regional Contrast they were made at.
struct FusionInputs
{
    ID3D11ShaderResourceView* scene;
    ID3D11ShaderResourceView* exposure;
    ID3D11ShaderResourceView* tag;
    ID3D11Buffer* imageSpace;
    ID3D11Buffer* constants;
    double regionalContrastPercent{};
};

struct ComputePass
{
    ID3D11ComputeShader* shader;
    std::array<ID3D11ShaderResourceView*, 4> inputs;
    std::array<ID3D11UnorderedAccessView*, 5> outputs;
    Extent size;
};

void RunPass(ID3D11DeviceContext& context, const ComputePass& pass)
{
    context.CSSetUnorderedAccessViews(0, static_cast<UINT>(pass.outputs.size()), pass.outputs.data(), nullptr);
    context.CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
    context.CSSetShader(pass.shader, nullptr, 0);
    context.Dispatch((pass.size[0] + 7) / 8, (pass.size[1] + 7) / 8, 1);
}

// The passes in the renderer's order, written as an independent check of its sequence.
void RunFusion(ID3D11DeviceContext& context, const FusionShaders& shaders, FusionImages& images,
    const FusionInputs& inputs)
{
    context.CSSetConstantBuffers(0, 1, &inputs.constants);
    context.CSSetConstantBuffers(2, 1, &inputs.imageSpace);
    context.CSSetSamplers(0, 1, shaders.tagSampler.GetAddressOf());
    const auto depth = LocalToneMappingBlendDepth(inputs.regionalContrastPercent);
    const auto levels = static_cast<std::size_t>(depth.levels);
    const auto& exposures = images.exposures;
    const auto& weights = images.weights;
    const auto& fused = images.fused;
    const auto& sizes = images.sizes;
    if (!images.measured)
    {
        constexpr auto kFull = static_cast<FLOAT>(
            std::max(kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv));
        constexpr std::array<FLOAT, 4> full{kFull, kFull, kFull, kFull};
        context.ClearUnorderedAccessViewFloat(images.brackets.uav.Get(), full.data());
    }
    constexpr std::array<UINT, 4> zero{};
    context.ClearUnorderedAccessViewUint(images.statistics.uav.Get(), zero.data());
    context.ClearUnorderedAccessViewUint(images.tiles.uav.Get(), zero.data());
    RunPass(context, {shaders.prepare.Get(), {inputs.scene, inputs.exposure, inputs.tag, images.brackets.srv.Get()},
        {images.base.uav.Get(), exposures[0].uav.Get(), weights[0].uav.Get(), images.statistics.uav.Get(),
            images.tiles.uav.Get()},
        sizes[0]});
    for (std::size_t level = 1; level <= levels; ++level)
        RunPass(context, {shaders.downsample.Get(), {exposures[level - 1].srv.Get(), weights[level - 1].srv.Get()},
            {exposures[level].uav.Get(), weights[level].uav.Get()}, sizes[level]});
    RunPass(context, {shaders.blend.Get(), {exposures[levels].srv.Get(), weights[levels].srv.Get()},
        {fused[levels].uav.Get()}, sizes[levels]});
    for (std::size_t level = levels; level > 0; --level)
    {
        const bool share = level == levels && depth.share < 1.0;
        RunPass(context, {share ? shaders.laplacianShare.Get() : shaders.laplacian.Get(),
            {fused[level].srv.Get(), exposures[level - 1].srv.Get(), exposures[level].srv.Get(),
                weights[level - 1].srv.Get()},
            {fused[level - 1].uav.Get()}, sizes[level - 1]});
    }
    RunPass(context, {shaders.gain.Get(),
        {fused[0].srv.Get(), images.base.srv.Get(), inputs.exposure, images.brackets.srv.Get()},
        {images.logGain.uav.Get()}, sizes[0]});
    RunPass(context, {shaders.fit.Get(), {images.logGain.srv.Get(), images.base.srv.Get()},
        {images.coefficients.uav.Get()}, sizes[0]});
    RunPass(context, {shaders.measure.Get(), {images.statistics.srv.Get(), images.tiles.srv.Get(), inputs.exposure},
        {images.brackets.uav.Get()}, {images.tileCount[0], images.tileCount[1] + 1U}});
    RunPass(context, {});
    images.measured = true;
}

// A dark room with a bright window, a lamp, a wide ramp, a tagged patch, and a NaN and
// a negative pixel the guide skips or counts as black.
struct SyntheticScene
{
    std::vector<Float4> pixels;
    std::vector<std::uint32_t> tags;
    std::vector<LocalToneMappingInputPixel> reference;
};

// A half-open rectangle of pixels.
struct PixelRect
{
    UINT left, top, right, bottom;

    [[nodiscard]] bool Contains(UINT x, UINT y) const
    {
        const std::array inside{x >= left, x < right, y >= top, y < bottom};
        return std::ranges::all_of(inside, [](bool value) { return value; });
    }
};

constexpr PixelRect kWindow{160, 20, 236, 100};
constexpr PixelRect kLamp{40, 140, 44, 144};
// On no guide block's edges, so some blocks hold tagged and untagged pixels together.
constexpr PixelRect kTaggedPatch{101, 122, 118, 137};
constexpr UINT kRampTop = 170;

[[nodiscard]] float SyntheticValue(UINT x, UINT y)
{
    const auto fx = static_cast<float>(x);
    if (y >= kRampTop) return std::exp2(-8.0F + 12.0F * fx / kSceneWidth);
    if (kWindow.Contains(x, y)) return 2.0F + 6.0F * static_cast<float>(y - kWindow.top) / 80.0F;
    if (kLamp.Contains(x, y)) return 40.0F;
    return 0.004F + 0.016F * fx / kSceneWidth;
}

[[nodiscard]] SyntheticScene MakeSyntheticScene()
{
    SyntheticScene scene;
    const auto count = static_cast<std::size_t>(kSceneWidth) * kSceneHeight;
    scene.pixels.resize(count);
    scene.tags.assign(count, 0xff000000U);
    for (UINT y = 0; y < kSceneHeight; ++y)
        for (UINT x = 0; x < kSceneWidth; ++x)
        {
            const auto index = static_cast<std::size_t>(y) * kSceneWidth + x;
            const float value = SyntheticValue(x, y);
            scene.pixels[index] = {value, value * 0.8F, value * 0.6F, 1.0F};
            if (kTaggedPatch.Contains(x, y)) scene.tags[index] = 0x04000000U;
        }
    scene.pixels[kSceneWidth * 10 + 10].red = std::numeric_limits<float>::quiet_NaN();
    scene.pixels[kSceneWidth * 11 + 13] = {-2.0F, -1.0F, -0.5F, 1.0F};
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto& pixel = scene.pixels[index];
        scene.reference.push_back(
            {pixel.red, pixel.green, pixel.blue, static_cast<double>(scene.tags[index] >> 24U) / 255.0});
    }
    return scene;
}

struct SceneTextures
{
    Texture scene, tag, exposure;
    ComPtr<ID3D11Buffer> imageSpace;
};

[[nodiscard]] SceneTextures CreateSceneTextures(
    ID3D11Device& device, const SyntheticScene& scene, const LocalToneMappingGameExposure& game = SceneGame(1.0F))
{
    const auto measuredExposure = static_cast<float>(game.measured);
    SceneTextures textures;
    const D3D11_SUBRESOURCE_DATA pixels{scene.pixels.data(), kSceneWidth * sizeof(Float4), 0};
    textures.scene = CreateSizedTexture(device,
        {kSceneWidth, kSceneHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &pixels});
    const D3D11_SUBRESOURCE_DATA tags{scene.tags.data(), kSceneWidth * sizeof(std::uint32_t), 0};
    textures.tag = CreateSizedTexture(device,
        {kSceneWidth, kSceneHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tags});
    // Steady Exposure's level has the light in view and a mark beside it.
    const Float4 steady{measuredExposure, static_cast<float>(game.lightInView.value_or(0.0)), 0.0F, 2.0F};
    const D3D11_SUBRESOURCE_DATA measured{&steady, sizeof(steady), 0};
    const auto format = game.lightInView ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32_FLOAT;
    textures.exposure = CreateSizedTexture(device, {1, 1, format, D3D11_BIND_SHADER_RESOURCE, &measured});
    ImageSpaceConstants imageSpace{};
    imageSpace.values[1] = {static_cast<float>(game.maximum), static_cast<float>(game.minimum),
        static_cast<float>(game.middleGrey), 0.0F};
    textures.imageSpace = CreateConstantBuffer(device, imageSpace);
    return textures;
}

// The passes' constants for the synthetic scene, which the tone map draws whole.
[[nodiscard]] fo4hdr::LocalToneMappingConstants PassConstants(
    const CpuSettings& settings, float sceneExposure, float reachBlend = 1.0F)
{
    const auto depth = LocalToneMappingBlendDepth(settings.regionalContrastPercent);
    return {.sceneExposure = sceneExposure,
        .highlightExposureEv = static_cast<float>(settings.highlightExposureEv),
        .shadowExposureEv = static_cast<float>(settings.shadowExposureEv),
        .middleGrayScale = static_cast<float>(std::exp2(settings.middleGrayEv)),
        .reachBlend = reachBlend,
        .highlightWeight = static_cast<float>(settings.highlightWeight),
        .shadowThresholdEv = static_cast<float>(settings.shadowThresholdEv),
        .highlightThresholdEv = static_cast<float>(settings.highlightThresholdEv),
        .regionalShare = static_cast<float>(depth.share),
        .contrastBoost = static_cast<float>(depth.boost),
        .region = {kSceneWidth, kSceneHeight}};
}

[[nodiscard]] ComPtr<ID3D11Buffer> CreatePassConstants(
    ID3D11Device& device, const CpuSettings& settings, float sceneExposure, float reachBlend = 1.0F)
{
    return CreateConstantBuffer(device, PassConstants(settings, sceneExposure, reachBlend));
}

[[nodiscard]] std::vector<float> ReadPlane(ID3D11DeviceContext& context, const Texture& texture, Extent size)
{
    return ReadTexels<float>(context, texture.texture.Get(), size);
}

// A frame the passes ran: its base, its settings and the reach its exposures used.
struct FusionFrame
{
    const LocalToneMappingPlane& base;
    const CpuSettings& settings;
    const LocalToneMappingBrackets& reach;
};

// The base, level-0 exposures, weights and fused value, and the gain against the model.
void CheckFusionImages(ID3D11DeviceContext& context, FusionImages& images, const FusionFrame& frame)
{
    const auto& base = frame.base;
    const auto constants = CpuConstants{};
    auto settings = frame.settings;
    settings.shadowExposureEv = std::min(settings.shadowExposureEv, frame.reach.shadowEv);
    const auto reach = LocalToneMappingHighlightReach(frame.reach, base.Size(), LocalToneMappingBracketConstants{});
    const auto exposures = LocalToneMappingExposures(base, settings, constants, &reach);
    const auto weights = LocalToneMappingWeights(exposures, constants);
    const auto fused =
        LocalToneMappingFuse(exposures, weights, LocalToneMappingBlendDepth(settings.regionalContrastPercent));
    const auto size = images.sizes[0];
    const auto gpuBase = ReadPlane(context, images.base, size);
    const auto gpuExposures = ReadTexels<Half4>(context, images.exposures[0].texture.Get(), size);
    const auto gpuWeights = ReadTexels<Half4>(context, images.weights[0].texture.Get(), size);
    const auto gpuFused = ReadPlane(context, images.fused[0], size);
    Worst baseError{"base (relative)", 1.0e-5};
    Worst exposureError{"exposures", 1.0e-3};
    Worst weightError{"weights", 1.0e-3};
    Worst fusedError{"fused", 1.0e-3};
    for (std::size_t index = 0; index < gpuBase.size(); ++index)
    {
        const double scale = std::max(base.values[index], 1.0e-6);
        baseError.Add(gpuBase[index] / scale, base.values[index] / scale);
        for (std::size_t k = 0; k < 3; ++k)
        {
            exposureError.Add(Binary16ToFloat(gpuExposures[index][k]), exposures[k].values[index]);
            weightError.Add(Binary16ToFloat(gpuWeights[index][k]), weights[k].values[index]);
        }
        fusedError.Add(gpuFused[index], fused.values[index]);
    }
    FO4HDR_WARP_CHECK(baseError.Within() && exposureError.Within());
    FO4HDR_WARP_CHECK(weightError.Within() && fusedError.Within());
}

// The model's frame for the base the passes read.
struct FusionExpectation
{
    const LocalToneMappingFrame& expected;
    const LocalToneMappingPlane& base;
};

// The log gain and the fit, as the gain each base texel applies to itself.
void CheckFusionGain(ID3D11DeviceContext& context, const FusionImages& images, const FusionExpectation& check)
{
    const auto& [expected, base] = check;
    const auto size = images.sizes[0];
    const auto gpuGain = ReadPlane(context, images.logGain, size);
    const auto gpuFit = ReadTexels<std::array<float, 2>>(context, images.coefficients.texture.Get(), size);
    Worst gainError{"log gain (EV)", 0.03};
    Worst appliedError{"fitted gain (EV)", 0.03};
    Worst slopeError{"slope", 0.01};
    for (std::size_t index = 0; index < gpuGain.size(); ++index)
    {
        FO4HDR_WARP_CHECK(std::isfinite(gpuGain[index]));
        gainError.Add(gpuGain[index], expected.logGain.values[index]);
        const double guide = std::log2(std::max(base.values[index], 5.9604644775390625e-08));
        const double a = expected.coefficients.a.values[index];
        const double b = expected.coefficients.b.values[index];
        appliedError.Add(gpuFit[index][0] * guide + gpuFit[index][1], a * guide + b);
        slopeError.Add(gpuFit[index][0], a);
    }
    FO4HDR_WARP_CHECK(gainError.Within());
    FO4HDR_WARP_CHECK(appliedError.Within());
    FO4HDR_WARP_CHECK(slopeError.Within());
}

// The reach the measure pass stored, and what the shadow reach comes from, against the model's.
void CheckBrackets(ID3D11DeviceContext& context, const FusionImages& images, const LocalToneMappingBrackets& expected)
{
    const auto tiles = images.tileCount;
    const auto reach = ReadTexels<float>(context, images.brackets.texture.Get(),
        {tiles[0], tiles[1] + fo4hdr::kLocalToneMappingFrameRows});
    const auto count = static_cast<std::size_t>(tiles[0]) * tiles[1];
    FO4HDR_WARP_CHECK(expected.highlightEv.values.size() == count);
    Worst error{"bracket reach (EV)", 1.0e-3};
    const std::array frame{
        expected.shadowEv, expected.darknessEv, expected.hold.heldEv, expected.hold.exposureEv};
    static_assert(frame.size() == fo4hdr::kLocalToneMappingFrameRows);
    for (std::size_t row = 0; row < frame.size(); ++row) error.Add(reach[count + row * tiles[0]], frame[row]);
    for (std::size_t tile = 0; tile < count; ++tile) error.Add(reach[tile], expected.highlightEv.values[tile]);
    FO4HDR_WARP_CHECK(error.Within());
}

// The regions the guide pass recorded against the model's: every bin's count and meter-weighted
// count exactly, for regions well inside their bins, and each tile's brightest region as float
// bits.
void CheckStatistics(ID3D11DeviceContext& context, const FusionImages& images, const LocalToneMappingPlane& base)
{
    const LocalToneMappingBracketConstants constants;
    FO4HDR_WARP_CHECK(constants.bins == static_cast<int>(fo4hdr::kLocalToneMappingBins));
    const auto expected = LocalToneMappingRecordRegions(base, constants);
    const auto texels = ReadTexels<std::uint32_t>(
        context, images.statistics.texture.Get(), {fo4hdr::kLocalToneMappingBins, 2U});
    const auto same = [](int count, std::uint32_t texel) { return static_cast<std::uint32_t>(count) == texel; };
    FO4HDR_WARP_CHECK(std::equal(expected.counts.begin(), expected.counts.end(), texels.begin(), same));
    FO4HDR_WARP_CHECK(std::equal(expected.meterCounts.begin(), expected.meterCounts.end(),
        texels.begin() + fo4hdr::kLocalToneMappingBins, same));
    const auto tiles = ReadTexels<std::uint32_t>(context, images.tiles.texture.Get(), images.tileCount);
    FO4HDR_WARP_CHECK(tiles.size() == expected.brightest.values.size());
    Worst brightest{"brightest region per tile (relative)", 1.0e-5};
    for (std::size_t tile = 0; tile < tiles.size(); ++tile)
        brightest.Add(std::bit_cast<float>(tiles[tile]) / expected.brightest.values[tile], 1.0);
    FO4HDR_WARP_CHECK(brightest.Within());
}

// Each compute pass against the double-precision model. The stage keeps no history, so a
// later frame's gain is its own scene's alone.
void VerifyLocalToneMappingPasses(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = MakeSyntheticScene();
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    FO4HDR_WARP_CHECK(images.sizes.size() == fo4hdr::kLocalToneMappingMaximumLevels + 1U);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.25F);
    FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(1.25F));
    const auto full = FullReach(base);
    const auto first = AtReach(base, settings, full);
    CheckFusionImages(context, images, {base, settings, full});
    CheckFusionGain(context, images, {first, base});
    const auto game = SceneGame(1.25F);
    const auto measured = MeasuredReach(base, settings, &game);
    CheckBrackets(context, images, measured);

    const auto brighter = CreatePassConstants(gpu, settings, 2.5F);
    inputs.constants = brighter.Get();
    RunFusion(context, shaders, images, inputs);
    const auto doubled = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(2.5F));
    const auto second = AtReach(doubled, settings, measured);
    CheckFusionGain(context, images, {second, doubled});
    // This frame every exposure shows the lamp past the proxy's white, so it takes exactly the
    // bound on a pull-down, its own highlight reach, and the check above covers that bound.
    const LocalToneMappingTexel lamp{static_cast<int>(kLamp.left) / 4, static_cast<int>(kLamp.top) / 4};
    const double lampReach =
        LocalToneMappingHighlightReach(measured, doubled.Size(), LocalToneMappingBracketConstants{}).At(lamp);
    FO4HDR_WARP_CHECK(lampReach > 0.5 && lampReach <= settings.highlightExposureEv);
    FO4HDR_WARP_CHECK(std::abs(second.logGain.At(lamp) + lampReach) < 1.0e-12);
    // A stop brighter, the gain moves well past its tolerance, so any carried over would show.
    const double change = LargestChange(first.logGain.values, second.logGain.values);
    if (change <= 0.1) std::cerr << "Local Tone Mapping gain moved only " << change << " EV between frames\n";
    FO4HDR_WARP_CHECK(change > 0.1);

    // At half the highlight weight each pull-down halves and each lift stays, at the reach
    // the brighter frame measured.
    const auto brighterGame = SceneGame(2.5F);
    const auto brighterReach = MeasuredReach(doubled, settings, &brighterGame);
    auto halfPull = settings;
    halfPull.highlightWeight = 0.5;
    const auto weighted = CreatePassConstants(gpu, halfPull, 1.25F);
    inputs.constants = weighted.Get();
    RunFusion(context, shaders, images, inputs);
    const auto third = AtReach(base, halfPull, brighterReach);
    CheckFusionGain(context, images, {third, base});
    const double halved =
        LargestChange(AtReach(base, settings, brighterReach).logGain.values, third.logGain.values);
    if (halved <= 0.1) std::cerr << "Local Tone Mapping half weight moved the gain only " << halved << " EV\n";
    FO4HDR_WARP_CHECK(halved > 0.1);
}

// The guide block follows the scene's height so the base holds about 360 rows, and a guide
// pass of another block side matches the model on the same scene, at Middle Gray 0 and +1 EV.
static_assert(fo4hdr::LocalToneMappingBlock(720) == 2 && fo4hdr::LocalToneMappingBlock(1080) == 3);
static_assert(fo4hdr::LocalToneMappingBlock(1440) == 4 && fo4hdr::LocalToneMappingBlock(2160) == 6);
static_assert(fo4hdr::LocalToneMappingBlock(1) == 1 && fo4hdr::LocalToneMappingBlock(4320) == 8);
// From the game's average, whole texels of it: one from 960 rows and two by two from 1920. Where a texel
// would leave the base too few rows or too many, the block nearest 360 rows stays.
static_assert(fo4hdr::LocalToneMappingAveragedBlock(720) == 2 && fo4hdr::LocalToneMappingAveragedBlock(959) == 3);
static_assert(fo4hdr::LocalToneMappingAveragedBlock(960) == 4 && fo4hdr::LocalToneMappingAveragedBlock(1440) == 4);
static_assert(fo4hdr::LocalToneMappingAveragedBlock(1619) == 4 && fo4hdr::LocalToneMappingAveragedBlock(1800) == 5);
static_assert(fo4hdr::LocalToneMappingAveragedBlock(1919) == 5 && fo4hdr::LocalToneMappingAveragedBlock(2160) == 8);

void VerifyLocalToneMappingBlocks(Device& device)
{
    constexpr UINT kBlock = 3;
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = MakeSyntheticScene();
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu, kBlock);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight, kBlock);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.25F);
    const FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base =
        LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}, kBlock}, GameExposure(1.25F));
    FO4HDR_WARP_CHECK(images.sizes[0] == (Extent{static_cast<UINT>(base.width), static_cast<UINT>(base.height)}));
    const auto full = FullReach(base);
    CheckFusionImages(context, images, {base, settings, full});
    CheckFusionGain(context, images, {AtReach(base, settings, full), base});
    CheckStatistics(context, images, base);
    const auto game = SceneGame(1.25F);
    const auto measured = MeasuredReach(base, settings, &game);
    CheckBrackets(context, images, measured);

    // Middle Gray moves the stage's mid grey through every pass: the exposures and the gain
    // at the reach the last frame measured, then the brackets this frame measures.
    auto anchored = settings;
    anchored.middleGrayEv = 1.0;
    const auto anchoredConstants = CreatePassConstants(gpu, anchored, 1.25F);
    auto anchoredInputs = inputs;
    anchoredInputs.constants = anchoredConstants.Get();
    RunFusion(context, shaders, images, anchoredInputs);
    CheckFusionImages(context, images, {base, anchored, measured});
    CheckFusionGain(context, images, {AtReach(base, anchored, measured), base});
    auto reach = MeasuredReach(base, anchored, &game);
    CheckBrackets(context, images, reach);

    // Regional Contrast through every pass, each frame at the reach the one before measured: a
    // quarter blends two levels, the first at half its share, with a quarter of the boost, and
    // all of it three whole levels with the whole boost. Each moves the gain well past its
    // tolerance from the stage without it.
    for (const double contrast : {25.0, 100.0})
    {
        auto regional = settings;
        regional.regionalContrastPercent = contrast;
        const auto regionalConstants = CreatePassConstants(gpu, regional, 1.25F);
        auto regionalInputs = inputs;
        regionalInputs.constants = regionalConstants.Get();
        regionalInputs.regionalContrastPercent = contrast;
        RunFusion(context, shaders, images, regionalInputs);
        CheckFusionImages(context, images, {base, regional, reach});
        const auto frame = AtReach(base, regional, reach);
        CheckFusionGain(context, images, {frame, base});
        FO4HDR_WARP_CHECK(LargestChange(AtReach(base, settings, reach).logGain.values, frame.logGain.values) > 0.1);
        reach = MeasuredReach(base, regional, &game);
        CheckBrackets(context, images, reach);
    }
}

// A tag mask and the scene the model reads with it.
struct TagMask
{
    Texture texture;
    std::vector<LocalToneMappingInputPixel> reference;
};

// The scene's tags at half its size, each pixel taking the tag of the texel over it.
[[nodiscard]] TagMask CreateHalfTagMask(ID3D11Device& device, const SyntheticScene& scene)
{
    constexpr UINT kHalfWidth = kSceneWidth / 2;
    std::vector<std::uint32_t> tags(static_cast<std::size_t>(kHalfWidth) * (kSceneHeight / 2));
    TagMask mask{{}, scene.reference};
    for (std::size_t index = 0; index < mask.reference.size(); ++index)
    {
        const auto x = index % kSceneWidth / 2;
        const auto y = index / kSceneWidth / 2;
        const auto source = y * 2 * kSceneWidth + x * 2;
        tags[y * kHalfWidth + x] = scene.tags[source];
        mask.reference[index].tag = scene.reference[source].tag;
    }
    const D3D11_SUBRESOURCE_DATA data{tags.data(), kHalfWidth * sizeof(std::uint32_t), 0};
    mask.texture = CreateSizedTexture(device,
        {kHalfWidth, kSceneHeight / 2, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &data});
    return mask;
}

void CheckTagMaskBase(ID3D11DeviceContext& context, const FusionImages& images, const TagMask& mask, UINT block)
{
    const auto expected = LocalToneMappingBase(
        {mask.reference, {kSceneWidth, kSceneHeight}, static_cast<int>(block)}, GameExposure(1.25F));
    const auto base = ReadPlane(context, images.base, images.sizes[0]);
    FO4HDR_WARP_CHECK(base.size() == expected.values.size());
    Worst error{"base per tag read (relative)", 1.0e-5};
    for (std::size_t index = 0; index < base.size(); ++index)
    {
        const double scale = std::max(expected.values[index], 1.0e-6);
        error.Add(base[index] / scale, expected.values[index] / scale);
    }
    FO4HDR_WARP_CHECK(error.Within());
}

// The tags read four at a time from a block side of 4 up, where an odd side leaves the last
// reads half outside the block, and one by one from a mask of another size than the scene:
// each base matches the model.
void VerifyLocalToneMappingTags(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = MakeSyntheticScene();
    const auto textures = CreateSceneTextures(gpu, scene);
    const std::array masks{TagMask{textures.tag, scene.reference}, CreateHalfTagMask(gpu, scene)};
    const auto constants = CreatePassConstants(gpu, CpuSettings{}, 1.25F);
    for (const UINT block : {4U, 5U, 6U, 7U, 8U})
    {
        const FusionShaders shaders(gpu, block);
        auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight, block);
        for (const auto& mask : masks)
        {
            RunFusion(context, shaders, images, {textures.scene.srv.Get(), textures.exposure.srv.Get(),
                mask.texture.srv.Get(), textures.imageSpace.Get(), constants.Get()});
            CheckTagMaskBase(context, images, mask, block);
        }
    }
}

// The bracket scene's stops from mid grey: a dark band 2.9 stops under it whose first eight
// regions sit 3.6 under, so its darkest 2% spans two bins, one region 2.3 stops over it, and
// the rest just over it. Each region holds one value, well inside its eighth-stop bin.
[[nodiscard]] double BracketStops(UINT x, UINT y)
{
    constexpr PixelRect kDarker{0, 0, 64, 8};
    constexpr PixelRect kBright{80, 80, 88, 88};
    if (kDarker.Contains(x, y)) return -3.6;
    if (y < 16) return -2.9;
    return kBright.Contains(x, y) ? 2.3 : 0.1;
}

// A grey scene whose base, after the game's exposure, is base(x, y).
template <class Base>
[[nodiscard]] SyntheticScene MakeGreyScene(double exposure, Base base)
{
    SyntheticScene scene;
    const auto count = static_cast<std::size_t>(kSceneWidth) * kSceneHeight;
    scene.pixels.resize(count);
    scene.tags.assign(count, 0xff000000U);
    for (UINT y = 0; y < kSceneHeight; ++y)
        for (UINT x = 0; x < kSceneWidth; ++x)
        {
            const auto value = static_cast<float>(base(x, y) / exposure);
            scene.pixels[static_cast<std::size_t>(y) * kSceneWidth + x] = {value, value, value, 1.0F};
        }
    for (const auto& pixel : scene.pixels) scene.reference.push_back({pixel.red, pixel.green, pixel.blue, 1.0});
    return scene;
}

// The measure pass's regions and reach against the model's, and the next frame's exposures
// taking it: the shadow reach past the setting is capped at it, the highlight reach of 1.05 EV
// is not. A frame inside both thresholds at a blend of a half then moves the reach halfway to
// its own closed one, from its own regions alone, and the next frame's exposures take that.
// Thresholds of 0.5 and 2 EV, with both exposures at their caps, move each side's reach by
// their own difference from the defaults: the shadow reach out by half a stop, the highlight
// reach in by three quarters.
void VerifyLocalToneMappingBrackets(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const double exposure = GameExposure(1.0F);
    const auto scene = MakeGreyScene(exposure, [](UINT x, UINT y) { return 0.18 * std::exp2(BracketStops(x, y)); });
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.0F);
    FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, exposure);
    CheckStatistics(context, images, base);
    const LocalToneMappingBracketConstants limits;
    const auto game = SceneGame(1.0F);
    const auto open = MeasuredReach(base, {limits.maxShadowEv, limits.maxHighlightEv}, &game);
    const double brightest = LargestMove(open.highlightEv);
    FO4HDR_WARP_CHECK(open.shadowEv > settings.shadowExposureEv + 0.1);
    FO4HDR_WARP_CHECK(brightest > 0.95 && brightest < 1.15);
    const auto stored = MeasuredReach(base, settings, &game);
    CheckBrackets(context, images, stored);
    RunFusion(context, shaders, images, inputs);
    CheckFusionImages(context, images, {base, settings, stored});
    CheckFusionGain(context, images, {AtReach(base, settings, stored), base});

    // Regions left over from the frames before would hold the reach where it was.
    const auto band = MakeGreyScene(exposure, [](UINT x, UINT) { return 0.15 + 0.07 * x / (kSceneWidth - 1.0); });
    const auto bandTextures = CreateSceneTextures(gpu, band);
    const auto halfway = CreatePassConstants(gpu, settings, 1.0F, 0.5F);
    inputs.scene = bandTextures.scene.srv.Get();
    inputs.constants = halfway.Get();
    RunFusion(context, shaders, images, inputs);
    const auto bandBase = LocalToneMappingBase({band.reference, {kSceneWidth, kSceneHeight}}, exposure);
    const auto followed = LocalToneMappingFollowReach(stored, MeasuredReach(bandBase, settings, &game), 0.5);
    CheckBrackets(context, images, followed);
    inputs.constants = constants.Get();
    RunFusion(context, shaders, images, inputs);
    CheckFusionImages(context, images, {bandBase, settings, followed});
    CheckFusionGain(context, images, {AtReach(bandBase, settings, followed), bandBase});

    CpuSettings shifted{limits.maxShadowEv, limits.maxHighlightEv};
    const auto unshifted = MeasuredReach(base, shifted, &game);
    shifted.shadowThresholdEv = 0.5;
    shifted.highlightThresholdEv = 2.0;
    const auto shiftedConstants = CreatePassConstants(gpu, shifted, 1.0F);
    inputs.scene = textures.scene.srv.Get();
    inputs.constants = shiftedConstants.Get();
    RunFusion(context, shaders, images, inputs);
    const auto moved = MeasuredReach(base, shifted, &game);
    CheckBrackets(context, images, moved);
    FO4HDR_WARP_CHECK(std::abs(moved.shadowEv - unshifted.shadowEv - 0.5) < 1.0e-9);
    FO4HDR_WARP_CHECK(std::abs(LargestMove(unshifted.highlightEv) - LargestMove(moved.highlightEv) - 0.75) < 1.0e-9);
}

// A scene under a game exposure, and the bounds its measured shadow reach must sit between.
struct HeldScene
{
    const SyntheticScene& scene;
    LocalToneMappingGameExposure game;
    double leastReach, mostReach;
};

// The measure pass's reach against the model's, held stops off the shadow reach alone, and
// the next frame's exposures taking it.
void CheckHeldScene(Device& device, const FusionShaders& shaders, const HeldScene& held)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    CpuSettings settings;
    settings.shadowExposureEv = 2.0;
    const auto textures = CreateSceneTextures(gpu, held.scene, held.game);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    const auto constants = CreatePassConstants(gpu, settings, static_cast<float>(held.game.sceneExposure));
    const FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base =
        LocalToneMappingBase({held.scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(held.game));
    const auto reach = MeasuredReach(base, settings, &held.game);
    if (reach.shadowEv <= held.leastReach || reach.shadowEv >= held.mostReach)
        std::cerr << "Local Tone Mapping held scene's model reach " << reach.shadowEv << " EV is outside "
                  << held.leastReach << " to " << held.mostReach << '\n';
    FO4HDR_WARP_CHECK(reach.shadowEv > held.leastReach && reach.shadowEv < held.mostReach);
    CheckBrackets(context, images, reach);
    RunFusion(context, shaders, images, inputs);
    const auto model = AtGameKey(settings, held.game);
    CheckFusionImages(context, images, {base, model, reach});
    CheckFusionGain(context, images, {AtReach(base, model, reach), base});
}

// A grey view of this light before the exposure, with a band five stops darker along its top, which asks for all the
// reach a setting allows.
[[nodiscard]] SyntheticScene MakeView(double light)
{
    return MakeGreyScene(1.0, [light](UINT, UINT y) { return y < 16 ? light / 32.0 : light; });
}

// The measure pass takes the stops the limits of the game's exposure hold a view off its shadow
// reach, here 2 EV by its setting where nothing is held:
// - a ceiling of 4 that gives a view a stop less than it asks for leaves a stop less, also while the
//   exposure still stands far under it;
// - a view that is dark only until the exposure has risen for it keeps the whole reach, here under an
//   Exposure EV of a stop;
// - a Middle Gray of 30 with a Max of 0.3 under its Min pins the exposure at the Max, which
//   holds more than the reach, so none is left;
// - a Middle Gray of 0.625 whose ceiling leaves the frame over 0.18 holds nothing;
// - a Middle Gray of 0.12 the exposure meets inside its bounds holds nothing either;
// - the light in view that Steady Exposure has read counts in place of the picture's, whose own would
//   hold nothing here.
void VerifyLocalToneMappingCeiling(Device& device)
{
    const FusionShaders shaders(*device.device.Get());
    const auto dim = MakeView(0.0237);
    CheckHeldScene(device, shaders, {dim, SceneGame(1.0F, 0.0215F), 0.9, 1.1});
    CheckHeldScene(device, shaders, {dim, SceneGame(1.0F), 0.9, 1.1});
    CheckHeldScene(device, shaders, {MakeView(0.08), SceneGame(2.0F), 1.99, 2.01});
    CheckHeldScene(device, shaders, {dim, {0.1, 30.0, 1.0, 0.3}, -0.001, 0.001});
    CheckHeldScene(device, shaders, {MakeView(0.11), {0.1, 0.625, 0.5, 3.0}, 1.99, 2.01});
    CheckHeldScene(device, shaders, {MakeView(0.066), {0.06, 0.12, 1.5, 3.5}, 1.99, 2.01});
    auto steady = SceneGame(1.0F);
    steady.lightInView = 0.0215;
    CheckHeldScene(device, shaders, {MakeView(0.08), steady, 0.9, 1.1});
}

// The held stops frame by frame, as the player turns from a window to the dim ground beside it and back. The numbers are
// the shares of its way that the exposure goes: a little, none, more than the lift may leave by, and all.
void VerifyLocalToneMappingInStep(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const FusionShaders shaders(gpu);
    const CpuSettings settings;
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    const auto window = MakeGreyScene(1.0, [](UINT, UINT y) { return y < 93 ? 1.0 : 0.02; });
    const auto ground = MakeView(0.02);
    LocalToneMappingGameExposure game{.maximum = 2.5};
    LocalToneMappingBrackets reach;
    const auto run = [&](const SyntheticScene& scene, double light, double share, double blend) {
        game.measured += (light - game.measured) * share;
        const auto textures = CreateSceneTextures(gpu, scene, game);
        const auto constants = CreatePassConstants(gpu, settings, 1.0F, static_cast<float>(blend));
        RunFusion(context, shaders, images, {textures.scene.srv.Get(), textures.exposure.srv.Get(),
            textures.tag.srv.Get(), textures.imageSpace.Get(), constants.Get()});
        const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(game));
        const auto measured = MeasuredReach(base, settings, &game);
        reach = blend < 1.0 ? LocalToneMappingFollowReach(reach, measured, blend) : measured;
        CheckBrackets(context, images, reach);
    };
    run(window, 0.5, 1.0, 1.0);
    const double frame = LocalToneMappingReachBlend(1.0 / 60.0, LocalToneMappingBracketConstants{});
    for (const double share : {0.05, 0.05, 0.0, 0.7, 1.0, 1.0}) run(ground, 0.0185, share, frame);
    for (const double share : {0.02, 0.3, 0.0, 1.0, 1.0}) run(window, 0.5, share, frame);
    run(ground, 0.0185, 1.0, 1.0);
}

// A scene's second frame under a game exposure, which fuses at the reach the first measured
// and measures it again: its base, exposures, weights, fused value, gain and reach against the
// model at the mid grey that exposure gives. Both exposures may reach their furthest, so no
// bracket that mid grey moves stops at its cap. Returns the model's frame.
[[nodiscard]] LocalToneMappingFrame CheckGameKeyScene(Device& device, const FusionShaders& shaders,
    const SyntheticScene& scene, const LocalToneMappingGameExposure& game)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto textures = CreateSceneTextures(gpu, scene, game);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    const CpuSettings settings{kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv};
    auto values = PassConstants(settings, static_cast<float>(game.sceneExposure));
    values.autoExposurePlaces = {
        static_cast<float>(game.darkPlaces - 1.0), static_cast<float>(game.brightPlaces - 1.0)};
    const auto constants = CreateConstantBuffer(gpu, values);
    const FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    RunFusion(context, shaders, images, inputs);
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(game));
    const auto model = AtGameKey(settings, game);
    const auto reach = MeasuredReach(base, settings, &game);
    auto frame = AtReach(base, model, reach);
    CheckFusionImages(context, images, {base, model, reach});
    CheckFusionGain(context, images, {frame, base});
    CheckBrackets(context, images, reach);
    return frame;
}

// The ImageSpace's Middle Gray moves the stage's mid grey through every pass, as the setting
// does. Under a Middle Gray of 0.36, which the exposure meets inside its bounds, the game
// exposes the scene twice as bright and the passes match the model at mid grey 0.36, more than
// 0.1 EV from its gain at 0.18. Under 0.12 with a floor that holds the frame at 0.15 they match
// it at 0.15, and under the loading screen's Middle Gray of 0 at 0.18.
void VerifyLocalToneMappingGameKey(Device& device)
{
    const FusionShaders shaders(*device.device.Get());
    const auto scene = MakeSyntheticScene();
    auto keyed = SceneGame(1.25F);
    keyed.middleGrey *= 2.0;
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingMidGrey(keyed) - keyed.middleGrey) < 1.0e-12);
    const auto frame = CheckGameKeyScene(device, shaders, scene, keyed);
    const CpuSettings open{kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv};
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(keyed));
    const double moved = LargestChange(AtReach(base, open, MeasuredReach(base, open)).logGain.values,
        frame.logGain.values);
    if (moved <= 0.1) std::cerr << "Local Tone Mapping Middle Gray 0.36 moved the gain only " << moved << " EV\n";
    FO4HDR_WARP_CHECK(moved > 0.1);
    const LocalToneMappingGameExposure floored{kMeasuredExposure, 0.12, 0.6, 4.0, 1.25};
    const double floorKey = LocalToneMappingMidGrey(floored);
    FO4HDR_WARP_CHECK(floorKey > 0.15 && floorKey < 0.152);
    (void)CheckGameKeyScene(device, shaders, scene, floored);
    auto loading = SceneGame(1.25F);
    loading.middleGrey = 0.0;
    FO4HDR_WARP_CHECK(LocalToneMappingMidGrey(loading) == 0.18);
    (void)CheckGameKeyScene(device, shaders, scene, loading);
}

// Every pass judges the picture at the exposure that Dark Places and Bright Places leave the tone map. The game's
// ceiling holds the dim view by a stop. Dark Places leaves the exposure further below that than a stop, so nothing is
// held and the stage opens the shadows further.
void VerifyLocalToneMappingPlaces(Device& device)
{
    const FusionShaders shaders(*device.device.Get());
    const auto scene = MakeSyntheticScene();
    const auto dim = MakeView(0.0237);
    auto bright = SceneGame(1.25F);
    auto dark = SceneGame(1.0F, 0.0215F);
    const auto shadowReach = [&] {
        const CpuSettings open{
            kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv};
        const auto base = LocalToneMappingBase({dim.reference, {kSceneWidth, kSceneHeight}}, GameExposure(dark));
        return MeasuredReach(base, open, &dark).shadowEv;
    };
    const double reach = shadowReach();
    for (const double strength : {0.0, 0.5, 2.0})
    {
        bright.brightPlaces = dark.darkPlaces = strength;
        (void)CheckGameKeyScene(device, shaders, scene, bright);
        (void)CheckGameKeyScene(device, shaders, dim, dark);
    }
    dark.darkPlaces = 0.0;
    FO4HDR_WARP_CHECK(reach > 2.9 && reach < 3.1 && shadowReach() > 3.9);
}

}  // namespace
}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

// The scene the tone-map programs draw: black, signed, near black (where the gain fades),
// grey, colour, past the HDR bound once doubled, tagged, and dim blue.
constexpr std::array<Float4, kWidth> kApplyScene{{
    {0.0F, 0.0F, 0.0F, 1.0F},
    {-0.5F, 0.25F, -0.125F, 1.0F},
    {1.0e-4F, 1.0e-4F, 1.0e-4F, 1.0F},
    {0.18F, 0.18F, 0.18F, 1.0F},
    {4.0F, 0.5F, 0.125F, 1.0F},
    {40000.0F, 20000.0F, 10000.0F, 1.0F},
    {2.0F, 1.0F, 0.5F, 1.0F},
    {0.02F, 0.05F, 0.3F, 1.0F},
}};
constexpr std::size_t kTaggedPixel = 6;

struct ApplyProgram
{
    const char* name;
    ComPtr<ID3D11PixelShader> production;
    ComPtr<ID3D11PixelShader> stageless;
    // New A and New B read the scene at t0 and bloom at t1.
    bool newLayout;
};

struct ApplyDraw
{
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11SamplerState> point, linear;
    Texture bloom, exposure, tag, output;
    ComPtr<ID3D11Buffer> imageSpace, toneMap;

    explicit ApplyDraw(ID3D11Device& device) :
        vertexShader(CreateVertexShader(device, generated::test::kFullscreenVs)),
        point(CreateClampPointSampler(device)), linear(CreateClampLinearSampler(device))
    {
        // Bloom and the measured exposure are not the scene's size, as in game, so a program
        // that took its blocks from either would misplace its coefficients.
        const auto zero = MakeFp16Pixels(UniformPixels({}));
        const D3D11_SUBRESOURCE_DATA zeroData{zero.data(), static_cast<UINT>(sizeof(zero)), 0};
        bloom = CreateSizedTexture(device,
            {kWidth / 2, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &zeroData});
        const auto one = MakeFp16Pixels(UniformPixels({1.0F, 1.0F, 1.0F, 1.0F}));
        const D3D11_SUBRESOURCE_DATA oneData{one.data(), static_cast<UINT>(sizeof(one)), 0};
        exposure =
            CreateSizedTexture(device, {1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &oneData});
        std::array<std::uint32_t, kWidth> tags{};
        tags.fill(0xff000000U);
        tags[kTaggedPixel] = 0x04000000U;
        const D3D11_SUBRESOURCE_DATA tagData{tags.data(), static_cast<UINT>(sizeof(tags)), 0};
        tag = CreateTexture(device, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tagData);
        output = CreateTexture(device, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
        // Exposure 1, and a scene filter that changes nothing.
        ImageSpaceConstantsWithFinalAffine values{};
        values.values[1] = {100.0F, 0.0F, 1.001F, 0.0F};
        values.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        imageSpace = CreateConstantBuffer(device, values);
        toneMap = CreateConstantBuffer(device,
            ToneMapConstants{0U, 1000.0F, kReferenceWhiteNits, kReferenceWhiteNits, 1.0F, kReferenceWhiteNits, 0.0F,
                0.0F});
    }

    // One program, the scene it reads and the coefficients at t10, if any.
    struct Inputs
    {
        ID3D11PixelShader* shader;
        ID3D11ShaderResourceView* scene;
        ID3D11ShaderResourceView* coefficients;
    };

    [[nodiscard]] Pixels Draw(Device& device, const ApplyProgram& program, const Inputs& inputs)
    {
        std::array<ID3D11ShaderResourceView*, kLocalToneMappingSlot + 1> resources{};
        resources[program.newLayout ? 0 : 1] = inputs.scene;
        resources[program.newLayout ? 1 : 0] = bloom.srv.Get();
        resources[2] = exposure.srv.Get();
        resources[3] = tag.srv.Get();
        resources[kLocalToneMappingSlot] = inputs.coefficients;
        const std::array samplers{point.Get(), point.Get(), point.Get(), point.Get(), linear.Get()};
        ID3D11RenderTargetView* targets[]{output.rtv.Get()};
        DrawFullscreen(*device.context.Get(),
            {vertexShader.Get(), inputs.shader, imageSpace.Get(), toneMap.Get(), resources.data(),
                static_cast<UINT>(resources.size()), samplers.data(), static_cast<UINT>(samplers.size()), targets, 1});
        ID3D11ShaderResourceView* none{};
        device.context->PSSetShaderResources(kLocalToneMappingSlot, 1, &none);
        Pixels pixels{};
        const auto texels = ReadTexels<Float4>(*device.context.Get(), output.texture.Get(), {kWidth, kHeight});
        std::ranges::copy(texels, pixels.begin());
        return pixels;
    }
};

[[nodiscard]] Texture CreateCoefficients(ID3D11Device& device, float a, float b)
{
    std::array<std::array<float, 2>, kWidth> texels{};
    texels.fill({a, b});
    const D3D11_SUBRESOURCE_DATA data{texels.data(), static_cast<UINT>(sizeof(texels)), 0};
    return CreateSizedTexture(device, {kWidth, kHeight, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
}

[[nodiscard]] bool SameBits(const Pixels& actual, const Pixels& expected)
{
    return std::memcmp(actual.data(), expected.data(), sizeof(Pixels)) == 0;
}

[[nodiscard]] bool Near(const Float4& actual, const Float4& expected)
{
    const std::array pairs{std::array{actual.red, expected.red}, std::array{actual.green, expected.green},
        std::array{actual.blue, expected.blue}};
    return std::ranges::all_of(pairs, [](const auto& pair) {
        return std::abs(pair[0] - pair[1]) <= 1.0e-5F * std::max(std::abs(pair[1]), 1.0e-3F);
    });
}

// Each pixel's gain for (a, b) = (0, stops).
[[nodiscard]] std::array<double, kWidth> ApplyGains(double stops)
{
    std::array<double, kWidth> gains{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto& pixel = kApplyScene[index];
        gains[index] = LocalToneMappingPixelGain(
            LocalToneMappingLuminance({pixel.red, pixel.green, pixel.blue}), {0.0, stops}, CpuConstants{});
    }
    return gains;
}

// The scene times each pixel's gain, the tagged pixel as it is.
[[nodiscard]] Pixels ScaledScene(double stops)
{
    const auto gains = ApplyGains(stops);
    Pixels scaled = kApplyScene;
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        if (index == kTaggedPixel) continue;
        const auto gain = static_cast<float>(gains[index]);
        scaled[index] = {kApplyScene[index].red * gain, kApplyScene[index].green * gain,
            kApplyScene[index].blue * gain, 1.0F};
    }
    return scaled;
}

[[nodiscard]] bool PixelMatches(const Float4& actual, const Float4& expected, bool exact)
{
    if (exact) return std::memcmp(&actual, &expected, sizeof(Float4)) == 0;
    return Near(actual, expected);
}

// The draw with (0, stops) against the draw without the stage of the scaled scene: bit for bit
// where the gain is whole, closely where it fades, and the tagged pixel as the plain draw.
[[nodiscard]] bool AppliedMatches(const Pixels& applied, const Pixels& scaled, const Pixels& plain, double stops)
{
    const auto gains = ApplyGains(stops);
    bool matches = true;
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const bool tagged = index == kTaggedPixel;
        const auto& expected = tagged ? plain[index] : scaled[index];
        matches = PixelMatches(applied[index], expected, tagged || gains[index] == std::exp2(stops)) && matches;
    }
    return matches;
}

// Guide blocks of three pixels overhang the eight-pixel scene by one pixel. The centre pixel
// of each block, the last included, takes its own block's gain: 1, 2^0.5 and 2 on mid grey.
[[nodiscard]] bool BlocksAligned(Device& device, ApplyDraw& draw, const ApplyProgram& program)
{
    auto& gpu = *device.device.Get();
    constexpr std::array<std::array<float, 2>, 3> kBlocks{{{0.0F, 0.0F}, {0.0F, 0.5F}, {0.0F, 1.0F}}};
    const D3D11_SUBRESOURCE_DATA data{kBlocks.data(), static_cast<UINT>(sizeof(kBlocks)), 0};
    const auto blocks = CreateSizedTexture(gpu, {3, 1, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    Pixels grey{};
    grey.fill({0.18F, 0.18F, 0.18F, 1.0F});
    Pixels scaled = grey;
    constexpr std::array<std::pair<std::size_t, float>, 3> kCentres{{{1, 1.0F}, {4, 1.41421356F}, {7, 2.0F}}};
    for (const auto& [index, gain] : kCentres) scaled[index] = {0.18F * gain, 0.18F * gain, 0.18F * gain, 1.0F};
    const auto greyScene = CreatePixels(gpu, grey);
    const auto scaledScene = CreatePixels(gpu, scaled);
    const auto applied = draw.Draw(device, program, {program.production.Get(), greyScene.srv.Get(), blocks.srv.Get()});
    const auto expected = draw.Draw(device, program, {program.stageless.Get(), scaledScene.srv.Get(), nullptr});
    return std::ranges::all_of(kCentres, [&](const auto& centre) {
        return Near(applied[centre.first], expected[centre.first]);
    });
}

// With no coefficients or zero ones each program draws exactly what it draws without the
// stage, black and signed pixels included. With a stop up or four down it draws what the program
// without the stage draws from the scene times each pixel's gain, and blocks that overhang the
// scene stay aligned with it.
void CheckApplyProgram(Device& device, ApplyDraw& draw, const ApplyProgram& program)
{
    auto& gpu = *device.device.Get();
    const auto scene = CreatePixels(gpu, kApplyScene);
    const auto zero = CreateCoefficients(gpu, 0.0F, 0.0F);
    auto* production = program.production.Get();
    const auto plain = draw.Draw(device, program, {program.stageless.Get(), scene.srv.Get(), nullptr});
    const bool unbound = SameBits(draw.Draw(device, program, {production, scene.srv.Get(), nullptr}), plain);
    const bool zeroed = SameBits(draw.Draw(device, program, {production, scene.srv.Get(), zero.srv.Get()}), plain);
    const bool applied = std::ranges::all_of(std::array{1.0F, -4.0F}, [&](float stops) {
        const auto fit = CreateCoefficients(gpu, 0.0F, stops);
        const auto scaled = CreatePixels(gpu, ScaledScene(stops));
        return AppliedMatches(draw.Draw(device, program, {production, scene.srv.Get(), fit.srv.Get()}),
            draw.Draw(device, program, {program.stageless.Get(), scaled.srv.Get(), nullptr}), plain, stops);
    });
    const bool aligned = BlocksAligned(device, draw, program);
    const std::array results{unbound, zeroed, applied, aligned};
    const bool passed = std::ranges::all_of(results, [](bool value) { return value; });
    if (!passed)
        std::cerr << "Local Tone Mapping in " << program.name << ": unbound=" << unbound << " zero=" << zeroed
                  << " applied=" << applied << " aligned=" << aligned << '\n';
    FO4HDR_WARP_CHECK(passed);
}

// A program with no build without the stage: its own draw with no coefficients stands in for
// one, which the four programs that have such builds prove draws as that build does.
template <std::size_t Size>
[[nodiscard]] ApplyProgram SelfComparedProgram(ID3D11Device& device, const char* name,
    const std::array<std::byte, Size>& bytecode, bool newLayout)
{
    const auto shader = CreatePixelShader(device, bytecode);
    return {name, shader, shader, newLayout};
}

void VerifyLocalToneMappingApply(Device& device)
{
    auto& gpu = *device.device.Get();
    ApplyDraw draw(gpu);
    const std::array programs{
        ApplyProgram{"ToneMapA", CreatePixelShader(gpu, generated::kToneMapA),
            CreatePixelShader(gpu, generated::test::kToneMapAWithoutLocalToneMapping), false},
        ApplyProgram{"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB),
            CreatePixelShader(gpu, generated::test::kToneMapNewBWithoutLocalToneMapping), true},
        ApplyProgram{"ToneMapASdr", CreatePixelShader(gpu, generated::kToneMapASdr),
            CreatePixelShader(gpu, generated::test::kToneMapASdrWithoutLocalToneMapping), false},
        ApplyProgram{"ToneMapNewBSdr", CreatePixelShader(gpu, generated::kToneMapNewBSdr),
            CreatePixelShader(gpu, generated::test::kToneMapNewBSdrWithoutLocalToneMapping), true},
        SelfComparedProgram(gpu, "ToneMapB", generated::kToneMapB, false),
        SelfComparedProgram(gpu, "ToneMapNewA", generated::kToneMapNewA, true),
        SelfComparedProgram(gpu, "ToneMapBSdr", generated::kToneMapBSdr, false),
        SelfComparedProgram(gpu, "ToneMapNewASdr", generated::kToneMapNewASdr, true)};
    for (const auto& program : programs) CheckApplyProgram(device, draw, program);
}

}  // namespace

void VerifyLocalToneMapping(Device& device)
{
    VerifyLocalToneMappingModel();
    VerifyLocalToneMappingPasses(device);
    VerifyLocalToneMappingBlocks(device);
    VerifyLocalToneMappingTags(device);
    VerifyLocalToneMappingBrackets(device);
    VerifyLocalToneMappingCeiling(device);
    VerifyLocalToneMappingInStep(device);
    VerifyLocalToneMappingGameKey(device);
    VerifyLocalToneMappingPlaces(device);
    VerifyLocalToneMappingApply(device);
    VerifyLocalToneMappingContext(device);
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kBenchmarkWidth = 2560;
constexpr UINT kBenchmarkHeight = 1440;

// The synthetic scene stretched to the benchmark's size, in FP16 as with High Precision.
[[nodiscard]] Texture CreateBenchmarkScene(ID3D11Device& device)
{
    std::vector<Half4> pixels(static_cast<std::size_t>(kBenchmarkWidth) * kBenchmarkHeight);
    for (UINT y = 0; y < kBenchmarkHeight; ++y)
        for (UINT x = 0; x < kBenchmarkWidth; ++x)
        {
            const float value = SyntheticValue(x * kSceneWidth / kBenchmarkWidth, y * kSceneHeight / kBenchmarkHeight);
            pixels[static_cast<std::size_t>(y) * kBenchmarkWidth + x] = {FloatToBinary16(value),
                FloatToBinary16(value * 0.8F), FloatToBinary16(value * 0.6F), FloatToBinary16(1.0F)};
        }
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), kBenchmarkWidth * sizeof(Half4), 0};
    return CreateSizedTexture(device, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data});
}

[[nodiscard]] Texture CreateBenchmarkTag(ID3D11Device& device)
{
    const std::vector<std::uint32_t> tags(static_cast<std::size_t>(kBenchmarkWidth) * kBenchmarkHeight, 0xff000000U);
    const D3D11_SUBRESOURCE_DATA data{tags.data(), kBenchmarkWidth * sizeof(std::uint32_t), 0};
    return CreateSizedTexture(device, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_BIND_SHADER_RESOURCE, &data});
}

struct BenchmarkDraw
{
    ID3D11PixelShader* shader;
    ID3D11ShaderResourceView* scene;
    ID3D11ShaderResourceView* tag;
    ID3D11RenderTargetView* target;
};

// Tone map A bound once over the whole frame, its scene doubling as bloom.
void BindBenchmarkToneMap(Device& device, const ApplyDraw& state, const BenchmarkDraw& draw)
{
    auto& context = *device.context.Get();
    const auto& [shader, scene, tag, target] = draw;
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kBenchmarkWidth),
        static_cast<float>(kBenchmarkHeight), 0.0F, 1.0F};
    const std::array resources{scene, scene, state.exposure.srv.Get(), tag};
    const std::array samplers{state.linear.Get(), state.point.Get(), state.point.Get(), state.point.Get(),
        state.linear.Get()};
    const std::array constants{state.imageSpace.Get(), state.toneMap.Get()};
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.RSSetViewports(1, &viewport);
    context.VSSetShader(state.vertexShader.Get(), nullptr, 0);
    context.PSSetShader(shader, nullptr, 0);
    context.PSSetConstantBuffers(2, 1, &constants[0]);
    context.PSSetConstantBuffers(13, 1, &constants[1]);
    context.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
    context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
    context.OMSetRenderTargets(1, &target, nullptr);
}

}  // namespace

void BenchmarkLocalToneMapping(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = CreateBenchmarkScene(gpu);
    const auto tag = CreateBenchmarkTag(gpu);
    const auto target = CreateSizedTexture(gpu, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_RENDER_TARGET});
    const ApplyDraw state(gpu);
    const auto toneMap = CreatePixelShader(gpu, generated::kToneMapA);
    const auto textures = CreateSceneTextures(gpu, MakeSyntheticScene());
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kBenchmarkWidth, kBenchmarkHeight);
    BindBenchmarkToneMap(device, state, {toneMap.Get(), scene.srv.Get(), tag.srv.Get(), target.rtv.Get()});
    // The default, one level, then the deepest blend with the whole boost.
    for (const double contrast : {0.0, 100.0})
    {
        CpuSettings settings;
        settings.regionalContrastPercent = contrast;
        auto values = PassConstants(settings, 1.0F);
        values.region = {kBenchmarkWidth, kBenchmarkHeight};
        const auto constants = CreateConstantBuffer(gpu, values);
        const FusionInputs inputs{scene.srv.Get(), textures.exposure.srv.Get(), tag.srv.Get(),
            textures.imageSpace.Get(), constants.Get(), contrast};
        PairedGpuTiming timing(device);
        timing.Measure([&](UINT arm) {
            ID3D11ShaderResourceView* coefficients{};
            if (arm == 1)
            {
                RunFusion(context, shaders, images, inputs);
                coefficients = images.coefficients.srv.Get();
            }
            context.PSSetShaderResources(kLocalToneMappingSlot, 1, &coefficients);
            context.Draw(3, 0);
            ID3D11ShaderResourceView* none{};
            context.PSSetShaderResources(kLocalToneMappingSlot, 1, &none);
        });
        const auto without = timing.Percentiles(0);
        const auto with = timing.Percentiles(1);
        std::cout << "Local Tone Mapping 2560x1440 at Regional Contrast " << contrast
                  << "% before tone map A: without the stage GPU p50/p95 ms=" << without[0] << '/' << without[1]
                  << ", with its compute passes p50/p95 ms=" << with[0] << '/' << with[1]
                  << ", median difference ms=" << with[0] - without[0]
                  << "; 16 warmups/64 alternating samples. Excludes the rest of the frame; no game FPS claim.\n";
    }
    context.ClearState();
}

}  // namespace fo4hdr::tests::gpu
