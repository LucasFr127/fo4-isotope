// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/stages/printing.py
// Modified by FO4Isotope on 2026-11-29: a double-precision C++ adaptation of
// spektrafilm's per-pixel chain in its lut_mode regime, from runtime/stages
// (filming.py, printing.py, scanning.py), runtime/services/color_reference.py,
// model (couplers.py, develop.py, color_filters.py, density_curves.py),
// utils/spectral_upsampling.py, utils/fast_interp_lut.py and
// utils/morph_curves.py, for the selected film and paper. The film exposure,
// print exposure and its auto compensation, the scanner's corrections, which
// lut_mode turns off, and the couplers, print filters, preflash and print
// chemistry are the tone mapper's settings. Grain, halation, coupler diffusion,
// glare, blurs, auto exposure and every other spatial, stochastic or
// image-global effect are omitted; the films' hanatos2025 exposure tables and
// the Colour matrices are compiled data. The CommonLib exceptions do not apply
// to this file.

#include "FilmModel.hpp"

#include "FilmData.generated.hpp"
#include "FilmStocks.hpp"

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
// params_builder.py's DIR coupler gammas for every negative: same-layer on the
// diagonal, inter-layer off it, donor rows and receiver columns.
constexpr Mat3 kNegativeCouplerGammas{
    0.336, 0.353, 0.302,
    0.154, 0.319, 0.353,
    0.168, 0.226, 0.273};
// morph_curves.SIGMA_FLOOR: the narrowest a morphed print layer gets.
constexpr double kSigmaFloor{0.05};
// colour's eotf_sRGB switches to its power segment above this code value.
constexpr double kSrgbLinearLimit{0.0031308 * 12.92};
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
[[nodiscard]] Vec3 SampleTcLut(std::span<const float, kTcLutValues> lut, const TcPoint& point) noexcept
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
            sum[channel] += weight * static_cast<double>(lut[texel + channel]);
    }
    // Mitchell's weights sum to 1, so the renormalisation never divides by 0.
    for (auto& channel : sum) channel /= weightSum;
    return sum;
}

// rgb_to_raw_hanatos2025: the exposure of each film layer, scaled so mid-grey is near 1.
[[nodiscard]] Vec3 FilmRaw(const NegativeStock& film, const Mat3& rgbToXyz, const Vec3& rgb) noexcept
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
    auto raw = SampleTcLut(film.tcLut, {squareX * scale, squareY * scale});
    for (auto& channel : raw) channel *= brightness;
    return raw;
}

[[nodiscard]] Curve CurveColumn(
    std::span<const double, kCurveSize * 3U> curves, std::size_t channel) noexcept
{
    Curve column{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        column[sample] = curves[sample * 3U + channel];
    return column;
}

// develop(): the normalised curves, the DIR inhibitors' exposure correction
// from the uninhibited density, and the pre-coupler curves read at it. Inactive
// couplers leave the uninhibited density.
[[nodiscard]] Vec3 DevelopFilm(const FilmModel& model, const Vec3& logRaw) noexcept
{
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] =
            Interpolate(logRaw[channel], model.film->logExposure, model.filmCurves[channel]);
    if (!model.couplersEnabled) return density;
    Vec3 inhibited{};
    for (std::size_t receiver = 0; receiver < 3U; ++receiver)
    {
        double correction = 0.0;
        for (std::size_t donor = 0; donor < 3U; ++donor)
            correction += density[donor] * model.couplers[donor * 3U + receiver];
        inhibited[receiver] = Interpolate(logRaw[receiver] - correction, model.film->logExposure,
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
        const auto& film = *model.film;
        const double spectral = density[0] * film.channelDensity[row] +
            density[1] * film.channelDensity[row + 1U] +
            density[2] * film.channelDensity[row + 2U] + film.baseDensity[wavelength];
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
    for (std::size_t channel = 0; channel < 3U; ++channel)
        raw[channel] = Log10Floor(raw[channel] * model.printGain + model.preflash[channel]);
    return raw;
}

// scanning.cmy_to_log_xyz, returned linear: the print viewed under its illuminant.
[[nodiscard]] Vec3 ScanXyz(const FilmModel& model, const Vec3& density) noexcept
{
    Vec3 xyz{};
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
    {
        const auto row = wavelength * 3U;
        const auto& paper = *model.paper;
        const double spectral = density[0] * paper.channelDensity[row] +
            density[1] * paper.channelDensity[row + 1U] +
            density[2] * paper.channelDensity[row + 2U] + paper.baseDensity[wavelength];
        const double light = Transmittance(spectral) * paper.viewingIlluminant[wavelength];
        if (std::isnan(light)) continue;
        for (std::size_t component = 0; component < 3U; ++component)
            xyz[component] += light * data::kCmfs[row + component];
    }
    for (auto& component : xyz)
        component = std::max(component / model.scanNormalization, 0.0) + kLogFloor;
    return xyz;
}

[[nodiscard]] Vec3 DevelopPaperReference(const PrintStock& paper, const Vec3& logRaw) noexcept
{
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] = Interpolate(logRaw[channel], paper.logExposure,
            CurveColumn(paper.densityCurves, channel));
    return density;
}

// compute_density_curves_before_dir_couplers: the curve that, inhibited,
// reproduces the data sheet's curve on a neutral ramp.
[[nodiscard]] Curve PreCouplerCurve(const FilmModel& model, std::size_t receiver) noexcept
{
    const auto logExposure = model.film->logExposure;
    Curve shifted{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
    {
        double amount = 0.0;
        for (std::size_t donor = 0; donor < 3U; ++donor)
            amount += model.filmCurves[donor][sample] * model.couplers[donor * 3U + receiver];
        shifted[sample] = logExposure[sample] - amount;
    }
    Curve curve{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        curve[sample] = Interpolate(logExposure[sample], shifted, model.filmCurves[receiver]);
    return curve;
}

// compute_dir_couplers_matrix times Amount: the same-layer gammas scaled by
// Same-Layer Inhibition, the inter-layer ones by Inter-Layer Inhibition.
[[nodiscard]] Mat3 CouplerMatrix(const SpektrafilmParameters& parameters) noexcept
{
    Mat3 matrix{};
    for (std::size_t index = 0; index < matrix.size(); ++index)
    {
        // Indices 0, 4 and 8 are the diagonal.
        const double inhibition = index % 4U == 0U ?
            parameters.sameLayerInhibition : parameters.interLayerInhibition;
        matrix[index] = kNegativeCouplerGammas[index] * inhibition * parameters.couplersAmount;
    }
    return matrix;
}

void PrepareFilmCurves(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        auto column = CurveColumn(model.film->densityCurves, channel);
        const double minimum = std::ranges::min(column);
        std::ranges::transform(
            column, column.begin(), [minimum](double value) { return value - minimum; });
        model.filmCurves[channel] = column;
    }
    model.couplersEnabled = parameters.couplersEnabled;
    if (!model.couplersEnabled) return;
    model.couplers = CouplerMatrix(parameters);
    for (std::size_t receiver = 0; receiver < 3U; ++receiver)
        model.preCouplerCurves[receiver] = PreCouplerCurve(model, receiver);
}

// color_enlarger: the enlarger's lamp through the dichroics at a pack in Kodak CC C/M/Y.
[[nodiscard]] std::array<double, kSpectrumSize> EnlargerLight(const Vec3& filtersCc) noexcept
{
    std::array<double, 3> transmittance{};
    for (std::size_t filter = 0; filter < 3U; ++filter)
        transmittance[filter] = std::pow(10.0, -filtersCc[filter] / 100.0);
    std::array<double, kSpectrumSize> light{};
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
        light[wavelength] = data::kEnlargerIlluminant[wavelength] * total;
    }
    return light;
}

// enlarger_filtered_illuminant: the neutral pack shifted by Print Y and M Filter,
// and the paper's spectral sensitivities.
void PreparePrintLight(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    const auto& neutral = model.neutralFilters;
    model.printLight = EnlargerLight({neutral[0], neutral[1] + parameters.printMFilterCc,
        neutral[2] + parameters.printYFilterCc});
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
        for (std::size_t channel = 0; channel < 3U; ++channel)
        {
            const double sensitivity =
                std::pow(10.0, model.paper->logSensitivity[wavelength * 3U + channel]);
            model.paperSensitivity[wavelength][channel] =
                std::isfinite(sensitivity) ? sensitivity : 0.0;
        }
}

// _compute_raw_preflash: the film's base, lit through the neutral pack shifted
// by the preflash filters, exposes the paper outside the mid-grey gain.
void PreparePreflash(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    if (!(parameters.preflashExposure > 0.0)) return;
    const auto& neutral = model.neutralFilters;
    const auto light = EnlargerLight({neutral[0], neutral[1] + parameters.preflashMFilterCc,
        neutral[2] + parameters.preflashYFilterCc});
    Vec3 raw{};
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
    {
        const double through =
            Transmittance(model.film->baseDensity[wavelength]) * light[wavelength];
        if (std::isnan(through)) continue;
        for (std::size_t channel = 0; channel < 3U; ++channel)
            raw[channel] += through * model.paperSensitivity[wavelength][channel];
    }
    for (std::size_t channel = 0; channel < 3U; ++channel)
        model.preflash[channel] = raw[channel] * parameters.preflashExposure;
}

// _compute_exposure_factor_midgray: one gain that exposes the paper to a grey's
// geometric-mean raw of 1. With Auto Compensation the grey is 0.184 at Film
// Exposure, so the print is re-timed for the negative; without it, 0.184. The
// grey is read through colour's sRGB matrix on the raw, uninhibited curves, as
// filming.py does.
void PreparePrintGain(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    const auto& film = *model.film;
    const double gray = parameters.printAutoCompensation ?
        kMidGray * std::pow(2.0, parameters.filmExposureEv) : kMidGray;
    const auto raw = FilmRaw(film, film.srgbToXyz, {gray, gray, gray});
    Vec3 density{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        density[channel] = Interpolate(std::log10(raw[channel] + kLogFloor), film.logExposure,
            CurveColumn(film.densityCurves, channel));
    const auto exposure = PaperExposure(model, density);
    double logSum = 0.0;
    for (const auto channel : exposure) logSum += std::log(std::max(channel, kLogFloor));
    model.printGain = 1.0 / std::exp(logSum / 3.0);
}

// One channel's three CDF layers in a paper's curve model.
struct PrintLayers
{
    Vec3 centers{};
    Vec3 amplitudes{};
    Vec3 sigmas{};
};

// _gumbel_matched_cdf: a Gumbel-max CDF with the normal CDF's median.
[[nodiscard]] double GumbelCdf(double z) noexcept
{
    const double location = -std::log(std::numbers::ln2);
    const double width = 0.5 * std::numbers::ln2 * std::sqrt(2.0 * std::numbers::pi);
    return std::exp(-std::exp(-(z / width + location)));
}

// _layer_cdf for a negative-working paper: the normal CDF, blended toward the
// Gumbel CDF by Developer Exhaustion.
[[nodiscard]] double LayerCdf(double z, double exhaustion) noexcept
{
    const double normal = 0.5 * std::erfc(-z / std::numbers::sqrt2);
    return exhaustion > 0.0 ? (1.0 - exhaustion) * normal + exhaustion * GumbelCdf(z) : normal;
}

// _evaluate_channel_density with every center moved by offset.
[[nodiscard]] double LayerDensity(
    const PrintLayers& layers, double logExposure, double offset, double exhaustion) noexcept
{
    double density = 0.0;
    for (std::size_t layer = 0; layer < 3U; ++layer)
    {
        const double z = (logExposure - (layers.centers[layer] + offset)) / layers.sigmas[layer];
        density += layers.amplitudes[layer] * LayerCdf(z, exhaustion);
    }
    return density;
}

// brentq's root within its xtol of 1e-10, by bisecting the sign change.
template <typename Function>
[[nodiscard]] double BisectRoot(
    const Function& function, double low, double high, double lowValue) noexcept
{
    for (int step = 0; step < 64 && high - low > 1e-12; ++step)
    {
        const double middle = 0.5 * (low + high);
        const double value = function(middle);
        if (value == 0.0) return middle;
        if ((value < 0.0) == (lowValue < 0.0))
        {
            low = middle;
            lowValue = value;
        }
        else
            high = middle;
    }
    return 0.5 * (low + high);
}

// _developer_exhaustion_center_offset: the shift of a channel's centers that
// keeps its density at log exposure 0 under the Gumbel mix, searched in
// upstream's widening brackets; 0 when none holds a sign change.
[[nodiscard]] double ExhaustionOffset(const PrintLayers& layers, double exhaustion) noexcept
{
    // np.allclose(mix, 0.0).
    if (std::abs(exhaustion) <= 1e-8) return 0.0;
    const double target = LayerDensity(layers, 0.0, 0.0, 0.0);
    const auto residual = [&layers, exhaustion, target](double offset) noexcept {
        return LayerDensity(layers, 0.0, offset, exhaustion) - target;
    };
    if (std::abs(residual(0.0)) <= 1e-12) return 0.0;
    double low = -0.25;
    double high = 0.25;
    for (int widening = 0; widening < 12; ++widening)
    {
        const double lowValue = residual(low);
        const double highValue = residual(high);
        if (lowValue == 0.0) return low;
        if (highValue == 0.0) return high;
        if (lowValue * highValue < 0.0) return BisectRoot(residual, low, high, lowValue);
        low *= 2.0;
        high *= 2.0;
    }
    return 0.0;
}

// _morph_channel_params: each layer's center and sigma over its gamma, the sigma
// no narrower than kSigmaFloor, then the exhaustion's center offset. Layers
// rank fast to slow by center, and the middle layer takes Gamma Factor Slow
// like the slow one, as upstream maps them.
[[nodiscard]] PrintLayers MorphLayers(
    const PrintStock& paper, const SpektrafilmParameters& parameters, std::size_t channel) noexcept
{
    PrintLayers layers{};
    for (std::size_t layer = 0; layer < 3U; ++layer)
    {
        layers.centers[layer] = paper.curveCenters[channel * 3U + layer];
        layers.amplitudes[layer] = paper.curveAmplitudes[channel * 3U + layer];
        layers.sigmas[layer] = paper.curveSigmas[channel * 3U + layer];
    }
    std::array<std::size_t, 3> bySpeed{0U, 1U, 2U};
    std::ranges::stable_sort(
        bySpeed, {}, [&layers](std::size_t layer) { return layers.centers[layer]; });
    const Vec3 channelGammas{
        parameters.gammaFactorRed, parameters.gammaFactorGreen, parameters.gammaFactorBlue};
    const double gamma = parameters.gammaFactor * channelGammas[channel];
    for (std::size_t rank = 0; rank < 3U; ++rank)
    {
        const double layerGamma =
            gamma * (rank == 0U ? parameters.gammaFactorFast : parameters.gammaFactorSlow);
        const auto layer = bySpeed[rank];
        layers.sigmas[layer] = std::max(layers.sigmas[layer] / layerGamma, kSigmaFloor);
        layers.centers[layer] /= layerGamma;
    }
    const double offset = ExhaustionOffset(layers, parameters.developerExhaustion);
    for (auto& center : layers.centers) center += offset;
    return layers;
}

// apply_print_curves_morph: the paper's morphed CDF-sum curves sampled on its grid.
void PreparePrintCurves(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    const auto& paper = *model.paper;
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const auto layers = MorphLayers(paper, parameters, channel);
        for (std::size_t sample = 0; sample < kCurveSize; ++sample)
            model.printCurves[channel][sample] = LayerDensity(
                layers, paper.logExposure[sample], 0.0, parameters.developerExhaustion);
    }
}

// The scan's Y of the prints of the clearest and the densest negative.
struct ScanReferences
{
    double black{};
    double white{};
};

[[nodiscard]] ScanReferences ScanBlackAndWhite(const FilmModel& model) noexcept
{
    Vec3 white{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const auto column = CurveColumn(model.film->densityCurves, channel);
        white[channel] = *std::max_element(column.begin(), column.end());
    }
    const Vec3 black{-kFilmClearDensity, -kFilmClearDensity, -kFilmClearDensity};
    const auto& paper = *model.paper;
    return {ScanXyz(model, DevelopPaperReference(paper, PrintLogRaw(model, black)))[1],
        ScanXyz(model, DevelopPaperReference(paper, PrintLogRaw(model, white)))[1]};
}

// color_reference.py: the linear correction that takes the scan's black and
// white references to the scanner's levels, and the print-exposure re-timing
// that keeps a 0.184 grey at 0.184 through it. A correction that is off keeps
// its reference where it is; with both off, the scan is left as it is.
void PrepareBlackWhiteCorrection(FilmModel& model, const SpektrafilmParameters& parameters) noexcept
{
    double scan = 0.0;
    for (std::size_t wavelength = 0; wavelength < kSpectrumSize; ++wavelength)
        scan += model.paper->viewingIlluminant[wavelength] * data::kCmfs[wavelength * 3U + 1U];
    model.scanNormalization = scan;
    model.scanCorrection = parameters.whiteCorrection || parameters.blackCorrection;
    model.whiteScale = 1.0;
    model.printCorrection = 1.0;
    if (!model.scanCorrection) return;

    const auto references = ScanBlackAndWhite(model);
    const double whiteLevel = parameters.whiteCorrection ?
        DecodeScannerLevel(parameters.whiteLevel) : references.white;
    const double blackLevel = parameters.blackCorrection ?
        DecodeScannerLevel(parameters.blackLevel) : references.black;
    model.whiteScale =
        (whiteLevel - blackLevel) / (references.white - references.black + kLogFloor);
    model.blackOffset = blackLevel - model.whiteScale * references.black;

    const auto& paper = *model.paper;
    std::array<double, kCurveSize> average{};
    for (std::size_t sample = 0; sample < kCurveSize; ++sample)
        average[sample] = (paper.densityCurves[sample * 3U] + paper.densityCurves[sample * 3U + 1U] +
            paper.densityCurves[sample * 3U + 2U]) / 3.0;
    double baseSum = 0.0;
    for (const auto base : paper.baseDensity) baseSum += base;
    const double baseAverage = baseSum / static_cast<double>(kSpectrumSize);
    const double corrected = (kMidGray - model.blackOffset) / model.whiteScale;
    const auto exposureAt = [&average, &paper, baseAverage](double density) noexcept {
        return Interpolate(density - baseAverage, average, paper.logExposure);
    };
    model.printCorrection = std::pow(
        10.0, exposureAt(-std::log10(corrected)) - exposureAt(-std::log10(kMidGray)));
}

// Fails for a film, paper or pair whose data is not compiled in.
[[nodiscard]] bool SelectStocks(const SpektrafilmParameters& parameters, FilmModel& model) noexcept
{
    model.film = FindNegativeStock(parameters.film);
    model.paper = FindPrintStock(parameters.print);
    const auto* filters = FindNeutralPrintFilters(parameters.film, parameters.print);
    if (filters == nullptr) return false;
    model.neutralFilters = *filters;
    return model.film != nullptr && model.paper != nullptr;
}

// black_white_xyz_correction: the scan scaled so its Y meets the clipped
// linear correction.
void CorrectScan(const FilmModel& model, Vec3& xyz) noexcept
{
    const double luminance = xyz[1];
    const double corrected = std::clamp(model.whiteScale * luminance + model.blackOffset, 0.0, 1.0);
    const double scale = corrected / (luminance + kLogFloor);
    for (auto& component : xyz) component *= scale;
}

}  // namespace

// np.interp and fast_interp: linear between samples of a rising axis, the end
// values held outside it.
double Interpolate(
    double x, std::span<const double> xs, std::span<const double> ys) noexcept
{
    if (!(x > xs.front())) return ys.front();
    if (x >= xs.back()) return ys.back();
    const auto high =
        static_cast<std::size_t>(std::upper_bound(xs.begin(), xs.end(), x) - xs.begin());
    const auto low = high - 1U;
    return ys[low] + (x - xs[low]) / (xs[high] - xs[low]) * (ys[high] - ys[low]);
}

double DecodeScannerLevel(double level) noexcept
{
    const double linear =
        level <= kSrgbLinearLimit ? level / 12.92 : std::pow((level + 0.055) / 1.055, 2.4);
    double sum = 0.0;
    for (std::size_t row = 0; row < 3U; ++row)
        sum += data::kSrgbToSrgb[row * 3U] * linear + data::kSrgbToSrgb[row * 3U + 1U] * linear +
            data::kSrgbToSrgb[row * 3U + 2U] * linear;
    return sum / 3.0;
}

bool BuildFilmModel(OutputGamut gamut, bool lightness, FilmModel& model,
    const SpektrafilmParameters& parameters) noexcept
{
    model = {};
    if (!SelectStocks(parameters, model)) return false;
    model.rgbToXyz = model.film->rgbToXyz;
    model.filmExposure = std::pow(2.0, parameters.filmExposureEv);
    model.printExposure = parameters.printExposure;
    PrepareFilmCurves(model, parameters);
    PreparePrintLight(model, parameters);
    PreparePreflash(model, parameters);
    PreparePrintGain(model, parameters);
    PreparePrintCurves(model, parameters);
    PrepareBlackWhiteCorrection(model, parameters);
    model.xyzToRgb = gamut == OutputGamut::bt709 ? model.paper->xyzToBt709 : model.paper->xyzToBt2020;
    return std::isfinite(model.printGain) && std::isfinite(model.printCorrection) &&
        std::isfinite(model.whiteScale) && model.whiteScale > 0.0 &&
        BuildGamutCompression(gamut, lightness, model.gamut);
}

Vec3 EvaluateFilm(const FilmModel& model, Vec3 sceneLinearBt709, FilmStages* stages) noexcept
{
    // filming.expose: the raw exposure at Film Exposure.
    auto logExposure = FilmRaw(*model.film, model.rgbToXyz, sceneLinearBt709);
    for (auto& channel : logExposure) channel = Log10Floor(channel * model.filmExposure);
    if (stages != nullptr) stages->logExposureFilm = logExposure;
    return EvaluatePrintScan(model, DevelopFilm(model, logExposure), stages);
}

Vec3 EvaluatePrintScan(const FilmModel& model, const Vec3& filmDensity, FilmStages* stages) noexcept
{
    // printing.expose: the gain and preflash, Print Exposure, then the re-timing.
    auto printLogExposure = PrintLogRaw(model, filmDensity);
    for (auto& channel : printLogExposure)
        channel = Log10Floor(std::pow(10.0, channel) * model.printExposure * model.printCorrection);
    Vec3 printDensity{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
        printDensity[channel] = Interpolate(printLogExposure[channel], model.paper->logExposure,
            model.printCurves[channel]);
    auto xyz = ScanXyz(model, printDensity);
    if (model.scanCorrection) CorrectScan(model, xyz);
    const auto rgb = CompressGamut(model.gamut, Apply(model.xyzToRgb, xyz));
    if (stages != nullptr)
        *stages = {stages->logExposureFilm, filmDensity, printLogExposure, printDensity, rgb};
    return rgb;
}

}  // namespace fo4hdr::film
