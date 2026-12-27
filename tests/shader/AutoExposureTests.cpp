// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "ToneMapPrograms.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

using Place = LocalToneMappingGameExposure;

constexpr std::array kLevels{0.002F, 0.01F, 0.05F, 0.2F};
constexpr UINT kPixels = static_cast<UINT>(kLevels.size());

// A dark place held by Max, one that Middle Gray exposes, a bright view held by Min and one over it, and limits that a
// mod may set: a Min of 0, a Min over the Max, and both the same.
constexpr std::array kPlaces{Place{0.01, 0.18, 0.1, 8.0}, Place{0.05, 0.18, 0.2, 4.0}, Place{3.0, 0.18, 0.1, 8.0},
    Place{0.6, 0.18, 0.1, 2.0}, Place{0.02, 0.18, 0.0, 4.0}, Place{0.05, 0.18, 1.0, 0.3}, Place{0.05, 0.18, 1.5, 1.5}};

// Draws a row of gray pixels in a place, without bloom or a scene filter.
class ExposedRow
{
public:
    explicit ExposedRow(Device& device) : gpu_(*device.device.Get()), context_(*device.context.Get())
    {
        std::array<Float4, kPixels> pixels{};
        std::ranges::transform(kLevels, pixels.begin(), [](float level) { return Float4{level, level, level, 1.0F}; });
        scene_ = Row(pixels);
        black_ = Row(std::array{Float4{0.0F, 0.0F, 0.0F, 1.0F}});
    }

    [[nodiscard]] std::vector<Float4> Draw(const ToneMap& program, const Place& place, float multiplier)
    {
        ImageSpaceConstantsWithFinalAffine game{};
        game.values[1] = {static_cast<float>(place.maximum), static_cast<float>(place.minimum),
            static_cast<float>(place.middleGrey), 0.02F};
        game.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        game.values[4] = {1.0F, 1.0F, 1.0F, 1.0F};
        ToneMapConstants settings{0U, 1000.0F, 203.0F, 203.0F, multiplier, 203.0F};
        settings.autoExposurePlaces = {
            static_cast<float>(place.darkPlaces - 1.0), static_cast<float>(place.brightPlaces - 1.0)};
        const auto imageSpace = CreateConstantBuffer(gpu_, game);
        const auto constants = CreateConstantBuffer(gpu_, settings);
        const auto measured = Row(std::array{Float4{static_cast<float>(place.measured), 0.0F, 0.0F, 1.0F}});
        const std::array resources{(program.newLayout ? scene_ : black_).srv.Get(),
            (program.newLayout ? black_ : scene_).srv.Get(), measured.srv.Get(), black_.srv.Get()};
        const std::array samplers{sampler_.Get(), sampler_.Get(), sampler_.Get(), sampler_.Get()};
        const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kPixels), 1.0F, 0.0F, 1.0F};
        context_.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_.RSSetViewports(1, &viewport);
        context_.VSSetShader(vertex_.Get(), nullptr, 0);
        context_.PSSetShader(program.shader.Get(), nullptr, 0);
        context_.PSSetConstantBuffers(2, 1, imageSpace.GetAddressOf());
        context_.PSSetConstantBuffers(13, 1, constants.GetAddressOf());
        context_.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
        context_.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
        context_.OMSetRenderTargets(1, output_.rtv.GetAddressOf(), nullptr);
        context_.Draw(3, 0);
        context_.ClearState();
        return ReadTexels<Float4>(context_, output_.texture.Get(), {kPixels, 1U});
    }

private:
    template <std::size_t Count>
    [[nodiscard]] Texture Row(const std::array<Float4, Count>& pixels) const
    {
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), sizeof(pixels), 0};
        return CreateSizedTexture(gpu_,
            {static_cast<UINT>(Count), 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
    }

    ID3D11Device& gpu_;
    ID3D11DeviceContext& context_;
    Texture scene_, black_;
    Texture output_{CreateSizedTexture(
        gpu_, {kPixels, 1U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET})};
    ComPtr<ID3D11VertexShader> vertex_{CreateVertexShader(gpu_, generated::test::kFullscreenVs)};
    ComPtr<ID3D11SamplerState> sampler_{CreateClampPointSampler(gpu_)};
};

// An HDR picture is the scene times the model's exposure. SDR's has the game's curve over it, where the strengths
// change the picture as Exposure EV does by the model's change.
void CheckPlace(ExposedRow& row, const ToneMap& program, const Place& place)
{
    auto own = place;
    own.darkPlaces = own.brightPlaces = 1.0;
    const double exposure = ToneMapExposure(place);
    const bool hdr = !program.name.ends_with("Sdr");
    const auto changed = row.Draw(program, place, 1.0F);
    const auto exposed = row.Draw(program, own, static_cast<float>(exposure / ToneMapExposure(own)));
    for (std::size_t index = 0; index < kLevels.size(); ++index)
    {
        const double expected = hdr ? kLevels[index] * exposure : double{exposed[index].red};
        const double error = std::abs(changed[index].red - expected);
        const double tolerance = 2.0e-5 * std::max(std::abs(expected), 0.02);
        if (!(error <= tolerance))
            std::cerr << program.name << " at " << kLevels[index] << " in a place of " << place.measured << ", "
                      << place.darkPlaces << " and " << place.brightPlaces << ": " << changed[index].red << " for "
                      << expected << '\n';
        FO4HDR_WARP_CHECK(error <= tolerance);
    }
}

// Where nothing is measured and Max is 0, the exposure is 0 and the picture black at any strength.
void CheckWithoutLimits(ExposedRow& row, const ToneMap& program)
{
    const auto pixels = row.Draw(program, {0.0, 0.18, 0.0, 0.0, 1.0, 2.0, 0.0}, 1.0F);
    for (const auto& pixel : pixels) FO4HDR_WARP_CHECK(std::isfinite(pixel.red) && std::abs(pixel.red) < 1.0e-6F);
}

}  // namespace

void VerifyAutoExposure(Device& device)
{
    ExposedRow row(device);
    for (const auto& program : EveryToneMap(*device.device.Get()))
    {
        for (const auto& place : kPlaces)
            for (const double strength : {0.0, 0.5, 1.0, 1.5, 2.0})
            {
                // The other strength counts nothing here.
                const bool dark = ToneMapExposure(place) > std::sqrt(place.minimum * place.maximum);
                auto strong = place;
                strong.darkPlaces = dark ? strength : 0.3;
                strong.brightPlaces = dark ? 0.3 : strength;
                CheckPlace(row, program, strong);
            }
        CheckWithoutLimits(row, program);
    }
    CheckDebugMessages(device);
    std::cout << "Auto exposure: Dark Places and Bright Places expose as their model in all eight tone maps\n";
}

}  // namespace fo4hdr::tests::gpu
