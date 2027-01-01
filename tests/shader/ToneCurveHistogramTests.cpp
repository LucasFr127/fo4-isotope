// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "ToneCurveLanes.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "FrameTrace.hpp"
#include "HostedPresentation.hpp"
#include "passes/ToneCurveHistogramPass.hpp"
#include "reference/ToneCurveReference.hpp"
#include "VanillaSettings.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <type_traits>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

enum class Output : std::uint8_t
{
    hdr,
    hosted,
    sdr
};

// High enough that only strips of SDR's picture are counted.
constexpr Extent kPicture{96U, 400U};
constexpr Extent kGraph{256U, 128U};
constexpr float kHostWhite{150.0F};
// A dark gray, a dull red and a bright blue, side by side.
constexpr std::array kBands{
    Float4{0.04F, 0.04F, 0.04F, 1.0F}, Float4{0.5F, 0.2F, 0.08F, 1.0F}, Float4{1.0F, 1.6F, 3.0F, 1.0F}};
using Light = std::array<double, 3>;
using Bands = std::array<Light, kBands.size()>;
using HalfTexel = std::array<std::uint16_t, 4>;

// One channel of R11G11B10, which has five bits of exponent over the others.
[[nodiscard]] double PackedChannel(std::uint32_t code, int bits)
{
    const int exponent = static_cast<int>(code >> bits);
    const double fraction = std::ldexp(static_cast<double>(code & ((1U << bits) - 1U)), -bits);
    return exponent == 0 ? std::ldexp(fraction, -14) : std::ldexp(1.0 + fraction, exponent - 15);
}

// BT.709 light over white, as SDR's target, a host's and our own HDR one hold it.
[[nodiscard]] Light SdrLight(std::uint32_t texel)
{
    return {PackedChannel(texel & 0x7FFU, 6), PackedChannel(texel >> 11U & 0x7FFU, 6), PackedChannel(texel >> 22U, 5)};
}

[[nodiscard]] Light HostedLight(const HalfTexel& texel)
{
    const auto light = [](std::uint16_t code) {
        return std::pow(std::max<double>(Binary16ToFloat(code), 0.0), 2.2) * kHostWhite / kSceneReferenceWhiteNits;
    };
    return {light(texel[0]), light(texel[1]), light(texel[2])};
}

[[nodiscard]] Light HdrLight(const HalfTexel& texel)
{
    const double white = g_replacements.configurationKey.uiTransportWhiteNits / kSceneReferenceWhiteNits;
    const auto narrow = ConvertBt2020ToBt709({Binary16ToFloat(texel[0]) * white, Binary16ToFloat(texel[1]) * white,
        Binary16ToFloat(texel[2]) * white});
    return {narrow.red, narrow.green, narrow.blue};
}

// The draw that holds the curve in a hooked context: HDR's or hosted HDR's LUT pass, or SDR's tone map.
struct HistogramFixture : SharedPresentationContextFixture
{
    Output output;
    Texture scene, black, level, target;
    Texture3D look;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11Buffer> weights, imageSpace, sentinel;
    ComPtr<ID3D11SamplerState> point;
    static constexpr D3D11_RECT kScissor{1, 2, 90, 380};

    HistogramFixture(Device& source, Output mode) : SharedPresentationContextFixture(source), output(mode)
    {
        BindHud();
        PluginConfiguration configuration{};
        configuration.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
        configuration.colorProcessing.gamutExpansionPercent = 0.0;
        configuration.sdrSettings = VanillaSdrSettings();
        InitializeLiveSettings(configuration);
        g_presentation.width = kPicture[0];
        g_presentation.height = kPicture[1];
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        auto& gpu = *device.device.Get();
        if (mode == Output::sdr)
        {
            SetSdrModeActive(true);
            FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(&gpu));
        }
        else if (mode == Output::hosted)
        {
            g_configuration.productionRequested = false;
            g_hostedState.matches = true;
            g_hostedState.paperWhiteNits = kHostWhite;
            g_hostedHdrActive = true;
            FO4HDR_WARP_CHECK(BuildHostedReplacementShaders(&gpu));
        }
        else FO4HDR_WARP_CHECK(BuildReplacementShaders(&gpu));
        CreateInputs(gpu);
    }
    ~HistogramFixture()
    {
        // The request of a page that was shown here lasts for another second.
        for (int frame = 0; frame < 60; ++frame) CommitToneCurveHistogramAtEndPresent(nullptr);
        ResetShaderRegistry();
        SetSdrModeActive(false);
        g_hostedHdrActive = false;
        g_hostedState.matches = false;
        g_hostedState.paperWhiteNits = 0.0F;
    }
    HistogramFixture(const HistogramFixture&) = delete;
    HistogramFixture& operator=(const HistogramFixture&) = delete;

    // Makes a scene of these columns.
    template <class ColorOf>
    void Fill(const ColorOf& colorOf)
    {
        std::vector<Float4> pixels;
        for (UINT texel = 0; texel < kPicture[0] * kPicture[1]; ++texel) pixels.push_back(colorOf(texel % kPicture[0]));
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), kPicture[0] * static_cast<UINT>(sizeof(Float4)), 0};
        scene = CreateSizedTexture(*device.device.Get(),
            {kPicture[0], kPicture[1], DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    void CreateInputs(ID3D11Device& gpu)
    {
        Fill([](UINT column) { return kBands[column * kBands.size() / kPicture[0]]; });
        const auto flat = [&gpu](const Float4& value) {
            const D3D11_SUBRESOURCE_DATA texel{&value, sizeof(value), 0};
            return CreateSizedTexture(gpu, {1U, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texel});
        };
        black = flat({});
        level = flat({0.499F, 0.0F, 0.0F, 1.0F});
        target = CreateSizedTexture(gpu, {kPicture[0], kPicture[1],
            output == Output::sdr ? DXGI_FORMAT_R11G11B10_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE});
        look = CreateIdentityLut(gpu);
        vertexShader = CreateVertexShader(gpu, generated::test::kFullscreenVs);
        LutConstants mix{};
        mix.values[1].red = 1.0F;
        weights = CreateConstantBuffer(gpu, mix);
        // The game's own filter and exposure at values that change nothing.
        ImageSpaceConstants game{};
        game.values[1] = {4.0F, 0.25F, 0.5F, 0.02F};
        game.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        game.values[4] = {1.0F, 1.0F, 1.0F, 1.0F};
        imageSpace = CreateConstantBuffer(gpu, game);
        sentinel = CreateConstantBuffer(gpu, std::array<Float4, 4>{});
        point = CreateClampPointSampler(gpu);
    }

    void EndPresent() { CommitToneCurveHistogramAtEndPresent(device.device.Get()); }

    // Whether the game's shader for the draw gives way to ours.
    [[nodiscard]] bool Bind()
    {
        return Bind(output == Output::sdr ? RenoDxShaderPass::toneMapA : RenoDxShaderPass::lut);
    }

    // toneMapped: whether the frame's tone map has drawn, without which the game's shader draws HDR's LUT pass.
    [[nodiscard]] bool Bind(RenoDxShaderPass pass, bool toneMapped = true)
    {
        ResetShaderRegistry();
        ++g_frame;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
        const bool sdr = output == Output::sdr;
        if (!sdr && toneMapped) g_heartbeat.Observe(RenoDxShaderPass::toneMapA);
        auto& context = *device.context.Get();
        auto* shader = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &shader);
        context.OMSetRenderTargets(1, target.rtv.GetAddressOf(), nullptr);
        const D3D11_VIEWPORT viewport{
            0.0F, 0.0F, static_cast<float>(kPicture[0]), static_cast<float>(kPicture[1]), 0.0F, 1.0F};
        context.RSSetViewports(1, &viewport);
        context.RSSetScissorRects(1, &kScissor);
        context.VSSetShader(vertexShader.Get(), nullptr, 0);
        context.PSSetShader(shader, nullptr, 0);
        std::array<ID3D11SamplerState*, 7> samplers{};
        samplers.fill(point.Get());
        context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        auto* const cube = look.srv.Get();
        const auto inputs = sdr ? std::array<ID3D11ShaderResourceView*, 7>{black.srv.Get(), scene.srv.Get(),
            level.srv.Get(), black.srv.Get()} :
            std::array<ID3D11ShaderResourceView*, 7>{scene.srv.Get(), nullptr, nullptr, cube, cube, cube, cube};
        context.PSSetShaderResources(0, static_cast<UINT>(inputs.size()), inputs.data());
        context.PSSetConstantBuffers(2, 1, (sdr ? imageSpace : weights).GetAddressOf());
        context.PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, sentinel.GetAddressOf());
        context.CSSetConstantBuffers(0, 1, sentinel.GetAddressOf());
        context.CSSetShaderResources(1, 1, level.srv.GetAddressOf());
        return record->currentReplacementActive;
    }

    void Draw()
    {
        FO4HDR_WARP_CHECK(Bind());
        device.context->Draw(3, 0);
    }

    // The game finds everything as it left it after a draw that was measured.
    void CheckDrawKeepsState()
    {
        FO4HDR_WARP_CHECK(Bind());
        auto& context = *device.context.Get();
        ComPtr<ID3D11RasterizerState> rasterizer, rasterizerAfter;
        context.RSGetState(&rasterizer);
        context.Draw(3, 0);
        ComPtr<ID3D11RenderTargetView> bound;
        context.OMGetRenderTargets(1, &bound, nullptr);
        FO4HDR_WARP_CHECK(bound.Get() == target.rtv.Get());
        ComPtr<ID3D11Buffer> pixel, compute;
        context.PSGetConstantBuffers(kProductionOperatorConstantSlot, 1, &pixel);
        context.CSGetConstantBuffers(0, 1, &compute);
        FO4HDR_WARP_CHECK(pixel == sentinel);
        FO4HDR_WARP_CHECK(compute == sentinel);
        ComPtr<ID3D11ShaderResourceView> second;
        context.CSGetShaderResources(1, 1, &second);
        FO4HDR_WARP_CHECK(second.Get() == level.srv.Get());
        context.RSGetState(&rasterizerAfter);
        FO4HDR_WARP_CHECK(rasterizer == rasterizerAfter);
        D3D11_VIEWPORT viewport{};
        D3D11_RECT scissor{};
        UINT viewports{1}, scissors{1};
        context.RSGetViewports(&viewports, &viewport);
        context.RSGetScissorRects(&scissors, &scissor);
        FO4HDR_WARP_CHECK(viewport.Width == static_cast<float>(kPicture[0]));
        FO4HDR_WARP_CHECK(viewport.Height == static_cast<float>(kPicture[1]));
        FO4HDR_WARP_CHECK(scissor == kScissor);
    }

    // The whole picture on the screen, whatever a texel of it means.
    [[nodiscard]] std::vector<std::uint32_t> Picture()
    {
        const UINT words = output == Output::sdr ? 1U : 2U;
        return ReadTexels<std::uint32_t>(
            *device.context.Get(), target.texture.Get(), {words * kPicture[0], kPicture[1]});
    }

    template <class Texel>
    [[nodiscard]] Bands MiddleOfBands(Light (*light)(Texel))
    {
        const auto texels =
            ReadTexels<std::remove_cvref_t<Texel>>(*device.context.Get(), target.texture.Get(), kPicture);
        Bands bands{};
        for (std::size_t band = 0; band < bands.size(); ++band)
            bands[band] = light(texels[kPicture[1] / 2U * kPicture[0] +
                (2U * band + 1U) * kPicture[0] / (2U * kBands.size())]);
        return bands;
    }

    // BT.709 light over white in the middle of each band, from the picture on the screen.
    [[nodiscard]] Bands ShownBands()
    {
        if (output == Output::sdr) return MiddleOfBands(SdrLight);
        return MiddleOfBands(output == Output::hosted ? HostedLight : HdrLight);
    }

    [[nodiscard]] ToneCurveScale Scale() const
    {
        return output == Output::sdr ? ToneCurveScale{} : ToneCurveScale::UpTo(g_activeSettings.displayPeakNits);
    }

    void Show(const ToneCurveSettings& curves)
    {
        g_activeSettings.toneCurve = curves;
        FO4HDR_WARP_CHECK(PublishReplacementSettings(device.context.Get(), g_activeSettings, g_settingsGeneration));
    }

    // The columns for one of the curves, in the next frame.
    [[nodiscard]] std::vector<UINT> Measured(std::uint32_t curve)
    {
        RequestToneCurveHistogram(curve);
        EndPresent();
        CheckDrawKeepsState();
        return Columns();
    }

    // How high each column stands, in rows.
    [[nodiscard]] std::vector<UINT> Columns()
    {
        std::vector<UINT> heights(kGraph[0]);
        auto* const view = ToneCurveHistogram();
        FO4HDR_WARP_CHECK(view != nullptr);
        if (view == nullptr) return heights;
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> texture;
        view->GetResource(&resource);
        CheckHresult(resource.As(&texture), "Histogram texture");
        const auto texels = ReadTexels<std::uint32_t>(*device.context.Get(), texture.Get(), kGraph);
        for (UINT column = 0; column < kGraph[0]; ++column)
            for (UINT row = 0; row < kGraph[1]; ++row)
                heights[column] += (texels[row * kGraph[0] + column] >> 24U) >= 128U ? 1U : 0U;
        return heights;
    }
};

// Where the picture has levels that go into one of the curves, in columns from the left.
[[nodiscard]] std::vector<double> ColumnsOf(const Bands& bands, std::uint32_t curve, const ToneCurveScale& scale)
{
    std::vector<double> columns;
    for (const auto& band : bands)
        for (std::size_t channel = 0; channel < band.size(); ++channel)
            if (curve == 0U || channel + 1U == curve)
                columns.push_back(
                    std::min(ToneCurveLevel(std::max(band[channel], 0.0)) / scale.top * kGraph[0], kGraph[0] - 0.5));
    return columns;
}

// A column of this height is right at this distance from the nearest level of the picture: tall at the level, nothing
// where none of them is among the six neighbors on either side, and anything between.
[[nodiscard]] bool RightHeight(UINT height, double distance)
{
    if (distance < 0.75) return height > kGraph[1] / 2U;
    return distance < 8.5 || height == 0U;
}

void CheckColumns(const std::vector<UINT>& heights, const std::vector<double>& levels)
{
    for (std::size_t column = 0; column < heights.size(); ++column)
    {
        double nearest{kGraph[0]};
        for (const double level : levels) nearest = std::min(nearest, std::abs(column + 0.5 - level));
        const bool right = RightHeight(heights[column], nearest);
        if (!right) std::cerr << "Histogram: column " << column << " is " << heights[column] << " high, " << nearest
                              << " from a level\n";
        FO4HDR_WARP_CHECK(right);
    }
}

// What the target's own precision and its dither allow; R11G11B10 has six bits, and blue five.
void CheckShown(const Bands& shown, const Bands& expected, double tolerance)
{
    for (std::size_t band = 0; band < shown.size(); ++band)
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            const double wanted = expected[band][channel];
            const bool matches = std::abs(shown[band][channel] - wanted) <= tolerance * std::max(wanted, 0.01);
            if (!matches) std::cerr << "Tone Curve, band " << band << ", channel " << channel << ": shown "
                                 << shown[band][channel] << ", expected " << wanted << '\n';
            FO4HDR_WARP_CHECK(matches);
        }
}

[[nodiscard]] Bands CurvedBands(const Bands& bands, const ToneCurveSettings& curves, const ToneCurveScale& scale)
{
    Bands result{};
    std::ranges::transform(
        bands, result.begin(), [&](const Light& light) { return CurvedColor(light, curves, scale); });
    return result;
}

// The graph gets the levels that go into its curve: the operator's own for the main one, and what that one leaves for
// red's, green's and blue's. They stay where they are while the curve itself and Gamut Expansion change the picture.
void CheckHistogram(Device& device, Output output)
{
    HistogramFixture fixture(device, output);
    const auto scale = fixture.Scale();
    const auto straight = fixture.Measured(0);
    const auto own = fixture.ShownBands();
    CheckColumns(straight, ColumnsOf(own, 0, scale));
    for (std::uint32_t curve = 1; curve <= 3U; ++curve)
        CheckColumns(fixture.Measured(curve), ColumnsOf(own, curve, scale));

    const double end = output == Output::sdr ? 100.0 : 200.0;
    const ToneCurveSettings main{.curves = {CurveOf({{0.0, 20.0}, {40.0, 60.0}, {end, 0.8 * end}})}};
    auto all = main;
    all.curves[2] = CurveOf({{0.0, 5.0}, {end, 0.9 * end}});
    fixture.Show(all);
    FO4HDR_WARP_CHECK(fixture.Measured(0) == straight);
    const double tolerance = output == Output::sdr ? 0.08 : 0.01;
    CheckShown(fixture.ShownBands(), CurvedBands(own, all, scale), tolerance);
    const auto between = CurvedBands(own, main, scale);
    for (std::uint32_t curve = 1; curve <= 3U; ++curve)
        CheckColumns(fixture.Measured(curve), ColumnsOf(between, curve, scale));
    if (output == Output::sdr) return;
    g_activeSettings.colorProcessing.gamutExpansionPercent = 100.0;
    fixture.Show(all);
    FO4HDR_WARP_CHECK(fixture.Measured(0) == straight);
}

// Measuring leaves the picture itself alone, bit by bit, and a frame trace records the game's draws without ours.
void CheckPictureKept(Device& device, Output output)
{
    HistogramFixture fixture(device, output);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!MeasuresToneCurve());
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
    const double end = output == Output::sdr ? 100.0 : 200.0;
    fixture.Show({.curves = {CurveOf({{0.0, 20.0}, {40.0, 60.0}, {end, 0.8 * end}})}});
    fixture.Draw();
    const auto unmeasured = fixture.Picture();
    RequestToneCurveHistogram(0);
    FO4HDR_WARP_CHECK(InitializeFrameTrace(true));
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!MeasuresToneCurve());
    FO4HDR_WARP_CHECK(!InitializeFrameTrace(false));
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(MeasuresToneCurve());
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
    fixture.Draw();
    FO4HDR_WARP_CHECK(ToneCurveHistogram() != nullptr);
    FO4HDR_WARP_CHECK(fixture.Picture() == unmeasured);
}

// A picture with this gray in 1 texel of 32 and a dark one in the rest.
void FillWithSpeck(HistogramFixture& fixture, float gray)
{
    fixture.Fill([gray](UINT column) {
        const float value = column < 3U ? gray : 0.02F;
        return Float4{value, value, value, 1.0F};
    });
}

// The column of that gray, where the dark one has the tallest.
[[nodiscard]] std::size_t SpeckColumn(const std::vector<UINT>& heights)
{
    const auto most = std::ranges::max_element(heights) - heights.begin();
    FO4HDR_WARP_CHECK(heights[static_cast<std::size_t>(most)] > kGraph[1] - 2U);
    std::size_t speck{};
    for (std::ptrdiff_t column = 0; column < std::ssize(heights); ++column)
        if (std::abs(column - most) > 8 && heights[static_cast<std::size_t>(column)] > heights[speck])
            speck = static_cast<std::size_t>(column);
    return speck;
}

// The speck's share of the picture, where all columns alike would have 1: its column keeps 23% of its own level.
constexpr double kSpeckShare{256.0 / 32.0 * 0.2303};
// How high a column is for a share.
[[nodiscard]] double HeightOf(double share) { return kGraph[1] * (1.0 - std::exp(-0.45 * share)); }

// A column is as high as its share of the picture makes it, for the main curve, which counts all channels, as for red's,
// and in SDR too, where only strips are drawn and counted. SDR's dither spreads a level over two columns.
void CheckHeights(Device& device, Output output, std::uint32_t curve)
{
    HistogramFixture fixture(device, output);
    FillWithSpeck(fixture, 1.0F);
    const auto heights = fixture.Measured(curve);
    const auto speck = heights[SpeckColumn(heights)];
    std::cout << "Histogram: 1 texel in 32 is " << speck << " of " << kGraph[1] << " rows high\n";
    FO4HDR_WARP_CHECK(speck < HeightOf(kSpeckShare) + 2.0);
    FO4HDR_WARP_CHECK(speck > HeightOf((output == Output::sdr ? 0.9 : 1.0) * kSpeckShare) - 2.0);
}

// A new picture moves the columns by the time that has gone, in however many frames, so that samples which change with
// every frame leave them steady. For another curve they are right at once.
void CheckSteadyColumns(Device& device)
{
    using Clock = std::chrono::steady_clock;
    HistogramFixture fixture(device, Output::hdr);
    FillWithSpeck(fixture, 0.3F);
    const auto late = fixture.Measured(1);
    FillWithSpeck(fixture, 1.0F);
    const auto start = Clock::now();
    const auto early = fixture.Measured(0);
    const auto measured = Clock::now();
    const auto from = SpeckColumn(early);
    const auto to = SpeckColumn(late);
    FO4HDR_WARP_CHECK(early[to] == 0U);
    FO4HDR_WARP_CHECK(late[from] == 0U);
    FillWithSpeck(fixture, 0.3F);
    for (int frame = 0; frame < 4; ++frame)
    {
        Sleep(40);
        const auto moved = [](const Clock::duration& gone) {
            return 1.0 - std::exp(-std::chrono::duration<double>(gone).count() / 0.2);
        };
        const double least = moved(Clock::now() - measured);
        const auto heights = fixture.Measured(0);
        const double most = moved(Clock::now() - start);
        const auto between = [](UINT height, double low, double high) {
            return height > low - 1.0 && height < high + 1.0;
        };
        const bool follows = between(heights[to], HeightOf(least * kSpeckShare), HeightOf(most * kSpeckShare)) &&
            between(heights[from], HeightOf((1.0 - most) * kSpeckShare), HeightOf((1.0 - least) * kSpeckShare));
        if (!follows) std::cerr << "Histogram: " << heights[from] << " and " << heights[to] << " rows after " << least
                                << " to " << most << " of the way\n";
        FO4HDR_WARP_CHECK(follows);
    }
}

// What the same pass draws later in the frame is not counted.
void CheckFirstDraw(Device& device)
{
    HistogramFixture fixture(device, Output::hdr);
    const auto first = fixture.Measured(0);
    fixture.Fill([](UINT) { return Float4{0.02F, 0.02F, 0.02F, 1.0F}; });
    auto& context = *fixture.device.context.Get();
    context.PSSetShaderResources(0, 1, fixture.scene.srv.GetAddressOf());
    context.Draw(3, 0);
    FO4HDR_WARP_CHECK(fixture.Columns() == first);
}

// A picture that the game's own shader draws is not counted.
void CheckGameDraw(Device& device)
{
    HistogramFixture fixture(device, Output::hdr);
    RequestToneCurveHistogram(0);
    fixture.EndPresent();
    (void)fixture.Bind(RenoDxShaderPass::lut, false);
    fixture.device.context->Draw(3, 0);
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
    fixture.Draw();
    FO4HDR_WARP_CHECK(ToneCurveHistogram() != nullptr);
}

// The game also tone maps pictures that are no scene, without its mask; they are not counted.
void CheckOtherPicture(Device& device)
{
    HistogramFixture fixture(device, Output::sdr);
    RequestToneCurveHistogram(0);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(fixture.Bind());
    ID3D11ShaderResourceView* const none{};
    fixture.device.context->PSSetShaderResources(3, 1, &none);
    fixture.device.context->Draw(3, 0);
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
}

// Without a request the images stay for a second and then go. A device that refuses one is asked once.
void CheckHistogramLifetime(Device& device)
{
    HistogramFixture fixture(device, Output::hdr);
    RequestToneCurveHistogram(0);
    fixture.EndPresent();
    fixture.Draw();
    for (int frame = 0; frame < 59; ++frame) fixture.EndPresent();
    FO4HDR_WARP_CHECK(MeasuresToneCurve());
    FO4HDR_WARP_CHECK(ToneCurveHistogram() != nullptr);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!MeasuresToneCurve());
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
    {
        const FailingDeviceCreation failure(fixture.device.device.Get(), kDeviceCreateTexture2D,
            reinterpret_cast<void*>(+[](ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*,
                                          ID3D11Texture2D**) noexcept -> HRESULT { return E_OUTOFMEMORY; }));
        RequestToneCurveHistogram(0);
        fixture.EndPresent();
    }
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(!MeasuresToneCurve());
    fixture.Draw();
    FO4HDR_WARP_CHECK(ToneCurveHistogram() == nullptr);
    ResetToneCurveHistogram();
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(MeasuresToneCurve());
}

// With neutral settings the game's own shaders draw in SDR, but for the tone map for as long as a page shows the graph.
// The sky, which a changed exposure makes ours too, stays the game's then.
void CheckNeutralSdr(Device& device)
{
    HistogramFixture fixture(device, Output::sdr);
    FO4HDR_WARP_CHECK(SdrSceneControlsNeutral(g_activeSettings));
    FO4HDR_WARP_CHECK(!fixture.Bind());
    g_activeSettings.exposureEv = 1.0;
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::skyDome));
    g_activeSettings.exposureEv = 0.0;
    RequestToneCurveHistogram(0);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(fixture.Bind());
    FO4HDR_WARP_CHECK(!fixture.Bind(RenoDxShaderPass::skyDome));
    ResetToneCurveHistogram();
    FO4HDR_WARP_CHECK(!fixture.Bind());
}

} // namespace

void VerifyToneCurveHistogram(Device& source)
{
    auto device = CreateNativeContextDevice(source);
    for (const auto output : {Output::hdr, Output::hosted, Output::sdr})
    {
        CheckHistogram(device, output);
        CheckPictureKept(device, output);
        for (const std::uint32_t curve : {0U, 1U}) CheckHeights(device, output, curve);
    }
    CheckSteadyColumns(device);
    CheckFirstDraw(device);
    CheckGameDraw(device);
    CheckOtherPicture(device);
    CheckHistogramLifetime(device);
    CheckNeutralSdr(device);
    CheckDebugMessages(device);
}

} // namespace fo4hdr::tests::gpu
