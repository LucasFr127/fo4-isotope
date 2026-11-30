// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/pipeline.py
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/engine/src/pipeline/engine.cpp
// Modified by FO4Isotope on 2026-11-30: the spektrafilm tone mapper's entry point.
// spektrafilm's pointwise chain renders the selected stock pair at the tone
// mapper's settings, and the HDR rendition reads SpektraLab's gain curve off
// that chain's own neutral ramp, on the print's own axis, as SpektraLab's Enable
// HDR does, with the gain taken from the pixel's own luminance in place of its
// grain-aware local luminance. Y 1 is 203 nits, and the headroom is the one
// whose curve brings the print's white to the display peak, past SpektraLab's
// limit of 16, or, where none in the search does, the one that takes it
// closest. The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Spektrafilm.hpp"

#include "film/FilmModel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <new>

namespace fo4hdr {
namespace {

// spektrafilm's mid-grey, the ramp's 0 EV.
constexpr double kMidGray{0.184};
// The neutral ramp: 0.025 stop a step over -12 ... +12 EV, where SpektraLab's
// curve reads 128 samples 0.19 stop apart.
constexpr double kRampLowEv{-12.0};
constexpr double kRampStepEv{0.025};
constexpr std::size_t kRampSamples{961};
// The headroom search: up to 4 stops over peak / (203 Y_w), to 2^-30 of that.
constexpr double kHeadroomSearchStops{4.0};
constexpr int kHeadroomSearchSteps{32};
// The fallback's grid over the same 4 stops, a sixteenth of a stop apart.
constexpr int kHeadroomGridSteps{64};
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
    double white{};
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
        ramp.ev[index] = kRampLowEv + kRampStepEv * static_cast<double>(index);
        const double scene = kMidGray * std::exp2(ramp.ev[index] - shiftEv);
        ramp.y[index] = Luminance(model.gamut, film::EvaluateFilm(model, {scene, scene, scene}));
        ramp.white = std::max(ramp.white, ramp.y[index]);
    }
}

// The white's gain in stops under headroom 2^log2Headroom; NaN without a curve.
[[nodiscard]] double WhiteGainStops(
    const NeutralRamp& ramp, double log2Headroom, film::HdrGainCurve& curve) noexcept
{
    if (!film::BuildHdrGainCurve(ramp.ev, ramp.y, std::exp2(log2Headroom), curve))
        return std::numeric_limits<double>::quiet_NaN();
    return std::log2(film::HdrGain(curve, ramp.white));
}

// Bisects for the H whose curve brings the white to target stops of gain.
[[nodiscard]] bool BisectHeadroom(
    const NeutralRamp& ramp, double target, film::HdrGainCurve& curve) noexcept
{
    double low = target;
    double high = target + kHeadroomSearchStops;
    for (int step = 0; step < kHeadroomSearchSteps; ++step)
    {
        const double middle = 0.5 * (low + high);
        const double gain = WhiteGainStops(ramp, middle, curve);
        if (std::isnan(gain)) return false;
        (gain < target ? low : high) = middle;
    }
    // A white still short of the peak means the search never bracketed it.
    return WhiteGainStops(ramp, high, curve) >= target - 1e-6;
}

// The H on a grid over the same stops whose curve takes the white highest; the
// lowest such H on a tie.
[[nodiscard]] bool BestHeadroom(
    const NeutralRamp& ramp, double target, film::HdrGainCurve& curve) noexcept
{
    double best = std::numeric_limits<double>::quiet_NaN();
    double bestGain = -std::numeric_limits<double>::infinity();
    for (int step = 0; step <= kHeadroomGridSteps; ++step)
    {
        const double log2Headroom =
            target + kHeadroomSearchStops * static_cast<double>(step) / kHeadroomGridSteps;
        const double gain = WhiteGainStops(ramp, log2Headroom, curve);
        if (gain > bestGain)
        {
            best = log2Headroom;
            bestGain = gain;
        }
    }
    return !std::isnan(best) && !std::isnan(WhiteGainStops(ramp, best, curve));
}

// SpektraLab's H caps the gain, and its smoothing leaves the print's white
// below H Y_w, by 0.31 stop at 1000 nits. Bisect for the H whose curve brings
// that white to the display peak: 1.61 at 300 nits, 6.75 at 1000, 51.6 at 4000.
// Past SpektraLab's limit of 16 the white's gain is not monotonic in H: once
// the knee's lower point reaches the toe, a larger H lowers it. Where the
// bisection finds no such H, as some prints at their settings' ends need at
// 4000 nits, the white stays below the peak at the H that takes it highest.
[[nodiscard]] bool BuildGainCurve(const film::FilmModel& model, double shiftEv,
    double displayPeakNits, film::HdrGainCurve& curve) noexcept
{
    NeutralRamp ramp;
    TraceRamp(model, shiftEv, ramp);
    if (!(ramp.white > 0.0)) return false;
    const double target = std::log2(displayPeakNits / (kSceneReferenceWhiteNits * ramp.white));
    return BisectHeadroom(ramp, target, curve) || BestHeadroom(ramp, target, curve);
}

}  // namespace

class SpektrafilmTransform
{
public:
    [[nodiscard]] bool PrepareHdr(
        double displayPeakNits, const SpektrafilmParameters& parameters) noexcept
    {
        return film::BuildFilmModel(film::OutputGamut::bt2020, false, model_, parameters) &&
            BuildGainCurve(model_, MediumShiftEv(parameters), displayPeakNits, gain_);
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

    [[nodiscard]] LinearRgb Scale(const film::Vec3& rgb) const noexcept
    {
        const double nits = sdr_ ? kSpektrafilmSdrPeakNits :
            kSceneReferenceWhiteNits * film::HdrGain(gain_, Luminance(model_.gamut, rgb));
        return {rgb[0] * nits, rgb[1] * nits, rgb[2] * nits};
    }

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        return Scale(Print(sceneLinear));
    }

private:
    film::FilmModel model_;
    film::HdrGainCurve gain_;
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

LinearRgb ScaleSpektrafilmPrint(
    const SpektrafilmTransform& transform, LinearRgb print) noexcept
{
    return transform.Scale({print.red, print.green, print.blue});
}

}  // namespace fo4hdr
