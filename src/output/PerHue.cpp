// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Thatcher Freeman
// Copyright Lucas Farias
// Upstream: thatcherfreeman/utility-dctls@a495531de3e4704a0a6e0113daa69be303172ed0/Effects/Smooth Tetra Skin.dctl
// Adapted for FO4Isotope: linear input only, fixed bounded hue centers,
// shared stabilized weights, CPU-prepared neutral planes, and HDR-domain
// finite/negative-channel containment. Hue Range sets the Polar Smoothness,
// Brightness weighs its stops by chroma squared without the neutral plane, the
// result keeps the input's luminance times Brightness's gain, and the Saturation
// and Value Masks blend the result with its input.
// Cylindrical conversion in the upstream source is attributed there to Juan
// Pablo Zambrano.
// Upstream: thatcherfreeman/utility-dctls@e78315c3600e23409f0f0cd7e1212af73323cbcb/Operations/Luminance Qualifier.dctl
// Modification: its smoothstep in stops, four stops wide around 0.18, is the Value Mask.

#include "FO4Isotope/output/PerHue.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace fo4hdr {
namespace {

constexpr double kTwoPi{2.0 * std::numbers::pi};
constexpr double kDegreesToRadians{kTwoPi / 360.0};
constexpr double kNeutralSmoothness{0.1};
// The image controls' BT.709 luminance weights and pivot, as the shaders use them.
constexpr std::array<double, 3> kImageLuma{0.212500006, 0.715399981, 0.0720999986};
constexpr double kImagePivot{0.18};
constexpr double kMaximumFiniteFp16{65504.0};
// Hue and saturation need the neutral plane; Brightness's chroma-squared weight is
// already flat at gray.
constexpr std::size_t kPlaneLanes{2};
// Orange sits at 20 degrees, where orange and skin fall in this hue, rather than the
// upstream 30, which is amber; Smooth Tetra Skin's own skin-hue setting moves it there.
constexpr std::array<double, kPerHueRegionCount> kCenters{
    0.0,
    std::numbers::pi / 9.0,
    std::numbers::pi / 3.0,
    2.0 * std::numbers::pi / 3.0,
    std::numbers::pi,
    4.0 * std::numbers::pi / 3.0,
    5.0 * std::numbers::pi / 3.0};

[[nodiscard]] bool InRange(
    double value, double minimum, double maximum) noexcept
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

[[nodiscard]] double WrapRadians(double value) noexcept
{
    value = std::fmod(value, kTwoPi);
    return value < 0.0 ? value + kTwoPi : value;
}

[[nodiscard]] std::array<double, kPerHueRegionCount> Weights(
    double hue, const PerHuePrepared& prepared) noexcept
{
    std::array<double, kPerHueRegionCount> exponents{};
    double maximum{-std::numeric_limits<double>::infinity()};
    for (std::size_t index = 0; index < exponents.size(); ++index)
    {
        exponents[index] = prepared.polarSmoothness *
            std::cos(hue - kCenters[index]);
        maximum = std::max(maximum, exponents[index]);
    }
    double sum{};
    for (auto& value : exponents)
    {
        value = std::exp(value - maximum);
        sum += value;
    }
    if (!(sum > 0.0) || !std::isfinite(sum)) return {};
    for (auto& value : exponents) value /= sum;
    return exponents;
}

// The output A and B at a hue and saturation, and the hue's Brightness in stops for a
// fully saturated color.
[[nodiscard]] std::array<double, 3> Unsmooth(
    double hue, double saturation,
    const PerHuePrepared& prepared) noexcept
{
    const auto weights = Weights(hue, prepared);
    double hueAdjustment{};
    double saturationMultiplier{};
    double gainStops{};
    for (std::size_t index = 0; index < weights.size(); ++index)
    {
        hueAdjustment += weights[index] * prepared.regions[index][0];
        saturationMultiplier += weights[index] * prepared.regions[index][1];
        gainStops += weights[index] * prepared.regions[index][2];
    }
    const auto outputHue = hue + hueAdjustment;
    const auto outputSaturation = saturation * saturationMultiplier;
    return {std::cos(outputHue) * outputSaturation,
        std::sin(outputHue) * outputSaturation, gainStops};
}

[[nodiscard]] bool Finite(PerHueRgb value) noexcept
{
    return std::isfinite(value.red) && std::isfinite(value.green) &&
        std::isfinite(value.blue);
}

[[nodiscard]] bool ValidRegion(const PerHueRegionSettings& region) noexcept
{
    return InRange(region.hueDegrees,
               kMinimumPerHueHueDegrees, kMaximumPerHueHueDegrees) &&
        InRange(region.saturationPercent,
            kMinimumPerHueSaturationPercent, kMaximumPerHueSaturationPercent) &&
        InRange(region.brightness,
            kMinimumPerHueBrightness, kMaximumPerHueBrightness);
}

[[nodiscard]] bool ValidSelection(const PerHueSettings& settings) noexcept
{
    return InRange(settings.hueRangePercent,
               kMinimumPerHueHueRangePercent, kMaximumPerHueHueRangePercent) &&
        InRange(settings.saturationMask, kMinimumPerHueMask, kMaximumPerHueMask) &&
        InRange(settings.valueMask, kMinimumPerHueMask, kMaximumPerHueMask);
}

struct NeutralPlaneFit
{
    double sumXx{};
    double sumXy{};
    double sumYy{};
    std::array<double, kPlaneLanes> sumXz{};
    std::array<double, kPlaneLanes> sumYz{};

    void AddSample(double hue, const PerHuePrepared& prepared) noexcept
    {
        const auto x = std::cos(hue);
        const auto y = std::sin(hue);
        const auto output = Unsmooth(hue, 1.0, prepared);
        sumXx += x * x;
        sumXy += x * y;
        sumYy += y * y;
        for (std::size_t lane = 0; lane < kPlaneLanes; ++lane) {
            sumXz[lane] += x * output[lane];
            sumYz[lane] += y * output[lane];
        }
    }

    [[nodiscard]] bool WriteTo(PerHuePrepared& prepared) const noexcept
    {
        const auto denominator = sumXx * sumYy - sumXy * sumXy;
        if (!(std::abs(denominator) > 1.0e-12) ||
            !std::isfinite(denominator))
            return false;
        for (std::size_t lane = 0; lane < kPlaneLanes; ++lane) {
            prepared.planeA[lane] =
                (sumYy * sumXz[lane] - sumXy * sumYz[lane]) / denominator;
            prepared.planeB[lane] =
                (sumXx * sumYz[lane] - sumXy * sumXz[lane]) / denominator;
            if (!std::isfinite(prepared.planeA[lane]) ||
                !std::isfinite(prepared.planeB[lane]))
                return false;
        }
        return true;
    }
};

[[nodiscard]] bool HasProcessableChroma(PerHueRgb value) noexcept
{
    return Finite(value) && std::min({value.red, value.green, value.blue}) >= 0.0 &&
        (value.red != value.green || value.green != value.blue);
}

struct CylindricalColor
{
    double mean{};
    double hue{};
    double saturation{};
    // (max - min) / max, which weighs Brightness.
    double chroma{};
};

[[nodiscard]] double Mean(PerHueRgb value) noexcept
{
    return (value.red + value.green + value.blue) / 3.0;
}

[[nodiscard]] double Luminance(PerHueRgb value) noexcept
{
    return kImageLuma[0] * value.red + kImageLuma[1] * value.green +
        kImageLuma[2] * value.blue;
}

// The input is normalized by its largest channel.
[[nodiscard]] bool ToCylindrical(
    PerHueRgb normalized, CylindricalColor& color) noexcept
{
    color.mean = Mean(normalized);
    if (!(color.mean > 0.0) || !std::isfinite(color.mean)) return false;
    color.chroma = 1.0 - std::min({normalized.red, normalized.green, normalized.blue});
    const auto a = normalized.red - 0.5 * normalized.green -
        0.5 * normalized.blue;
    const auto b = std::sqrt(3.0) * 0.5 *
        (normalized.green - normalized.blue);
    color.hue = WrapRadians(std::atan2(b / color.mean, a / color.mean));
    color.saturation = std::hypot(a / color.mean, b / color.mean) / 3.0;
    return color.saturation != 0.0;
}

[[nodiscard]] PerHueRgb AdjustCylindrical(
    const CylindricalColor& color, const PerHuePrepared& prepared) noexcept
{
    const auto unsmooth = Unsmooth(color.hue, color.saturation, prepared);
    const auto x = std::cos(color.hue) * color.saturation;
    const auto y = std::sin(color.hue) * color.saturation;
    const auto bump = std::exp2(-color.saturation * color.saturation /
        (kNeutralSmoothness * kNeutralSmoothness));
    std::array<double, 3> outputAbz{};
    for (std::size_t lane = 0; lane < kPlaneLanes; ++lane)
        outputAbz[lane] = std::lerp(unsmooth[lane],
            prepared.planeA[lane] * x + prepared.planeB[lane] * y, bump);
    // Jed Smith's n6_chroma_value chroma strength at its default: full on every pure
    // hue, where the upstream saturation weight gave pure secondaries half.
    outputAbz[2] = color.chroma * color.chroma * unsmooth[2];
    const auto outputMean = color.mean * std::exp2(outputAbz[2]);
    // The Cartesian chroma already contains direction times saturation.
    // Avoid reconstructing polar coordinates before forming small RGB values.
    return {
        outputMean * (1.0 + 2.0 * outputAbz[0]),
        outputMean * (1.0 - outputAbz[0] + std::sqrt(3.0) * outputAbz[1]),
        outputMean * (1.0 - outputAbz[0] - std::sqrt(3.0) * outputAbz[1])};
}

[[nodiscard]] bool ContractNegativeChannels(PerHueRgb& result) noexcept
{
    const auto minimum = std::min({result.red, result.green, result.blue});
    if (minimum >= 0.0) return true;
    const auto safeMean = (result.red + result.green + result.blue) / 3.0;
    const auto denominator = safeMean - minimum;
    if (!(safeMean > 0.0)) return false;
    if (!(denominator > 0.0) || !std::isfinite(denominator)) return false;
    const auto contraction = safeMean / denominator;
    // Equivalent contraction with an exact zero at the minimum channel.
    result.red = (result.red - minimum) * contraction;
    result.green = (result.green - minimum) * contraction;
    result.blue = (result.blue - minimum) * contraction;
    return true;
}

// Hue and Saturation keep luminance, as OpenColorIO's GradingHueCurve does, and
// Brightness scales it by its gain; the opponent plane alone keeps the RGB mean, which
// brightened desaturated blues by more than a stop. One positive scale keeps the hue
// and the nonnegative channels.
void KeepLuminance(PerHueRgb& result, double target) noexcept
{
    const auto luminance = Luminance(result);
    if (!(luminance > 0.0)) return;
    const auto factor = target / luminance;
    result.red *= factor;
    result.green *= factor;
    result.blue *= factor;
}

[[nodiscard]] PerHueRgb RestoreScaleAndContain(
    PerHueRgb result, double scale, PerHueRgb input) noexcept
{
    if (!Finite(result)) return input;
    // The rebuilt mean is the input's times Brightness's gain, and the contraction keeps it.
    const auto gain = Mean(result) * scale / Mean(input);
    if (!ContractNegativeChannels(result)) return input;
    result.red *= scale;
    result.green *= scale;
    result.blue *= scale;
    if (!Finite(result)) return input;
    KeepLuminance(result, Luminance(input) * gain);
    const auto maximum = std::max({result.red, result.green, result.blue});
    if (maximum > kMaximumFiniteFp16) {
        // Aim one binary64 step below the FP16 ceiling so multiplication
        // roundoff cannot leave the largest channel infinitesimally above it.
        const auto containment =
            std::nextafter(kMaximumFiniteFp16, 0.0) / maximum;
        result.red *= containment;
        result.green *= containment;
        result.blue *= containment;
    }
    return result;
}

// Smoothstep over 0 to 1.
[[nodiscard]] double SmoothUnit(double value) noexcept
{
    const auto t = std::clamp(value, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// One mask's selection, 0 to 1, and its amount, -1 to 1.
struct Mask
{
    double selection;
    double amount;
};

// How much of the selection applies: none at 0, all of it at 1 or -1.
[[nodiscard]] double MaskWeight(Mask mask) noexcept
{
    const auto selected = mask.amount > 0.0 ? mask.selection : 1.0 - mask.selection;
    return std::lerp(1.0, selected, std::abs(mask.amount));
}

// Saturation Mask over (max - min) / max and Value Mask over the stops of
// luminance around 0.18, four stops wide.
[[nodiscard]] double SelectionWeight(PerHueRgb input, const PerHuePrepared& prepared) noexcept
{
    const auto largest = std::max({input.red, input.green, input.blue});
    const auto smallest = std::min({input.red, input.green, input.blue});
    const auto stops = std::log2(std::max(Luminance(input) / kImagePivot, 1.0e-6));
    return MaskWeight({SmoothUnit((largest - smallest) / largest), prepared.saturationMask}) *
        MaskWeight({SmoothUnit((stops + 2.0) / 4.0), prepared.valueMask});
}

[[nodiscard]] PerHueRgb ApplySelection(
    PerHueRgb input, PerHueRgb adjusted, const PerHuePrepared& prepared) noexcept
{
    if (prepared.saturationMask == 0.0 && prepared.valueMask == 0.0) return adjusted;
    const auto weight = SelectionWeight(input, prepared);
    return {std::lerp(input.red, adjusted.red, weight),
        std::lerp(input.green, adjusted.green, weight),
        std::lerp(input.blue, adjusted.blue, weight)};
}

}  // namespace

bool ValidatePerHueSettings(
    const PerHueSettings& settings) noexcept
{
    if (!InRange(settings.strengthPercent,
            kMinimumPerHueStrengthPercent,
            kMaximumPerHueStrengthPercent) ||
        !ValidSelection(settings))
        return false;
    return std::all_of(settings.regions.begin(), settings.regions.end(), ValidRegion);
}

bool IsPerHueEffective(
    const PerHueSettings& settings) noexcept
{
    if (!settings.enabled || settings.strengthPercent == 0.0) return false;
    return std::any_of(settings.regions.begin(), settings.regions.end(),
        [](const PerHueRegionSettings& region) {
            return region.hueDegrees != 0.0 ||
            region.saturationPercent != 100.0 ||
            region.brightness != 0.0;
        });
}

bool PreparePerHue(
    const PerHueSettings& settings,
    PerHuePrepared& prepared) noexcept
{
    prepared = {};
    if (!ValidatePerHueSettings(settings)) return false;
    // Hue Range spans Polar Smoothness 10 to 2.5; its 50% default keeps 5.
    prepared.polarSmoothness = kDefaultPerHuePolarSmoothness *
        std::exp2(1.0 - 2.0 * settings.hueRangePercent / 100.0);
    prepared.saturationMask = settings.saturationMask / 100.0;
    prepared.valueMask = settings.valueMask / 100.0;
    const auto strength = settings.strengthPercent / 100.0;
    for (std::size_t index = 0; index < settings.regions.size(); ++index)
    {
        const auto& source = settings.regions[index];
        prepared.regions[index] = {
            source.hueDegrees * kDegreesToRadians * strength,
            std::lerp(1.0, source.saturationPercent / 100.0, strength),
            source.brightness / 100.0 * strength};
    }
    prepared.effectiveActive = IsPerHueEffective(settings);
    if (!prepared.effectiveActive) return true;

    NeutralPlaneFit fit;
    for (const auto hue : kCenters) fit.AddSample(hue, prepared);
    return fit.WriteTo(prepared);
}

PerHueRgb ApplyPerHue(
    PerHueRgb input,
    const PerHuePrepared& prepared) noexcept
{
    if (!prepared.effectiveActive || !HasProcessableChroma(input))
        return input;
    const auto scale = std::max({input.red, input.green, input.blue});
    if (!(scale > 0.0) || !std::isfinite(scale)) return input;
    const PerHueRgb normalized{
        input.red / scale, input.green / scale, input.blue / scale};
    CylindricalColor color;
    if (!ToCylindrical(normalized, color)) return input;
    return ApplySelection(input,
        RestoreScaleAndContain(AdjustCylindrical(color, prepared), scale, input), prepared);
}

double EvaluatePerHueShiftDegrees(
    double inputHueDegrees,
    const PerHuePrepared& prepared) noexcept
{
    if (!prepared.effectiveActive || !std::isfinite(inputHueDegrees))
        return 0.0;
    const auto weights = Weights(inputHueDegrees * kDegreesToRadians, prepared);
    double shift{};
    for (std::size_t index = 0; index < weights.size(); ++index)
        shift += weights[index] * prepared.regions[index][0];
    return shift / kDegreesToRadians;
}

}  // namespace fo4hdr
