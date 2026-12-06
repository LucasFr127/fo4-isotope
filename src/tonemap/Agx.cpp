// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/tonemap/Agx.hpp"

#include "AgxLooks.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace fo4hdr {
namespace {

using Matrix = std::array<std::array<double, 3>, 3>;

constexpr double kMaximumSceneValue = 65504.0;

[[nodiscard]] LinearRgb Multiply(
    const Matrix& matrix,
    LinearRgb color) noexcept
{
    return {
        matrix[0][0] * color.red + matrix[0][1] * color.green +
            matrix[0][2] * color.blue,
        matrix[1][0] * color.red + matrix[1][1] * color.green +
            matrix[1][2] * color.blue,
        matrix[2][0] * color.red + matrix[2][1] * color.green +
            matrix[2][2] * color.blue
    };
}

[[nodiscard]] LinearRgb SanitizeScene(LinearRgb value) noexcept
{
    // CustomToneMappingURP bakes AgX over a nonnegative LUT domain. Contain
    // invalid or out-of-domain scene samples before evaluating logarithms.
    std::array channels{value.red, value.green, value.blue};
    for (double& channel : channels)
    {
        if (std::isnan(channel) || channel <= 0.0) channel = 0.0;
        else if (std::isinf(channel)) channel = kMaximumSceneValue;
        else channel = std::min(channel, kMaximumSceneValue);
    }
    return {channels[0], channels[1], channels[2]};
}

[[nodiscard]] LinearRgb Clamp01(LinearRgb value) noexcept
{
    return {
        std::clamp(value.red, 0.0, 1.0),
        std::clamp(value.green, 0.0, 1.0),
        std::clamp(value.blue, 0.0, 1.0)
    };
}

// SPDX-SnippetBegin
// SPDX-License-Identifier: MIT
// SPDX-SnippetCopyrightText: Copyright (c) 2025 Akihiro Noguchi
// SPDX-SnippetComment: adapted constants and matrices from aki-null/CustomToneMappingURP@ba6c68b5deafe4896115500d12cf976169d402ff/Runtime/Baker/AgX/AgXConstants.cs; transcribed to dependency-free C++ double and row-major project storage. See THIRD_PARTY_NOTICES.md.

constexpr double kMidGrey = 0.18;
constexpr double kLog2Minimum = -10.0;
constexpr double kLog2Maximum = 6.5;
constexpr double kExponentToe = 1.5;
constexpr double kExponentShoulder = 1.5;
constexpr double kChromaMix = 0.4;
constexpr double kSmallestNormalFloat = 1.17549435e-38;

// Row-major transcription of the matrices passed to Unity.Mathematics and
// applied there with math.mul(matrix, rgb).
constexpr Matrix kInsetMatrix{{
    {{0.856627153315983, 0.095121240538159, 0.048251606145858}},
    {{0.137318972929847, 0.761241990602591, 0.101439036467562}},
    {{0.111898212999950, 0.076799418603190, 0.811302368396859}}
}};

constexpr Matrix kOutsetMatrix{{
    {{1.127100581814437, -0.110606643096603, -0.016493938717835}},
    {{-0.141329763498438, 1.157823702216272, -0.016493938717834}},
    {{-0.141329763498438, -0.110606643096603, 1.251936406595040}}
}};

// Rec2020LuminanceCoeffs, the luminance weights of ApplyLuminanceCompensation.
constexpr std::array kGuardRailLuminance{0.2589235355689848, 0.6104985346066525, 0.13057792982436284};
// SPDX-SnippetEnd

// kInsetMatrix inverted exactly in double precision; Blender's AgX Log leaves
// through it, so a look's result reaches Rec.2020 before AgX forms the image.
constexpr Matrix kInverseInsetMatrix{{
    {{1.1974410768877046, -0.14426151269800097, -0.05317956418970371}},
    {{-0.19647462632134563, 1.3540951314697303, -0.15762050514838485}},
    {{-0.14655741710660072, -0.10828405878846889, 1.254841475895071}}
}};

struct Hsv
{
    double hue{};
    double saturation{};
    double value{};
};

// SPDX-SnippetBegin
// SPDX-License-Identifier: BSD-3-Clause
// SPDX-SnippetCopyrightText: Copyright 2013 Colour Developers
// SPDX-SnippetComment: adapted RGB/HSV and Log2 helpers from aki-null/CustomToneMappingURP@ba6c68b5deafe4896115500d12cf976169d402ff/Runtime/Baker/ColorUtility.cs, where they are attributed to Colour; translated from Unity C# float3 to dependency-free C++ double. See THIRD_PARTY_NOTICES.md.
[[nodiscard]] double SafeDivide(double numerator, double denominator) noexcept
{
    return denominator != 0.0 ? numerator / denominator : 0.0;
}

[[nodiscard]] Hsv RgbToHsv(LinearRgb rgb) noexcept
{
    const auto maximum = std::max({rgb.red, rgb.green, rgb.blue});
    const auto minimum = std::min({rgb.red, rgb.green, rgb.blue});
    const auto delta = maximum - minimum;

    const auto saturation = SafeDivide(delta, maximum);
    const auto deltaRed = SafeDivide(
        (maximum - rgb.red) / 6.0 + delta * 0.5, delta);
    const auto deltaGreen = SafeDivide(
        (maximum - rgb.green) / 6.0 + delta * 0.5, delta);
    const auto deltaBlue = SafeDivide(
        (maximum - rgb.blue) / 6.0 + delta * 0.5, delta);

    auto hue = deltaBlue - deltaGreen;
    if (maximum == rgb.green)
        hue = 1.0 / 3.0 + deltaRed - deltaBlue;
    if (maximum == rgb.blue)
        hue = 2.0 / 3.0 + deltaGreen - deltaRed;
    if (hue < 0.0) hue += 1.0;
    if (hue > 1.0) hue -= 1.0;
    if (delta == 0.0) hue = 0.0;

    return {hue, saturation, maximum};
}

[[nodiscard]] LinearRgb HsvToRgb(Hsv hsv) noexcept
{
    const auto hue = std::clamp(hsv.hue, 0.0, 1.0);
    const auto saturation = std::clamp(hsv.saturation, 0.0, 1.0);
    const auto value = std::clamp(hsv.value, 0.0, 1.0);
    const auto hue6 = (hue - std::floor(hue)) * 6.0;
    const auto sector = static_cast<int>(std::floor(hue6));
    const auto fraction = hue6 - std::floor(hue6);
    const auto low = value * (1.0 - saturation);
    const auto falling = value * (1.0 - saturation * fraction);
    const auto rising = value * (1.0 - saturation * (1.0 - fraction));

    switch (sector)
    {
    case 1: return {falling, value, low};
    case 2: return {low, value, rising};
    case 3: return {low, falling, value};
    case 4: return {rising, low, value};
    case 5: return {value, low, falling};
    default: return {value, rising, low};
    }
}

struct Log2Encoding
{
    double minimumExponent;
    double maximumExponent;
    double middleGrey;
};

[[nodiscard]] double Log2Encode(
    double linear,
    const Log2Encoding& encoding) noexcept
{
    const auto safeLinear = std::max(linear, kSmallestNormalFloat);
    return (std::log2(safeLinear / encoding.middleGrey) - encoding.minimumExponent) /
        (encoding.maximumExponent - encoding.minimumExponent);
}

[[nodiscard]] double Log2Decode(
    double encoded,
    const Log2Encoding& encoding) noexcept
{
    return encoding.middleGrey * std::exp2(
        encoded * (encoding.maximumExponent - encoding.minimumExponent) + encoding.minimumExponent);
}
// SPDX-SnippetEnd

// SPDX-SnippetBegin
// SPDX-License-Identifier: MIT
// SPDX-SnippetCopyrightText: Copyright (c) 2025 Akihiro Noguchi
// SPDX-SnippetComment: adapted the selected neutral AgX core from aki-null/CustomToneMappingURP@ba6c68b5deafe4896115500d12cf976169d402ff/Runtime/Baker/AgX/AgXToneMapping.cs and Runtime/Baker/AgX/Sigmoid.cs. Modifications: translated the Unity C# float3 baker to dependency-free C++ double; exposed bounded middle-gray, contrast, HDR-purity, and shoulder controls around the source defaults; fixed P3Limit=false and SdrMaxNits=203; adapted scene-linear BT.709 input to absolute display-linear BT.2020-nit output; added fail-closed finite/range handling; applies only the Punchy look after the inset, where the source applies its look, with look intensity and shadow fade arguments for that look; and returns that look's result through the inverse inset, ApplyLuminanceCompensation and the inset, as Blender's AgX forms a look's result. This adaptation omits ApplyLuminanceCompensation on the scene input, where nonnegative values pass unchanged, the P3 limiter and the other looks. See THIRD_PARTY_NOTICES.md.
[[nodiscard]] double LinearBreakpoint(
    double numerator,
    double slope,
    double coordinate) noexcept
{
    return numerator / std::sqrt(slope * slope + 1.0) + coordinate;
}

struct CurvePoint
{
    double x;
    double y;
};

struct SigmoidShape
{
    double slope;
    double toePower;
    double shoulderPower;
};

[[nodiscard]] double SigmoidScale(
    CurvePoint limit,
    CurvePoint transition,
    double power,
    double slope) noexcept
{
    const auto termA =
        std::pow(slope * (limit.x - transition.x), -power);
    const auto termB = std::pow(
        slope * (limit.x - transition.x) / (limit.y - transition.y),
        power) - 1.0;
    return std::pow(termA * termB, -1.0 / power);
}

[[nodiscard]] double ExponentialCurve(
    double value,
    const AgxTransform::Sigmoid& sigmoid,
    AgxTransform::SigmoidSegment segment) noexcept
{
    const auto coordinate = sigmoid.slope * (value - sigmoid.transitionX) / segment.scale;
    const auto normalized = coordinate /
        std::pow(1.0 + std::pow(coordinate, segment.power), 1.0 / segment.power);
    return segment.scale * normalized + sigmoid.transitionY;
}

[[nodiscard]] AgxTransform::Sigmoid PrepareSigmoid(
    CurvePoint pivot,
    SigmoidShape shape) noexcept
{
    // CustomToneMappingURP fixes both transition lengths to zero and the
    // limiting coordinates to (0,0) and (1,1).
    const auto transitionToeX = LinearBreakpoint(0.0, shape.slope, pivot.x);
    const auto transitionToeY = LinearBreakpoint(0.0, shape.slope, pivot.y);
    const auto transitionShoulderX = transitionToeX;
    const auto transitionShoulderY = transitionToeY;

    const auto scaleToe = -SigmoidScale(
        {1.0, 1.0},
        {1.0 - transitionToeX, 1.0 - transitionToeY},
        shape.toePower,
        shape.slope);
    const auto scaleShoulder = SigmoidScale(
        {1.0, 1.0},
        {transitionShoulderX, transitionShoulderY},
        shape.shoulderPower,
        shape.slope);
    const auto intercept = transitionToeY - shape.slope * transitionToeX;

    return {
        transitionToeX,
        transitionToeY,
        {scaleToe, shape.toePower},
        {scaleShoulder, shape.shoulderPower},
        shape.slope,
        intercept
    };
}

[[nodiscard]] double EvaluateSigmoid(
    double value,
    const AgxTransform::Sigmoid& sigmoid) noexcept
{
    if (value < sigmoid.transitionX)
        return ExponentialCurve(
            value,
            sigmoid,
            sigmoid.toe);
    if (value <= sigmoid.transitionX)
        return sigmoid.slope * value + sigmoid.intercept;
    return ExponentialCurve(
        value,
        sigmoid,
        sigmoid.shoulder);
}

[[nodiscard]] double LerpChromaticityAngle(
    double first,
    double second,
    double amount) noexcept
{
    const auto delta = second - first;
    if (delta > 0.5)
        second -= 1.0;
    else if (delta < -0.5)
        second += 1.0;

    const auto result = first + amount * (second - first);
    return result - std::floor(result);
}

[[nodiscard]] LinearRgb ApplySigmoid(
    LinearRgb value,
    const AgxTransform::Sigmoid& sigmoid) noexcept
{
    const auto apply = [=](double channel) noexcept {
        return EvaluateSigmoid(channel, sigmoid);
    };
    return {apply(value.red), apply(value.green), apply(value.blue)};
}

[[nodiscard]] LinearRgb DarkenMiddleGrey(
    LinearRgb color,
    const AgxTransform& transform) noexcept
{
    const auto preHsv = RgbToHsv(color);
    constexpr double minimumExponent = -20.0;
    const Log2Encoding encoding{minimumExponent, transform.DarkMaximumExponent(), kMidGrey};

    const auto darken = [&](double channel) noexcept {
        const auto encoded = Log2Encode(
            channel, encoding);
        const auto sigmoid = EvaluateSigmoid(
            encoded, transform.DarkeningSigmoid());
        return Log2Decode(
            sigmoid, encoding);
    };
    const LinearRgb darkenedLinear{
        darken(color.red), darken(color.green), darken(color.blue)};
    const auto postHsv = RgbToHsv(darkenedLinear);

    return HsvToRgb({
        LerpChromaticityAngle(
            preHsv.hue, postHsv.hue, transform.HdrPurity()),
        preHsv.saturation +
            transform.HdrPurity() *
                (postHsv.saturation - preHsv.saturation),
        postHsv.value
    });
}

[[nodiscard]] double GuardRailLuminance(LinearRgb rgb) noexcept
{
    return kGuardRailLuminance[0] * rgb.red + kGuardRailLuminance[1] * rgb.green +
        kGuardRailLuminance[2] * rgb.blue;
}

// The inverted color's maximum minus its luminance, plus the color's own.
[[nodiscard]] double CompensatedLuminance(LinearRgb rgb) noexcept
{
    const auto maximum = std::max({rgb.red, rgb.green, rgb.blue});
    const LinearRgb inverted{maximum - rgb.red, maximum - rgb.green, maximum - rgb.blue};
    return std::max({inverted.red, inverted.green, inverted.blue}) -
        GuardRailLuminance(inverted) + GuardRailLuminance(rgb);
}

// ApplyLuminanceCompensation, AgX's lower guard rail: offsets a negative
// channel up to zero, then scales back down to the color's compensated
// luminance. Nonnegative colors pass unchanged.
[[nodiscard]] LinearRgb CompensateLowSide(LinearRgb rgb) noexcept
{
    const auto target = CompensatedLuminance(rgb);
    const auto offset = std::max(-std::min({rgb.red, rgb.green, rgb.blue}), 0.0);
    const LinearRgb shifted{rgb.red + offset, rgb.green + offset, rgb.blue + offset};
    const auto shiftedLuminance = CompensatedLuminance(shifted);
    const auto ratio = shiftedLuminance > target ? target / shiftedLuminance : 1.0;
    return {shifted.red * ratio, shifted.green * ratio, shifted.blue * ratio};
}

[[nodiscard]] LinearRgb ApplyNeutralAgx(
    LinearRgb rec2020,
    const AgxTransform& transform,
    double lookIntensity,
    double shadowFade) noexcept
{
    auto formation = Multiply(kInsetMatrix, rec2020);
    // Blender grades a look in AgX Log, then forms its result like any scene
    // input: back in Rec.2020 the guard rail lifts channels the look pushed
    // below zero, and the inset applies again.
    if (transform.Look() == AgxLook::punchy && lookIntensity > 0.0)
        formation = Multiply(kInsetMatrix, CompensateLowSide(Multiply(
            kInverseInsetMatrix, ApplyPunchyLook(formation, lookIntensity, shadowFade))));
    const auto preFormationHsv = RgbToHsv(formation);

    constexpr Log2Encoding encoding{kLog2Minimum, kLog2Maximum, kMidGrey};
    formation = Clamp01({
        Log2Encode(formation.red, encoding),
        Log2Encode(formation.green, encoding),
        Log2Encode(formation.blue, encoding)
    });

    auto displayLinear = ApplySigmoid(
        formation, transform.FormationSigmoid());
    displayLinear = {
        std::copysign(std::pow(std::abs(displayLinear.red), 2.4),
            displayLinear.red),
        std::copysign(std::pow(std::abs(displayLinear.green), 2.4),
            displayLinear.green),
        std::copysign(std::pow(std::abs(displayLinear.blue), 2.4),
            displayLinear.blue)
    };
    displayLinear = DarkenMiddleGrey(displayLinear, transform);

    const auto postFormationHsv = RgbToHsv(displayLinear);
    displayLinear = HsvToRgb({
        LerpChromaticityAngle(
            preFormationHsv.hue,
            postFormationHsv.hue,
            kChromaMix),
        postFormationHsv.saturation,
        postFormationHsv.value
    });

    const auto outset = Multiply(kOutsetMatrix, displayLinear);
    return {
        outset.red * transform.HdrSdrRatio(),
        outset.green * transform.HdrSdrRatio(),
        outset.blue * transform.HdrSdrRatio()
    };
}

// SPDX-SnippetEnd

constexpr double kBt2020RedLuminance = 0.2627;
constexpr double kBt2020GreenLuminance = 0.6780;
constexpr double kBt2020BlueLuminance = 0.0593;
constexpr double kGamutScaleKnee = 0.05;

[[nodiscard]] double Bt2020Luminance(LinearRgb value) noexcept
{
    return kBt2020RedLuminance * value.red + kBt2020GreenLuminance * value.green +
        kBt2020BlueLuminance * value.blue;
}

[[nodiscard]] double SmoothMinimum(
    double first, double second, double knee) noexcept
{
    const auto blend = std::clamp(
        1.0 - std::abs(first - second) / knee, 0.0, 1.0);
    return std::min(first, second) -
        0.25 * knee * blend * blend;
}

[[nodiscard]] bool IsValidDisplayPeak(double peak) noexcept
{
    return std::isfinite(peak) && peak >= kMinimumDisplayPeakNits &&
        peak <= kMaximumDisplayPeakNits;
}

[[nodiscard]] bool IsFinite(LinearRgb value) noexcept
{
    return std::isfinite(value.red) && std::isfinite(value.green) &&
        std::isfinite(value.blue);
}

[[nodiscard]] LinearRgb ContainNegativeChroma(LinearRgb value) noexcept
{
    const auto luminance = Bt2020Luminance(value);
    const auto center = std::max(luminance, 0.0);
    const LinearRgb chroma{
        value.red - luminance,
        value.green - luminance,
        value.blue - luminance
    };

    auto maximumScale = std::numeric_limits<double>::infinity();
    for (const auto channel : {chroma.red, chroma.green, chroma.blue})
    {
        if (channel < 0.0)
            maximumScale = std::min(maximumScale, center / -channel);
    }

    // Lower containment contracts chroma about BT.2020 luminance. Upper
    // containment then scales RGB uniformly, avoiding the unstable division
    // by peak-minus-luminance for saturated highlights near display peak.
    const auto lowerScale = std::isfinite(maximumScale) ?
        std::clamp(SmoothMinimum(1.0, std::max(maximumScale, 0.0),
            kGamutScaleKnee), 0.0, 1.0) : 1.0;
    LinearRgb result{
        center + lowerScale * chroma.red,
        center + lowerScale * chroma.green,
        center + lowerScale * chroma.blue
    };
    return result;
}

[[nodiscard]] LinearRgb ContainHighlightChroma(
    LinearRgb result, double displayPeakNits) noexcept
{
    const auto maximum = std::max({result.red, result.green, result.blue});
    const auto minimum = std::min({result.red, result.green, result.blue});
    if (!(maximum > 0.0)) return {};

    const auto chromaFraction = std::clamp(
        (maximum - minimum) / maximum, 0.0, 1.0);
    const auto upperLimit = displayPeakNits / maximum;
    const auto upperKnee = kGamutScaleKnee * chromaFraction;
    const auto upperScale = upperKnee > 0.0 ?
        std::clamp(SmoothMinimum(1.0, upperLimit, upperKnee), 0.0, 1.0) :
        std::clamp(upperLimit, 0.0, 1.0);
    return ContainBt2020Nits({
        upperScale * result.red,
        upperScale * result.green,
        upperScale * result.blue
    }, displayPeakNits);
}

[[nodiscard]] LinearRgb ContainProductionGamut(
    LinearRgb value, double displayPeakNits) noexcept
{
    if (!IsFinite(value) || !IsValidDisplayPeak(displayPeakNits)) return {};
    return ContainHighlightChroma(ContainNegativeChroma(value), displayPeakNits);
}

// The SDR response keeps its own luminance with the reference's RGB ratios.
[[nodiscard]] LinearRgb WithReferenceColor(
    LinearRgb relativeDisplay, LinearRgb reference) noexcept
{
    const auto luminance = Bt2020Luminance(relativeDisplay);
    const auto referenceLuminance = Bt2020Luminance(reference);
    if (!(luminance > 0.0) || !(referenceLuminance > 0.0)) return relativeDisplay;
    const auto scale = luminance / referenceLuminance;
    return {reference.red * scale, reference.green * scale, reference.blue * scale};
}

// Punchy's shadow lift, one gain per pixel from a neutral at the level of its
// brightest formation channel, with the look at full intensity. Below middle
// gray that neutral's shadow curves fade by the weight ACES 2.0 gives its shadow
// response, 1 at black and 0 from gray up, and the gain follows the faded
// neutral's brightness over the full one's, never below 1, so a pixel keeps the
// look's RGB ratios and black and nothing reads darker. Look Intensity scales
// the look's log offsets, so it scales the gain in EV and the lift fades out
// with the look; Shadow Lift scales it the same way, and 0 keeps the look.
[[nodiscard]] double PunchyShadowGain(LinearRgb rec2020, const AgxTransform& transform) noexcept
{
    const auto strength = transform.LookIntensity() * transform.ShadowLift();
    if (transform.Look() != AgxLook::punchy || !(strength > 0.0)) return 1.0;
    const auto formation = Multiply(kInsetMatrix, rec2020);
    const auto level = std::max({formation.red, formation.green, formation.blue});
    const auto q = std::clamp(level / kMidGrey, 0.0, 1.0);
    const auto shadowFade = 1.0 - q * q * (3.0 - 2.0 * q);
    if (!(shadowFade > 0.0)) return 1.0;
    const LinearRgb neutral{level, level, level};
    const auto full = Bt2020Luminance(ApplyNeutralAgx(neutral, transform, 1.0, 0.0));
    const auto faded = Bt2020Luminance(ApplyNeutralAgx(neutral, transform, 1.0, shadowFade));
    if (!(full > 0.0)) return 1.0;
    // Deep in the shadows the faded curves fall below the look, which lifts black
    // there. An order-4 p-norm smooth maximum with the full neutral, weighted like
    // the fade so the gain still settles to 1 at gray, rounds that crossing into a
    // curve the table's interpolation follows at any edge. Where its two inputs
    // meet, a p-norm exceeds both, by up to 2^(1/4); at a low intensity the two
    // neutrals would meet everywhere, so the gain comes from the full look.
    const auto fadedSquared = faded * faded;
    const auto weightedSquared = shadowFade * full * shadowFade * full;
    const auto lifted =
        std::sqrt(std::sqrt(fadedSquared * fadedSquared + weightedSquared * weightedSquared));
    const auto gain = std::max(lifted / full, 1.0);
    return strength < 1.0 ? std::pow(gain, strength) : gain;
}

// liftShadows selects production, with Punchy's lifted shadows; the explicit
// source path keeps the look itself.
[[nodiscard]] LinearRgb EvaluateSourceLutNits(
    const AgxTransform& transform,
    LinearRgb sceneLinear,
    bool liftShadows) noexcept
{
    const LinearRgb containedBt709 = SanitizeScene(sceneLinear);
    const auto rec2020 = ConvertBt709ToBt2020(containedBt709);
    auto relativeDisplay = ApplyNeutralAgx(rec2020, transform, transform.LookIntensity(), 0.0);
    if (const auto gain = liftShadows ? PunchyShadowGain(rec2020, transform) : 1.0; gain > 1.0)
        relativeDisplay = {
            relativeDisplay.red * gain, relativeDisplay.green * gain, relativeDisplay.blue * gain};
    if (const auto* reference = transform.ColorReference())
        relativeDisplay = WithReferenceColor(relativeDisplay,
            ApplyNeutralAgx(rec2020, *reference, reference->LookIntensity(), 0.0));

    return {
        relativeDisplay.red * kSceneReferenceWhiteNits,
        relativeDisplay.green * kSceneReferenceWhiteNits,
        relativeDisplay.blue * kSceneReferenceWhiteNits
    };
}

// SDR AgX's color reference: the same settings with each look's default
// Highlight Shoulder.
[[nodiscard]] ToneMapperParameters SdrColorReferenceParameters(
    ToneMapperParameters parameters) noexcept
{
    parameters.agxHdrShoulderPower = ToneMapperParameters{}.agxHdrShoulderPower;
    for (std::size_t slot = 0; slot < parameters.agxLooks.size(); ++slot)
        parameters.agxLooks[slot].hdrShoulderPower = kDefaultAgxLooks[slot].hdrShoulderPower;
    return parameters;
}

}  // namespace

AgxLook AgxTransform::Look() const noexcept
{
    return look_;
}

double AgxTransform::LookIntensity() const noexcept
{
    return lookIntensity_;
}

double AgxTransform::ShadowLift() const noexcept
{
    return shadowLift_;
}

double AgxTransform::DisplayPeakNits() const noexcept
{
    return displayPeakNits_;
}

double AgxTransform::HdrSdrRatio() const noexcept
{
    return hdrSdrRatio_;
}

double AgxTransform::DarkMaximumExponent() const noexcept
{
    return darkMaximumExponent_;
}

double AgxTransform::HdrPurity() const noexcept
{
    return hdrPurity_;
}

const AgxTransform::Sigmoid& AgxTransform::FormationSigmoid() const noexcept
{
    return formationSigmoid_;
}

const AgxTransform::Sigmoid& AgxTransform::DarkeningSigmoid() const noexcept
{
    return darkeningSigmoid_;
}

const AgxTransform* AgxTransform::ColorReference() const noexcept
{
    return colorReference_.get();
}

std::optional<AgxTransform> CreateAgxTransform(
    double displayPeakNits,
    const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidDisplayPeak(displayPeakNits)) return std::nullopt;
    return AgxTransform::Prepare(displayPeakNits, parameters);
}

std::optional<AgxTransform> CreateSdrAgxTransform(
    const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::agX, parameters))
        return std::nullopt;
    auto transform = AgxTransform::Prepare(kAgxSdrPeakNits, parameters);
    const auto reference = AgxTransform::Prepare(
        kAgxSdrColorReferencePeakNits, SdrColorReferenceParameters(parameters));
    if (!transform || !reference) return std::nullopt;
    try
    {
        transform->colorReference_ = std::make_shared<const AgxTransform>(*reference);
    }
    catch (...)
    {
        return std::nullopt;
    }
    return transform;
}

std::optional<AgxTransform> AgxTransform::Prepare(
    double displayPeakNits,
    const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateToneMapperParameters(
            ProductionToneMapperAlgorithm::agX, parameters))
        return std::nullopt;
    const auto selected = SelectedAgxParameters(parameters);

    constexpr double fulcrumInput =
        -kLog2Minimum / (kLog2Maximum - kLog2Minimum);
    const auto fulcrumOutput = std::pow(kMidGrey, 1.0 / 2.4);
    const auto hdrSdrRatio = displayPeakNits / kSceneReferenceWhiteNits;
    const auto hdrShoulderPower = std::pow(
        hdrSdrRatio, std::log10(selected.hdrShoulderPower));
    const auto shoulderExponent = kExponentShoulder * hdrShoulderPower;
    constexpr double minimumExponent = -20.0;
    const auto maximumExponent = std::log2(1.0 / kMidGrey);
    const Log2Encoding encoding{minimumExponent, maximumExponent, kMidGrey};
    const auto originalMiddleGrey = Log2Encode(
        kMidGrey, encoding);
    const auto darkenedMiddleGrey = Log2Encode(
        kMidGrey * std::exp2(selected.middleGrayEv) / hdrSdrRatio,
        encoding);

    AgxTransform transform;
    transform.look_ = parameters.agxLook;
    transform.lookIntensity_ = selected.lookIntensity;
    transform.shadowLift_ = selected.shadowLift;
    transform.displayPeakNits_ = displayPeakNits;
    transform.hdrSdrRatio_ = hdrSdrRatio;
    transform.darkMaximumExponent_ = maximumExponent;
    transform.hdrPurity_ = selected.hdrPurity;
    transform.formationSigmoid_ = PrepareSigmoid(
        {fulcrumInput, fulcrumOutput},
        {selected.contrast, kExponentToe, shoulderExponent});
    transform.darkeningSigmoid_ = PrepareSigmoid(
        {originalMiddleGrey, darkenedMiddleGrey}, {1.000001, 3.0, 1.0});
    return transform;
}

LinearRgb EvaluateAgxLutNits(
    const AgxTransform& transform,
    LinearRgb sceneLinear) noexcept
{
    return EvaluateSourceLutNits(transform, sceneLinear, true);
}

LinearRgb EvaluateAgxLutNits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateAgxTransform(displayPeakNits, parameters);
    return transform ? EvaluateAgxLutNits(*transform, sceneLinear) :
        LinearRgb{};
}

LinearRgb MapAgxToBt2020Nits(
    const AgxTransform& transform,
    LinearRgb sceneLinear) noexcept
{
    return ApplyAgxDisplayGamut(
        EvaluateAgxLutNits(transform, sceneLinear),
        transform.DisplayPeakNits());
}

LinearRgb ApplyAgxDisplayGamut(
    LinearRgb displayLinearBt2020Nits,
    double displayPeakNits) noexcept
{
    return ContainProductionGamut(
        displayLinearBt2020Nits, displayPeakNits);
}

LinearRgb MapAgxToBt2020Nits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateAgxTransform(displayPeakNits, parameters);
    return transform ? MapAgxToBt2020Nits(*transform, sceneLinear) :
        LinearRgb{};
}

LinearRgb MapAgxSourceToBt2020Nits(
    LinearRgb sceneLinear,
    double displayPeakNits,
    const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateAgxTransform(displayPeakNits, parameters);
    return transform ? ContainBt2020Nits(
        EvaluateSourceLutNits(*transform, sceneLinear, false), displayPeakNits) :
        LinearRgb{};
}

}  // namespace fo4hdr
