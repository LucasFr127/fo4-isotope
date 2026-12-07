// SPDX-License-Identifier: AGPL-3.0-only
// SPDX-FileCopyrightText: Hadi Farid
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/flim.py
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/utils.py
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/super_sigmoid.py
// Upstream: bean-mhm/flim@e096cb9b2ea18988a323843e6c4a344aa6cb7962/main.py
// Modified by FO4Isotope on 2026-12-07: a C++ adaptation of flim's transform_rgb, in
// double and per pixel, without its LUT compression and sRGB encoding, at the
// selected look's settings; main.py's presets are the looks in FlimSettings.hpp. The
// three dye layers of rgb_develop reduce to one transmittance per channel. The black
// offset applies at every luminance above 0, where upstream skips it below 1e-4, and
// Target Black lifts black above the print's own black in place of upstream's
// absolute black point. Curve Contrast offsets the print's exposure and re-times the
// scene to keep the look's middle gray. The HDR rendition expands the SDR picture
// with SpektraLab's family A gain curve, as the spektrafilm tone mapper's does, read
// off flim's neutral ramp with Y 1 at 203 nits. The shaders evaluate the same
// constants through shaders/tonemap/Flim.hlsli.
// The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Flim.hpp"

#include "film/FilmModel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <new>
#include <span>

namespace fo4hdr {
namespace {

using Vec3 = std::array<double, 3>;
using Vec4 = std::array<double, 4>;
using Matrix3 = std::array<Vec3, 3>;

// transform_rgb's "big" input, the print's white.
constexpr double kWhiteCapInput{10'000'000.0};
// rgb_uniform_offset's limit on the black point.
constexpr double kMaximumBlackPoint{0.999};
// Midtone saturation applies fully at luminance 0.5 and fades out 0.45 away.
constexpr double kMidtoneCenter{0.5};
constexpr double kMidtoneWidth{0.45};
// The neutral ramp, as SpektraLab's: 1024 samples over -12 ... +12 EV around middle
// gray, of which family A reads every 8th, 128 samples.
constexpr double kMiddleGray{0.18};
constexpr double kRampLowEv{-12.0};
constexpr double kRampHighEv{12.0};
constexpr std::size_t kRampProbeSamples{1024};
constexpr std::size_t kRampStride{8};
constexpr std::size_t kRampSamples{kRampProbeSamples / kRampStride};
// Family A refuses a white at Y 1, which flim's clipped picture reaches: samples from
// here up are left out of the ramp, so the curve's white is the last below it.
constexpr double kRampWhiteLimit{1.0 - 1.0e-6};
// Curve Contrast's re-timing searches 6 stops either side of the look's Exposure.
constexpr double kRetimeSpanEv{6.0};
constexpr int kRetimeSteps{60};
constexpr double kMaximumSceneValue{65504.0};
constexpr double kPercent{0.01};
// Target Black is in hundredths of a percent of white.
constexpr double kTargetBlackUnit{1.0e-4};
constexpr Vec3 kBt709Luminance{0.2126390058715104, 0.7151686787677559, 0.0721923153607337};

[[nodiscard]] double Dot(const Vec3& left, const Vec3& right) noexcept
{
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

[[nodiscard]] Vec3 Multiply(const Matrix3& matrix, const Vec3& value) noexcept
{
    return {Dot(matrix[0], value), Dot(matrix[1], value), Dot(matrix[2], value)};
}

[[nodiscard]] Vec3 Scale(const Vec3& value, const Vec3& scale) noexcept
{
    return {value[0] * scale[0], value[1] * scale[1], value[2] * scale[2]};
}

// lerp(1, filter, strength), the pre- and post-formation filters.
[[nodiscard]] Vec3 Filter(const Vec3& filter, double strengthPercent) noexcept
{
    const double strength = strengthPercent * kPercent;
    return {1.0 + strength * (filter[0] - 1.0), 1.0 + strength * (filter[1] - 1.0),
        1.0 + strength * (filter[2] - 1.0)};
}

// One primary of the extended gamut: its hue and its settings.
struct Primary
{
    double hue{};
    double attenuationPercent{};
    double rotationDegrees{};
    double multiplier{};
};

// gamut_extension_mat_row: the primary at its hue, turned by the rotation, its
// saturation 1 / scale, normalized to a sum of 1 and times the multiplier.
// Attenuation is 1 - 1 / scale, so the saturation is 1 - Attenuation.
[[nodiscard]] Vec3 ExtensionRow(const Primary& primary) noexcept
{
    const double turned = primary.hue + primary.rotationDegrees / 360.0;
    const double hue = (turned - std::floor(turned)) * 6.0;
    const double sector = std::floor(hue);
    const double fraction = hue - sector;
    const double saturation = 1.0 - primary.attenuationPercent * kPercent;
    const double p = 1.0 - saturation;
    const double q = 1.0 - saturation * fraction;
    const double t = 1.0 - saturation * (1.0 - fraction);
    constexpr std::size_t kSectors{6};
    const std::array<Vec3, kSectors> rows{{
        {1.0, t, p}, {q, 1.0, p}, {p, 1.0, t}, {p, q, 1.0}, {t, p, 1.0}, {1.0, p, q}}};
    const Vec3& row = rows[static_cast<std::size_t>(sector) % kSectors];
    const double gain = primary.multiplier / (row[0] + row[1] + row[2]);
    return {row[0] * gain, row[1] * gain, row[2] * gain};
}

// The adjugate inverse; fails for a singular matrix.
[[nodiscard]] bool Invert(const Matrix3& a, Matrix3& inverse) noexcept
{
    const Vec3 cofactor0{a[1][1] * a[2][2] - a[1][2] * a[2][1], a[1][2] * a[2][0] - a[1][0] * a[2][2],
        a[1][0] * a[2][1] - a[1][1] * a[2][0]};
    const double determinant = Dot(a[0], cofactor0);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1.0e-12) return false;
    const double scale = 1.0 / determinant;
    inverse = {{{cofactor0[0], a[0][2] * a[2][1] - a[0][1] * a[2][2], a[0][1] * a[1][2] - a[0][2] * a[1][1]},
        {cofactor0[1], a[0][0] * a[2][2] - a[0][2] * a[2][0], a[0][2] * a[1][0] - a[0][0] * a[1][2]},
        {cofactor0[2], a[0][1] * a[2][0] - a[0][0] * a[2][1], a[0][0] * a[1][1] - a[0][1] * a[1][0]}}};
    for (auto& row : inverse)
        for (auto& value : row) value *= scale;
    return true;
}

// super_sigmoid's points, with its slope, intercept and powers derived once.
struct Curve
{
    double toeX{};
    double toeY{};
    double shoulderX{};
    double shoulderY{};
    double slope{};
    double intercept{};
    double toePower{};
    double shoulderPower{};
};

[[nodiscard]] Curve MakeCurve(const FlimParameters& parameters) noexcept
{
    Curve curve{parameters.toeX, parameters.toeY, parameters.shoulderX, parameters.shoulderY};
    curve.slope = (curve.shoulderY - curve.toeY) / (curve.shoulderX - curve.toeX);
    curve.intercept = curve.toeY - curve.slope * curve.toeX;
    curve.toePower = curve.slope * curve.toeX / curve.toeY;
    // Upstream's -slope / (((sx - 1) / (1 - sx)^2) (1 - sy)).
    curve.shoulderPower = curve.slope * (1.0 - curve.shoulderX) / (1.0 - curve.shoulderY);
    return curve;
}

[[nodiscard]] double SuperSigmoid(double value, const Curve& curve) noexcept
{
    const double x = std::clamp(value, 0.0, 1.0);
    if (x < curve.toeX) return curve.toeY * std::pow(x / curve.toeX, curve.toePower);
    if (x < curve.shoulderX) return curve.slope * x + curve.intercept;
    const double remaining = 1.0 - (x - curve.shoulderX) / (1.0 - curve.shoulderX);
    return (1.0 - std::pow(remaining, curve.shoulderPower)) * (1.0 - curve.shoulderY) + curve.shoulderY;
}

// A film's exposure, as a gain, and its maximum density.
struct Stage
{
    double exposureGain{};
    double density{};
};

// flim at a look's settings in upstream's terms, with what apply_transform derives
// before its per-pixel transform.
struct FlimModel
{
    // 2^pre_exposure times the pre-formation filter.
    Vec3 preGain{};
    Vec3 preFilter{};
    Matrix3 extend{};
    Matrix3 extendInverse{};
    Vec3 backlight{};
    Stage negative{};
    Stage print{};
    double log2Minimum{};
    double log2Maximum{};
    Curve curve{};
    Vec3 whiteInverse{};
    Vec3 weights{};
    double blackPoint{};
    Vec3 postFilter{};
    double midtoneSaturation{};
};

// rgb_develop: each channel's transmittance, 2^-(density S(normalized log2)).
[[nodiscard]] Vec3 Develop(const FlimModel& model, const Vec3& value, const Stage& stage) noexcept
{
    const double offset = std::exp2(model.log2Minimum);
    const double span = model.log2Maximum - model.log2Minimum;
    Vec3 developed{};
    for (std::size_t channel = 0; channel < developed.size(); ++channel)
    {
        const double normalized = std::clamp(
            (std::log2(value[channel] * stage.exposureGain + offset) - model.log2Minimum) / span, 0.0, 1.0);
        developed[channel] =
            std::clamp(std::exp2(-SuperSigmoid(normalized, model.curve) * stage.density), 0.0, 1.0);
    }
    return developed;
}

[[nodiscard]] Vec3 NegativeAndPrint(const FlimModel& model, const Vec3& value) noexcept
{
    return Develop(model, Scale(Develop(model, value, model.negative), model.backlight), model.print);
}

// rgb_uniform_offset with the black point, applied at any luminance above 0.
[[nodiscard]] Vec3 OffsetBlack(const FlimModel& model, const Vec3& value) noexcept
{
    const double mono = Dot(value, model.weights);
    if (!(mono > 0.0)) return value;
    const double black = std::min(model.blackPoint, kMaximumBlackPoint);
    const double scale = std::clamp((mono - black) / (1.0 - black), 0.0, 1.0) / mono;
    return {value[0] * scale, value[1] * scale, value[2] * scale};
}

// rgb_adjust_hsv's saturation at the same hue and value, faded in by the luminance's
// distance from mid-tones.
[[nodiscard]] Vec3 SaturateMidtones(const FlimModel& model, const Vec3& value) noexcept
{
    const double fade = std::max(1.0 - std::abs(Dot(value, model.weights) - kMidtoneCenter) / kMidtoneWidth, 0.0);
    const double maximum = std::max({value[0], value[1], value[2]});
    const double minimum = std::min({value[0], value[1], value[2]});
    const double saturation = maximum > 0.0 ? (maximum - minimum) / maximum : 0.0;
    const double ratio =
        saturation > 0.0 ? std::clamp(saturation * model.midtoneSaturation, 0.0, 1.0) / saturation : 0.0;
    Vec3 result{};
    for (std::size_t channel = 0; channel < result.size(); ++channel)
    {
        const double saturated = maximum - (maximum - value[channel]) * ratio;
        result[channel] = std::clamp(value[channel] + fade * (saturated - value[channel]), 0.0, 1.0);
    }
    return result;
}

// transform_rgb after pre-exposure: display-linear BT.709 in [0, 1].
[[nodiscard]] Vec3 FormPicture(const FlimModel& model, const Vec3& scene) noexcept
{
    const Vec3 printed = Scale(NegativeAndPrint(model, Multiply(model.extend, Scale(scene, model.preGain))),
        model.whiteInverse);
    Vec3 picture = Multiply(model.extendInverse, OffsetBlack(model, printed));
    for (std::size_t channel = 0; channel < picture.size(); ++channel)
        picture[channel] = std::clamp(std::max(picture[channel], 0.0) * model.postFilter[channel], 0.0, 1.0);
    return SaturateMidtones(model, picture);
}

[[nodiscard]] double GrayLuminance(const FlimModel& model) noexcept
{
    return Dot(FormPicture(model, {kMiddleGray, kMiddleGray, kMiddleGray}), kBt709Luminance);
}

void SetPreExposure(const FlimParameters& parameters, FlimModel& model) noexcept
{
    const double gain = std::exp2(parameters.preExposureEv);
    model.preGain = {gain * model.preFilter[0], gain * model.preFilter[1], gain * model.preFilter[2]};
}

[[nodiscard]] bool BuildExtendedGamut(const FlimParameters& parameters, FlimModel& model) noexcept
{
    constexpr Vec3 kPrimaryHues{0.0, 1.0 / 3.0, 2.0 / 3.0};
    for (std::size_t row = 0; row < model.extend.size(); ++row)
        model.extend[row] = ExtensionRow({kPrimaryHues[row], parameters.attenuationPercent[row],
            parameters.rotationDegrees[row], parameters.multiplier[row]});
    if (!Invert(model.extend, model.extendInverse)) return false;
    model.backlight = Multiply(model.extend, parameters.printBacklight);
    return true;
}

// The print's white and black caps and the black point: Target Black above the
// print's own black.
void CapPrint(const FlimParameters& parameters, FlimModel& model) noexcept
{
    const Vec3 white = NegativeAndPrint(model, {kWhiteCapInput, kWhiteCapInput, kWhiteCapInput});
    model.whiteInverse = {1.0 / white[0], 1.0 / white[1], 1.0 / white[2]};
    const Vec3 black = Scale(NegativeAndPrint(model, {}), model.whiteInverse);
    model.blackPoint = Dot(black, model.weights) - parameters.targetBlack * kTargetBlackUnit;
}

// The look at its settings; false for a singular extended gamut.
[[nodiscard]] bool BuildModel(const FlimParameters& parameters, FlimModel& model) noexcept
{
    model.preFilter = Filter(parameters.preFormationFilter, parameters.preFormationFilterStrengthPercent);
    SetPreExposure(parameters, model);
    if (!BuildExtendedGamut(parameters, model)) return false;
    model.negative = {std::exp2(parameters.filmExposureEv), parameters.filmDensity};
    model.print = {std::exp2(parameters.printExposureEv), parameters.printDensity};
    model.log2Minimum = parameters.log2Minimum;
    model.log2Maximum = parameters.log2Maximum;
    model.curve = MakeCurve(parameters);
    const auto& weights = parameters.luminanceWeights;
    const double weightSum = weights[0] + weights[1] + weights[2];
    model.weights = {weights[0] / weightSum, weights[1] / weightSum, weights[2] / weightSum};
    model.postFilter = Filter(parameters.postFormationFilter, parameters.postFormationFilterStrengthPercent);
    model.midtoneSaturation = parameters.midtoneSaturationPercent * kPercent;
    CapPrint(parameters, model);
    return true;
}

// Curve Contrast: the print's exposure offset, then the scene's exposure found by
// bisection so middle gray keeps the look's own luminance.
[[nodiscard]] bool ResolveModel(const FlimParameters& parameters, FlimModel& model) noexcept
{
    if (!BuildModel(parameters, model)) return false;
    if (parameters.curveContrast == 0.0) return true;
    const double target = GrayLuminance(model);
    FlimParameters retimed = parameters;
    retimed.printExposureEv += parameters.curveContrast;
    if (!BuildModel(retimed, model)) return false;
    double low = parameters.preExposureEv - kRetimeSpanEv;
    double high = parameters.preExposureEv + kRetimeSpanEv;
    for (int step = 0; step < kRetimeSteps; ++step)
    {
        retimed.preExposureEv = 0.5 * (low + high);
        SetPreExposure(retimed, model);
        (GrayLuminance(model) < target ? low : high) = retimed.preExposureEv;
    }
    return true;
}

// Family A on the SDR picture's neutral ramp, in stops over middle gray.
[[nodiscard]] bool BuildGainCurve(const FlimModel& model, double headroom, film::HdrGainCurve& curve) noexcept
{
    std::array<double, kRampSamples> ev{};
    std::array<double, kRampSamples> y{};
    std::size_t count{};
    for (std::size_t index = 0; index < kRampSamples; ++index)
    {
        const auto sample = static_cast<double>(index * kRampStride);
        const double stops =
            kRampLowEv + (kRampHighEv - kRampLowEv) * sample / static_cast<double>(kRampProbeSamples - 1U);
        const double scene = kMiddleGray * std::exp2(stops);
        const double luminance = Dot(FormPicture(model, {scene, scene, scene}), kBt709Luminance);
        if (luminance >= kRampWhiteLimit) break;
        ev[count] = stops;
        y[count] = luminance;
        ++count;
    }
    return film::BuildHdrGainCurve(
        std::span<const double>(ev.data(), count), std::span<const double>(y.data(), count), headroom, curve);
}

// ISO 21496-1's weight, as SpektraLab's kernels apply it: a display with less
// headroom over SDR white than H shows that share of the gain's stops.
[[nodiscard]] double DisplayWeight(double displayPeakNits, double headroom) noexcept
{
    const double display = std::max(displayPeakNits / kSceneReferenceWhiteNits, 1.0);
    return std::min(1.0, std::log2(display) / std::log2(headroom));
}

[[nodiscard]] bool IsValidPeak(double displayPeakNits) noexcept
{
    return displayPeakNits >= kMinimumDisplayPeakNits && displayPeakNits <= kMaximumDisplayPeakNits;
}

// NaN and negatives to zero, the FP16 maximum at most.
[[nodiscard]] Vec3 SanitizeScene(LinearRgb scene) noexcept
{
    Vec3 rgb{scene.red, scene.green, scene.blue};
    for (auto& channel : rgb) channel = channel > 0.0 ? std::min(channel, kMaximumSceneValue) : 0.0;
    return rgb;
}

[[nodiscard]] std::array<float, 4> Lane(const Vec4& value) noexcept
{
    return {static_cast<float>(value[0]), static_cast<float>(value[1]), static_cast<float>(value[2]),
        static_cast<float>(value[3])};
}

[[nodiscard]] std::array<float, 4> Lane(const Vec3& value) noexcept
{
    return Lane(Vec4{value[0], value[1], value[2], 0.0});
}

}  // namespace

class FlimTransform
{
public:
    [[nodiscard]] bool PrepareSdr(const FlimParameters& parameters) noexcept
    {
        return ResolveModel(parameters, model_);
    }

    [[nodiscard]] bool PrepareHdr(double displayPeakNits, const FlimParameters& parameters) noexcept
    {
        if (!ResolveModel(parameters, model_)) return false;
        // H in stops over SDR white, as spektrafilm's HDR Headroom.
        const double headroom = std::exp2(FlimHdrHeadroomEv(parameters, displayPeakNits));
        weight_ = DisplayWeight(displayPeakNits, headroom);
        // SpektraLab's app shows the SDR picture where its engine refuses the curve:
        // a gain of 1.
        if (!BuildGainCurve(model_, headroom, gain_)) gain_ = {};
        return true;
    }

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const Vec3 picture = FormPicture(model_, SanitizeScene(sceneLinear));
        const double nits =
            kSceneReferenceWhiteNits * std::pow(film::HdrGain(gain_, Dot(picture, kBt709Luminance)), weight_);
        return ConvertBt709ToBt2020({picture[0] * nits, picture[1] * nits, picture[2] * nits});
    }

    [[nodiscard]] FlimShaderConstants Constants() const noexcept
    {
        FlimShaderConstants constants;
        for (std::size_t row = 0; row < constants.inset.size(); ++row)
        {
            constants.inset[row] = Lane(model_.extend[row]);
            constants.outset[row] = Lane(model_.extendInverse[row]);
        }
        constants.preGain = Lane(model_.preGain);
        constants.backlight = Lane(model_.backlight);
        constants.whiteInverse = Lane(model_.whiteInverse);
        constants.postFilter = Lane(model_.postFilter);
        const auto& weights = model_.weights;
        constants.weights =
            Lane(Vec4{weights[0], weights[1], weights[2], std::min(model_.blackPoint, kMaximumBlackPoint)});
        constants.stages = Lane(Vec4{model_.negative.exposureGain, model_.negative.density,
            model_.print.exposureGain, model_.print.density});
        const double span = model_.log2Maximum - model_.log2Minimum;
        constants.range =
            Lane(Vec4{std::exp2(model_.log2Minimum), model_.log2Minimum, 1.0 / span, model_.midtoneSaturation});
        const Curve& curve = model_.curve;
        constants.toe = Lane(Vec4{1.0 / curve.toeX, curve.toeY, curve.toePower, curve.toeX});
        constants.shoulder = Lane(
            Vec4{1.0 / (1.0 - curve.shoulderX), 1.0 - curve.shoulderY, curve.shoulderPower, curve.shoulderX});
        constants.straight = Lane(Vec3{curve.slope, curve.intercept, weight_});
        // The gain lanes hold family A's whole table, four samples a register.
        static_assert(kFlimGainRegisters * 4U == film::kHdrGainSamples);
        for (std::size_t index = 0; index < film::kHdrGainSamples; ++index)
            constants.gain[index / 4U][index % 4U] = static_cast<float>(gain_.smoothed[index]);
        return constants;
    }

private:
    FlimModel model_;
    film::HdrGainCurve gain_;
    // The SDR rendition shows no gain.
    double weight_{};
};

void FlimTransformDeleter::operator()(const FlimTransform* transform) const noexcept
{
    delete transform;
}

FlimTransformHandle CreateFlimTransform(double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) ||
        !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::flim, parameters)) return {};
    std::unique_ptr<FlimTransform> transform(new (std::nothrow) FlimTransform());
    if (transform == nullptr || !transform->PrepareHdr(displayPeakNits, SelectedFlimParameters(parameters)))
        return {};
    return FlimTransformHandle(transform.release());
}

FlimTransformHandle CreateSdrFlimTransform(const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::flim, parameters)) return {};
    std::unique_ptr<FlimTransform> transform(new (std::nothrow) FlimTransform());
    if (transform == nullptr || !transform->PrepareSdr(SelectedFlimParameters(parameters))) return {};
    return FlimTransformHandle(transform.release());
}

LinearRgb EvaluateFlimNits(const FlimTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

std::optional<FlimShaderConstants> ComputeFlimShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateFlimTransform(displayPeakNits, parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

std::optional<FlimShaderConstants> ComputeSdrFlimShaderConstants(const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateSdrFlimTransform(parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

}  // namespace fo4hdr
