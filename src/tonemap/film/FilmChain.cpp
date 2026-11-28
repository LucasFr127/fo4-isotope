// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/stages/printing.py
// Modified by FO4Isotope on 2026-11-29: a double-precision C++ adaptation of
// spektrafilm's per-pixel chain in its lut_mode regime, from runtime/stages
// (filming.py, printing.py, scanning.py), runtime/services/color_reference.py,
// model (couplers.py, develop.py, color_filters.py, density_curves.py),
// utils/spectral_upsampling.py, utils/fast_interp_lut.py and
// utils/morph_curves.py, for Kodak Portra 400 printed on Kodak Portra Endura
// with the scanner's black and white correction on. Grain, halation, coupler
// diffusion, glare, blurs, auto exposure and every other spatial, stochastic
// or image-global effect are omitted; the film's hanatos2025 exposure table and
// the Colour matrices are compiled data. The CommonLib exceptions do not apply
// to this file.

#include "FilmModel.hpp"

#include "FilmData.generated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

namespace fo4hdr::film {
namespace {

using Curve = std::array<double, kCurveSize>;

constexpr int kTcSide{static_cast<int>(data::kTcLutSide)};

constexpr double kMidGray{0.184};
constexpr double kLogFloor{1e-10};
// GrainParams.density_min: the clearest negative, which prints the black reference.
constexpr double kFilmClearDensity{0.03};
// params_builder.py's DIR couplers for a negative: same-layer gammas and the
// interlayer ones, donor rows and receiver columns, at amount and inhibition 1.
constexpr Mat3 kNegativeCouplers{
    0.336, 0.353, 0.302,
    0.154, 0.319, 0.353,
    0.168, 0.226, 0.273};
// color_filters.py's custom dichroics: edges and transitions in nm for the
// yellow, magenta short, magenta long and cyan filters.
constexpr std::array<double, 4> kDichroicEdges{516.0, 500.0, 610.0, 607.0};
constexpr std::array<double, 4> kDichroicTransitions{12.0, 8.0, 8.0, 8.0};

[[nodiscard]] Vec3 Apply(const Mat3& matrix, const Vec3& value) noexcept
{
    return {matrix[0] * value[0] + matrix[1] * value[1] + matrix[2] * value[2],
        matrix[3] * value[0] + matrix[4] * value[1] + matrix[5] * value[2],
        matrix[6] * value[0] + matrix[7] * value[1] + matrix[8] * value[2]};
}

// np.interp and fast_interp: linear between samples of a rising axis, the end
// values held outside it.
[[nodiscard]] double Interpolate(
    double x, std::span<const double> xs, std::span<const double> ys) noexcept
{
    if (!(x > xs.front())) return ys.front();
    if (x >= xs.back()) return ys.back();
    const auto high =
        static_cast<std::size_t>(std::upper_bound(xs.begin(), xs.end(), x) - xs.begin());
    const auto low = high - 1U;
    return ys[low] + (x - xs[low]) / (xs[high] - xs[low]) * (ys[high] - ys[low]);
}

[[nodiscard]] double Transmittance(double density) noexcept
{
    return std::exp(-density * std::numbers::ln10);
}

[[nodiscard]] double Log10Floor(double value) noexcept
{
    return std::log10(std::max(value, 0.0) + kLogFloor);
}

// fast_interp_lut.mitchell_weight, B = C = 1/3.
[[nodiscard]] double MitchellWeight(double t) noexcept
{
    constexpr double b = 1.0 / 3.0;
    constexpr double c = 1.0 / 3.0;
    const double x = std::abs(t);
    if (x < 1.0)
        return (1.0 / 6.0) * ((12.0 - 9.0 * b - 6.0 * c) * x * x * x +
            (-18.0 + 12.0 * b + 6.0 * c) * x * x + (6.0 - 2.0 * b));
    if (x < 2.0)
        return (1.0 / 6.0) * ((-b - 6.0 * c) * x * x * x + (6.0 * b + 30.0 * c) * x * x +
            (-12.0 * b - 48.0 * c) * x + (8.0 * b + 24.0 * c));
    return 0.0;
}

// A position in the tc_lut's square, in texels.
struct TcPoint
{
    double x;
    double y;
};

// One axis's four taps: their reflected indices and Mitchell weights.
struct CubicTaps
{
    std::array<int, 4> index{};
    std::array<double, 4> weight{};
};

[[nodiscard]] int ReflectIndex(int index) noexcept
{
    if (index < 0) return -index;
    return index >= kTcSide ? 2 * (kTcSide - 1) - index : index;
}

[[nodiscard]] CubicTaps CubicCoordinate(double coordinate) noexcept
{
    const double upper = static_cast<double>(kTcSide - 1);
    coordinate = coordinate <= 0.0 ? 0.0 : std::min(coordinate, upper);
    int base = kTcSide - 2;
    double fraction = 1.0;
    if (coordinate < upper)
    {
        const double floor = std::floor(coordinate);
        base = static_cast<int>(floor);
        fraction = coordinate - floor;
    }
    CubicTaps taps;
    for (int tap = 0; tap < 4; ++tap)
    {
        taps.index[static_cast<std::size_t>(tap)] = ReflectIndex(base - 1 + tap);
        taps.weight[static_cast<std::size_t>(tap)] =
            MitchellWeight(fraction + 1.0 - static_cast<double>(tap));
    }
    return taps;
}

// _cubic_interp_lut_at_2d: a Mitchell bicubic read of the tc_lut with
// reflected edges and the weights renormalised.
[[nodiscard]] Vec3 SampleTcLut(const TcPoint& point) noexcept
{
    const auto xs = CubicCoordinate(point.x);
    const auto ys = CubicCoordinate(point.y);
    Vec3 sum{};
    double weightSum = 0.0;
    for (std::size_t tap = 0; tap < 16U; ++tap)
    {
        const auto i = tap / 4U;
        const auto j = tap % 4U;
        const double weight = xs.weight[i] * ys.weight[j];
        weightSum += weight;
        const auto texel = static_cast<std::size_t>((xs.index[i] * kTcSide + ys.index[j]) * 3);
        for (std::size_t channel = 0; channel < 3U; ++channel)
            sum[channel] += weight * static_cast<double>(data::kTcLut[texel + channel]);
    }
    // Mitchell's weights sum to 1, so the renormalisation never divides by 0.
    for (auto& channel : sum) channel /= weightSum;
    return sum;
}

// rgb_to_raw_hanatos2025: the exposure of each film layer, scaled so mid-grey is near 1.
[[nodiscard]] Vec3 FilmRaw(const Mat3& rgbToXyz, const Vec3& rgb) noexcept
{
    const auto xyz = Apply(rgbToXyz, rgb);
    double brightness = xyz[0] + xyz[1] + xyz[2];
    const double denominator = std::max(brightness, kLogFloor);
    const double x = xyz[0] / denominator;
    const double y = xyz[1] / denominator;
    // _tri2quad: the table's square coordinates of the xy triangle.
    const double squareY = std::clamp(y / std::max(1.0 - x, kLogFloor), 0.0, 1.0);
    const double squareX = std::clamp((1.0 - x) * (1.0 - x), 0.0, 1.0);
    if (!std::isfinite(brightness)) brightness = 0.0;
    constexpr double scale = static_cast<double>(data::kTcLutSide - 1U);
    auto raw = SampleTcLut({squareX * scale, squareY * scale});
    for (auto& channel : raw) channel *= brightness;
    return raw;
}

[[nodiscard]] Curve CurveColumn(
    const std::array<double, kCurveSize * 3U>& curves, std::size_t channel) noexcept
{
    Curve column{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        column[sample] = curves[sample * 3U + channel];
    return column;
}

// develop(): the normalised curves, the DIR inhibitors' exposure correction
// from the uninhibited density, and the pre-coupler curves read at it.
[[nodiscard]] Vec3 DevelopFilm(const FilmModel& model, const Vec3& logRaw) noexcept
{
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] =
            Interpolate(logRaw[channel], data::kFilmLogExposure, model.filmCurves[channel]);
    Vec3 inhibited{};
    for (std::size_t receiver = 0; receiver < 3U; ++receiver)
    {
        double correction = 0.0;
        for (std::size_t donor = 0; donor < 3U; ++donor)
            correction += density[donor] * model.couplers[donor * 3U + receiver];
        inhibited[receiver] = Interpolate(logRaw[receiver] - correction, data::kFilmLogExposure,
            model.preCouplerCurves[receiver]);
    }
    return inhibited;
}

// _film_cmy_to_print_log_raw's raw paper exposure, before the mid-grey gain.
[[nodiscard]] Vec3 PaperExposure(const FilmModel& model, const Vec3& density) noexcept
{
    Vec3 raw{};
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
    {
        const auto row = wavelength * 3U;
        const double spectral = density[0] * data::kFilmChannelDensity[row] +
            density[1] * data::kFilmChannelDensity[row + 1U] +
            density[2] * data::kFilmChannelDensity[row + 2U] + data::kFilmBaseDensity[wavelength];
        // density_to_light: a wavelength with no data transmits nothing.
        const double light = Transmittance(spectral) * model.printLight[wavelength];
        if (std::isnan(light)) continue;
        for (std::size_t channel = 0; channel < 3U; ++channel)
            raw[channel] += light * model.paperSensitivity[wavelength][channel];
    }
    return raw;
}

[[nodiscard]] Vec3 PrintLogRaw(const FilmModel& model, const Vec3& density) noexcept
{
    auto raw = PaperExposure(model, density);
    for (auto& channel : raw) channel = Log10Floor(channel * model.printGain);
    return raw;
}

// scanning.cmy_to_log_xyz, returned linear: the print viewed under its illuminant.
[[nodiscard]] Vec3 ScanXyz(const FilmModel& model, const Vec3& density) noexcept
{
    Vec3 xyz{};
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
    {
        const auto row = wavelength * 3U;
        const double spectral = density[0] * data::kPaperChannelDensity[row] +
            density[1] * data::kPaperChannelDensity[row + 1U] +
            density[2] * data::kPaperChannelDensity[row + 2U] + data::kPaperBaseDensity[wavelength];
        const double light = Transmittance(spectral) * data::kScanIlluminant[wavelength];
        if (std::isnan(light)) continue;
        for (std::size_t component = 0; component < 3U; ++component)
            xyz[component] += light * data::kCmfs[row + component];
    }
    for (auto& component : xyz)
        component = std::max(component / model.scanNormalization, 0.0) + kLogFloor;
    return xyz;
}

[[nodiscard]] Vec3 DevelopPaperReference(const Vec3& logRaw) noexcept
{
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] = Interpolate(logRaw[channel], data::kPaperLogExposure,
            CurveColumn(data::kPaperDensityCurves, channel));
    return density;
}

// compute_density_curves_before_dir_couplers: the curve that, inhibited,
// reproduces the data sheet's curve on a neutral ramp.
[[nodiscard]] Curve PreCouplerCurve(const FilmModel& model, std::size_t receiver) noexcept
{
    Curve shifted{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
    {
        double amount = 0.0;
        for (std::size_t donor = 0; donor < 3U; ++donor)
            amount += model.filmCurves[donor][sample] * model.couplers[donor * 3U + receiver];
        shifted[sample] = data::kFilmLogExposure[sample] - amount;
    }
    Curve curve{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        curve[sample] =
            Interpolate(data::kFilmLogExposure[sample], shifted, model.filmCurves[receiver]);
    return curve;
}

void PrepareFilmCurves(FilmModel& model) noexcept
{
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        auto column = CurveColumn(data::kFilmDensityCurves, channel);
        const double minimum = std::ranges::min(column);
        std::ranges::transform(
            column, column.begin(), [minimum](double value) { return value - minimum; });
        model.filmCurves[channel] = column;
    }
    model.couplers = kNegativeCouplers;
    for (std::size_t receiver = 0; receiver < 3U; ++receiver)
        model.preCouplerCurves[receiver] = PreCouplerCurve(model, receiver);
}

// The enlarger light through the dichroics at the neutral pack (color_enlarger).
void PreparePrintLight(FilmModel& model) noexcept
{
    std::array<double, 3> transmittance{};
    for (std::size_t filter = 0; filter < 3U; ++filter)
        transmittance[filter] = std::pow(10.0, -data::kNeutralPrintFiltersCmy[filter] / 100.0);
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
    {
        const double lambda = 380.0 + 5.0 * static_cast<double>(wavelength);
        const double magenta = lambda <= 550.0 ?
            -std::erf((lambda - kDichroicEdges[1]) / kDichroicTransitions[1]) :
            std::erf((lambda - kDichroicEdges[2]) / kDichroicTransitions[2]);
        const std::array<double, 3> filters{
            -std::erf((lambda - kDichroicEdges[3]) / kDichroicTransitions[3]) / 2.0 + 0.5,
            magenta / 2.0 + 0.5,
            std::erf((lambda - kDichroicEdges[0]) / kDichroicTransitions[0]) / 2.0 + 0.5};
        double total = 1.0;
        for (std::size_t filter = 0; filter < 3U; ++filter)
            total *= 1.0 - (1.0 - filters[filter]) * (1.0 - transmittance[filter]);
        model.printLight[wavelength] = data::kEnlargerIlluminant[wavelength] * total;
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            const double sensitivity =
                std::pow(10.0, data::kPaperLogSensitivity[wavelength * 3U + channel]);
            model.paperSensitivity[wavelength][channel] =
                std::isfinite(sensitivity) ? sensitivity : 0.0;
        }
    }
}

// _compute_exposure_factor_midgray: one gain that exposes the paper to a 0.184
// grey's geometric-mean raw of 1. The grey is read through colour's sRGB matrix
// on the raw, uninhibited curves, as filming.py does.
void PreparePrintGain(FilmModel& model) noexcept
{
    const auto raw = FilmRaw(data::kRgbToXyzSrgbD55, {kMidGray, kMidGray, kMidGray});
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] = Interpolate(std::log10(raw[channel] + kLogFloor), data::kFilmLogExposure,
            CurveColumn(data::kFilmDensityCurves, channel));
    const auto exposure = PaperExposure(model, density);
    double logSum = 0.0;
    for (const auto channel : exposure) logSum += std::log(std::max(channel, kLogFloor));
    model.printGain = 1.0 / std::exp(logSum / 3.0);
}

// morph_curves._evaluate_fitted_density: the paper's CDF-sum curves sampled on its grid.
void PreparePrintCurves(FilmModel& model) noexcept
{
    for (std::size_t channel = 0; channel < 3U; ++channel)
        for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        {
            double density = 0.0;
            for (std::size_t layer = 0; layer < 3U; ++layer)
            {
                const auto index = channel * 3U + layer;
                const double z =
                    (data::kPaperLogExposure[sample] - data::kPaperCurveCenters[index]) /
                    data::kPaperCurveSigmas[index];
                density += data::kPaperCurveAmplitudes[index] * 0.5 *
                    std::erfc(-z / std::numbers::sqrt2);
            }
            model.printCurves[channel][sample] = density;
        }
}

// color_reference.py: the scan's black and white references, the linear
// correction that takes them to the scanner's levels, and the print-exposure
// re-timing that keeps a 0.184 grey at 0.184 through it.
void PrepareBlackWhiteCorrection(FilmModel& model) noexcept
{
    double scan = 0.0;
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
        scan += data::kScanIlluminant[wavelength] * data::kCmfs[wavelength * 3U + 1U];
    model.scanNormalization = scan;

    Vec3 white{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const auto column = CurveColumn(data::kFilmDensityCurves, channel);
        white[channel] = *std::max_element(column.begin(), column.end());
    }
    const Vec3 black{-kFilmClearDensity, -kFilmClearDensity, -kFilmClearDensity};
    const double yBlack = ScanXyz(model, DevelopPaperReference(PrintLogRaw(model, black)))[1];
    const double yWhite = ScanXyz(model, DevelopPaperReference(PrintLogRaw(model, white)))[1];
    const double whiteLevel = data::kScannerLevels[0];
    const double blackLevel = data::kScannerLevels[1];
    model.whiteScale = (whiteLevel - blackLevel) / (yWhite - yBlack + kLogFloor);
    model.blackOffset = blackLevel - model.whiteScale * yBlack;

    std::array<double, kCurveSize> average{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        average[sample] = (data::kPaperDensityCurves[sample * 3U] +
            data::kPaperDensityCurves[sample * 3U + 1U] +
            data::kPaperDensityCurves[sample * 3U + 2U]) / 3.0;
    double baseSum = 0.0;
    for (const auto base : data::kPaperBaseDensity) baseSum += base;
    const double baseAverage = baseSum / static_cast<double>(kSpectrumSize);
    const double corrected = (kMidGray - model.blackOffset) / model.whiteScale;
    const auto exposureAt = [&average, baseAverage](double density) noexcept {
        return Interpolate(density - baseAverage, average, data::kPaperLogExposure);
    };
    model.printCorrection = std::pow(
        10.0, exposureAt(-std::log10(corrected)) - exposureAt(-std::log10(kMidGray)));
}

}  // namespace

bool BuildFilmModel(OutputGamut gamut, bool lightness, FilmModel& model) noexcept
{
    model = {};
    model.rgbToXyz = data::kRgbToXyzBt709D55;
    PrepareFilmCurves(model);
    PreparePrintLight(model);
    PreparePrintGain(model);
    PreparePrintCurves(model);
    PrepareBlackWhiteCorrection(model);
    model.xyzToRgb = gamut == OutputGamut::bt709 ? data::kXyzToBt709D50 : data::kXyzToBt2020D50;
    return std::isfinite(model.printGain) && std::isfinite(model.printCorrection) &&
        std::isfinite(model.whiteScale) && model.whiteScale > 0.0 &&
        BuildGamutCompression(gamut, lightness, model.gamut);
}

Vec3 EvaluateFilm(const FilmModel& model, Vec3 sceneLinearBt709, FilmStages* stages) noexcept
{
    auto logExposure = FilmRaw(model.rgbToXyz, sceneLinearBt709);
    for (auto& channel : logExposure) channel = Log10Floor(channel);
    const auto filmDensity = DevelopFilm(model, logExposure);
    // printing.expose: the gain, the print exposure of 1, then the re-timing.
    auto printLogExposure = PrintLogRaw(model, filmDensity);
    for (auto& channel : printLogExposure)
        channel = Log10Floor(std::pow(10.0, channel) * model.printCorrection);
    Vec3 printDensity{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        printDensity[channel] = Interpolate(printLogExposure[channel], data::kPaperLogExposure,
            model.printCurves[channel]);
    auto xyz = ScanXyz(model, printDensity);
    const double luminance = xyz[1];
    const double corrected = std::clamp(model.whiteScale * luminance + model.blackOffset, 0.0, 1.0);
    const double scale = corrected / (luminance + kLogFloor);
    for (auto& component : xyz) component *= scale;
    const auto rgb = CompressGamut(model.gamut, Apply(model.xyzToRgb, xyz));
    if (stages != nullptr)
        *stages = {logExposure, filmDensity, printLogExposure, printDensity, rgb};
    return rgb;
}

}  // namespace fo4hdr::film
