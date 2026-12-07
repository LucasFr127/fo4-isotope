// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "OperatorLutLattice.hpp"
#include "ShaderTestSuite.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"
#include "FO4Isotope/output/PerHue.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderReference.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kBenchmarkWidth = 2560;
constexpr UINT kBenchmarkHeight = 1440;
constexpr UINT kSamples = 64;
constexpr float kBenchmarkPeak = 1000.0F;

// Hue across, fourteen stops of brightness down and saturation cycling every 32
// rows, so the controls' branches and masks take both sides.
[[nodiscard]] std::vector<std::array<std::uint16_t, 4>> BenchmarkScene()
{
    std::vector<std::array<std::uint16_t, 4>> pixels(
        std::size_t{kBenchmarkWidth} * kBenchmarkHeight);
    for (UINT y = 0; y < kBenchmarkHeight; ++y)
    {
        const float value = std::exp2(4.0F - 14.0F * static_cast<float>(y) / kBenchmarkHeight);
        const float saturation = static_cast<float>(y % 32) / 31.0F;
        for (UINT x = 0; x < kBenchmarkWidth; ++x)
        {
            const float hue = 6.0F * static_cast<float>(x) / kBenchmarkWidth;
            // HSV to RGB: n is 5, 3 and 1 for red, green and blue.
            const auto channel = [&](float n) {
                const float k = std::fmod(n + hue, 6.0F);
                return FloatToBinary16(
                    value * (1.0F - saturation * std::clamp(std::min(k, 4.0F - k), 0.0F, 1.0F)));
            };
            pixels[std::size_t{y} * kBenchmarkWidth + x] = {
                channel(5.0F), channel(3.0F), channel(1.0F), FloatToBinary16(1.0F)};
        }
    }
    return pixels;
}

// A 16^3 identity in the game's own LUT format.
[[nodiscard]] Texture3D GameFormatLut(ID3D11Device& device)
{
    constexpr UINT size = 16;
    std::array<std::uint32_t, size * size * size> texels{};
    for (UINT index = 0; index < texels.size(); ++index)
    {
        const UINT red = index % size;
        const UINT green = index / size % size;
        const UINT blue = index / (size * size);
        texels[index] = red * 17U | green * 17U << 8U | blue * 17U << 16U | 0xFF000000U;
    }
    D3D11_TEXTURE3D_DESC description{};
    description.Width = size;
    description.Height = size;
    description.Depth = size;
    description.MipLevels = 1;
    description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{texels.data(), size * 4, size * size * 4};
    Texture3D result;
    CheckHresult(device.CreateTexture3D(&description, &data, &result.texture),
        "Create benchmark game LUT");
    CheckHresult(device.CreateShaderResourceView(result.texture.Get(), nullptr, &result.srv),
        "Create benchmark game LUT view");
    return result;
}

// GT7 at 1000 nits with the game's grade, as the defaults run the pass.
[[nodiscard]] ToneMapConstants DefaultGradeConstants()
{
    constexpr auto algorithm = fo4hdr::ProductionToneMapperAlgorithm::gt7;
    return {ProductionMode(TestedToneMapper::gt7), kBenchmarkPeak, kReferenceWhiteNits,
        kReferenceWhiteNits, 1.0F, kReferenceWhiteNits,
        static_cast<float>(fo4hdr::OperatorLutInputShaperMinimum(algorithm, kBenchmarkPeak)),
        static_cast<float>(fo4hdr::OperatorLutInputShaperMaximum(algorithm, kBenchmarkPeak))};
}

// Per Hue with three adjusted colors, the narrowest Hue Range and both masks.
void AddPerHue(ToneMapConstants& settings)
{
    fo4hdr::PerHueSettings perHue{};
    perHue.enabled = true;
    perHue.hueRangePercent = 0.0;
    perHue.saturationMask = 40.0;
    perHue.valueMask = -30.0;
    perHue.regions[0] = {6.0, 120.0, 20.0};
    perHue.regions[3] = {-4.0, 90.0, -15.0};
    perHue.regions[5] = {5.0, 110.0, 10.0};
    fo4hdr::PerHuePrepared prepared{};
    if (!fo4hdr::PreparePerHue(perHue, prepared))
        throw std::runtime_error("Per Hue benchmark settings were rejected");
    SetPerHueLanes(settings, prepared);
}

// Every image control on at once, with Perceptual saturation, the heaviest method,
// Contrast per channel after the range contrasts, and Split Tone's and Density's
// Preserve Luminance in the last lanes of the highlight gain and Power. Slope's last
// lane holds Shadow Saturation at 125%.
[[nodiscard]] ToneMapConstants AllControlsConstants()
{
    auto settings = DefaultGradeConstants();
    settings.colorBalanceSlope = {1.05F, 1.0F, 0.95F, 0.25F};
    settings.colorBalanceOffset = {0.002F, 0.0F, -0.002F, 1.0F};
    settings.colorBalancePower = {1.1F, 1.0F, 0.9F, 1.0F};
    settings.shadowsEv = 0.3F;
    settings.highlightsEv = -0.3F;
    settings.contrastSlope = 1.15F;
    settings.shadowContrastSlope = 1.3F;
    settings.highlightContrastSlope = 0.85F;
    settings.contrastPivot = 0.25F;
    settings.blacksStrength = 0.2F;
    settings.saturationMethod = 1U;
    settings.saturation = 1.2F;
    settings.highlightSaturation = 0.8F;
    settings.colorBoost = 0.5F;
    settings.densityExponent = 1.5F;
    settings.densityRange = 0.5F;
    settings.splitToneShadowGain = {0.95F, 1.0F, 1.12F, 0.0F};
    settings.splitToneHighlightGain = {1.08F, 1.0F, 0.88F, 1.0F};
    settings.colorAdaptationRow0 = {1.02F, -0.01F, -0.01F, 0.0F};
    settings.colorAdaptationRow2 = {-0.01F, -0.01F, 0.98F, 0.0F};
    AddPerHue(settings);
    return settings;
}

// Times both arms back to back in every sample, alternating which goes first,
// inside one disjoint query.
class PairedGpuTiming
{
public:
    explicit PairedGpuTiming(Device& device) : context_(*device.context.Get())
    {
        const D3D11_QUERY_DESC disjoint{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        const D3D11_QUERY_DESC timestamp{D3D11_QUERY_TIMESTAMP, 0};
        CheckHresult(device.device->CreateQuery(&disjoint, &disjoint_), "Create grade disjoint query");
        for (auto& query : queries_)
            CheckHresult(device.device->CreateQuery(&timestamp, &query), "Create grade timestamp");
    }

    template <class Draw>
    void Measure(const Draw& draw)
    {
        for (UINT warmup = 0; warmup < 16; ++warmup)
        {
            draw(0U);
            draw(1U);
        }
        context_.Begin(disjoint_.Get());
        for (UINT sample = 0; sample < kSamples; ++sample)
            for (UINT order = 0; order < 2; ++order)
            {
                const UINT arm = (sample + order) % 2;
                context_.End(queries_[Slot(sample, arm)].Get());
                draw(arm);
                context_.End(queries_[Slot(sample, arm) + 1].Get());
            }
        context_.End(disjoint_.Get());
        context_.Flush();
        Collect();
    }

    // The arm's median and 95th-percentile GPU time in milliseconds.
    [[nodiscard]] std::array<double, 2> Percentiles(UINT arm) const
    {
        auto sorted = milliseconds_[arm];
        std::ranges::sort(sorted);
        return {(sorted[kSamples / 2 - 1] + sorted[kSamples / 2]) * 0.5,
            sorted[kSamples * 95 / 100]};
    }

private:
    [[nodiscard]] static UINT Slot(UINT sample, UINT arm) noexcept { return sample * 4 + arm * 2; }

    void Read(ID3D11Query* query, void* data, UINT bytes,
        std::chrono::steady_clock::time_point deadline) const
    {
        HRESULT status{};
        // Without a swap chain, Flush alone may leave the work queued; GetData flushes.
        while ((status = context_.GetData(query, data, bytes, 0)) == S_FALSE)
        {
            if (std::chrono::steady_clock::now() >= deadline)
                throw std::runtime_error("Grade timestamp query timed out");
            Sleep(1);
        }
        CheckHresult(status, "Read grade timestamp query");
    }

    void Collect()
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        Read(disjoint_.Get(), &timing, sizeof(timing), deadline);
        if (timing.Disjoint || timing.Frequency == 0)
            throw std::runtime_error("Grade timestamps were disjoint");
        for (UINT sample = 0; sample < kSamples; ++sample)
            for (UINT arm = 0; arm < 2; ++arm)
            {
                UINT64 start{};
                UINT64 end{};
                Read(queries_[Slot(sample, arm)].Get(), &start, sizeof(start), deadline);
                Read(queries_[Slot(sample, arm) + 1].Get(), &end, sizeof(end), deadline);
                milliseconds_[arm][sample] =
                    static_cast<double>(end - start) * 1000.0 / static_cast<double>(timing.Frequency);
            }
    }

    ID3D11DeviceContext& context_;
    ComPtr<ID3D11Query> disjoint_;
    std::array<ComPtr<ID3D11Query>, kSamples * 4> queries_;
    std::array<std::array<double, kSamples>, 2> milliseconds_{};
};

// One timed arm: its b13 settings and the operator table it binds at t7, none for
// sigmoid, which reads no table.
struct GradeArm
{
    ComPtr<ID3D11Buffer> constants;
    ID3D11ShaderResourceView* operatorLut{};
};

// Each arm's p50 and p95 GPU milliseconds, timed alternately over the bound pass.
[[nodiscard]] std::array<std::array<double, 2>, 2> MeasureArms(Device& device, const std::array<GradeArm, 2>& arms)
{
    auto& context = *device.context.Get();
    PairedGpuTiming timing(device);
    timing.Measure([&](UINT arm) {
        ID3D11Buffer* constants = arms[arm].constants.Get();
        ID3D11ShaderResourceView* table = arms[arm].operatorLut;
        context.PSSetConstantBuffers(13, 1, &constants);
        context.PSSetShaderResources(7, 1, &table);
        context.Draw(3, 0);
    });
    return {timing.Percentiles(0), timing.Percentiles(1)};
}

// Defaults otherwise, the harness filling the mode's shaper, sigmoid or flim lanes.
[[nodiscard]] ToneMapConstants ModeConstants(TestedToneMapper toneMapper)
{
    return {ProductionMode(toneMapper), kBenchmarkPeak, kReferenceWhiteNits, kReferenceWhiteNits, 1.0F,
        kReferenceWhiteNits};
}

// Sigmoid's RGB Ratio lanes, which the harness does not fill.
[[nodiscard]] ComPtr<ID3D11Buffer> SigmoidRgbRatioConstants(ID3D11Device& device)
{
    ToneMapperParameters parameters{};
    parameters.sigmoid.colorProcessing = SigmoidColorProcessing::rgbRatio;
    const auto sigmoid = ComputeSigmoidShaderConstants(kBenchmarkPeak, parameters);
    if (!sigmoid) throw std::runtime_error("Sigmoid benchmark settings were rejected");
    auto settings = ModeConstants(TestedToneMapper::sigmoid);
    SetSigmoidLanes(settings, *sigmoid);
    return CreateConstantBuffer<ToneMapConstants>(device, settings);
}

void ReportGradeTiming(const std::array<std::array<double, 2>, 2>& arms)
{
    const auto& [defaults, allOn] = arms;
    std::cout << "Creative grade 2560x1440, GT7 at 1000 nits, game grade on: defaults GPU p50/p95 ms="
              << defaults[0] << '/' << defaults[1] << ", every image control and Per Hue on p50/p95 ms="
              << allOn[0] << '/' << allOn[1] << ", median difference ms=" << allOn[0] - defaults[0]
              << '\n';
}

void ReportOperatorTiming(
    const char* comparison, const char* perPixel, const std::array<std::array<double, 2>, 2>& arms)
{
    const auto& [table, pixel] = arms;
    std::cout << "Operator in the creative grade, 2560x1440 at 1000 nits, game grade on, " << comparison
              << ": table GPU p50/p95 ms=" << table[0] << '/' << table[1] << ", " << perPixel
              << " per pixel p50/p95 ms=" << pixel[0] << '/' << pixel[1]
              << ", median difference ms=" << pixel[0] - table[0] << '\n';
}

// Sigmoid per pixel against a table of the size its own would take as a table:
// ACES 2.0's 64^3 for Per Channel and an ACES 2.0 table at 96^3 for RGB Ratio;
// flim against AgX's 36^3 table, the size a table of its defaults would take.
void MeasureOperators(Device& device)
{
    auto& gpu = *device.device.Get();
    using enum fo4hdr::ProductionToneMapperAlgorithm;
    const auto aces2Table = CreateOperatorLut(gpu, aces2, kBenchmarkPeak);
    const auto rgbRatioSizedTable = CreateOperatorLut(
        gpu, BuildOperatorLutAtEdge({.algorithm = aces2, .displayPeakNits = kBenchmarkPeak, .edge = 96}));
    const auto aces2Constants = CreateConstantBuffer(gpu, ModeConstants(TestedToneMapper::aces2));
    ReportOperatorTiming("ACES 2.0 64^3 table vs sigmoid Per Channel", "sigmoid",
        MeasureArms(device, {GradeArm{aces2Constants, aces2Table.srv.Get()},
                                GradeArm{CreateConstantBuffer(gpu, ModeConstants(TestedToneMapper::sigmoid))}}));
    ReportOperatorTiming("ACES 2.0 table at 96^3 vs sigmoid RGB Ratio", "sigmoid",
        MeasureArms(device, {GradeArm{aces2Constants, rgbRatioSizedTable.srv.Get()},
                                GradeArm{SigmoidRgbRatioConstants(gpu)}}));
    const auto agxTable = CreateOperatorLut(gpu, agX, kBenchmarkPeak);
    const auto agxConstants = CreateConstantBuffer(gpu, ModeConstants(TestedToneMapper::agX));
    ReportOperatorTiming("AgX 36^3 table vs flim", "flim",
        MeasureArms(device, {GradeArm{agxConstants, agxTable.srv.Get()},
                                GradeArm{CreateConstantBuffer(gpu, ModeConstants(TestedToneMapper::flim))}}));
}

}  // namespace

void BenchmarkCreativeGrade(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto pixels = BenchmarkScene();
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), kBenchmarkWidth * 8, 0};
    const auto scene = CreateSizedTexture(gpu, {kBenchmarkWidth, kBenchmarkHeight,
        DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    const auto target = CreateSizedTexture(gpu, {kBenchmarkWidth, kBenchmarkHeight,
        DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET});
    const auto gameLut = GameFormatLut(gpu);
    const auto operatorLut =
        CreateOperatorLut(gpu, fo4hdr::ProductionToneMapperAlgorithm::gt7, kBenchmarkPeak);
    const auto lutSampler = CreateClampLinearSampler(gpu);
    const auto sceneSampler = CreateClampPointSampler(gpu);
    const auto vertexShader = CreateVertexShader(gpu, fo4hdr::generated::test::kFullscreenVs);
    const auto shader = CreatePixelShader(gpu, fo4hdr::generated::kCreativeGradeLut);
    // Four blended looks, as a weather transition draws them.
    LutConstants lutValues{};
    lutValues.values[1] = {0.4F, 0.3F, 0.2F, 0.1F};
    const auto lutConstants = CreateConstantBuffer(gpu, lutValues);
    const std::array<ID3D11ShaderResourceView*, 9> resources{scene.srv.Get(), nullptr, nullptr,
        gameLut.srv.Get(), gameLut.srv.Get(), gameLut.srv.Get(), gameLut.srv.Get(),
        operatorLut.srv.Get(), nullptr};
    const std::array<ID3D11SamplerState*, 8> samplers{sceneSampler.Get(), nullptr, nullptr,
        lutSampler.Get(), lutSampler.Get(), lutSampler.Get(), lutSampler.Get(), lutSampler.Get()};
    // The harness's fullscreen draw unbinds after itself, so the pass binds here once.
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kBenchmarkWidth),
        static_cast<float>(kBenchmarkHeight), 0.0F, 1.0F};
    ID3D11Buffer* gameLutConstants = lutConstants.Get();
    ID3D11RenderTargetView* output = target.rtv.Get();
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.RSSetViewports(1, &viewport);
    context.VSSetShader(vertexShader.Get(), nullptr, 0);
    context.PSSetShader(shader.Get(), nullptr, 0);
    context.PSSetConstantBuffers(2, 1, &gameLutConstants);
    context.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
    context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
    context.OMSetRenderTargets(1, &output, nullptr);
    ReportGradeTiming(MeasureArms(device, {GradeArm{CreateConstantBuffer(gpu, DefaultGradeConstants()),
                                               operatorLut.srv.Get()},
                                              GradeArm{CreateConstantBuffer(gpu, AllControlsConstants()),
                                                  operatorLut.srv.Get()}}));
    MeasureOperators(device);
    std::cout << "Shipping CreativeGradeLut, identical synthetic scene and four blended 16^3 RGBA8 "
                 "identity game LUTs; 16 warmups/64 alternating samples. Excludes the rest of the "
                 "frame; no game FPS claim.\n";
    context.ClearState();
}

}  // namespace fo4hdr::tests::gpu
