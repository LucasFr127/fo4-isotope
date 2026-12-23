// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/tonemap/FilmGrain.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace fo4hdr::tests {
namespace {

using Rgb = std::array<double, 3>;
constexpr std::size_t kEdge{kFilmGrainTileEdge};
// The noise range a sheet's texels cover, in spreads.
constexpr double kRange{4.0};
// SpektraLab's strength for Portra 400, which spektrafilm's own grain does not carry.
constexpr double kPortra400{1.06};

struct GrayOracle
{
    double ev;
    Rgb code;
    Rgb spread;
    // Of the channels weighted by their luminance in the rendition's primaries.
    double brightness;
};

// spektrafilm 3bb2c2d2's own pipeline and apply_grain on flat grays, Portra 400 on Portra
// Endura at the shipped settings: each gray's display code, and the spread its grain gives that
// code. The HDR print carries SpektraLab's gain for a 1000-nit display.
constexpr std::array<GrayOracle, 7> kSdrGrays{{
    {-4.0, {0.0487811, 0.0528007, 0.0578441}, {0.00146974, 0.00164016, 0.00144023}, 0.00154991},
    {-2.0, {0.135277, 0.140581, 0.137681}, {0.00606259, 0.00391098, 0.00505547}, 0.00371368},
    {-1.0, {0.2348, 0.235253, 0.22999}, {0.0105067, 0.00680661, 0.0107525}, 0.00621556},
    {0.0, {0.390725, 0.394529, 0.394223}, {0.0147816, 0.0100334, 0.0170056}, 0.00888983},
    {1.0, {0.583745, 0.589835, 0.596838}, {0.0136035, 0.00916836, 0.0157336}, 0.0081316},
    {2.0, {0.735525, 0.743248, 0.753781}, {0.00902189, 0.0055838, 0.0100486}, 0.0048551},
    {3.0, {0.821418, 0.82353, 0.829557}, {0.00488557, 0.00265459, 0.00550871}, 0.00206662},
}};
constexpr std::array<GrayOracle, 7> kHdrGrays{{
    {-4.0, {0.0244963, 0.0254786, 0.0277505}, {0.000711395, 0.000781313, 0.000702774}, 0.000751681},
    {-2.0, {0.0664407, 0.0679111, 0.0668023}, {0.0021846, 0.00185066, 0.00229857}, 0.00179925},
    {-1.0, {0.113715, 0.113919, 0.111678}, {0.0036678, 0.00317454, 0.00479917}, 0.00301243},
    {0.0, {0.189959, 0.190991, 0.190957}, {0.00509612, 0.00463847, 0.00755807}, 0.00430795},
    {1.0, {0.292307, 0.293886, 0.297134}, {0.00660609, 0.00643954, 0.0084351}, 0.00617704},
    {2.0, {0.478886, 0.481453, 0.487757}, {0.00783808, 0.00775434, 0.0087637}, 0.00755927},
    {3.0, {0.638464, 0.639228, 0.643453}, {0.00489878, 0.00494023, 0.00560883}, 0.0047524},
}};

[[nodiscard]] double Texel(const FilmGrainSheet& sheet, std::size_t x, std::size_t y, std::size_t channel)
{
    return std::max(static_cast<double>(sheet.texels[(y * kEdge + x) * 4U + channel]) / 127.0, -1.0);
}

// The spread the shader gives a display code: the tile's noise, a quarter of a spread a unit,
// times the strength of the nearest entry.
[[nodiscard]] double Spread(const FilmGrainSheet& sheet, double code, std::size_t channel)
{
    const auto entry = static_cast<std::size_t>(code * 255.0 + 0.5);
    return Texel(sheet, entry, kEdge, channel) * static_cast<double>(sheet.scale) / kRange;
}

[[nodiscard]] FilmGrainSource DefaultSource(std::optional<double> peak)
{
    HdrSettings settings;
    settings.displayPeakNits = peak.value_or(settings.displayPeakNits);
    return FilmGrainSourceFor(settings, !peak);
}

// Without color, every channel takes the brightness spread.
void CheckGrays(std::span<const GrayOracle> grays, std::optional<double> peak, bool colorless)
{
    auto source = DefaultSource(peak);
    if (colorless) source.colorPercent = 0.0;
    const auto sheet = BuildFilmGrainSheet(source);
    FO4HDR_CHECK(sheet != nullptr);
    if (!sheet) return;
    // A strength is stored in 127 steps of the strongest, and an entry stands for 1/255 of code.
    const double step = static_cast<double>(sheet->scale) / kRange / 127.0;
    const double tolerance = colorless ? 0.04 : 0.03;
    for (const auto& gray : grays)
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            const double expected = (colorless ? gray.brightness : gray.spread[channel]) * kPortra400;
            const double measured = Spread(*sheet, gray.code[channel], channel);
            FO4HDR_CHECK(std::abs(measured - expected) <= expected * tolerance + step);
        }
}

struct TileStatistics
{
    Rgb mean{};
    Rgb spread{};
    Rgb right{};
    Rgb below{};
    Rgb correlation{};
};

// In spreads of the noise the tile stands for; neighbours wrap as the shader's do.
[[nodiscard]] TileStatistics MeasureTile(const FilmGrainSheet& sheet)
{
    constexpr double count = static_cast<double>(kEdge * kEdge);
    constexpr std::array<std::array<std::size_t, 2>, 3> pairs{{{0U, 1U}, {0U, 2U}, {1U, 2U}}};
    TileStatistics result;
    for (std::size_t y = 0; y < kEdge; ++y)
        for (std::size_t x = 0; x < kEdge; ++x)
        {
            Rgb value{};
            for (std::size_t channel = 0; channel < 3U; ++channel)
            {
                value[channel] = Texel(sheet, x, y, channel) * kRange;
                result.mean[channel] += value[channel] / count;
                result.spread[channel] += value[channel] * value[channel] / count;
                result.right[channel] +=
                    value[channel] * Texel(sheet, (x + 1U) % kEdge, y, channel) * kRange / count;
                result.below[channel] +=
                    value[channel] * Texel(sheet, x, (y + 1U) % kEdge, channel) * kRange / count;
            }
            for (std::size_t pair = 0; pair < pairs.size(); ++pair)
                result.correlation[pair] += value[pairs[pair][0]] * value[pairs[pair][1]] / count;
        }
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        result.right[channel] /= result.spread[channel];
        result.below[channel] /= result.spread[channel];
        result.spread[channel] = std::sqrt(result.spread[channel]);
    }
    return result;
}

void CheckTile(std::optional<double> peak, const Rgb& correlation)
{
    const auto sheet = BuildFilmGrainSheet(DefaultSource(peak));
    FO4HDR_CHECK(sheet != nullptr);
    if (!sheet) return;
    const auto tile = MeasureTile(*sheet);
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        FO4HDR_CHECK(std::abs(tile.mean[channel]) <= 0.02);
        FO4HDR_CHECK(std::abs(tile.spread[channel] - 1.0) <= 0.02);
        // spektrafilm's sampler and blur give neighbouring pixels a correlation of 0.52.
        FO4HDR_CHECK(std::abs(tile.right[channel] - 0.52) <= 0.02);
        FO4HDR_CHECK(std::abs(tile.below[channel] - 0.52) <= 0.02);
        FO4HDR_CHECK(std::abs(tile.correlation[channel] - correlation[channel]) <= 0.04);
    }
}

void TestGrainFollowsSpektrafilm()
{
    for (const bool colorless : {false, true})
    {
        CheckGrays(kSdrGrays, std::nullopt, colorless);
        CheckGrays(kHdrGrays, 1000.0, colorless);
    }
}

// A scan in BT.709 separates the dye layers far more than one in BT.2020, so each rendition
// needs its own tile.
void TestGrainTile()
{
    CheckTile(1000.0, {0.79, 0.49, 0.66});
    CheckTile(std::nullopt, {0.23, 0.01, 0.42});
}

// Coarser or finer noise, by the correlation its blur leaves between neighbours, at the film's own
// strength.
void TestGrainSize()
{
    struct Size { double percent; double neighbor; };
    const auto film = BuildFilmGrainSheet(DefaultSource(1000.0));
    FO4HDR_CHECK(film != nullptr);
    for (const auto& size : {Size{50.0, 0.02}, Size{200.0, 0.86}, Size{300.0, 0.94}})
    {
        auto source = DefaultSource(1000.0);
        source.sizePercent = size.percent;
        const auto sheet = BuildFilmGrainSheet(source);
        FO4HDR_CHECK(sheet != nullptr);
        if (!sheet || !film) return;
        const auto tile = MeasureTile(*sheet);
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            FO4HDR_CHECK(std::abs(tile.spread[channel] - 1.0) <= 0.02);
            FO4HDR_CHECK(std::abs(tile.right[channel] - size.neighbor) <= 0.02);
            FO4HDR_CHECK(std::abs(tile.below[channel] - size.neighbor) <= 0.02);
        }
        FO4HDR_CHECK(sheet->scale == film->scale);
        FO4HDR_CHECK(std::ranges::equal(std::span{sheet->texels}.subspan(kEdge * kEdge * 4U),
            std::span{film->texels}.subspan(kEdge * kEdge * 4U)));
    }
}

// The spread of a gray's brightness under the whole tile, against the sampler's.
[[nodiscard]] double BrightnessRatio(const FilmGrainSheet& sheet, const GrayOracle& gray, const Rgb& luminance)
{
    double squares = 0.0;
    for (std::size_t texel = 0; texel < kEdge * kEdge; ++texel)
    {
        double brightness = 0.0;
        for (std::size_t channel = 0; channel < 3U; ++channel)
            brightness += luminance[channel] * Texel(sheet, texel % kEdge, texel / kEdge, channel) * kRange *
                Spread(sheet, gray.code[channel], channel);
        squares += brightness * brightness;
    }
    return std::sqrt(squares / static_cast<double>(kEdge * kEdge)) / (gray.brightness * kPortra400);
}

// Grain Color takes the color out of the noise and leaves the brightness of the grain.
void CheckColor(std::span<const GrayOracle> grays, std::optional<double> peak, const Rgb& luminance)
{
    std::array<TileStatistics, 3> tiles;
    for (std::size_t half = 0; half < tiles.size(); ++half)
    {
        auto source = DefaultSource(peak);
        source.colorPercent = 50.0 * static_cast<double>(half);
        const auto sheet = BuildFilmGrainSheet(source);
        FO4HDR_CHECK(sheet != nullptr);
        if (!sheet) return;
        tiles[half] = MeasureTile(*sheet);
        // A tile holds one channel mix for the whole ramp, which its darkest and brightest grays
        // are far from.
        for (const auto& gray : grays.subspan(1U, 5U))
            FO4HDR_CHECK(std::abs(BrightnessRatio(*sheet, gray, luminance) - 1.0) <= 0.08);
    }
    for (std::size_t pair = 0; pair < 3U; ++pair)
    {
        FO4HDR_CHECK(std::abs(tiles[0].correlation[pair] - 1.0) <= 0.01);
        FO4HDR_CHECK(tiles[1].correlation[pair] < tiles[0].correlation[pair] - 0.05);
        FO4HDR_CHECK(tiles[2].correlation[pair] < tiles[1].correlation[pair] - 0.05);
    }
}

void TestGrainColor()
{
    CheckColor(kSdrGrays, std::nullopt, {0.2126, 0.7152, 0.0722});
    CheckColor(kHdrGrays, 1000.0, {0.2627, 0.6780, 0.0593});
}

void TestGrainSource()
{
    HdrSettings settings;
    settings.toneMapperParameters.spektrafilm.film = SpektrafilmFilm::kodakEktar100;
    settings.toneMapperParameters.spektrafilm.filmExposureEv = -1.0;
    settings.displayPeakNits = 600.0;
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    const auto borrowed = FilmGrainSourceFor(settings, false);
    FO4HDR_CHECK(borrowed.film.film == SpektrafilmFilm::kodakPortra400);
    FO4HDR_CHECK(borrowed.film.print == SpektrafilmPrint::kodakPortraEndura);
    FO4HDR_CHECK(borrowed.film.filmExposureEv == SpektrafilmParameters{}.filmExposureEv);
    FO4HDR_CHECK(borrowed.displayPeakNits == 600.0);

    settings.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    const auto own = FilmGrainSourceFor(settings, false);
    FO4HDR_CHECK(own.film.film == SpektrafilmFilm::kodakEktar100);
    FO4HDR_CHECK(own.film.print == RecommendedSpektrafilmPrint(SpektrafilmFilm::kodakEktar100));
    FO4HDR_CHECK(own.film.filmExposureEv == -1.0);
    // Auto Print and the same paper chosen by hand bake one sheet.
    settings.toneMapperParameters.spektrafilm.printAuto = false;
    settings.toneMapperParameters.spektrafilm.print = own.film.print;
    FO4HDR_CHECK(FilmGrainSourceFor(settings, false) == own);
    FO4HDR_CHECK(!FilmGrainSourceFor(settings, true).displayPeakNits.has_value());
    settings.filmGrainSizePercent = 150.0;
    settings.filmGrainColorPercent = 25.0;
    const auto adjusted = FilmGrainSourceFor(settings, false);
    FO4HDR_CHECK(adjusted.sizePercent == 150.0 && adjusted.colorPercent == 25.0);
}

// Black and everything past the print's white stay clean, and the strongest code fills the row.
void CheckStrengthRow(const FilmGrainSheet& sheet)
{
    FO4HDR_CHECK(std::isfinite(sheet.scale) && sheet.scale > 0.0F && sheet.scale < 0.5F);
    int strongest = 0;
    for (std::size_t entry = 0; entry < kEdge; ++entry)
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            const int texel = sheet.texels[(kEdge * kEdge + entry) * 4U + channel];
            FO4HDR_CHECK(texel >= 0);
            strongest = std::max(strongest, texel);
        }
    FO4HDR_CHECK(strongest == 127);
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        FO4HDR_CHECK(sheet.texels[kEdge * kEdge * 4U + channel] == 0);
        FO4HDR_CHECK(sheet.texels[(kEdge * kEdge + kEdge - 1U) * 4U + channel] == 0);
    }
}

void TestEveryFilmBakes()
{
    for (std::size_t film = 0; film < kSpektrafilmFilmCount; ++film)
        for (const auto peak : {std::optional<double>{}, std::optional<double>{1000.0}})
        {
            auto source = DefaultSource(peak);
            source.film.film = static_cast<SpektrafilmFilm>(film);
            source.film.print = RecommendedSpektrafilmPrint(source.film.film);
            const auto sheet = BuildFilmGrainSheet(source);
            FO4HDR_CHECK(sheet != nullptr);
            if (sheet) CheckStrengthRow(*sheet);
        }
}

// C200 on Ultra Endura with every coupler at its end prints a gray ramp the HDR gain curve
// refuses; its picture renders without the gain, and so does its grain.
void TestGrainWithoutHdrGain()
{
    auto source = DefaultSource(1000.0);
    source.film.film = SpektrafilmFilm::fujifilmC200;
    source.film.print = SpektrafilmPrint::kodakUltraEndura;
    source.film.couplersAmount = kMaximumSpektrafilmCouplersAmount;
    source.film.sameLayerInhibition = kMaximumSpektrafilmSameLayerInhibition;
    source.film.interLayerInhibition = kMaximumSpektrafilmInterLayerInhibition;
    const auto sheet = BuildFilmGrainSheet(source);
    FO4HDR_CHECK(sheet != nullptr);
    if (sheet) FO4HDR_CHECK(std::isfinite(sheet->scale) && sheet->scale > 0.0F);
    source.displayPeakNits = 1.0;
    FO4HDR_CHECK(BuildFilmGrainSheet(source) == nullptr);
}

void TestGrainOffsets()
{
    std::array<int, 16> regions{};
    for (std::uint64_t frame = 0; frame < 4096U; ++frame)
    {
        const auto offset = FilmGrainOffset(frame);
        FO4HDR_CHECK(offset[0] < kFilmGrainTileEdge && offset[1] < kFilmGrainTileEdge);
        FO4HDR_CHECK(offset != FilmGrainOffset(frame + 1U));
        ++regions[offset[1] / 64U * 4U + offset[0] / 64U];
    }
    // 256 frames in each sixteenth of the tile, give or take five spreads.
    FO4HDR_CHECK(std::ranges::all_of(regions, [](int count) { return count > 176 && count < 336; }));
}

}  // namespace

void RunFilmGrainTests()
{
    TestGrainFollowsSpektrafilm();
    TestGrainTile();
    TestGrainSize();
    TestGrainColor();
    TestGrainSource();
    TestEveryFilmBakes();
    TestGrainWithoutHdrGain();
    TestGrainOffsets();
}

}  // namespace fo4hdr::tests
