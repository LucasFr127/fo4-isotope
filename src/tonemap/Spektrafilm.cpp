// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/pipeline.py
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/engine/src/pipeline/engine.cpp
// Modified by FO4Isotope on 2026-12-06: the spektrafilm tone mapper's entry point,
// with the paper SpektraLab's ownPaper(of:) recommends for each film.
// spektrafilm's pointwise chain renders the selected stock pair at the tone
// mapper's settings, and the HDR rendition expands that print as SpektraLab's
// Enable HDR does: the lightness roll-off kept, its gain curve read off the
// chain's own neutral ramp at its 128 samples and on the print's own axis, at a
// headroom in its HDR Peak Brightness range, or with Auto HDR Headroom the
// display's own, and the display's share of it, with the gain taken from the
// pixel's own luminance in place of its grain-aware local luminance. A print the
// curve cannot model keeps its SDR picture, as SpektraLab's app shows one whose
// curve its engine refuses. Y 1 is 203 nits. The CommonLib exceptions do not
// apply to this file.

#include "FO4Isotope/tonemap/Spektrafilm.hpp"

#include "film/FilmModel.hpp"
#include "film/FilmStocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <new>

namespace fo4hdr {
namespace {

// spektrafilm's mid-grey, the ramp's 0 EV.
constexpr double kMidGray{0.184};
// SpektraLab's ramp: 1024 samples over -12 ... +12 EV, of which its curve reads
// every 8th, 128 samples 0.19 stop apart.
constexpr double kRampLowEv{-12.0};
constexpr double kRampHighEv{12.0};
constexpr std::size_t kRampProbeSamples{1024};
constexpr std::size_t kRampStride{8};
constexpr std::size_t kRampSamples{kRampProbeSamples / kRampStride};
constexpr double kMaximumSceneValue{65504.0};

[[nodiscard]] double Luminance(const film::GamutCompression& gamut, const film::Vec3& rgb) noexcept
{
    return gamut.rgbToXyz[3] * rgb[0] + gamut.rgbToXyz[4] * rgb[1] + gamut.rgbToXyz[5] * rgb[2];
}

// NaN and infinite peaks fail a comparison.
[[nodiscard]] bool IsValidPeak(double displayPeakNits) noexcept
{
    return displayPeakNits >= kMinimumDisplayPeakNits &&
        displayPeakNits <= kMaximumDisplayPeakNits;
}

// The LUT's input contract: NaN and negatives to zero, the FP16 maximum at most.
[[nodiscard]] film::Vec3 SanitizeScene(LinearRgb scene) noexcept
{
    film::Vec3 rgb{scene.red, scene.green, scene.blue};
    for (auto& channel : rgb)
        channel = channel > 0.0 ? std::min(channel, kMaximumSceneValue) : 0.0;
    return rgb;
}

struct NeutralRamp
{
    std::array<double, kRampSamples> ev{};
    std::array<double, kRampSamples> y{};
};

// SpektraLab's medium_shift_ev: without Auto Compensation the print is not
// re-timed, so Film Exposure only slides the scene along one print, and every
// Film Exposure reads that print's one curve.
[[nodiscard]] double MediumShiftEv(const SpektrafilmParameters& parameters) noexcept
{
    return parameters.printAutoCompensation ? 0.0 : parameters.filmExposureEv;
}

// The ramp in stops over mid-grey on the print's own axis.
void TraceRamp(const film::FilmModel& model, double shiftEv, NeutralRamp& ramp) noexcept
{
    for (std::size_t index = 0; index < kRampSamples; ++index)
    {
        const auto sample = static_cast<double>(index * kRampStride);
        ramp.ev[index] = kRampLowEv +
            (kRampHighEv - kRampLowEv) * sample / static_cast<double>(kRampProbeSamples - 1U);
        const double scene = kMidGray * std::exp2(ramp.ev[index] - shiftEv);
        ramp.y[index] = Luminance(model.gamut, film::EvaluateFilm(model, {scene, scene, scene}));
    }
}

[[nodiscard]] bool BuildGainCurve(const film::FilmModel& model, double shiftEv,
    double headroom, film::HdrGainCurve& curve) noexcept
{
    NeutralRamp ramp;
    TraceRamp(model, shiftEv, ramp);
    return film::BuildHdrGainCurve(ramp.ev, ramp.y, headroom, curve);
}

// ISO 21496-1's weight, as SpektraLab's kernels apply it: a display with less
// headroom over SDR white than H shows that share of the gain's stops.
[[nodiscard]] double DisplayWeight(double displayPeakNits, double headroom) noexcept
{
    const double display = std::max(displayPeakNits / kSceneReferenceWhiteNits, 1.0);
    return std::min(1.0, std::log2(display) / std::log2(headroom));
}

}  // namespace

class SpektrafilmTransform
{
public:
    [[nodiscard]] bool PrepareHdr(
        double displayPeakNits, const SpektrafilmParameters& parameters) noexcept
    {
        // H, SpektraLab's HDR Peak Brightness in stops over SDR white.
        const double headroom = std::exp2(SpektrafilmHdrHeadroomEv(parameters, displayPeakNits));
        weight_ = DisplayWeight(displayPeakNits, headroom);
        if (!film::BuildFilmModel(film::OutputGamut::bt2020, true, model_, parameters))
            return false;
        // SpektraLab's app greys Enable HDR and shows the SDR picture where its engine
        // refuses the curve (HDRSessionCurve.swift, HDRLook.of): a gain of 1.
        if (!BuildGainCurve(model_, MediumShiftEv(parameters), headroom, gain_)) gain_ = {};
        return true;
    }

    [[nodiscard]] bool PrepareSdr(const SpektrafilmParameters& parameters) noexcept
    {
        sdr_ = true;
        return film::BuildFilmModel(film::OutputGamut::bt709, true, model_, parameters);
    }

    [[nodiscard]] film::Vec3 Print(LinearRgb sceneLinear) const noexcept
    {
        return film::EvaluateFilm(model_, SanitizeScene(sceneLinear));
    }

    [[nodiscard]] film::Vec3 Develop(LinearRgb sceneLinear) const noexcept
    {
        film::FilmStages stages;
        (void)film::EvaluateFilm(model_, SanitizeScene(sceneLinear), &stages);
        return stages.densityFilm;
    }

    [[nodiscard]] film::Vec3 PrintDensity(const film::Vec3& density) const noexcept
    {
        return film::EvaluatePrintScan(model_, density);
    }

    [[nodiscard]] LinearRgb Scale(const film::Vec3& rgb) const noexcept
    {
        const double nits = sdr_ ? kSpektrafilmSdrPeakNits : kSceneReferenceWhiteNits *
            std::pow(film::HdrGain(gain_, Luminance(model_.gamut, rgb)), weight_);
        return {rgb[0] * nits, rgb[1] * nits, rgb[2] * nits};
    }

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        return Scale(Print(sceneLinear));
    }

private:
    film::FilmModel model_;
    film::HdrGainCurve gain_;
    double weight_{1.0};
    bool sdr_{};
};

void SpektrafilmTransformDeleter::operator()(const SpektrafilmTransform* transform) const noexcept
{
    delete transform;
}

SpektrafilmTransformHandle CreateSpektrafilmTransform(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits)) return {};
    std::unique_ptr<SpektrafilmTransform> transform(new (std::nothrow) SpektrafilmTransform());
    if (transform == nullptr || !transform->PrepareHdr(displayPeakNits, parameters.spektrafilm))
        return {};
    return SpektrafilmTransformHandle(transform.release());
}

SpektrafilmTransformHandle CreateSdrSpektrafilmTransform(
    const ToneMapperParameters& parameters) noexcept
{
    std::unique_ptr<SpektrafilmTransform> transform(new (std::nothrow) SpektrafilmTransform());
    if (transform == nullptr || !transform->PrepareSdr(parameters.spektrafilm)) return {};
    return SpektrafilmTransformHandle(transform.release());
}

LinearRgb EvaluateSpektrafilmLutNits(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

LinearRgb EvaluateSpektrafilmPrint(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept
{
    const auto rgb = transform.Print(sceneLinear);
    return {rgb[0], rgb[1], rgb[2]};
}

std::array<double, 3> DevelopSpektrafilm(
    const SpektrafilmTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Develop(sceneLinear);
}

LinearRgb PrintSpektrafilmDensity(
    const SpektrafilmTransform& transform, const std::array<double, 3>& density) noexcept
{
    const auto rgb = transform.PrintDensity(density);
    return {rgb[0], rgb[1], rgb[2]};
}

LinearRgb ScaleSpektrafilmPrint(
    const SpektrafilmTransform& transform, LinearRgb print) noexcept
{
    return transform.Scale({print.red, print.green, print.blue});
}

SpektrafilmPrint RecommendedSpektrafilmPrint(SpektrafilmFilm film) noexcept
{
    // SpektraLab's own picks for three films whose profiles target Portra Endura.
    switch (film)
    {
    case SpektrafilmFilm::kodakEktar100:
    case SpektrafilmFilm::kodakGold200: return SpektrafilmPrint::kodakSupraEndura;
    case SpektrafilmFilm::kodakUltramax400: return SpektrafilmPrint::kodakUltraEndura;
    default: break;
    }
    const auto* stock = film::FindNegativeStock(film);
    return stock != nullptr ? stock->targetPrint : SpektrafilmParameters{}.print;
}

}  // namespace fo4hdr
