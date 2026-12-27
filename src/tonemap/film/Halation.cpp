// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/model/diffusion.py
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/params_builder.py
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/params_schema.py
// Modified by FO4Isotope on 2026-12-24 and 2026-12-28: spektrafilm's back-reflection halation
// (apply_halation_um, with the strengths and sizes of _HALATION_PRESETS and HalationParams' three
// bounces, each half as strong as the one before) reduced to constants a shader can apply in real
// time. spektrafilm blurs each film layer's exposure three times at full
// size. Here the sum of the three Gaussians runs once along the rows and once along the columns of
// a small grid, and a matrix stands for how the layers see a scene color. The scatter inside the
// emulsion, which softens the whole picture, and the highlight boost are left out. The CommonLib
// exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Halation.hpp"

#include "FilmModel.hpp"
#include "FilmStocks.hpp"

#include <algorithm>
#include <cmath>

namespace fo4hdr {
namespace {

using film::Mat3;
using film::Vec3;

constexpr double kFilmWidthUm{35000.0};

// The first bounce's spread, set by the thickness of a still or a cinema film's base.
constexpr double kStillSpreadUm{65.0};
constexpr double kCineSpreadUm{50.0};

// The share of its light that comes back to each layer, red first.
constexpr Vec3 kStrongLayerShare{0.015, 0.005, 0.0};
constexpr Vec3 kWeakLayerShare{0.08, 0.02, 0.0};
constexpr Vec3 kNoLayerShare{0.30, 0.10, 0.015};

[[nodiscard]] const film::NegativeStock* StockFor(const HdrSettings& settings) noexcept
{
    const auto selected = settings.productionAlgorithm == ProductionToneMapperAlgorithm::spektrafilm ?
        settings.toneMapperParameters.spektrafilm.film : SpektrafilmParameters{}.film;
    return film::FindNegativeStock(selected);
}

[[nodiscard]] Vec3 ReturnedShare(const film::NegativeStock& stock, const HdrSettings& settings) noexcept
{
    if (settings.antiHalationLayerRemoved) return kNoLayerShare;
    return stock.antiHalation == film::AntiHalation::strong ? kStrongLayerShare : kWeakLayerShare;
}

// How much a step in one scene color changes each layer's exposure, near white.
[[nodiscard]] Vec3 StepResponse(const film::NegativeStock& stock, std::size_t color) noexcept
{
    constexpr double step = 0.02;
    Vec3 more{1.0, 1.0, 1.0};
    Vec3 less{1.0, 1.0, 1.0};
    more[color] += step;
    less[color] -= step;
    const auto brighter = film::FilmRaw(stock, stock.rgbToXyz, more);
    const auto darker = film::FilmRaw(stock, stock.rgbToXyz, less);
    return {brighter[0] - darker[0], brighter[1] - darker[1], brighter[2] - darker[2]};
}

// How each layer's exposure follows scene red, green and blue near white, one row per layer and
// white 1 in each. On muted colors its error against the film's spectral exposure averages under 2%.
[[nodiscard]] std::array<Vec3, 3> LayerResponse(const film::NegativeStock& stock) noexcept
{
    const auto red = StepResponse(stock, 0);
    const auto green = StepResponse(stock, 1);
    const auto blue = StepResponse(stock, 2);
    std::array<Vec3, 3> rows{};
    for (std::size_t layer = 0; layer < 3U; ++layer)
    {
        const double white = red[layer] + green[layer] + blue[layer];
        rows[layer] = {red[layer] / white, green[layer] / white, blue[layer] / white};
    }
    return rows;
}

[[nodiscard]] Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

[[nodiscard]] std::array<float, 4> Lane(const Vec3& value) noexcept
{
    return {static_cast<float>(value[0]), static_cast<float>(value[1]), static_cast<float>(value[2]), 0.0F};
}

// What the grid points along one axis get, from the light's own outward.
using GridLight = std::array<double, 2U * kHalationReadings - 1U>;

// Three bounces, the second and third spread sqrt(2) and sqrt(3) times as far as the first and each half
// as strong as the one before. Every bounce is made to sum to its strength, since a narrow one falls
// between the points.
[[nodiscard]] GridLight BouncedLight(double firstVariance) noexcept
{
    GridLight light{};
    double strength = 4.0 / 7.0;
    for (int bounce = 1; bounce <= 3; ++bounce)
    {
        // Filling the grid and reading it back are tents one point wide, a variance of 1/6 each.
        const double variance = std::max(firstVariance * bounce - 1.0 / 3.0, 0.05);
        GridLight bell{};
        double sum{};
        for (std::size_t point = 0; point < bell.size(); ++point)
        {
            const auto distance = static_cast<double>(point);
            bell[point] = std::exp(-0.5 * distance * distance / variance);
            sum += point == 0U ? bell[point] : 2.0 * bell[point];
        }
        for (std::size_t point = 0; point < light.size(); ++point) light[point] += strength * bell[point] / sum;
        strength *= 0.5;
    }
    return light;
}

}  // namespace

std::optional<HalationShaderConstants> ComputeHalationShaderConstants(const HdrSettings& settings) noexcept
{
    const auto* stock = StockFor(settings);
    if (stock == nullptr) return std::nullopt;
    // (E + a H) / (1 + a): a layer gives up as much of its own light as the returned light brings,
    // so an even area keeps its exposure.
    auto share = ReturnedShare(*stock, settings);
    for (auto& layer : share)
    {
        const double returned = layer * settings.halationAmountPercent / 100.0;
        layer = returned / (1.0 + returned);
    }
    const auto [red, green, blue] = LayerResponse(*stock);
    // The columns of the rows' inverse: the scene color that exposes one layer alone.
    const auto redAlone = Cross(green, blue);
    const auto greenAlone = Cross(blue, red);
    const auto blueAlone = Cross(red, green);
    const double volume = red[0] * redAlone[0] + red[1] * redAlone[1] + red[2] * redAlone[2];
    Vec3 redReturn{};
    Vec3 greenReturn{};
    for (std::size_t color = 0; color < 3U; ++color)
    {
        redReturn[color] = share[0] * redAlone[color] / volume;
        // The blue layer gets 1.5% at most, so it follows the green one and needs no blur of its own.
        greenReturn[color] = (share[1] * greenAlone[color] + share[2] * blueAlone[color]) / volume;
    }
    return HalationShaderConstants{Lane(red), Lane(green), Lane(redReturn), Lane(greenReturn)};
}

std::array<HalationReading, kHalationReadings> ComputeHalationBlur(
    const HdrSettings& settings, const HalationGrid& grid) noexcept
{
    std::array<HalationReading, kHalationReadings> readings{};
    readings[0].weight = 1.0F;
    const auto* stock = StockFor(settings);
    if (stock == nullptr) return readings;
    const double firstUm = stock->use == film::FilmUse::cine ? kCineSpreadUm : kStillSpreadUm;
    const double points = firstUm * grid.pictureWidth / (kFilmWidthUm * grid.pointSpacing);
    const auto light = BouncedLight(points * points);
    readings[0].weight = static_cast<float>(light[0]);
    for (std::size_t reading = 1; reading < kHalationReadings; ++reading)
    {
        const std::size_t first = 2U * reading - 1U;
        const double both = light[first] + light[first + 1U];
        const double far = both > 0.0 ? light[first + 1U] / both : 0.0;
        readings[reading] = {static_cast<float>(static_cast<double>(first) + far), static_cast<float>(both)};
    }
    return readings;
}

}  // namespace fo4hdr
