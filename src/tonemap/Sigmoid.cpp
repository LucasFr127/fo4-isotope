// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: darktable developers
// Upstream: darktable-org/darktable@71da58bafcb96a4309f6d40055c706daf8af0560/src/iop/sigmoid.c
// Modified by FO4Isotope on 2026-12-06: a C++ adaptation of the sigmoid module's
// per-pixel path for linear Rec.709 input in darktable's default linear Rec.2020
// working space, at upstream's defaults for every parameter it does not expose.
// The curve fit, _compute_curve, runs in float operation for operation as upstream
// fits it; the per-channel and RGB-ratio paths run in double. "Follow output
// peak" scales the target white by the display's headroom over darktable's
// 203-nit reference white, and the result returns in absolute nits. The inset,
// rotation and purity primaries, identity at their defaults, the base-primaries
// choice, the target white control, presets, GUI and OpenCL kernel are omitted.
// The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Sigmoid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <new>

namespace fo4hdr {
namespace {

using Rgb = std::array<double, 3>;

// MIDDLE_GREY, the gray the curve keeps.
constexpr float kMiddleGrey{0.1845F};
// The slider's 1600%, where _pipe_data caps the target white.
constexpr float kMaximumWhiteTarget{16.0F};
constexpr double kMaximumSceneValue{65504.0};
// DT_ONE_THIRD, the float nearest to 1/3, and the RGB-ratio path's float epsilon.
constexpr double kOneThird{static_cast<double>(0x1.555556p-2F)};
constexpr double kEpsilon{static_cast<double>(1e-6F)};

// dt_iop_sigmoid_data_t's fitted curve.
struct Curve
{
    float whiteTarget;
    float blackTarget;
    float paperExposure;
    float filmFog;
    float filmPower;
    float paperPower;
};

// _generalized_loglogistic_sigmoid in float, as _compute_curve evaluates it, the
// white target being its magnitude.
[[nodiscard]] float LoglogisticSigmoid(float value, const Curve& curve) noexcept
{
    const float clampedValue = std::fmax(value, 0.0F);
    const float filmResponse = std::pow(curve.filmFog + clampedValue, curve.filmPower);
    const float paperResponse =
        curve.whiteTarget * std::pow(filmResponse / (curve.paperExposure + filmResponse), curve.paperPower);
    return std::isnan(paperResponse) ? curve.whiteTarget : paperResponse;
}

// A curve's slope at MIDDLE_GREY by upstream's float central differences.
[[nodiscard]] float SlopeAtGrey(const Curve& curve) noexcept
{
    constexpr float delta{1e-6F};
    return (LoglogisticSigmoid(kMiddleGrey + delta, curve) - LoglogisticSigmoid(kMiddleGrey - delta, curve)) /
        2.0F / delta;
}

// The sliders as commit_params reads them, in float.
struct CurveTargets
{
    float contrast;
    float skew;
    float blackTarget;
    float whiteTarget;
};

// _compute_curve: f(0) = black, f(MIDDLE_GREY) = MIDDLE_GREY, f(inf) = white, with
// the slope at gray set by contrast alone.
[[nodiscard]] Curve ComputeCurve(const CurveTargets& targets) noexcept
{
    // The reference: contrast's film power at unit magnitude and paper power, no fog.
    Curve reference{.whiteTarget = 1.0F, .filmFog = 0.0F, .filmPower = targets.contrast, .paperPower = 1.0F};
    reference.paperExposure = std::pow(reference.filmFog + kMiddleGrey, reference.filmPower) *
        ((reference.whiteTarget / kMiddleGrey) - 1.0F);
    const float refSlope = SlopeAtGrey(reference);

    Curve curve{};
    curve.paperPower = std::pow(5.0F, -targets.skew);

    // The target white and skew at a film power of 1.
    Curve temp{.whiteTarget = targets.whiteTarget, .filmFog = reference.filmFog, .filmPower = 1.0F,
        .paperPower = curve.paperPower};
    const float tempWhiteGreyRelation = std::pow(temp.whiteTarget / kMiddleGrey, 1.0F / curve.paperPower) - 1.0F;
    temp.paperExposure = std::pow(kMiddleGrey, temp.filmPower) * tempWhiteGreyRelation;
    const float tempSlope = SlopeAtGrey(temp);

    curve.filmPower = refSlope / tempSlope;
    curve.whiteTarget = targets.whiteTarget;
    curve.blackTarget = targets.blackTarget;
    const float whiteGreyRelation = std::pow(curve.whiteTarget / kMiddleGrey, 1.0F / curve.paperPower) - 1.0F;
    const float whiteBlackRelation =
        std::pow(curve.blackTarget / curve.whiteTarget, -1.0F / curve.paperPower) - 1.0F;
    curve.filmFog = kMiddleGrey * std::pow(whiteGreyRelation, 1.0F / curve.filmPower) /
        (std::pow(whiteBlackRelation, 1.0F / curve.filmPower) -
            std::pow(whiteGreyRelation, 1.0F / curve.filmPower));
    curve.paperExposure = std::pow(curve.filmFog + kMiddleGrey, curve.filmPower) * whiteGreyRelation;
    return curve;
}

// _generalized_loglogistic_sigmoid per pixel, in double.
[[nodiscard]] double Sigmoid(double value, const Curve& curve) noexcept
{
    const double filmResponse = std::pow(static_cast<double>(curve.filmFog) + std::max(value, 0.0),
        static_cast<double>(curve.filmPower));
    const double paperResponse = curve.whiteTarget *
        std::pow(filmResponse / (curve.paperExposure + filmResponse), static_cast<double>(curve.paperPower));
    return std::isnan(paperResponse) ? curve.whiteTarget : paperResponse;
}

[[nodiscard]] Rgb DesaturateNegativeValues(const Rgb& in) noexcept
{
    const double average = std::max(kOneThird * (in[0] + in[1] + in[2]), 0.0);
    const double minimum = std::min({in[0], in[1], in[2]});
    const double saturation = minimum < 0.0 ? -average / (minimum - average) : 1.0;
    Rgb out{};
    for (std::size_t c = 0; c < out.size(); ++c) out[c] = average + saturation * (in[c] - average);
    return out;
}

struct ValueOrder
{
    std::size_t min;
    std::size_t mid;
    std::size_t max;
};

// _pixel_channel_order, case for case.
[[nodiscard]] ValueOrder PixelChannelOrder(const Rgb& in) noexcept
{
    if (in[0] >= in[1])
    {
        if (in[1] > in[2]) return {2, 1, 0};
        if (in[2] > in[0]) return {1, 0, 2};
        if (in[2] > in[1]) return {1, 2, 0};
        return {2, 1, 0};
    }
    if (in[0] >= in[2]) return {2, 0, 1};
    if (in[2] > in[1]) return {0, 1, 2};
    return {0, 2, 1};
}

// _preserve_hue_and_energy: the naive mid-channel hue correction, constrained to
// the per-channel result's energy.
[[nodiscard]] Rgb PreserveHueAndEnergy(
    const Rgb& in, const Rgb& perChannel, ValueOrder order, double huePreservation) noexcept
{
    const double chroma = in[order.max] - in[order.min];
    const double midscale = chroma != 0.0 ? (in[order.mid] - in[order.min]) / chroma : 0.0;
    const double fullHueCorrection =
        perChannel[order.min] + (perChannel[order.max] - perChannel[order.min]) * midscale;
    const double naiveHueMid =
        (1.0 - huePreservation) * perChannel[order.mid] + huePreservation * fullHueCorrection;

    const double perChannelEnergy = perChannel[0] + perChannel[1] + perChannel[2];
    const double naiveHueEnergy = perChannel[order.min] + naiveHueMid + perChannel[order.max];
    const double inMinPlusMid = in[order.min] + in[order.mid];
    const double blendFactor = inMinPlusMid != 0.0 ? 2.0 * in[order.min] / inMinPlusMid : 0.0;
    const double energyTarget = blendFactor * perChannelEnergy + (1.0 - blendFactor) * naiveHueEnergy;

    Rgb out{};
    if (naiveHueMid <= perChannel[order.mid])
    {
        const double correctedMid = ((1.0 - huePreservation) * perChannel[order.mid] +
                                        huePreservation *
                                            (midscale * perChannel[order.max] +
                                                (1.0 - midscale) * (energyTarget - perChannel[order.max]))) /
            (1.0 + huePreservation * (1.0 - midscale));
        out[order.min] = energyTarget - perChannel[order.max] - correctedMid;
        out[order.mid] = correctedMid;
        out[order.max] = perChannel[order.max];
        return out;
    }
    const double correctedMid = ((1.0 - huePreservation) * perChannel[order.mid] +
                                    huePreservation *
                                        (perChannel[order.min] * (1.0 - midscale) +
                                            midscale * (energyTarget - perChannel[order.min]))) /
        (1.0 + huePreservation * midscale);
    out[order.min] = perChannel[order.min];
    out[order.mid] = correctedMid;
    out[order.max] = energyTarget - perChannel[order.min] - correctedMid;
    return out;
}

// process_loglogistic_per_channel with its matrices at identity.
[[nodiscard]] Rgb ProcessPerChannel(const Rgb& in, const Curve& curve, double huePreservation) noexcept
{
    const auto rendering = DesaturateNegativeValues(in);
    Rgb perChannel{};
    for (std::size_t c = 0; c < perChannel.size(); ++c) perChannel[c] = Sigmoid(rendering[c], curve);
    return PreserveHueAndEnergy(rendering, perChannel, PixelChannelOrder(rendering), huePreservation);
}

// process_loglogistic_rgb_ratio: the curve on the channel mean, then hyperbolic
// chroma compression toward the display's white and black targets.
[[nodiscard]] Rgb ProcessRgbRatio(const Rgb& in, const Curve& curve) noexcept
{
    const auto positive = DesaturateNegativeValues(in);
    const double luma = kOneThird * (positive[0] + positive[1] + positive[2]);
    const double mappedLuma = Sigmoid(luma, curve);
    Rgb preOut{mappedLuma, mappedLuma, mappedLuma};
    if (luma > 1e-9)
        for (std::size_t c = 0; c < preOut.size(); ++c) preOut[c] = mappedLuma / luma * positive[c];

    const auto order = PixelChannelOrder(preOut);
    const double pixelMin = preOut[order.min];
    const double pixelMax = preOut[order.max];
    const double borderWhite = (curve.whiteTarget - mappedLuma) / (pixelMax - mappedLuma + kEpsilon);
    const double borderBlack = (curve.blackTarget - mappedLuma) / (pixelMin - mappedLuma - kEpsilon);
    const double displayBorderVsChroma = std::min(borderWhite, borderBlack);
    const double chromaVsMappingBorder = (mappedLuma - pixelMin) / (mappedLuma + kEpsilon);

    const double pixelChromaAdjustment = 1.0 / (chromaVsMappingBorder * displayBorderVsChroma + kEpsilon);
    const double hyperbolicChroma = 2.0 * chromaVsMappingBorder /
        (1.0 - chromaVsMappingBorder * chromaVsMappingBorder + kEpsilon) * pixelChromaAdjustment;
    const double hyperbolicZ = std::sqrt(hyperbolicChroma * hyperbolicChroma + 1.0);
    const double chromaFactor = hyperbolicChroma / (1.0 + hyperbolicZ) * displayBorderVsChroma;
    Rgb out{};
    for (std::size_t c = 0; c < out.size(); ++c) out[c] = mappedLuma + chromaFactor * (preOut[c] - mappedLuma);
    return out;
}

[[nodiscard]] bool IsValidPeak(double displayPeakNits) noexcept
{
    return displayPeakNits >= kMinimumDisplayPeakNits && displayPeakNits <= kMaximumDisplayPeakNits;
}

}  // namespace

class SigmoidTransform
{
public:
    // Creation has validated the settings. A headroom of 1 is upstream's SDR output.
    SigmoidTransform(const SigmoidParameters& parameters, float headroom) noexcept :
        rgbRatio_(parameters.colorProcessing == SigmoidColorProcessing::rgbRatio),
        huePreservation_(std::fmin(
            std::fmax(0.01F * static_cast<float>(parameters.preserveHuePercent), 0.0F), 1.0F)),
        curve_(Fit(parameters, headroom))
    {}

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const auto working = ConvertBt709ToBt2020(Sanitize(sceneLinear));
        const Rgb in{working.red, working.green, working.blue};
        const auto out = rgbRatio_ ? ProcessRgbRatio(in, curve_) : ProcessPerChannel(in, curve_, huePreservation_);
        return {out[0] * kSceneReferenceWhiteNits, out[1] * kSceneReferenceWhiteNits,
            out[2] * kSceneReferenceWhiteNits};
    }

private:
    // commit_params and, past a headroom of 1, _pipe_data's refit at the
    // target white times the headroom, capped at 16.
    [[nodiscard]] static Curve Fit(const SigmoidParameters& parameters, float headroom) noexcept
    {
        // Target Black is in hundredths of upstream's percent.
        const auto blackPercent = static_cast<float>(parameters.targetBlack / 100.0);
        const float blackTarget = 0.01F * blackPercent;
        const float whiteTarget = 0.01F * 100.0F;
        CurveTargets targets{static_cast<float>(parameters.contrast), static_cast<float>(parameters.skew),
            blackTarget, whiteTarget};
        if (headroom > 1.0F) targets.whiteTarget = std::fmin(whiteTarget * headroom, kMaximumWhiteTarget);
        return ComputeCurve(targets);
    }

    [[nodiscard]] static LinearRgb Sanitize(LinearRgb scene) noexcept
    {
        const auto channel = [](double value) noexcept {
            return value > 0.0 ? std::min(value, kMaximumSceneValue) : 0.0;
        };
        return {channel(scene.red), channel(scene.green), channel(scene.blue)};
    }

    bool rgbRatio_;
    double huePreservation_;
    Curve curve_;
};

void SigmoidTransformDeleter::operator()(const SigmoidTransform* transform) const noexcept
{
    delete transform;
}

SigmoidTransformHandle CreateSigmoidTransform(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) ||
        !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return {};
    // dt_ioppr_profile_headroom: the peak over the 203-nit reference white, in float.
    const float headroom = std::fmax(1.0F,
        static_cast<float>(displayPeakNits) / static_cast<float>(kSceneReferenceWhiteNits));
    return SigmoidTransformHandle(new (std::nothrow) SigmoidTransform(parameters.sigmoid, headroom));
}

SigmoidTransformHandle CreateSdrSigmoidTransform(const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return {};
    return SigmoidTransformHandle(new (std::nothrow) SigmoidTransform(parameters.sigmoid, 1.0F));
}

LinearRgb EvaluateSigmoidLutNits(const SigmoidTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

}  // namespace fo4hdr
