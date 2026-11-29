// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// SPDX-FileCopyrightText: Hanze Qiu
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/pipeline.py
// Upstream: JamesQiu2005/SpektraLab@e6fdcdb79c9b1e114e38f2ab12a505152d6e632f/engine/src/pipeline/engine.cpp
// Modified by FO4Isotope on 2026-11-29: the spektrafilm tone mapper's entry point.
// spektrafilm's pointwise chain renders one stock pair, and the HDR rendition
// reads SpektraLab's gain curve off that chain's own neutral ramp, as
// SpektraLab's Enable HDR does, with the gain taken from the pixel's own
// luminance in place of its grain-aware local luminance. The print's white is
// 203 nits, and the headroom is the one whose curve brings that white to the
// display peak, past SpektraLab's limit of 16. The CommonLib exceptions do not
// apply to this file.

#include "FO4Isotope/tonemap/Spektrafilm.hpp"

#include "film/FilmModel.hpp"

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
// SpektraLab's reply ramp: 0.025 stop a step over -12 ... +12 EV.
constexpr double kRampLowEv{-12.0};
constexpr double kRampStepEv{0.025};
constexpr std::size_t kRampSamples{961};
// The headroom search: up to 4 stops over peak / (203 Y_w), to 2^-30 of that.
constexpr double kHeadroomSearchStops{4.0};
constexpr int kHeadroomSearchSteps{32};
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

void TraceRamp(const film::FilmModel& model, NeutralRamp& ramp) noexcept
{
    for (std::size_t index = 0; index < kRampSamples; ++index)
    {
        ramp.ev[index] = kRampLowEv + kRampStepEv * static_cast<double>(index);
        const double scene = kMidGray * std::exp2(ramp.ev[index]);
        ramp.y[index] = Luminance(model.gamut, film::EvaluateFilm(model, {scene, scene, scene}));
        ramp.white = std::max(ramp.white, ramp.y[index]);
    }
}

// SpektraLab's H caps the gain, and its smoothing leaves the print's white
// below H Y_w, by 0.31 stop at 1000 nits. Bisect for the H whose curve brings
// that white to the display peak: 1.61 at 300 nits, 6.75 at 1000, 51.6 at 4000.
[[nodiscard]] bool BuildGainCurve(const film::FilmModel& model, double displayPeakNits,
    film::HdrGainCurve& curve) noexcept
{
    NeutralRamp ramp;
    TraceRamp(model, ramp);
    if (!(ramp.white > 0.0)) return false;
    const double target = std::log2(displayPeakNits / (kSceneReferenceWhiteNits * ramp.white));
    double low = target;
    double high = target + kHeadroomSearchStops;
    for (int step = 0; step < kHeadroomSearchSteps; ++step)
    {
        const double middle = 0.5 * (low + high);
        if (!film::BuildHdrGainCurve(ramp.ev, ramp.y, std::exp2(middle), curve)) return false;
        (std::log2(film::HdrGain(curve, ramp.white)) < target ? low : high) = middle;
    }
    // A white still short of the peak means the search never bracketed it.
    return film::BuildHdrGainCurve(ramp.ev, ramp.y, std::exp2(high), curve) &&
        std::log2(film::HdrGain(curve, ramp.white)) >= target - 1e-6;
}

}  // namespace

class SpektrafilmTransform
{
public:
    [[nodiscard]] bool PrepareHdr(double displayPeakNits) noexcept
    {
        return film::BuildFilmModel(film::OutputGamut::bt2020, false, model_) &&
            BuildGainCurve(model_, displayPeakNits, gain_);
    }

    [[nodiscard]] bool PrepareSdr() noexcept
    {
        sdr_ = true;
        return film::BuildFilmModel(film::OutputGamut::bt709, true, model_);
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

SpektrafilmTransformHandle CreateSpektrafilmTransform(double displayPeakNits) noexcept
{
    if (!IsValidPeak(displayPeakNits)) return {};
    std::unique_ptr<SpektrafilmTransform> transform(new (std::nothrow) SpektrafilmTransform());
    if (transform == nullptr || !transform->PrepareHdr(displayPeakNits)) return {};
    return SpektrafilmTransformHandle(transform.release());
}

SpektrafilmTransformHandle CreateSdrSpektrafilmTransform() noexcept
{
    std::unique_ptr<SpektrafilmTransform> transform(new (std::nothrow) SpektrafilmTransform());
    if (transform == nullptr || !transform->PrepareSdr()) return {};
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
