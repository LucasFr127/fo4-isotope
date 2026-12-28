// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "reference/HalationReference.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "FO4Isotope/tonemap/Halation.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// Neither side divides by any guide block over 2, so the last blocks overhang the picture.
constexpr UINT kPictureWidth = 131, kPictureHeight = 121;
constexpr std::size_t kPicturePixels = std::size_t{kPictureWidth} * kPictureHeight;
constexpr UINT kComputeBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
// The game's exposure and the player's, and what a scene is multiplied by for both.
constexpr float kGameExposure = 2.0F;
constexpr float kSceneExposure = 1.5F;
constexpr float kExposure = kGameExposure * kSceneExposure;

struct Picture
{
    std::vector<Float4> pixels = std::vector<Float4>(kPicturePixels, Float4{0.25F, 0.25F, 0.25F, 1.0F});
    std::vector<std::uint32_t> tags = std::vector<std::uint32_t>(kPicturePixels, kPlainTag);
};

// A half-open rectangle of pixels.
struct Area
{
    UINT left, top, right, bottom;
};
constexpr Area kWhole{0, 0, kPictureWidth, kPictureHeight};

void Paint(Picture& picture, const Area& area, const Float4& color, std::uint32_t tag = kPlainTag)
{
    for (UINT y = area.top; y < area.bottom; ++y)
        for (UINT x = area.left; x < area.right; ++x)
        {
            picture.pixels[std::size_t{y} * kPictureWidth + x] = color;
            picture.tags[std::size_t{y} * kPictureWidth + x] = tag;
        }
}

[[nodiscard]] const Float4& At(const std::vector<Float4>& pixels, UINT x, UINT y)
{
    return pixels[std::size_t{y} * kPictureWidth + x];
}

// The guide pass per block side, from 1 pixel: without Halation, then with it.
constexpr std::array<std::array<std::span<const std::byte>, 2>, kLocalToneMappingMaximumBlock> kGuideShaders{{
    {generated::kLocalToneMappingPrepareBlock1Cs, generated::kLocalToneMappingPrepareHalationBlock1Cs},
    {generated::kLocalToneMappingPrepareBlock2Cs, generated::kLocalToneMappingPrepareHalationBlock2Cs},
    {generated::kLocalToneMappingPrepareBlock3Cs, generated::kLocalToneMappingPrepareHalationBlock3Cs},
    {generated::kLocalToneMappingPrepareBlock4Cs, generated::kLocalToneMappingPrepareHalationBlock4Cs},
    {generated::kLocalToneMappingPrepareBlock5Cs, generated::kLocalToneMappingPrepareHalationBlock5Cs},
    {generated::kLocalToneMappingPrepareBlock6Cs, generated::kLocalToneMappingPrepareHalationBlock6Cs},
    {generated::kLocalToneMappingPrepareBlock7Cs, generated::kLocalToneMappingPrepareHalationBlock7Cs},
    {generated::kLocalToneMappingPrepareBlock8Cs, generated::kLocalToneMappingPrepareHalationBlock8Cs},
}};

[[nodiscard]] ComPtr<ID3D11ComputeShader> CreateGuideShader(ID3D11Device& gpu, UINT block, bool halation)
{
    const auto bytecode = kGuideShaders[block - 1U][halation ? 1U : 0U];
    ComPtr<ID3D11ComputeShader> shader;
    CheckHresult(gpu.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader), "Create guide pass");
    return shader;
}

// Every output the guide pass's two builds have.
using GuideOutputs = std::array<ID3D11UnorderedAccessView*, 8>;

// The images of Local Tone Mapping's guide, which its build with Halation writes too.
struct GuideImages
{
    std::array<Texture, 5> outputs;
    Texture brackets;

    GuideImages(ID3D11Device& gpu, Extent blocks)
    {
        constexpr UINT kTile = kLocalToneMappingTileTexels;
        const Extent tiles{(blocks[0] + kTile - 1U) / kTile, (blocks[1] + kTile - 1U) / kTile};
        const auto create = [&gpu](Extent size, DXGI_FORMAT format) {
            return CreateSizedTexture(gpu, {size[0], size[1], format, kComputeBind});
        };
        outputs = {create(blocks, DXGI_FORMAT_R32_FLOAT), create(blocks, DXGI_FORMAT_R16G16B16A16_FLOAT),
            create(blocks, DXGI_FORMAT_R16G16B16A16_FLOAT), create({kLocalToneMappingBins, 2U}, DXGI_FORMAT_R32_UINT),
            create(tiles, DXGI_FORMAT_R32_UINT)};
        brackets = create({tiles[0], tiles[1] + kLocalToneMappingFrameRows}, DXGI_FORMAT_R32_FLOAT);
    }
};

struct RigOptions
{
    HdrSettings settings;
    // The frame the picture stands for a part of, which sets the blur.
    HalationGrid frame{2560U, 4U};
    // The pixels the tone map draws.
    Extent region{kPictureWidth, kPictureHeight};
    // Pip-Boy Brightness as a factor.
    float pipBoyBrightness{1.0F};
};

struct ToneMapProgram
{
    std::string_view name;
    ComPtr<ID3D11PixelShader> shader;
    // New A and New B read the scene at t0 and bloom at t1.
    bool newLayout{};
};

[[nodiscard]] ID3D11UnorderedAccessView* View(const Texture& image) { return image.uav.Get(); }

// Halation's passes over one picture and a tone map that draws with their light.
class HalationRig
{
public:
    HalationRig(Device& device, const Picture& picture, const RigOptions& options) :
        gpu_(*device.device.Get()), context_(*device.context.Get()), options_(options),
        film_(ComputeHalationShaderConstants(options.settings).value()),
        toneMapA_{"ToneMapA", CreatePixelShader(gpu_, generated::kToneMapA)}
    {
        const auto block = options.frame.pointSpacing;
        blocks_ = {(kPictureWidth + block - 1U) / block, (kPictureHeight + block - 1U) / block};
        const Extent points{blocks_[0] + 1U, blocks_[1] + 1U};
        const auto create = [this](Extent size, DXGI_FORMAT format) {
            return CreateSizedTexture(gpu_, {size[0], size[1], format, kComputeBind});
        };
        upper_ = create(blocks_, DXGI_FORMAT_R16G16B16A16_FLOAT);
        lower_ = create(blocks_, DXGI_FORMAT_R16G16B16A16_FLOAT);
        source_ = create(blocks_, DXGI_FORMAT_R16G16_FLOAT);
        light_ = create(points, DXGI_FORMAT_R16G16_FLOAT);
        rows_ = create(points, DXGI_FORMAT_R16G16_FLOAT);
        scene_ = CreateScene(picture.pixels);
        const D3D11_SUBRESOURCE_DATA tags{picture.tags.data(), kPictureWidth * sizeof(std::uint32_t), 0};
        tag_ = CreateSizedTexture(gpu_,
            {kPictureWidth, kPictureHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tags});
        constexpr float kMeasured = 1.0F / kGameExposure - 0.001F;
        const D3D11_SUBRESOURCE_DATA measured{&kMeasured, sizeof(float), 0};
        exposure_ = CreateSizedTexture(gpu_, {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &measured});
        // Bloom is not the scene's size, as in game, so a program that took its blocks from it
        // would misplace the light.
        const std::array<float, 4> black{};
        const D3D11_SUBRESOURCE_DATA bloom{black.data(), sizeof(black), 0};
        bloom_ = CreateSizedTexture(gpu_,
            {1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &bloom});
        CreateConstants();
    }

    // The guide pass with Halation. Local Tone Mapping's images are optional, as in the renderer.
    void Guide(const GuideImages* images = nullptr)
    {
        GuideOutputs outputs{};
        if (images != nullptr)
            std::ranges::transform(images->outputs, outputs.begin(), View);
        outputs[5] = upper_.uav.Get();
        outputs[6] = lower_.uav.Get();
        outputs[7] = source_.uav.Get();
        RunGuide(images, true, outputs);
    }

    // The same pass's build without Halation.
    void PlainGuide(const GuideImages& images)
    {
        GuideOutputs outputs{};
        std::ranges::transform(images.outputs, outputs.begin(), View);
        RunGuide(&images, false, outputs);
    }

    // The passes from the shares to the light, with Local Tone Mapping's coefficients if any.
    void Blur(ID3D11ShaderResourceView* coefficients = nullptr)
    {
        Extent points{};
        for (std::size_t axis = 0; axis < points.size(); ++axis)
            points[axis] = (options_.region[axis] - 1U) / options_.frame.pointSpacing + 2U;
        const auto gather = CreateShader(gpu_, generated::kHalationGatherCs);
        const auto rows = CreateShader(gpu_, generated::kHalationBlurRowsCs);
        const auto columns = CreateShader(gpu_, generated::kHalationBlurColumnsCs);
        Run({gather.Get(), {upper_.srv.Get(), lower_.srv.Get(), coefficients, source_.srv.Get()}, {light_.uav.Get()},
            points});
        Run({rows.Get(), {light_.srv.Get()}, {rows_.uav.Get()}, points});
        Run({columns.Get(), {rows_.srv.Get()}, {light_.uav.Get()}, points});
    }

    [[nodiscard]] std::vector<std::array<float, 2>> Light()
    {
        const auto texels = ReadTexels<std::array<std::uint16_t, 2>>(
            context_, light_.texture.Get(), {blocks_[0] + 1U, blocks_[1] + 1U});
        std::vector<std::array<float, 2>> light;
        for (const auto& texel : texels) light.push_back({Binary16ToFloat(texel[0]), Binary16ToFloat(texel[1])});
        return light;
    }

    // Tone map A's picture over the exposure, which is the scene it drew.
    [[nodiscard]] std::vector<Float4> Draw(ID3D11ShaderResourceView* coefficients = nullptr)
    {
        auto pixels = DrawWith(toneMapA_, scene_, light_.srv.Get(), coefficients);
        for (auto& pixel : pixels)
            pixel = {pixel.red / kExposure, pixel.green / kExposure, pixel.blue / kExposure, 1.0F};
        return pixels;
    }

    [[nodiscard]] std::vector<Float4> Halated()
    {
        Guide();
        Blur();
        return Draw();
    }

    [[nodiscard]] std::vector<Float4> DrawWith(const ToneMapProgram& program, const Texture& scene,
        ID3D11ShaderResourceView* light, ID3D11ShaderResourceView* coefficients = nullptr)
    {
        std::array<ID3D11ShaderResourceView*, kHalationSlot + 1U> resources{};
        resources[program.newLayout ? 0 : 1] = scene.srv.Get();
        resources[program.newLayout ? 1 : 0] = bloom_.srv.Get();
        resources[2] = exposure_.srv.Get();
        resources[3] = tag_.srv.Get();
        resources[kLocalToneMappingSlot] = coefficients;
        resources[kHalationSlot] = light;
        const std::array samplers{point_.Get(), point_.Get(), point_.Get(), point_.Get(), linear_.Get()};
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kPictureWidth),
            static_cast<float>(kPictureHeight), 0.0F, 1.0F};
        context_.IASetInputLayout(nullptr);
        context_.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_.RSSetViewports(1, &viewport);
        context_.VSSetShader(vertex_.Get(), nullptr, 0);
        context_.PSSetShader(program.shader.Get(), nullptr, 0);
        context_.PSSetConstantBuffers(2, 1, imageSpace_.GetAddressOf());
        context_.PSSetConstantBuffers(13, 1, toneMap_.GetAddressOf());
        context_.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
        context_.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        context_.OMSetRenderTargets(1, output_.rtv.GetAddressOf(), nullptr);
        context_.Draw(3, 0);
        context_.ClearState();
        return ReadTexels<Float4>(context_, output_.texture.Get(), {kPictureWidth, kPictureHeight});
    }

    [[nodiscard]] Texture CreateScene(const std::vector<Float4>& pixels)
    {
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), kPictureWidth * sizeof(Float4), 0};
        return CreateSizedTexture(gpu_,
            {kPictureWidth, kPictureHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    [[nodiscard]] const HalationShaderConstants& Film() const { return film_; }
    [[nodiscard]] Extent Blocks() const { return blocks_; }
    [[nodiscard]] const Texture& Scene() const { return scene_; }
    [[nodiscard]] ID3D11ShaderResourceView* LightView() const { return light_.srv.Get(); }

private:
    struct Pass
    {
        ID3D11ComputeShader* shader;
        std::array<ID3D11ShaderResourceView*, 4> inputs;
        GuideOutputs outputs;
        Extent size;
    };

    void Run(const Pass& pass)
    {
        context_.CSSetConstantBuffers(0, 1, passConstants_.GetAddressOf());
        context_.CSSetConstantBuffers(2, 1, imageSpace_.GetAddressOf());
        context_.CSSetSamplers(0, 1, linear_.GetAddressOf());
        context_.CSSetUnorderedAccessViews(0, static_cast<UINT>(pass.outputs.size()), pass.outputs.data(), nullptr);
        context_.CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
        context_.CSSetShader(pass.shader, nullptr, 0);
        context_.Dispatch((pass.size[0] + 7U) / 8U, (pass.size[1] + 7U) / 8U, 1);
        context_.ClearState();
    }

    void RunGuide(const GuideImages* images, bool halation, const GuideOutputs& outputs)
    {
        ID3D11ShaderResourceView* brackets{};
        if (images != nullptr)
        {
            brackets = images->brackets.srv.Get();
            constexpr std::array<FLOAT, 4> reach{1.5F, 1.5F, 1.5F, 1.5F};
            context_.ClearUnorderedAccessViewFloat(images->brackets.uav.Get(), reach.data());
            constexpr std::array<UINT, 4> none{};
            for (const std::size_t counts : {3U, 4U})
                context_.ClearUnorderedAccessViewUint(images->outputs[counts].uav.Get(), none.data());
        }
        const auto shader = CreateGuideShader(gpu_, options_.frame.pointSpacing, halation);
        Run({shader.Get(), {scene_.srv.Get(), exposure_.srv.Get(), tag_.srv.Get(), brackets}, outputs, blocks_});
    }

    void CreateConstants()
    {
        ImageSpaceConstantsWithFinalAffine game{};
        game.values[1] = {100.0F, 0.0F, 1.0F, 0.0F};
        game.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        imageSpace_ = CreateConstantBuffer(gpu_, game);

        const auto lane = [](const std::array<float, 4>& value) {
            return Float4{value[0], value[1], value[2], 0.0F};
        };
        ToneMapConstants toneMap{
            0U, 1000.0F, kReferenceWhiteNits, kReferenceWhiteNits, kSceneExposure, kReferenceWhiteNits, 0.0F, 0.0F};
        toneMap.halationRedLayer = lane(film_.redLayer);
        toneMap.halationGreenLayer = lane(film_.greenLayer);
        toneMap.halationRedReturn = lane(film_.redReturn);
        toneMap.halationGreenReturn = lane(film_.greenReturn);
        toneMap.pipBoyBrightnessChange = options_.pipBoyBrightness - 1.0F;
        toneMap_ = CreateConstantBuffer(gpu_, toneMap);

        fo4hdr::LocalToneMappingConstants passes{.sceneExposure = kSceneExposure, .highlightExposureEv = 2.0F,
            .shadowExposureEv = 2.0F, .middleGrayScale = 1.0F, .reachBlend = 1.0F, .highlightWeight = 1.0F,
            .region = options_.region, .pipBoyBrightness = options_.pipBoyBrightness};
        std::copy_n(film_.redLayer.begin(), 3, passes.halationRedLayer.begin());
        std::copy_n(film_.greenLayer.begin(), 3, passes.halationGreenLayer.begin());
        passes.halationBlock = options_.frame.pointSpacing;
        passes.halationReadings = ComputeHalationBlur(options_.settings, options_.frame);
        for (std::size_t axis = 0; axis < passes.halationLastPoint.size(); ++axis)
            passes.halationLastPoint[axis] =
                (options_.region[axis] + passes.halationBlock - 1U) / passes.halationBlock;
        passConstants_ = CreateConstantBuffer(gpu_, passes);
    }

    ID3D11Device& gpu_;
    ID3D11DeviceContext& context_;
    RigOptions options_;
    HalationShaderConstants film_;
    ToneMapProgram toneMapA_;
    Extent blocks_{};
    Texture upper_, lower_, source_, light_, rows_, scene_, tag_, exposure_, bloom_;
    Texture output_{CreateSizedTexture(gpu_,
        {kPictureWidth, kPictureHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET})};
    ComPtr<ID3D11Buffer> imageSpace_, toneMap_, passConstants_;
    ComPtr<ID3D11VertexShader> vertex_{CreateVertexShader(gpu_, generated::test::kFullscreenVs)};
    ComPtr<ID3D11SamplerState> point_{CreateClampPointSampler(gpu_)}, linear_{CreateClampLinearSampler(gpu_)};
};

[[nodiscard]] double Exposed(const std::array<float, 4>& layer, const Float4& color)
{
    return static_cast<double>(layer[0]) * color.red + static_cast<double>(layer[1]) * color.green +
        static_cast<double>(layer[2]) * color.blue;
}

// Portra 400 as every tone mapper but spektrafilm takes it, and a cinema film without its
// anti-halation layer: spektrafilm's faintest and strongest halation.
[[nodiscard]] HdrSettings FilmSettings(bool strongest)
{
    HdrSettings settings;
    settings.halation = true;
    if (!strongest) return settings;
    settings.antiHalationLayerRemoved = true;
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    settings.toneMapperParameters.spektrafilm.film = SpektrafilmFilm::kodakVision3_500t;
    return settings;
}

using LayerValues = std::array<std::array<double, 4>, 2>;
// How far outside the light each value was taken, in whole pixels from its first dark one.
constexpr std::array<UINT, 4> kDistances{1, 4, 8, 14};

// What spektrafilm 3bb2c2d2's apply_halation_um adds to its film's red and green layers beside a
// white light of 1 over half the picture.
struct EdgeOracle
{
    HalationGrid frame;
    bool strongest;
    LayerValues added;
};
constexpr std::array<EdgeOracle, 6> kEdges{{
    {{1920U, 3U}, false, {{{0.005316504, 0.002272624, 0.000590884, 8.172773e-05},
        {0.001789802, 0.0007650789, 0.0001989211, 2.751365e-05}}}},
    {{1920U, 3U}, true, {{{0.07381277, 0.02103703, 0.003206976, 0.0003521542},
        {0.02907776, 0.008287314, 0.001263354, 0.0001387274}}}},
    {{2560U, 4U}, false, {{{0.005826382, 0.003213332, 0.0012185, 0.0002524091},
        {0.001961452, 0.001081769, 0.000410208, 8.497354e-05}}}},
    {{2560U, 4U}, true, {{{0.08381489, 0.03678509, 0.009921732, 0.00142051},
        {0.03301799, 0.0144911, 0.003908561, 0.000559595}}}},
    {{3840U, 6U}, false, {{{0.00633898, 0.004402914, 0.002443183, 0.0008700057},
        {0.002134018, 0.001482241, 0.0008224977, 0.0002928875}}}},
    {{3840U, 6U}, true, {{{0.0941749, 0.05714613, 0.02527988, 0.006399463},
        {0.0370992, 0.02251211, 0.009958742, 0.002521}}}},
}};

// The share of its light a layer gets back, which its values above stay under half of.
[[nodiscard]] double Share(bool strongest, std::size_t layer)
{
    constexpr std::array<double, 2> kStrong{0.015, 0.005};
    constexpr std::array<double, 2> kNone{0.30, 0.10};
    const double returned = strongest ? kNone[layer] : kStrong[layer];
    return returned / (1.0 + returned);
}

// The share of a white half picture's light that spektrafilm's formula brings back at a distance in pixels from
// its edge: three bounces of 4, 2 and 1 parts, the later ones spread sqrt(2) and sqrt(3) times as far.
[[nodiscard]] double BouncedBesideEdge(double distance, double firstSpread)
{
    constexpr std::array<double, 3> kParts{4.0, 2.0, 1.0};
    double light{};
    for (std::size_t bounce = 0; bounce < kParts.size(); ++bounce)
        light += kParts[bounce] / 7.0 * 0.5 *
            std::erfc(distance / (firstSpread * std::sqrt(2.0 * static_cast<double>(bounce + 1U))));
    return light;
}

// `added` is what a layer got at one of the distances, over the light it sees. It is spektrafilm's own halation's,
// to 1.3% of the light that comes back. Its fast blur spreads a little further than its formula, which the passes
// follow within 5% of the glow, or a thousandth of that light where the glow is fainter still.
void CheckBesideEdge(const EdgeOracle& oracle, std::size_t layer, std::size_t index, double added)
{
    const double share = Share(oracle.strongest, layer);
    const double error = std::abs(added - oracle.added[layer][index]) / share;
    // The strongest film is a cinema one, whose thinner base spreads the light less.
    const double firstSpread = (oracle.strongest ? 50.0 : 65.0) / 35000.0 * oracle.frame.pictureWidth;
    const double formula = BouncedBesideEdge(kDistances[index] + 0.5, firstSpread);
    const double beside = std::abs(added / share - formula);
    const double allowed = 0.05 * formula + 0.001;
    if (error > 0.013 || beside > allowed)
        std::cerr << "Halation edge at " << oracle.frame.pictureWidth << " wide, layer " << layer << ", "
                  << kDistances[index] << " px: off by " << error << " of the share, " << beside
                  << " from the formula's " << formula << '\n';
    FO4HDR_WARP_CHECK(error <= 0.013 && beside <= allowed);
}

// Both ways across the picture, the film's layers get what they should. The light is colored, so each layer sees
// its own amount of it.
void VerifyHalationEdges(Device& device)
{
    constexpr UINT kEdge = 67;
    constexpr Float4 kLight{2.0F, 1.0F, 0.4F, 0.0F};
    for (const auto& oracle : kEdges)
        for (const bool columns : {false, true})
        {
            Picture picture;
            auto light = kWhole;
            (columns ? light.top : light.left) = kEdge;
            Paint(picture, light, {0.25F + kLight.red, 0.25F + kLight.green, 0.25F + kLight.blue, 1.0F});
            HalationRig rig(device, picture, {FilmSettings(oracle.strongest), oracle.frame});
            const auto pixels = rig.Halated();
            const std::array layers{rig.Film().redLayer, rig.Film().greenLayer};
            for (std::size_t layer = 0; layer < layers.size(); ++layer)
                for (std::size_t index = 0; index < kDistances.size(); ++index)
                {
                    const UINT along = kEdge - 1U - kDistances[index];
                    const auto& pixel = columns ? At(pixels, 60, along) : At(pixels, along, 60);
                    const double added = Exposed(layers[layer], pixel) - 0.25;
                    CheckBesideEdge(oracle, layer, index, added / Exposed(layers[layer], kLight));
                }
        }
}

// The red layer's light of a whole picture.
[[nodiscard]] double TotalLight(const HalationRig& rig, const std::vector<Float4>& pixels)
{
    double total{};
    for (const auto& pixel : pixels) total += Exposed(rig.Film().redLayer, pixel);
    return total;
}

// The brightest light a pixel gives, a hundred times white, as the scene holds it.
constexpr float kBrightestGiven = 100.0F / kExposure;

// A small lamp glows round it and dims by as much, so the picture keeps its light. The values are
// apply_halation_um's red layer for an 8x8 lamp of 1, in kDistances and then inside it. A lamp
// brighter than a pixel may give glows like the brightest that may, so only its glow is checked.
void VerifyHalationLamp(Device& device, float lamp)
{
    constexpr std::array<double, 5> kExpected{0.05970186, 0.02799483, 0.007347722, 0.0008870305, 0.8617971 - 1.0};
    constexpr UINT kLeft = 57, kTop = 54, kSide = 8;
    Picture picture;
    Paint(picture, {kLeft, kTop, kLeft + kSide, kTop + kSide}, {lamp + 0.25F, lamp + 0.25F, lamp + 0.25F, 1.0F});
    HalationRig rig(device, picture, {FilmSettings(true)});
    const auto pixels = rig.Halated();
    const auto added = [&](UINT x) {
        return Exposed(rig.Film().redLayer, At(pixels, x, kTop + 3U)) -
            Exposed(rig.Film().redLayer, At(picture.pixels, x, kTop + 3U));
    };
    const double given = std::min(lamp + 0.25F, kBrightestGiven) - 0.25F;
    const double tolerance = 0.03 * given * Share(true, 0);
    for (std::size_t index = 0; index < kDistances.size(); ++index)
    {
        const double error = std::abs(added(kLeft + kSide - 1U + kDistances[index]) - given * kExpected[index]);
        if (error > tolerance)
            std::cerr << "Halation beside a lamp of " << lamp << ", " << kDistances[index] << " px: off by "
                      << 0.03 * error / tolerance << " of the share\n";
        FO4HDR_WARP_CHECK(error <= tolerance);
    }
    if (given < lamp) return;
    FO4HDR_WARP_CHECK(std::abs(added(kLeft + 3U) - lamp * kExpected.back()) <= tolerance);
    FO4HDR_WARP_CHECK(std::abs(TotalLight(rig, pixels) / TotalLight(rig, picture.pixels) - 1.0) < 1.0e-3);
}

// A lamp that touches the picture's edge, or its corner, gives the picture as much light as it takes from it.
// Where the last guide blocks overhang the picture, as here on the right and at the bottom, a lamp this small
// may miss 8% of that light.
void VerifyHalationAtEdges(Device& device)
{
    constexpr float kLevel = 30.0F;
    constexpr std::array<std::pair<Area, double>, 8> kLamps{{{{0, 50, 3, 53}, 0.01}, {{60, 0, 63, 3}, 0.01},
        {{0, 0, 4, 4}, 0.01}, {{2, 60, 5, 63}, 0.01}, {{128, 50, 131, 53}, 0.08}, {{60, 118, 63, 121}, 0.08},
        {{127, 117, 131, 121}, 0.08}, {{124, 60, 127, 63}, 0.08}}};
    for (const auto& [lamp, tolerance] : kLamps)
    {
        Picture picture;
        Paint(picture, lamp, {kLevel, kLevel, kLevel, 1.0F});
        HalationRig rig(device, picture, {FilmSettings(true)});
        const double returned = (lamp.right - lamp.left) * (lamp.bottom - lamp.top) * (kLevel - 0.25) * Share(true, 0);
        const double change = (TotalLight(rig, rig.Halated()) - TotalLight(rig, picture.pixels)) / returned;
        if (std::abs(change) > tolerance)
            std::cerr << "Halation of a lamp at " << lamp.left << ", " << lamp.top << " is off by " << change
                      << " of the light that comes back\n";
        FO4HDR_WARP_CHECK(std::abs(change) <= tolerance);
    }
}

// The game's glints pass a thousand times white and come and go with every frame. One gives no more glow
// than a pixel at a hundred times white, and up to that the glow follows the light.
void VerifyHalationGlint(Device& device)
{
    const auto glow = [&device](float level) {
        Picture picture;
        Paint(picture, {60, 60, 61, 61}, {level, 0.8F * level, 0.5F * level, 1.0F});
        HalationRig rig(device, picture, {FilmSettings(true)});
        const auto& film = rig.Film().redLayer;
        const double given = Exposed(film, {level, 0.8F * level, 0.5F * level, 1.0F}) - 0.25;
        return std::pair{Exposed(film, At(rig.Halated(), 64, 60)) - 0.25, given};
    };
    const auto [most, mostGiven] = glow(kBrightestGiven);
    const auto [less, lessGiven] = glow(0.5F * kBrightestGiven);
    FO4HDR_WARP_CHECK(std::abs(glow(20000.0F).first / most - 1.0) <= 2.0e-3);
    FO4HDR_WARP_CHECK(less > 0.0 && std::abs(most / less * lessGiven / mostGiven - 1.0) <= 5.0e-3);
}

[[nodiscard]] double LargestDifference(
    const std::vector<Float4>& actual, const std::vector<Float4>& expected, Extent region)
{
    double largest{};
    for (UINT y = 0; y < region[1]; ++y)
        for (UINT x = 0; x < region[0]; ++x)
        {
            const auto& a = At(actual, x, y);
            const auto& b = At(expected, x, y);
            for (const double difference : {a.red - b.red, a.green - b.green, a.blue - b.blue})
                largest = std::max(largest, std::abs(difference));
        }
    return largest;
}

// An even area keeps its color up to the picture's edges, and under dynamic resolution up to the
// drawn region's, whatever the game left past it, also where it is brighter than a pixel may give. The
// light's FP16 stores round it a little.
void VerifyHalationFlat(Device& device)
{
    constexpr std::array<std::pair<UINT, Float4>, 6> kFlats{{{1U, {0.9F, 0.4F, 0.2F, 1.0F}},
        {3U, {0.0F, 0.0F, 1.0F, 1.0F}}, {4U, {1.0F, 0.0F, 0.0F, 1.0F}}, {6U, {0.0F, 1.0F, 0.0F, 1.0F}},
        {8U, {1.0F, 1.0F, 0.0F, 1.0F}}, {4U, {400.0F, 150.0F, 90.0F, 1.0F}}}};
    for (const auto& [block, color] : kFlats)
        for (const Extent region : {Extent{kPictureWidth, kPictureHeight}, Extent{97U, 83U}})
        {
            Picture picture;
            Paint(picture, kWhole, {900.0F, 900.0F, 900.0F, 1.0F});
            Paint(picture, {0, 0, region[0], region[1]}, color);
            HalationRig rig(device, picture, {FilmSettings(true), {block * 640U, block}, region});
            const double brightest = std::max({color.red, color.green, color.blue});
            const double error = LargestDifference(rig.Halated(), picture.pixels, region) / brightest;
            if (error > 5.0e-4)
                std::cerr << "Halation changed a flat picture by " << error << " at block " << block << '\n';
            FO4HDR_WARP_CHECK(error <= 5.0e-4);
        }
}

// A dark room with a lamp smaller than a guide block, a larger one and the Pip-Boy's screen.
[[nodiscard]] Picture DarkRoom()
{
    Picture picture;
    Paint(picture, kWhole, {0.004F, 0.004F, 0.004F, 1.0F});
    Paint(picture, {30, 29, 32, 31}, {2.0F, 1.5F, 1.0F, 1.0F});
    Paint(picture, {90, 30, 101, 41}, {2.0F, 1.5F, 1.0F, 1.0F});
    Paint(picture, {50, 80, 73, 97}, {0.2F, 0.9F, 0.3F, 1.0F}, kPipBoyTag);
    return picture;
}

// The picture with the local gain the tone map gives each pixel. The Pip-Boy's screen gets none.
[[nodiscard]] Picture WithLocalGain(Picture picture, float stops)
{
    for (std::size_t index = 0; index < kPicturePixels; ++index)
    {
        if (picture.tags[index] == kPipBoyTag) continue;
        auto& pixel = picture.pixels[index];
        const double luminance = LocalToneMappingLuminance({pixel.red, pixel.green, pixel.blue});
        const auto gain =
            static_cast<float>(LocalToneMappingPixelGain(luminance * kExposure, {0.0, stops}, CpuConstants{}));
        pixel = {pixel.red * gain, pixel.green * gain, pixel.blue * gain, 1.0F};
    }
    return picture;
}

// Under a local gain the glow is that of the picture the tone map shows. A lamp too bright for a
// lift gives none to its glow, however small it is, and the Pip-Boy's screen takes no gain at all.
void VerifyHalationLocalGain(Device& device, float stops)
{
    const auto picture = DarkRoom();
    const auto shown = WithLocalGain(picture, stops);
    HalationRig gained(device, shown, {FilmSettings(true)});
    const auto expected = gained.Halated();
    HalationRig rig(device, picture, {FilmSettings(true)});
    const std::vector<std::array<float, 2>> fit(std::size_t{rig.Blocks()[0]} * rig.Blocks()[1], {0.0F, stops});
    const D3D11_SUBRESOURCE_DATA data{fit.data(), rig.Blocks()[0] * sizeof(fit[0]), 0};
    const auto coefficients = CreateSizedTexture(*device.device.Get(),
        {rig.Blocks()[0], rig.Blocks()[1], DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    rig.Guide();
    rig.Blur(coefficients.srv.Get());
    const auto drawn = rig.Draw(coefficients.srv.Get());
    // Beside the small lamp, the large one and the screen.
    constexpr std::array<std::array<UINT, 2>, 3> kBeside{{{35, 30}, {104, 35}, {76, 88}}};
    for (const auto& [x, y] : kBeside)
    {
        const double dark = Exposed(rig.Film().redLayer, At(shown.pixels, x, y));
        const double glow = Exposed(rig.Film().redLayer, At(expected, x, y)) - dark;
        const double error = std::abs(Exposed(rig.Film().redLayer, At(drawn, x, y)) - dark - glow);
        if (error > 0.06 * glow)
            std::cerr << "Halation under a gain of " << stops << " EV is off by " << error / glow << " at " << x << ", "
                      << y << '\n';
        FO4HDR_WARP_CHECK(glow > 0.2 * dark && error <= 0.06 * glow);
    }
}

// Light from the Pip-Boy's screen, which the tone map shows unexposed, counts as bright as it is
// shown, Pip-Boy Brightness included.
void VerifyHalationPipBoy(Device& device)
{
    constexpr Area kLamp{60, 50, 70, 60};
    Picture picture;
    Paint(picture, kLamp, {8.0F, 6.0F, 4.0F, 1.0F});
    HalationRig rig(device, picture, {FilmSettings(true)});
    const auto plain = rig.Halated();
    auto screen = picture;
    Paint(screen, kLamp, {8.0F * kExposure, 6.0F * kExposure, 4.0F * kExposure, 1.0F}, kPipBoyTag);
    HalationRig tagged(device, screen, {FilmSettings(true)});
    const auto glow = tagged.Halated();
    FO4HDR_WARP_CHECK(std::abs(At(glow, 74, 55).red - At(plain, 74, 55).red) <= 1.0e-3F);
    FO4HDR_WARP_CHECK(At(plain, 74, 55).red > 0.35F);
    // The screen itself draws as it is.
    FO4HDR_WARP_CHECK(std::abs(At(glow, 65, 55).red - 8.0F) <= 1.0e-3F);
    auto dim = picture;
    Paint(dim, kLamp, {4.0F * kExposure, 3.0F * kExposure, 2.0F * kExposure, 1.0F}, kPipBoyTag);
    RigOptions doubled{FilmSettings(true)};
    doubled.pipBoyBrightness = 2.0F;
    HalationRig brightened(device, dim, doubled);
    const auto same = [](const Float4& first, const Float4& second) {
        return first.red == second.red && first.green == second.green && first.blue == second.blue;
    };
    FO4HDR_WARP_CHECK(std::ranges::equal(brightened.Halated(), glow, same));
}

[[nodiscard]] bool SameTexels(Device& device, const Texture& first, const Texture& second)
{
    D3D11_TEXTURE2D_DESC description{};
    first.texture->GetDesc(&description);
    const Extent size{description.Width, description.Height};
    auto& context = *device.context.Get();
    const auto same = [&]<class Texel>(Texel) {
        return ReadTexels<Texel>(context, first.texture.Get(), size) ==
            ReadTexels<Texel>(context, second.texture.Get(), size);
    };
    if (description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) return same(std::array<std::uint16_t, 4>{});
    return same(std::uint32_t{});
}

constexpr std::size_t kNotANumber = kPictureWidth * 20U + 31U;
constexpr std::size_t kInfinite = kPictureWidth * 21U + 90U;

// Pixels that differ from each of their neighbors, some of them the Pip-Boy's, with a NaN, an
// infinite and a negative one.
[[nodiscard]] Picture RoughPicture()
{
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    Picture picture;
    for (std::size_t index = 0; index < kPicturePixels; ++index)
    {
        const auto value = 0.002F * static_cast<float>((index * 7919U) % 4001U);
        picture.pixels[index] = {value, value * 0.7F, value * 0.4F, 1.0F};
        if (index % 53U == 0U) picture.tags[index] = kPipBoyTag;
    }
    picture.pixels[kNotANumber] = {kNaN, 0.5F, 0.5F, 1.0F};
    picture.pixels[kInfinite] = {kInfinity, kInfinity, kInfinity, 1.0F};
    picture.pixels[kPictureWidth * 60U + 7U] = {-3.0F, -2.0F, -1.0F, 1.0F};
    return picture;
}

// At every block side the guide pass with Halation writes Local Tone Mapping's guide bit for bit,
// so its switch changes nothing there. The NaN and the infinite pixel give as much light as black.
void VerifyHalationGuide(Device& device)
{
    const auto picture = RoughPicture();
    auto blackened = picture;
    blackened.pixels[kNotANumber] = blackened.pixels[kInfinite] = {0.0F, 0.0F, 0.0F, 1.0F};
    auto& gpu = *device.device.Get();
    for (UINT block = 1; block <= kLocalToneMappingMaximumBlock; ++block)
    {
        HalationRig rig(device, picture, {FilmSettings(true), {block * 640U, block}, {117U, 101U}});
        const GuideImages plain(gpu, rig.Blocks());
        const GuideImages with(gpu, rig.Blocks());
        rig.PlainGuide(plain);
        rig.Guide(&with);
        for (std::size_t image = 0; image < plain.outputs.size(); ++image)
            FO4HDR_WARP_CHECK(SameTexels(device, plain.outputs[image], with.outputs[image]));
        rig.Blur();
        HalationRig black(device, blackened, {FilmSettings(true), {block * 640U, block}, {117U, 101U}});
        black.Guide();
        black.Blur();
        FO4HDR_WARP_CHECK(rig.Light() == black.Light());
    }
}

// Every tone map adds the glow tone map A adds: each draws the scene with it as it draws tone map
// A's finished scene without it.
void VerifyHalationPrograms(Device& device)
{
    Picture picture;
    for (const auto& lamp : {Area{0, 0, 23, 19}, Area{60, 38, 71, 90}, Area{100, 95, 131, 121}})
        Paint(picture, lamp, {6.0F, 3.0F, 1.0F, 1.0F});
    HalationRig rig(device, picture, {FilmSettings(true)});
    const auto finished = rig.CreateScene(rig.Halated());
    auto& gpu = *device.device.Get();
    const std::array programs{ToneMapProgram{"ToneMapB", CreatePixelShader(gpu, generated::kToneMapB)},
        ToneMapProgram{"ToneMapNewA", CreatePixelShader(gpu, generated::kToneMapNewA), true},
        ToneMapProgram{"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB), true},
        ToneMapProgram{"ToneMapASdr", CreatePixelShader(gpu, generated::kToneMapASdr)},
        ToneMapProgram{"ToneMapBSdr", CreatePixelShader(gpu, generated::kToneMapBSdr)},
        ToneMapProgram{"ToneMapNewASdr", CreatePixelShader(gpu, generated::kToneMapNewASdr), true},
        ToneMapProgram{"ToneMapNewBSdr", CreatePixelShader(gpu, generated::kToneMapNewBSdr), true}};
    for (const auto& program : programs)
    {
        const auto drawn = rig.DrawWith(program, rig.Scene(), rig.LightView());
        const auto expected = rig.DrawWith(program, finished, nullptr);
        const auto without = rig.DrawWith(program, rig.Scene(), nullptr);
        constexpr Extent whole{kPictureWidth, kPictureHeight};
        const double error = LargestDifference(drawn, expected, whole);
        if (error > 1.0e-4) std::cerr << "Halation in " << program.name << " is off by " << error << '\n';
        FO4HDR_WARP_CHECK(error <= 1.0e-4);
        FO4HDR_WARP_CHECK(LargestDifference(drawn, without, whole) > 0.01);
    }
}

}  // namespace

void VerifyHalation(Device& device)
{
    VerifyHalationEdges(device);
    for (const float lamp : {10.0F, 50000.0F}) VerifyHalationLamp(device, lamp);
    VerifyHalationAtEdges(device);
    VerifyHalationGlint(device);
    VerifyHalationFlat(device);
    for (const float stops : {1.7F, -1.0F}) VerifyHalationLocalGain(device, stops);
    VerifyHalationPipBoy(device);
    VerifyHalationGuide(device);
    VerifyHalationPrograms(device);
}

}  // namespace fo4hdr::tests::gpu
