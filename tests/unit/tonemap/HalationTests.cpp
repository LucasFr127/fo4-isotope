// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/tonemap/Halation.hpp"
#include "TestHarness.hpp"
#include "film/FilmModel.hpp"
#include "film/FilmStocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr::tests {
namespace {

using film::Vec3;

// The films spektrafilm's profiles tag as having a weak anti-halation layer, and its cinema films.
constexpr std::array kWeakFilms{SpektrafilmFilm::fujifilmC200, SpektrafilmFilm::fujifilmXtra400,
    SpektrafilmFilm::kodakGold200, SpektrafilmFilm::kodakUltramax400};
constexpr std::array kCinemaFilms{SpektrafilmFilm::kodakVerita200d, SpektrafilmFilm::kodakVision3_50d,
    SpektrafilmFilm::kodakVision3_200t, SpektrafilmFilm::kodakVision3_250d, SpektrafilmFilm::kodakVision3_500t};

[[nodiscard]] HdrSettings FilmSettings(SpektrafilmFilm film)
{
    HdrSettings settings;
    settings.halation = true;
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    settings.toneMapperParameters.spektrafilm.film = film;
    return settings;
}

// The halation strengths of spektrafilm 3bb2c2d2's _HALATION_PRESETS, red layer first.
[[nodiscard]] Vec3 PresetStrength(SpektrafilmFilm film, bool layerRemoved)
{
    if (layerRemoved) return {0.30, 0.10, 0.015};
    if (std::ranges::contains(kWeakFilms, film)) return {0.08, 0.02, 0.0};
    return {0.015, 0.005, 0.0};
}

[[nodiscard]] double Dot(const std::array<float, 4>& layer, const Vec3& color)
{
    return layer[0] * color[0] + layer[1] * color[1] + layer[2] * color[2];
}

// The shader's sum, for a pixel with `returned` as the blurred scene round it.
[[nodiscard]] Vec3 Halated(const HalationShaderConstants& film, const Vec3& pixel, const Vec3& returned)
{
    const double red = Dot(film.redLayer, returned) - Dot(film.redLayer, pixel);
    const double green = Dot(film.greenLayer, returned) - Dot(film.greenLayer, pixel);
    Vec3 result{};
    for (std::size_t color = 0; color < 3U; ++color)
        result[color] = pixel[color] + red * film.redReturn[color] + green * film.greenReturn[color];
    return result;
}

struct LightPair
{
    Vec3 pixel;
    Vec3 returned;
    // The largest error of a layer's exposure, as a share of what the halation does to it.
    double tolerance;
    // The layers checked where the anti-halation layer is gone and the blue one gets light too. It
    // follows the green one, so it is right for gray light alone.
    std::size_t layers{2};
};
// The blue layer's own, set by the tungsten films, to which that gray light is blue.
constexpr double kBlueTolerance = 0.15;

// spektrafilm adds the halation to its film's exposures, so the shader's color must expose the
// film as (E + a H) / (1 + a) does. Grays and muted light sit within a few percent; the film's
// response to a saturated light is not quite the matrix's.
constexpr std::array<LightPair, 6> kLightPairs{{
    {{0.18, 0.18, 0.18}, {2.0, 2.0, 2.0}, 0.02, 3},
    {{2.0, 1.8, 1.5}, {0.2, 0.2, 0.2}, 0.02},
    {{0.3, 0.25, 0.2}, {0.8, 0.9, 1.1}, 0.02},
    {{0.2, 0.2, 0.25}, {3.0, 2.2, 1.5}, 0.04},
    {{0.1, 0.1, 0.1}, {3.0, 1.0, 0.3}, 0.07},
    {{0.1, 0.1, 0.1}, {0.3, 0.6, 2.0}, 0.12},
}};

void CheckExposures(SpektrafilmFilm film, bool layerRemoved)
{
    auto settings = FilmSettings(film);
    settings.antiHalationLayerRemoved = layerRemoved;
    const auto constants = ComputeHalationShaderConstants(settings).value();
    const auto& stock = *film::FindNegativeStock(film);
    const auto strength = PresetStrength(film, layerRemoved);
    for (const auto& pair : kLightPairs)
    {
        const auto own = film::FilmRaw(stock, stock.rgbToXyz, pair.pixel);
        const auto around = film::FilmRaw(stock, stock.rgbToXyz, pair.returned);
        const auto result = film::FilmRaw(stock, stock.rgbToXyz, Halated(constants, pair.pixel, pair.returned));
        for (std::size_t layer = 0; layer < (layerRemoved ? pair.layers : 2U); ++layer)
        {
            const double expected = (own[layer] + strength[layer] * around[layer]) / (1.0 + strength[layer]);
            const double tolerance = layer == 2U ? kBlueTolerance : pair.tolerance;
            FO4HDR_CHECK(std::abs(result[layer] - expected) <= tolerance * std::abs(expected - own[layer]));
        }
    }
}

// A layer that lost light to a color would let the shader change an even area of it.
void CheckResponses(SpektrafilmFilm film)
{
    const auto constants = ComputeHalationShaderConstants(FilmSettings(film)).value();
    for (const auto& layer : {constants.redLayer, constants.greenLayer})
        FO4HDR_CHECK(std::ranges::all_of(layer, [](float response) { return response >= 0.0F; }));
}

void TestHalationFollowsSpektrafilm()
{
    for (std::size_t film = 0; film < kSpektrafilmFilmIds.size(); ++film)
    {
        CheckResponses(static_cast<SpektrafilmFilm>(film));
        for (const bool layerRemoved : {false, true})
            CheckExposures(static_cast<SpektrafilmFilm>(film), layerRemoved);
    }
}

// spektrafilm uses its own film. Every other tone mapper uses Portra 400, whichever film
// spektrafilm's settings hold, and a film that is not compiled in gives none.
void TestHalationFilm()
{
    const auto portra = ComputeHalationShaderConstants(FilmSettings(SpektrafilmFilm::kodakPortra400));
    auto other = FilmSettings(SpektrafilmFilm::fujifilmC200);
    FO4HDR_CHECK(portra && ComputeHalationShaderConstants(other) != portra);
    for (const auto algorithm : {ProductionToneMapperAlgorithm::gt7, ProductionToneMapperAlgorithm::native})
    {
        other.productionAlgorithm = algorithm;
        FO4HDR_CHECK(ComputeHalationShaderConstants(other) == portra);
    }
    const auto missing = FilmSettings(static_cast<SpektrafilmFilm>(kSpektrafilmFilmIds.size()));
    FO4HDR_CHECK(!ComputeHalationShaderConstants(missing));
    FO4HDR_CHECK(ComputeHalationBlur(missing, {2560U, 4U})[0].weight == 1.0F);
}

// Light in one film layer comes back to that layer alone, in the share the Amount leaves it, so
// an even area keeps its color at every Amount.
void TestHalationAmount()
{
    for (const double amount : {0.0, 50.0, 100.0, kMaximumHalationAmountPercent})
    {
        auto settings = FilmSettings(SpektrafilmFilm::kodakGold200);
        settings.halationAmountPercent = amount;
        const auto film = ComputeHalationShaderConstants(settings);
        FO4HDR_CHECK(film.has_value());
        if (!film) continue;
        const auto color = [](const std::array<float, 4>& lane) { return Vec3{lane[0], lane[1], lane[2]}; };
        const double red = 0.08 * amount / 100.0;
        const double green = 0.02 * amount / 100.0;
        FO4HDR_CHECK(test::Approx(Dot(film->redLayer, {1.0, 1.0, 1.0}), 1.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(Dot(film->greenLayer, {1.0, 1.0, 1.0}), 1.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(Dot(film->redLayer, color(film->redReturn)), red / (1.0 + red), 1.0e-6));
        FO4HDR_CHECK(test::Approx(Dot(film->greenLayer, color(film->redReturn)), 0.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(Dot(film->redLayer, color(film->greenReturn)), 0.0, 1.0e-6));
        FO4HDR_CHECK(test::Approx(Dot(film->greenLayer, color(film->greenReturn)), green / (1.0 + green), 1.0e-6));
        FO4HDR_CHECK(HalationActive(settings) == (amount > 0.0));
        settings.halation = false;
        FO4HDR_CHECK(!HalationActive(settings));
    }
}

struct BlurShape
{
    double weight{};
    // In square grid points.
    double variance{};
};

// What the readings give each grid point, where a filtered read splits its weight between two.
[[nodiscard]] BlurShape MeasureBlur(std::span<const HalationReading, kHalationReadings> readings)
{
    BlurShape shape{readings[0].weight, 0.0};
    for (std::size_t reading = 1; reading < readings.size(); ++reading)
    {
        const double first = 2.0 * static_cast<double>(reading) - 1.0;
        const double far = readings[reading].offset - first;
        FO4HDR_CHECK(far >= 0.0 && far <= 1.0);
        const double weight = 2.0 * readings[reading].weight;
        shape.weight += weight;
        shape.variance += weight * ((1.0 - far) * first * first + far * (first + 1.0) * (first + 1.0));
    }
    return shape;
}

// The grid's two tents and the blur spread the light as far as spektrafilm's three Gaussians do on
// average, with a 35 mm frame as wide as the picture, from 1080p to a 32:9 screen.
void TestHalationBlur()
{
    constexpr std::array<HalationGrid, 6> grids{{{1280U, 2U}, {1920U, 3U}, {2560U, 4U}, {3840U, 6U}, {3440U, 4U},
        {5120U, 4U}}};
    for (std::size_t film = 0; film < kSpektrafilmFilmIds.size(); ++film)
        for (const auto& grid : grids)
        {
            const auto selected = static_cast<SpektrafilmFilm>(film);
            const auto shape = MeasureBlur(ComputeHalationBlur(FilmSettings(selected), grid));
            const double firstUm = std::ranges::contains(kCinemaFilms, selected) ? 50.0 : 65.0;
            const double first = firstUm / 35000.0 * grid.pictureWidth / grid.pointSpacing;
            FO4HDR_CHECK(test::Approx(shape.weight, 1.0, 1.0e-6));
            // Weights 4:2:1 on variances 1:2:3.
            const double expected = first * first * (4.0 * 1.0 + 2.0 * 2.0 + 1.0 * 3.0) / 7.0;
            FO4HDR_CHECK(std::abs(shape.variance + 1.0 / 3.0 - expected) <= 0.04 * expected);
        }
    // A picture so small that the grid alone spreads the light further keeps a finite blur.
    for (const auto& grid : {HalationGrid{0U, 1U}, HalationGrid{8U, 1U}, HalationGrid{160U, 1U}})
        FO4HDR_CHECK(test::Approx(MeasureBlur(ComputeHalationBlur(HdrSettings{}, grid)).weight, 1.0, 1.0e-6));
}

}  // namespace

void RunHalationTests()
{
    TestHalationFollowsSpektrafilm();
    TestHalationFilm();
    TestHalationAmount();
    TestHalationBlur();
}

}  // namespace fo4hdr::tests
