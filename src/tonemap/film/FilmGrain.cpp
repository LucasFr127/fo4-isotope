// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/model/grain.py
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/app/SpektraLab/tools/gen_catalog.py
// Modified by FO4Isotope on 2026-12-23: spektrafilm's film grain reduced to a texture a
// shader can add in real time. spektrafilm counts each emulsion sub-layer's particles
// (apply_grain_to_density_layers, with params_schema.py's GrainParams), blurs the grained
// negative and prints it. At a game's pixel pitch those counts are normal to within one
// percent, so their closed-form spread, carried through the print along the gray ramp,
// scales normal noise instead. The blur acts on that noise alone, where spektrafilm's also
// softens the picture. Its dye-cloud blur and micro-structure, which change nothing at that
// pitch, are left out. FO4Isotope's own Grain Size widens the blur and its Grain Color fades the
// grain's color. Each film's strength is SpektraLab's COLOUR_GRAIN. SpektraLab's code is
// GPL-3.0-or-later and used here as GPL-3.0-only. The CommonLib exceptions do not apply to
// this file.

#include "FO4Isotope/tonemap/FilmGrain.hpp"

#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "FilmModel.hpp"
#include "FilmStocks.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <numbers>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

using film::kCurveSize;
using film::Mat3;
using film::Vec3;

constexpr std::size_t kTileEdge{kFilmGrainTileEdge};

// GrainParams' defaults, which spektrafilm uses for every film.
constexpr double kParticleAreaUm2{0.2};
constexpr Vec3 kParticleScale{1.6, 1.6, 3.2};
constexpr Vec3 kParticleScaleLayers{2.0, 1.0, 0.5};
constexpr Vec3 kUniformity{0.97, 0.99, 0.97};
constexpr double kDensityMinimum{0.03};
constexpr double kBlurPixels{0.65};
constexpr double kFilmWidthUm{35000.0};

// COLOUR_GRAIN in SpektrafilmFilm's order: the strength that gives each film its published
// granularity, or its speed's.
constexpr std::array<double, kSpektrafilmFilmCount> kFilmStrength{
    0.70, 1.20, 0.74, 0.79, 0.97, 1.09, 0.92, 1.06, 1.23, 1.23, 1.23, 1.06, 0.69, 1.01, 0.83, 1.01};

// The gray ramp, in stops over spektrafilm's mid-grey, and the part of it that sets the
// channels' correlation: grain beyond it is too faint to see.
constexpr double kMidGray{0.184};
constexpr double kRampLowEv{-12.0};
constexpr double kRampHighEv{9.0};
constexpr double kVisibleLowEv{-5.0};
constexpr double kVisibleHighEv{4.0};
constexpr std::size_t kRampSamples{256};
constexpr double kDensityStep{2e-3};

// The largest noise a texel holds, in spreads: one value in 16,000 is past it.
constexpr double kNoiseRange{4.0};

constexpr Vec3 kRec2020Luminance{0.2627, 0.6780, 0.0593};
constexpr Vec3 kRec709Luminance{0.2126, 0.7152, 0.0722};

// fast_gaussian_filter's kernel, cut at three sigmas.
[[nodiscard]] std::vector<double> MakeBlurKernel(double sigma)
{
    const auto radius = static_cast<std::size_t>(3.0 * sigma + 0.5);
    std::vector<double> kernel(2U * radius + 1U);
    double sum = 0.0;
    for (std::size_t tap = 0; tap < kernel.size(); ++tap)
    {
        const double distance = (static_cast<double>(tap) - static_cast<double>(radius)) / sigma;
        kernel[tap] = std::exp(-0.5 * distance * distance);
        sum += kernel[tap];
    }
    for (auto& weight : kernel) weight /= sum;
    return kernel;
}

// The share of white noise's spread that the blur leaves, over both directions.
[[nodiscard]] double BlurredSpread(std::span<const double> kernel) noexcept
{
    double squares = 0.0;
    for (const auto weight : kernel) squares += weight * weight;
    return squares;
}

// A film's net density curves, and the spread its grain gives each of their samples.
struct FilmSpread
{
    film::ChannelCurves density{};
    film::ChannelCurves spread{};
};

// One of the three emulsion sub-layers that make up a channel.
struct SubLayer
{
    double maximum{};
    // Its share of the channel's density.
    double fraction{};
    // In the area of a pixel.
    double particles{};

    // layer_particle_model's variance, D (Dmax - u D) / N, at a density over the layer's floor.
    [[nodiscard]] double Variance(double density, double uniformity) const noexcept
    {
        const double floor = fraction * kDensityMinimum;
        const double grained = density + floor;
        return grained * (maximum + floor - uniformity * grained) / particles;
    }
};

[[nodiscard]] double LayerDensity(
    const film::NegativeStock& stock, std::size_t sample, std::size_t channel, std::size_t layer) noexcept
{
    return stock.densityCurveLayers[(sample * 3U + layer) * 3U + channel];
}

[[nodiscard]] std::array<SubLayer, 3> SubLayers(const film::NegativeStock& stock, std::size_t channel) noexcept
{
    constexpr double pitch = kFilmWidthUm / kFilmGrainReferenceEdge;
    std::array<SubLayer, 3> layers;
    for (std::size_t entry = 0; entry < kCurveSize * 3U; ++entry)
    {
        auto& maximum = layers[entry % 3U].maximum;
        maximum = std::max(maximum, LayerDensity(stock, entry / 3U, channel, entry % 3U));
    }
    const double total = layers[0].maximum + layers[1].maximum + layers[2].maximum;
    for (std::size_t layer = 0; layer < layers.size(); ++layer)
    {
        layers[layer].fraction = layers[layer].maximum / total;
        layers[layer].particles = pitch * pitch * layers[layer].fraction /
            (kParticleAreaUm2 * kParticleScale[channel] * kParticleScaleLayers[layer]);
    }
    return layers;
}

[[nodiscard]] double LowestDensity(const film::NegativeStock& stock, std::size_t channel) noexcept
{
    double lowest = stock.densityCurves[channel];
    for (std::size_t sample = 1; sample < kCurveSize; ++sample)
        lowest = std::min(lowest, stock.densityCurves[sample * 3U + channel]);
    return lowest;
}

[[nodiscard]] FilmSpread MeasureFilmSpread(const film::NegativeStock& stock)
{
    // The film's own blur at every Grain Size, which changes the grain's texture and not its strength.
    const double blurredSpread = BlurredSpread(MakeBlurKernel(kBlurPixels));
    FilmSpread result;
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const auto layers = SubLayers(stock, channel);
        const double lowest = LowestDensity(stock, channel);
        for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        {
            double variance = 0.0;
            for (std::size_t layer = 0; layer < layers.size(); ++layer)
                variance += layers[layer].Variance(
                    LayerDensity(stock, sample, channel, layer), kUniformity[channel]);
            result.density[channel][sample] = stock.densityCurves[sample * 3U + channel] - lowest;
            result.spread[channel][sample] = std::sqrt(std::max(variance, 0.0)) * blurredSpread;
        }
    }
    return result;
}

[[nodiscard]] Vec3 DisplayCode(
    const SpektrafilmTransform& transform, const Vec3& density, double whiteNits) noexcept
{
    const auto nits = ScaleSpektrafilmPrint(transform, PrintSpektrafilmDensity(transform, density));
    const auto code = [whiteNits](double value) noexcept {
        return std::pow(std::clamp(value / whiteNits, 0.0, 1.0), 1.0 / 2.2);
    };
    return {code(nits.red), code(nits.green), code(nits.blue)};
}

// The display codes of one gray, and the spread the grain of each dye layer gives them,
// [channel][layer].
struct GrayGrain
{
    Vec3 code{};
    std::array<Vec3, 3> spread{};

    [[nodiscard]] double Strength(std::size_t channel) const noexcept
    {
        const auto& layers = spread[channel];
        return std::sqrt(layers[0] * layers[0] + layers[1] * layers[1] + layers[2] * layers[2]);
    }
};

[[nodiscard]] GrayGrain MeasureGray(const SpektrafilmTransform& transform, const FilmSpread& film,
    double scene, double whiteNits) noexcept
{
    const auto density = DevelopSpektrafilm(transform, {scene, scene, scene});
    GrayGrain gray{DisplayCode(transform, density, whiteNits), {}};
    for (std::size_t layer = 0; layer < 3U; ++layer)
    {
        auto above = density;
        auto below = density;
        above[layer] += kDensityStep;
        below[layer] -= kDensityStep;
        const auto high = DisplayCode(transform, above, whiteNits);
        const auto low = DisplayCode(transform, below, whiteNits);
        const double spread =
            film::Interpolate(density[layer], film.density[layer], film.spread[layer]);
        for (std::size_t channel = 0; channel < 3U; ++channel)
            gray.spread[channel][layer] = (high[channel] - low[channel]) / (2.0 * kDensityStep) * spread;
    }
    return gray;
}

// Moves the grain of each dye layer toward the brightness it adds, the same in every channel.
// Mixing the channels' noise instead would leave the blue layer's stronger grain as color.
void FadeColor(GrayGrain& gray, const Vec3& luminance, double color) noexcept
{
    for (std::size_t layer = 0; layer < 3U; ++layer)
    {
        double brightness = 0.0;
        for (std::size_t channel = 0; channel < 3U; ++channel)
            brightness += luminance[channel] * gray.spread[channel][layer];
        for (auto& channel : gray.spread) channel[layer] = std::lerp(brightness, channel[layer], color);
    }
}

struct GrainResponse
{
    std::array<Vec3, kFilmGrainTileEdge> strength{};
    Mat3 correlation{};
};

using RampGrain = std::array<GrayGrain, kRampSamples>;

[[nodiscard]] double RampEv(std::size_t sample) noexcept
{
    return kRampLowEv +
        (kRampHighEv - kRampLowEv) * static_cast<double>(sample) / static_cast<double>(kRampSamples - 1U);
}

[[nodiscard]] double Correlation(const GrayGrain& gray, std::size_t left, std::size_t right) noexcept
{
    const auto& one = gray.spread[left];
    const auto& other = gray.spread[right];
    return (one[0] * other[0] + one[1] * other[1] + one[2] * other[2]) /
        (gray.Strength(left) * gray.Strength(right));
}

// A gray counts by how strong its grain is, and one too faint to see not at all.
[[nodiscard]] double CorrelationWeight(const GrayGrain& gray, double ev) noexcept
{
    if (ev < kVisibleLowEv || ev > kVisibleHighEv) return 0.0;
    const Vec3 strength{gray.Strength(0), gray.Strength(1), gray.Strength(2)};
    return std::ranges::min(strength) > 0.0 ? strength[0] + strength[1] + strength[2] : 0.0;
}

[[nodiscard]] Mat3 MeasureCorrelation(const RampGrain& ramp) noexcept
{
    Mat3 correlation{};
    double weights = 0.0;
    for (std::size_t sample = 0; sample < kRampSamples; ++sample)
    {
        const double weight = CorrelationWeight(ramp[sample], RampEv(sample));
        if (weight == 0.0) continue;
        weights += weight;
        for (std::size_t entry = 0; entry < correlation.size(); ++entry)
            correlation[entry] += weight * Correlation(ramp[sample], entry / 3U, entry % 3U);
    }
    if (weights == 0.0) return {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    for (auto& value : correlation) value /= weights;
    return correlation;
}

// One channel's strength at each display code. A print can fall back as the scene brightens, so
// the grays are ordered by code. Grain ends at black and just past the print's white.
void ReadStrength(const RampGrain& ramp, std::size_t channel, GrainResponse& response) noexcept
{
    std::array<std::pair<double, double>, kRampSamples> grays;
    for (std::size_t sample = 0; sample < kRampSamples; ++sample)
        grays[sample] = {ramp[sample].code[channel], ramp[sample].Strength(channel)};
    std::ranges::sort(grays);
    std::array<double, kRampSamples + 2U> codes{};
    std::array<double, kRampSamples + 2U> strengths{};
    for (std::size_t sample = 0; sample < kRampSamples; ++sample)
    {
        codes[sample + 1U] = grays[sample].first;
        strengths[sample + 1U] = grays[sample].second;
    }
    codes.back() = grays.back().first + 0.02;
    for (std::size_t entry = 0; entry < response.strength.size(); ++entry)
        response.strength[entry][channel] = film::Interpolate(
            static_cast<double>(entry) / static_cast<double>(response.strength.size() - 1U), codes, strengths);
}

[[nodiscard]] GrainResponse MeasureResponse(
    const SpektrafilmTransform& transform, const FilmSpread& film, const FilmGrainSource& source) noexcept
{
    const double whiteNits = source.displayPeakNits.value_or(kSpektrafilmSdrPeakNits);
    const auto& luminance = source.displayPeakNits ? kRec2020Luminance : kRec709Luminance;
    RampGrain ramp;
    for (std::size_t sample = 0; sample < kRampSamples; ++sample)
    {
        ramp[sample] = MeasureGray(transform, film, kMidGray * std::exp2(RampEv(sample)), whiteNits);
        FadeColor(ramp[sample], luminance, source.colorPercent / 100.0);
    }
    GrainResponse response;
    response.correlation = MeasureCorrelation(ramp);
    for (std::size_t channel = 0; channel < 3U; ++channel) ReadStrength(ramp, channel, response);
    return response;
}

using NoiseTile = std::vector<std::array<float, 3>>;

// Normal noise by Box and Muller's transform: std::normal_distribution may differ between
// standard libraries, and every build must bake the same tile.
[[nodiscard]] NoiseTile DrawNoise()
{
    std::mt19937 random(1U);
    const auto uniform = [&random]() noexcept {
        return (static_cast<double>(random()) + 0.5) / 4294967296.0;
    };
    NoiseTile noise(kTileEdge * kTileEdge);
    for (auto& texel : noise)
        for (auto& value : texel)
        {
            const double radius = std::sqrt(-2.0 * std::log(uniform()));
            value = static_cast<float>(radius * std::cos(2.0 * std::numbers::pi * uniform()));
        }
    return noise;
}

// One pass of the blur along a direction, wrapping at the tile's edges.
[[nodiscard]] NoiseTile BlurAlong(
    const NoiseTile& source, std::span<const double> kernel, std::size_t stepX, std::size_t stepY)
{
    // The first tap, plus the edge to keep the sums below positive.
    const std::size_t first = kTileEdge - kernel.size() / 2U;
    NoiseTile result(source.size());
    for (std::size_t texel = 0; texel < result.size(); ++texel)
        for (std::size_t tap = 0; tap < kernel.size(); ++tap)
        {
            const auto column = (texel % kTileEdge + (first + tap) * stepX) % kTileEdge;
            const auto row = (texel / kTileEdge + (first + tap) * stepY) % kTileEdge;
            const auto weight = static_cast<float>(kernel[tap]);
            for (std::size_t channel = 0; channel < 3U; ++channel)
                result[texel][channel] += weight * source[row * kTileEdge + column][channel];
        }
    return result;
}

// The lower triangle that gives three independent channels this correlation.
[[nodiscard]] Mat3 CorrelationRoot(const Mat3& correlation) noexcept
{
    const double greenRed = correlation[3];
    const double blueRed = correlation[6];
    const double green = std::sqrt(std::max(1.0 - greenRed * greenRed, 0.0));
    const double blueGreen = green > 0.0 ? (correlation[7] - blueRed * greenRed) / green : 0.0;
    const double blue = std::sqrt(std::max(1.0 - blueRed * blueRed - blueGreen * blueGreen, 0.0));
    return {1.0, 0.0, 0.0, greenRed, green, 0.0, blueRed, blueGreen, blue};
}

[[nodiscard]] std::int8_t Snorm(double value) noexcept
{
    return static_cast<std::int8_t>(std::lround(std::clamp(value, -1.0, 1.0) * 127.0));
}

void StoreTile(const NoiseTile& noise, const Mat3& root, double blurredSpread, FilmGrainSheet& sheet) noexcept
{
    const double scale = 1.0 / (blurredSpread * kNoiseRange);
    for (std::size_t texel = 0; texel < noise.size(); ++texel)
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            double value = 0.0;
            for (std::size_t source = 0; source < 3U; ++source)
                value += root[channel * 3U + source] * static_cast<double>(noise[texel][source]);
            sheet.texels[texel * 4U + channel] = Snorm(value * scale);
        }
}

void StoreStrength(const GrainResponse& response, double filmStrength, FilmGrainSheet& sheet) noexcept
{
    double strongest = 0.0;
    for (const auto& entry : response.strength) strongest = std::max(strongest, std::ranges::max(entry));
    if (!(strongest > 0.0) || !std::isfinite(strongest)) return;
    auto* row = sheet.texels.data() + kTileEdge * kTileEdge * 4U;
    for (std::size_t entry = 0; entry < response.strength.size(); ++entry)
        for (std::size_t channel = 0; channel < 3U; ++channel)
            row[entry * 4U + channel] = Snorm(response.strength[entry][channel] / strongest);
    sheet.scale = static_cast<float>(strongest * kNoiseRange * filmStrength);
}

[[nodiscard]] SpektrafilmTransformHandle MakeTransform(const FilmGrainSource& source) noexcept
{
    ToneMapperParameters parameters{};
    parameters.spektrafilm = source.film;
    return source.displayPeakNits ? CreateSpektrafilmTransform(*source.displayPeakNits, parameters) :
        CreateSdrSpektrafilmTransform(parameters);
}

}  // namespace

FilmGrainSource FilmGrainSourceFor(const HdrSettings& settings, bool sdr) noexcept
{
    FilmGrainSource source;
    if (settings.productionAlgorithm == ProductionToneMapperAlgorithm::spektrafilm)
        source.film = settings.toneMapperParameters.spektrafilm;
    if (source.film.printAuto) source.film.print = RecommendedSpektrafilmPrint(source.film.film);
    source.film.printAuto = false;
    if (!sdr) source.displayPeakNits = settings.displayPeakNits;
    source.sizePercent = settings.filmGrainSizePercent;
    source.colorPercent = settings.filmGrainColorPercent;
    return source;
}

std::unique_ptr<const FilmGrainSheet> BuildFilmGrainSheet(const FilmGrainSource& source) noexcept
{
    const auto* stock = film::FindNegativeStock(source.film.film);
    const auto transform = MakeTransform(source);
    if (stock == nullptr || transform == nullptr) return {};
    try
    {
        auto sheet = std::make_unique<FilmGrainSheet>();
        const auto response = MeasureResponse(*transform, MeasureFilmSpread(*stock), source);
        const auto kernel = MakeBlurKernel(kBlurPixels * source.sizePercent / 100.0);
        const auto noise = BlurAlong(BlurAlong(DrawNoise(), kernel, 1U, 0U), kernel, 0U, 1U);
        StoreTile(noise, CorrelationRoot(response.correlation), BlurredSpread(kernel), *sheet);
        StoreStrength(response, kFilmStrength[static_cast<std::size_t>(source.film.film)], *sheet);
        return sheet;
    }
    catch (...)
    {
        return {};
    }
}

}  // namespace fo4hdr
