// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Christian Bouhon
// SPDX-FileCopyrightText: darktable developers
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/iop/basecurve.c
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/common/colorspaces_inline_conversions.h
// Modified by FO4Isotope on 2026-12-08: a C++ adaptation, in double and per pixel, of
// basecurve.c's apply_postprocess for its three scene-referred workflows at
// reload_defaults' values, Kinematic (Narkowicz's fit), Dynamic (Hill's fit) and
// Cinematic DRT, in darktable's linear Rec.2020 working space, without exposure fusion
// and the base curve's spline, which is the identity in those workflows. The input is
// 0.7 EV under upstream's. HDR is FO4Isotope's: Kinematic and Dynamic run
// FO4Isotope's fit of the ACES 1.1 Output Transform tone scale (Aces1Fit.cpp) at the
// display peak in place of their fits, their display-referred masks reading the pixel's
// SDR rendering, and Cinematic DRT multiplies its SDR picture by SpektraLab's family A
// gain read by scene exposure. libre-dt-lab is GPL-3.0-or-later and used here as
// GPL-3.0-only. The shaders evaluate the three workflows per pixel through
// shaders/tonemap/Basecurve.hlsli. Modified by FO4Isotope on 2026-12-12: the workflows
// share one set of settings, Kinematic and Dynamic take Highlight Gain, and every workflow
// takes Saturation Boost and the gamut compression without its purity boost, as upstream's
// module does. Modified by FO4Isotope on 2026-12-13: while Preserve Color is on, Kinematic
// and Dynamic end with Ottosson's gamut clip (OklabGamutClip.cpp) in place of
// upstream's final clip, which they keep while it is off, and Dynamic's fit takes Hill's
// value at 0 to 0, so its deepest shadows no longer clip to black. Modified by FO4Isotope on
// 2026-12-14: every workflow applies the base curve's own spline to each channel before the
// look while its points leave the straight line (BasecurveCurve.cpp), as apply_legacy_curve
// does. The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/BasecurveCurve.hpp"

#include "Aces1Fit.hpp"
#include "OklabGamutClip.hpp"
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
using Matrix3 = std::array<Vec3, 3>;

enum class Workflow : std::uint8_t
{
    kinematic,
    dynamic,
    cinematic
};

// FO4Isotope's input, 0.7 EV under upstream's.
const double kInputGain{std::exp2(-0.7)};
constexpr double kMaximumSceneValue{65504.0};
constexpr double kPercent{0.01};
// Upstream's SDR white, which HDR keeps at 100 nits.
constexpr double kSdrWhiteNits{100.0};
constexpr double kJzazbzScale{400.0};
constexpr Vec3 kRec2020Luminance{0.2627, 0.678, 0.0593};
constexpr Vec3 kBt709Luminance{0.2126, 0.7152, 0.0722};

// color_looks: rows acting on a column of working RGB.
constexpr std::array<Matrix3, kBasecurveLookCount> kLooks{{
    {{{1.000, 0.000, 0.000}, {0.000, 1.000, 0.000}, {0.000, 0.000, 1.000}}},
    {{{1.076, -0.047, -0.058}, {-0.014, 1.044, -0.052}, {-0.105, 0.049, 1.076}}},
    {{{1.029, -0.023, -0.002}, {-0.008, 1.008, 0.007}, {-0.074, 0.046, 1.010}}},
    {{{1.074, -0.054, -0.071}, {0.006, 1.009, -0.059}, {-0.103, 0.060, 1.086}}},
    {{{1.084, -0.006, -0.093}, {-0.074, 1.008, 0.060}, {-0.011, 0.005, 1.024}}},
    {{{1.218, -0.119, -0.099}, {0.007, 1.076, -0.069}, {-0.192, 0.048, 1.154}}},
    {{{1.050, 0.020, -0.010}, {-0.020, 1.020, 0.000}, {-0.010, -0.020, 1.030}}},
    {{{1.082, -0.051, -0.047}, {-0.020, 1.052, -0.045}, {0.103, 0.042, 1.073}}},
    {{{0.980, -0.010, -0.010}, {0.000, 1.050, -0.020}, {0.020, 0.010, 1.100}}},
    {{{1.020, -0.010, -0.010}, {-0.030, 1.040, -0.010}, {0.000, -0.030, 1.030}}},
    {{{1.067, -0.049, -0.031}, {-0.017, 1.033, -0.026}, {-0.088, 0.042, 1.055}}},
}};

// darktable's linear Rec.2020 working profile as lcms2 builds it: D65 adapted to D50 by
// Bradford, read back in float; the output matrix is its inverse.
constexpr Matrix3 kWorkingToXyz{{{0.673474789, 0.165675461, 0.125049725},
    {0.279040545, 0.675347328, 0.0456121005}, {-0.00193270971, 0.0299814418, 0.796851277}}};
constexpr Matrix3 kXyzToWorking{{{1.64725029, -0.393625885, -0.235971376},
    {-0.682616651, 1.64760947, 0.0128130456}, {0.0296786707, -0.0629458427, 1.25388491}}};
// FO4Isotope's binary32 BT.709-to-BT.2020 matrix (src/output/Hdr10Color.cpp).
constexpr Matrix3 kBt709ToBt2020{{{0.627403895934699, 0.329283038377884, 0.043313065687417},
    {0.069097289358232, 0.919540395075459, 0.011362315566309},
    {0.016391438875150, 0.088013307877226, 0.895595253247624}}};

[[nodiscard]] Vec3 Multiply(const Matrix3& matrix, const Vec3& value) noexcept
{
    Vec3 result{};
    for (std::size_t row = 0; row < 3U; ++row)
        result[row] = matrix[row][0] * value[0] + matrix[row][1] * value[1] + matrix[row][2] * value[2];
    return result;
}

[[nodiscard]] Matrix3 Multiply(const Matrix3& left, const Matrix3& right) noexcept
{
    Matrix3 result{};
    for (std::size_t row = 0; row < 3U; ++row)
        for (std::size_t column = 0; column < 3U; ++column)
            result[row][column] = left[row][0] * right[0][column] + left[row][1] * right[1][column] +
                left[row][2] * right[2][column];
    return result;
}

[[nodiscard]] double Dot(const Vec3& left, const Vec3& right) noexcept
{
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

[[nodiscard]] Vec3 Scale(const Vec3& value, double scale) noexcept
{
    return {value[0] * scale, value[1] * scale, value[2] * scale};
}

[[nodiscard]] Vec3 ClipNegative(const Vec3& value) noexcept
{
    return {std::max(value[0], 0.0), std::max(value[1], 0.0), std::max(value[2], 0.0)};
}

// dt_XYZ_2_JzAzBz on D65 XYZ in nits.
[[nodiscard]] Vec3 XyzToJzazbz(const Vec3& xyz) noexcept
{
    constexpr double b = 1.15;
    constexpr double g = 0.66;
    constexpr double c1 = 0.8359375;
    constexpr double c2 = 18.8515625;
    constexpr double c3 = 18.6875;
    constexpr double n = 0.159301758;
    constexpr double p = 134.034375;
    constexpr double d = -0.56;
    constexpr double d0 = 1.6295499532821566e-11;
    constexpr Matrix3 toLms{{{0.41478972, 0.57999900, 0.01464800}, {-0.2015100, 1.1206490, 0.0531008},
        {-0.0166008, 0.2648000, 0.6684799}}};
    constexpr Matrix3 toIab{{{0.5, 0.5, 0.0}, {3.524000, -4.066708, 0.542708}, {0.199076, 1.096799, -1.295875}}};
    const Vec3 adjusted{b * xyz[0] - (b - 1.0) * xyz[2], g * xyz[1] - (g - 1.0) * xyz[0], xyz[2]};
    Vec3 lms = Multiply(toLms, adjusted);
    for (auto& cone : lms)
    {
        const double power = std::pow(std::max(cone / 10000.0, 0.0), n);
        cone = std::pow((c1 + c2 * power) / (1.0 + c3 * power), p);
    }
    Vec3 jab = Multiply(toIab, lms);
    jab[0] = std::max((1.0 + d) * jab[0] / (1.0 + d * jab[0]) - d0, 0.0);
    return jab;
}

// dt_JzAzBz_2_XYZ.
[[nodiscard]] Vec3 JzazbzToXyz(const Vec3& jab) noexcept
{
    constexpr double b = 1.15;
    constexpr double g = 0.66;
    constexpr double c1 = 0.8359375;
    constexpr double c2 = 18.8515625;
    constexpr double c3 = 18.6875;
    constexpr double inverseN = 1.0 / 0.159301758;
    constexpr double inverseP = 1.0 / 134.034375;
    constexpr double d = -0.56;
    constexpr double d0 = 1.6295499532821566e-11;
    constexpr Matrix3 toLms{{{1.0, 0.1386050432715393, 0.0580473161561189},
        {1.0, -0.1386050432715393, -0.0580473161561189}, {1.0, -0.0960192420263190, -0.8118918960560390}}};
    constexpr Matrix3 toXyz{{{1.9242264357876067, -1.0047923125953657, 0.0376514040306180},
        {0.3503167620949991, 0.7264811939316552, -0.0653844229480850},
        {-0.0909828109828475, -0.3127282905230739, 1.5227665613052603}}};
    const double shifted = jab[0] + d0;
    const Vec3 iab{std::max(shifted / (1.0 + d - d * shifted), 0.0), jab[1], jab[2]};
    Vec3 lms = ClipNegative(Multiply(toLms, iab));
    for (auto& cone : lms)
    {
        const double power = std::pow(cone, inverseP);
        cone = 10000.0 * std::pow(std::max((c1 - power) / (c3 * power - c2), 0.0), inverseN);
    }
    const Vec3 adjusted = Multiply(toXyz, lms);
    const double x = (adjusted[0] + (b - 1.0) * adjusted[2]) / b;
    return {x, (adjusted[1] + (g - 1.0) * x) / g, adjusted[2]};
}

// rgb_to_oklab_cpu and oklab_to_rgb_cpu, which upstream feeds working Rec.2020 values.
[[nodiscard]] Vec3 RgbToOklab(const Vec3& rgb) noexcept
{
    constexpr Matrix3 toLms{{{0.4122214708, 0.5363325363, 0.0514459929},
        {0.2119034982, 0.6806995451, 0.1073969566}, {0.0883024619, 0.2817188376, 0.6299787005}}};
    constexpr Matrix3 toLab{{{0.2104542553, 0.7936177850, -0.0040720403},
        {1.9779984951, -2.4285922050, 0.4505937099}, {0.0259040371, 0.7827717662, -0.8086757660}}};
    Vec3 lms = Multiply(toLms, rgb);
    for (auto& cone : lms) cone = std::cbrt(std::max(cone, 0.0));
    return Multiply(toLab, lms);
}

[[nodiscard]] Vec3 OklabToRgb(const Vec3& lab) noexcept
{
    constexpr Matrix3 toLms{{{1.0, 0.3963377774, 0.2158037573}, {1.0, -0.1055613458, -0.0638541728},
        {1.0, -0.0894841775, -1.2914855480}}};
    constexpr Matrix3 toRgb{{{4.0767416621, -3.3077115913, 0.2309699292},
        {-1.2684380046, 2.6097574011, -0.3413193965}, {-0.0041960863, -0.7034186147, 1.7076147010}}};
    Vec3 lms = Multiply(toLms, lab);
    for (auto& cone : lms) cone = cone * cone * cone;
    return Multiply(toRgb, lms);
}

// _aces_tone_map: Narkowicz's 2016 fit.
[[nodiscard]] double NarkowiczFit(double x) noexcept
{
    return std::clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// ACES_RRT_ODT_tonemap before its clamp: Stephen Hill's fit (BakingLab).
[[nodiscard]] double HillRatio(double x) noexcept
{
    return (x * (x + 0.0245786) - 0.000090537) / (x * (0.983729 * x + 0.4329510) + 0.238081);
}

// ACES_RRT_ODT_tonemap: Stephen Hill's fit (BakingLab).
[[nodiscard]] double HillFit(double x) noexcept
{
    return std::clamp(HillRatio(x), 0.0, 1.0);
}

// Dynamic's fit: Hill's, shifted so its value at 0 becomes 0 and rescaled so white stays 1.
// The fit goes negative under an input of 0.00325, where ACES 1.0's SDR output has subtracted
// its display black, and the clamp alone would make every shadow there black.
[[nodiscard]] double DynamicFit(double x) noexcept
{
    const double black = HillRatio(0.0);
    return std::clamp((HillRatio(x) - black) / (1.0 - black), 0.0, 1.0);
}

// The fits' input over the curve's: EXPOSURE_BOOST_EV for both, ACES_EXPOSURE_ADJUST for
// Hill's. The tone scale takes ACES exposure: Narkowicz's fit reads ACES x 0.6.
const double kExposureBoost{std::exp2(0.25)};
constexpr double kAcesExposureAdjust{2.0};
constexpr double kNarkowiczAcesScale{0.6};

// The resolved settings of one workflow.
struct Settings
{
    Workflow workflow{};
    // The base curve's spline, applied while its points leave the straight line.
    bool curved{};
    BasecurveSpline curve{};
    bool look{};
    Matrix3 lookMatrix{};
    // Kinematic's and Dynamic's Highlight Gain, a gain on the looked values; 1 in Cinematic
    // DRT, which reads it through gainOffset.
    double highlightGain{1.0};
    double saturationBoost{};
    double saturationBalance{};
    double highlightHueSat{};
    double rollOff{};
    double shadowExponent{1.0};
    double contrast{1.0};
    double gainOffset{};
    double gatePower{};
    // Gamut Compression's strength, and per channel its distance threshold and its curve's
    // scale.
    double gamutCompression{};
    Vec3 gamutThreshold{};
    Vec3 gamutScale{};
    // Kinematic's and Dynamic's Preserve Color; Cinematic DRT keeps upstream's clip.
    bool preserveColor{};
};

// Gamut Compression as upstream folds it: each channel's distance threshold 1 - t, and the
// scale that takes its limit 1 + l, read as at least 1.001, to the gamut's edge.
void ResolveGamut(const BasecurveParameters& parameters, Settings& settings) noexcept
{
    settings.gamutCompression = parameters.gamutCompressionPercent * kPercent;
    const Vec3 thresholds{
        parameters.cyanThresholdPercent, parameters.magentaThresholdPercent, parameters.yellowThresholdPercent};
    const Vec3 limits{parameters.cyanLimitPercent, parameters.magentaLimitPercent, parameters.yellowLimitPercent};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const double threshold = 1.0 - thresholds[channel] * kPercent;
        settings.gamutThreshold[channel] = threshold;
        settings.gamutScale[channel] =
            (1.0 - threshold) / std::sqrt(std::max(1.001, 1.0 + limits[channel] * kPercent) - 1.0);
    }
}

[[nodiscard]] Settings Resolve(Workflow workflow, const BasecurveParameters& parameters) noexcept
{
    Settings settings;
    settings.workflow = workflow;
    if (const auto spline = FitBasecurveSpline(parameters))
    {
        settings.curved = !IsStraightBasecurveCurve(parameters);
        settings.curve = *spline;
    }
    const auto look = static_cast<std::size_t>(parameters.look);
    settings.look = look > 0U;
    const double intensity = parameters.lookIntensityPercent * kPercent;
    for (std::size_t row = 0; row < 3U; ++row)
        for (std::size_t column = 0; column < 3U; ++column)
            settings.lookMatrix[row][column] =
                (row == column ? 1.0 - intensity : 0.0) + kLooks[look][row][column] * intensity;
    settings.saturationBoost = parameters.saturationBoostPercent * kPercent;
    settings.saturationBalance = parameters.saturationBalancePercent * kPercent;
    settings.highlightHueSat = parameters.highlightHueSatPercent * kPercent;
    settings.rollOff = parameters.highlightRollOffPercent * kPercent;
    // The menu shows Highlight Gain's and Shadow Correction's values v as (v - 1) x 100%.
    const double highlightGain = 1.0 + parameters.highlightGainPercent * kPercent;
    if (workflow != Workflow::cinematic) settings.highlightGain = highlightGain;
    // commit_params' inversion: Shadow Correction above 0% lowers the exponent.
    settings.shadowExponent = 1.0 - parameters.shadowCorrectionPercent * kPercent;
    // The menu shows Contrast's power p as (p - 1) x 400%.
    settings.contrast = 1.0 + parameters.contrastPercent * kPercent / 4.0;
    settings.gainOffset = highlightGain + 1.189;
    settings.gatePower = 0.5 * (1.0 - settings.highlightHueSat);
    settings.preserveColor = parameters.preserveColor && workflow != Workflow::cinematic;
    ResolveGamut(parameters, settings);
    return settings;
}

// The look, blended by its opacity and clamped at 0, as upstream applies a look other
// than the first.
[[nodiscard]] Vec3 ApplyLook(const Settings& settings, const Vec3& rgb) noexcept
{
    return settings.look ? ClipNegative(Multiply(settings.lookMatrix, rgb)) : rgb;
}

[[nodiscard]] Vec3 RollOff(Vec3 rgb, double mask, double target, double amount) noexcept
{
    constexpr double threshold = 0.8;
    if (!(amount > 0.0) || !(mask > threshold)) return rgb;
    const double factor = std::clamp((mask - threshold) / (1.0 - threshold), 0.0, 1.0) * amount;
    for (auto& channel : rgb) channel = channel * (1.0 - factor) + target * factor;
    return rgb;
}

// Saturation Balance's UCS weighting in workflows 1-2, in the masks' units.
[[nodiscard]] double SaturationBalanceAdjust(
    const Settings& settings, const Vec3& rgb, const Vec3& xyz, double maskScale) noexcept
{
    const double chroma = (std::max({rgb[0], rgb[1], rgb[2]}) - std::min({rgb[0], rgb[1], rgb[2]})) * maskScale;
    const double effective = settings.saturationBalance * std::min(chroma * 2.0, 1.0);
    constexpr double fulcrum = 0.65;
    const double lightness = std::sqrt(std::max(xyz[1] * maskScale, 0.0));
    const double shadowMask = 1.0 / (1.0 + std::exp((lightness - fulcrum) / fulcrum * 4.0));
    return effective * (2.0 * shadowMask - 1.0) * std::min(lightness * 4.0, 1.0);
}

// Highlight Hue/Sat's desaturation and turn, faded in by Jz; false where it is 0 or the
// mask is.
[[nodiscard]] bool TurnHighlights(double highlightHueSat, double maskJz, Vec3& jab) noexcept
{
    if (highlightHueSat == 0.0) return false;
    double mask = std::clamp((maskJz - 0.22) / 0.68, 0.0, 1.0);
    if (std::isnan(mask)) mask = 0.0;
    if (!(mask > 0.0)) return false;
    const double desaturate = 1.0 - std::abs(highlightHueSat) * mask * 0.75;
    const double angle = highlightHueSat * mask * 1.5;
    const double a = jab[1] * desaturate;
    const double b = jab[2] * desaturate;
    jab[1] = a * std::cos(angle) - b * std::sin(angle);
    jab[2] = a * std::sin(angle) + b * std::cos(angle);
    return true;
}

// What the JzAzBz stage reads besides its settings: the color, its XYZ and the scale that
// takes them to the values the masks read.
struct StageInput
{
    const Vec3& rgb;
    const Vec3& xyz;
    double maskScale;
};

// Saturation Balance and then Saturation Boost on the chroma, in workflows 1-2; false
// where neither runs.
[[nodiscard]] bool BalanceSaturation(const Settings& settings, const StageInput& input, Vec3& jab) noexcept
{
    const bool saturates = settings.saturationBalance != 0.0 || settings.saturationBoost != 0.0;
    if (settings.workflow == Workflow::cinematic || !saturates) return false;
    const double adjust = settings.saturationBalance != 0.0 ?
        SaturationBalanceAdjust(settings, input.rgb, input.xyz, input.maskScale) : 0.0;
    const double scale = (1.0 + adjust) * (1.0 + settings.saturationBoost);
    jab[1] *= scale;
    jab[2] *= scale;
    return true;
}

// Gamut Compression's chroma step, more in brighter colors, read on the SDR rendering
// through maskScale; false while it is off.
[[nodiscard]] bool CompressChroma(const Settings& settings, const StageInput& input, Vec3& jab) noexcept
{
    if (!(settings.gamutCompression > 0.0)) return false;
    const double lightness = std::sqrt(std::max(input.xyz[1] * input.maskScale, 0.0));
    const double factor = 1.0 - settings.gamutCompression * (0.2 + 0.2 * lightness);
    jab[1] *= factor;
    jab[2] *= factor;
    return true;
}

// The chroma fade above Jz 0.95; false below it.
[[nodiscard]] bool FadeNearWhite(double maskJz, Vec3& jab) noexcept
{
    if (!(maskJz > 0.95)) return false;
    const double fade = std::clamp((1.0 - maskJz) * 20.0, 0.0, 1.0);
    jab[1] *= fade;
    jab[2] *= fade;
    return true;
}

// Negative channels pulled toward the color's luminance where it is positive.
[[nodiscard]] Vec3 PullNegatives(Vec3 rgb) noexcept
{
    const double minimum = std::min({rgb[0], rgb[1], rgb[2]});
    const double luminance = Dot(rgb, kRec2020Luminance);
    const bool pulls = minimum < 0.0 && luminance > 0.0;
    if (!pulls) return rgb;
    const double factor = luminance / (luminance - minimum);
    for (auto& channel : rgb) channel = luminance + factor * (channel - luminance);
    return rgb;
}

// Gamut Compression's distance step, in every workflow: each channel's distance from the
// largest, past its threshold, compressed so its limit reaches the gamut's edge, the result
// blended in by the strength. The step scales with the color, so HDR needs no mask.
[[nodiscard]] Vec3 CompressDistances(const Settings& settings, const Vec3& rgb) noexcept
{
    const double achromatic = std::max({rgb[0], rgb[1], rgb[2]});
    if (!(settings.gamutCompression > 0.0) || !(achromatic > 0.0)) return rgb;
    Vec3 result{};
    for (std::size_t channel = 0; channel < 3U; ++channel)
    {
        const double threshold = settings.gamutThreshold[channel];
        const double scale = settings.gamutScale[channel];
        const double quarter = scale * scale * 0.25;
        const double distance = (achromatic - rgb[channel]) / achromatic;
        const double compressed = distance < threshold ? distance :
            scale * std::sqrt(distance - threshold + quarter) - scale * std::sqrt(quarter) + threshold;
        result[channel] = rgb[channel] * (1.0 - settings.gamutCompression) +
            (achromatic - compressed * achromatic) * settings.gamutCompression;
    }
    return result;
}

// Saturation Boost's last step, in every workflow: red and blue pushed away from the
// luminance, each spared as it moves 2/3 of white from it, read on the SDR rendering
// through maskScale.
[[nodiscard]] Vec3 BoostRedAndBlue(const Settings& settings, Vec3 rgb, double maskScale) noexcept
{
    if (settings.saturationBoost == 0.0) return rgb;
    const double luminance = Dot(rgb, kRec2020Luminance);
    for (const std::size_t channel : {0U, 2U})
    {
        const double offset = rgb[channel] - luminance;
        const double protection = std::max(0.0, 1.0 - std::abs(offset * maskScale) * 1.5);
        rgb[channel] += settings.saturationBoost * offset * protection;
    }
    return rgb;
}

// Upstream runs the JzAzBz stage only while Saturation Balance, Gamut Compression or
// Highlight Hue/Sat is on.
[[nodiscard]] bool RunsJzazbzStage(const Settings& settings) noexcept
{
    return settings.saturationBalance != 0.0 || settings.gamutCompression > 0.0 ||
        settings.highlightHueSat != 0.0;
}

// The JzAzBz stage. maskScale takes this pixel's values to those its masks read: its SDR
// rendering in HDR.
[[nodiscard]] Vec3 ApplyJzazbzStage(const Settings& settings, Vec3 rgb, double maskScale) noexcept
{
    if (!RunsJzazbzStage(settings)) return rgb;
    const Vec3 xyz = ClipNegative(Multiply(kWorkingToXyz, rgb));
    Vec3 jab = XyzToJzazbz(Scale(xyz, kJzazbzScale));
    const double maskJz = maskScale == 1.0 ? jab[0] : XyzToJzazbz(Scale(xyz, kJzazbzScale * maskScale))[0];
    const StageInput input{rgb, xyz, maskScale};
    bool modified = BalanceSaturation(settings, input, jab);
    modified = CompressChroma(settings, input, jab) || modified;
    modified = TurnHighlights(settings.highlightHueSat, maskJz, jab) || modified;
    modified = FadeNearWhite(maskJz, jab) || modified;
    if (!modified) return rgb;
    return PullNegatives(Multiply(kXyzToWorking, Scale(JzazbzToXyz(jab), 1.0 / kJzazbzScale)));
}

// Kinematic's and Dynamic's curve on luminance, scaled by Jz's adaptive k. An HDR tone
// scale replaces the fit; the fit's output still sets the masks' scale.
struct LuminanceCurve
{
    double output{};
    double maskScale{1.0};
};

[[nodiscard]] LuminanceCurve CurveLuminance(
    Workflow workflow, const aces1::FittedToneScale* toneScale, const Vec3& xyz) noexcept
{
    const double jz = std::clamp(XyzToJzazbz(Scale(ClipNegative(xyz), kJzazbzScale))[0], 0.0, 1.0);
    const double k = 1.0 + 0.6 * jz * jz;
    const double scaled = xyz[1] / k;
    const bool narkowicz = workflow == Workflow::kinematic;
    const double fitInput = scaled * kExposureBoost * (narkowicz ? 1.0 : kAcesExposureAdjust);
    const double sdr = (narkowicz ? NarkowiczFit(fitInput) : DynamicFit(fitInput)) * k;
    if (toneScale == nullptr) return {sdr, 1.0};
    const double aces = narkowicz ? fitInput / kNarkowiczAcesScale : fitInput;
    const double hdr = aces1::ToneScale(aces, *toneScale) / kSdrWhiteNits * k;
    return {hdr, sdr / std::max(hdr, 1e-12)};
}

// Workflows 1-2 after the look, relative to SDR white.
[[nodiscard]] Vec3 ApplyFitWorkflow(
    const Settings& settings, const aces1::FittedToneScale* toneScale, Vec3 rgb) noexcept
{
    rgb = Scale(rgb, settings.highlightGain);
    if (settings.shadowExponent != 1.0)
        for (auto& channel : rgb) channel = channel > 0.0 ? std::pow(channel, settings.shadowExponent) : channel;
    const Vec3 xyz = Multiply(kWorkingToXyz, rgb);
    const auto curve = CurveLuminance(settings.workflow, toneScale, xyz);
    rgb = Scale(rgb, curve.output / std::max(xyz[1], 1e-6));
    rgb = RollOff(rgb, curve.output * curve.maskScale, curve.output, settings.rollOff);
    rgb = CompressDistances(settings, ApplyJzazbzStage(settings, rgb, curve.maskScale));
    return BoostRedAndBlue(settings, rgb, curve.maskScale);
}

// Cinematic DRT's Oklab stage: its Oklab color after the 25% detail blend, and the
// mapped norm, which places the path to white.
struct CinematicLab
{
    Vec3 lab{};
    double mapped{};
};

[[nodiscard]] CinematicLab FormCinematicLab(const Settings& settings, const Vec3& rgb) noexcept
{
    Vec3 lab = RgbToOklab(rgb);
    const double lightness = lab[0];
    const double weight = 2.0 / (1.0 + std::exp((lightness - 0.5) * 10.0)) - 1.0;
    const double midTones = 1.0 - weight * weight * (0.7 + 0.3 * lightness);
    const double muted = std::max(0.0, 1.0 - std::hypot(lab[1], lab[2]) * 2.5);
    const double saturation = (1.0 + settings.saturationBoost * midTones * muted) *
        (1.0 + settings.saturationBalance * weight * weight * weight);
    lab[1] *= saturation;
    lab[2] *= saturation;
    const double saturated = std::hypot(lab[1], lab[2]);
    const double knee = std::min(0.30, std::max(0.01, 0.32 * (1.0 - std::max(0.0, lightness - 0.2))) * 0.75);
    if (saturated > knee && saturated > 1e-6)
    {
        const double excess = saturated - knee;
        const double compressed = (knee + excess / (1.0 + 2.0 * excess)) / saturated;
        lab[1] *= compressed;
        lab[2] *= compressed;
    }
    const double achromatic = lab[0];
    const double chroma = std::hypot(lab[1], lab[2]);
    const double norm = std::sqrt(achromatic * achromatic + chroma * chroma);
    const double purity = norm > 1e-6 ? chroma / norm : 0.0;
    const double compressedPurity = purity > 0.5 ? 0.5 + (purity - 0.5) / (1.0 + 0.2 * (purity - 0.5)) : purity;
    double scene = settings.contrast != 1.0 && settings.contrast > 0.0 ? std::pow(std::max(0.0, norm), settings.contrast) :
                                                                         std::max(0.0, norm);
    scene *= settings.gainOffset * (1.0 - 0.5 * purity);
    scene *= scene;
    const double mapped = HillFit(scene);
    const double compression = norm > 1e-4 ? mapped / norm : 1.0;
    const double gate = std::clamp(std::pow(compression, settings.gatePower), 0.0, 1.0);
    const double chromaScale = mapped * compressedPurity * gate / std::max(chroma, 1e-6);
    const double formed = mapped * std::sqrt(std::max(0.0, 1.0 - compressedPurity * compressedPurity));
    return {{formed * 0.75 + achromatic * 0.25, lab[1] * chromaScale, lab[2] * chromaScale}, mapped};
}

// Workflow 3 after the look, relative to SDR white.
[[nodiscard]] Vec3 ApplyCinematicWorkflow(const Settings& settings, const Vec3& rgb) noexcept
{
    const auto [lab, mapped] = FormCinematicLab(settings, rgb);
    Vec3 picture = OklabToRgb(lab);
    if (mapped > 0.85)
    {
        const double t = std::clamp((mapped - 0.85) / 0.15, 0.0, 1.0);
        const double fade = t * t * (3.0 - 2.0 * t);
        for (auto& channel : picture) channel = channel * (1.0 - fade) + fade;
    }
    picture = RollOff(picture, lab[0], 1.0, settings.rollOff);
    picture = CompressDistances(settings, ApplyJzazbzStage(settings, picture, 1.0));
    return BoostRedAndBlue(settings, picture, 1.0);
}

// Upstream's final clip on working Rec.2020 with SDR white at 1, at a ceiling.
[[nodiscard]] Vec3 ClipToCeiling(Vec3 rgb, double ceiling) noexcept
{
    const double minimum = std::min({rgb[0], rgb[1], rgb[2]});
    const double maximum = std::max({rgb[0], rgb[1], rgb[2]});
    if (minimum >= 0.0 && maximum <= ceiling) return rgb;
    const double target = std::clamp(Dot(rgb, kRec2020Luminance), 0.0, ceiling);
    double fraction = 1.0;
    for (const double channel : rgb)
    {
        if (channel < 0.0) fraction = std::min(fraction, target / (target - channel));
        if (channel > ceiling) fraction = std::min(fraction, (ceiling - target) / (channel - target));
    }
    fraction = std::max(0.0, fraction);
    for (auto& channel : rgb) channel = target + fraction * (channel - target);
    return rgb;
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

[[nodiscard]] bool ToWorkflow(ProductionToneMapperAlgorithm algorithm, Workflow& workflow) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    if (algorithm == kinematic) workflow = Workflow::kinematic;
    else if (algorithm == dynamic) workflow = Workflow::dynamic;
    else if (algorithm == cinematicDrt) workflow = Workflow::cinematic;
    else return false;
    return true;
}

[[nodiscard]] std::array<float, 4> Lane(double x, double y, double z, double w) noexcept
{
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w)};
}

// The fitted tone scale's value and slope at each knot, two knots to a register.
void SetFittedKnots(const aces1::FittedToneScale& curve, std::span<std::array<float, 4>> lanes) noexcept
{
    for (std::size_t knot = 0; knot < aces1::kFitKnots; ++knot)
    {
        auto& lane = lanes[knot / 2U];
        lane[2U * (knot % 2U)] = static_cast<float>(curve.values[knot]);
        lane[2U * (knot % 2U) + 1U] = static_cast<float>(curve.slopes[knot]);
    }
}

// Family A's neutral ramp, as flim's: 128 samples of -12 ... +12 EV around 0.18.
constexpr double kMiddleGray{0.18};
constexpr double kRampLowEv{-12.0};
constexpr double kRampHighEv{12.0};
constexpr std::size_t kRampProbeSamples{1024};
constexpr std::size_t kRampStride{8};
constexpr std::size_t kRampSamples{kRampProbeSamples / kRampStride};
constexpr std::size_t kGainSamples{kBasecurveGainRegisters * 4U};

}  // namespace

class BasecurveTransform
{
public:
    void PrepareSdr(Workflow workflow, const BasecurveParameters& parameters) noexcept
    {
        settings_ = Resolve(workflow, parameters);
    }

    void PrepareHdr(Workflow workflow, double displayPeakNits, const BasecurveParameters& parameters) noexcept
    {
        settings_ = Resolve(workflow, parameters);
        hdr_ = true;
        peak_ = displayPeakNits;
        if (workflow != Workflow::cinematic)
        {
            toneScale_ = aces1::FitToneScale(displayPeakNits);
            return;
        }
        // ISO 21496-1's weight: a display with less headroom over SDR white than H shows
        // that share of the gain's stops.
        const double headroomEv = CinematicHdrHeadroomEv(parameters, displayPeakNits);
        weight_ = std::min(1.0, std::log2(std::max(displayPeakNits / kSdrWhiteNits, 1.0)) / headroomEv);
        // A ramp family A refuses keeps the SDR picture: a gain of 1.
        if (!BuildGain(std::exp2(headroomEv))) gain_ = {};
    }

    // Relative to SDR white, after the curve and the look and before the final step.
    [[nodiscard]] Vec3 Form(const Vec3& scene, bool look) const noexcept
    {
        Vec3 rgb = Multiply(kBt709ToBt2020, Scale(scene, kInputGain));
        if (settings_.curved)
            for (auto& channel : rgb) channel = EvaluateBasecurveSpline(settings_.curve, channel);
        if (look) rgb = ApplyLook(settings_, rgb);
        if (settings_.workflow == Workflow::cinematic) return ApplyCinematicWorkflow(settings_, rgb);
        return ApplyFitWorkflow(settings_, hdr_ ? &toneScale_ : nullptr, rgb);
    }

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const Vec3 scene = SanitizeScene(sceneLinear);
        Vec3 nits = Scale(Fit(Form(scene, true)), kSdrWhiteNits);
        if (hdr_ && settings_.workflow == Workflow::cinematic)
            nits = Scale(nits, std::exp2(GainStops(Dot(scene, kBt709Luminance))));
        if (hdr_)
            for (auto& channel : nits) channel = std::clamp(channel, 0.0, peak_);
        return {nits[0], nits[1], nits[2]};
    }

    [[nodiscard]] BasecurveShaderConstants Constants() const noexcept
    {
        BasecurveShaderConstants constants;
        // The lanes take scene Rec.709 to the looked BT.2020 working values, input gain and
        // Kinematic's and Dynamic's Highlight Gain included, which a clamp at 0 lets through;
        // the first row's w is 1 while a look applies, which also clamps at 0. While the curve
        // applies, the shader converts and scales the scene itself and the lanes start from
        // the curve's output.
        const bool curved = settings_.curved;
        const Matrix3 look = curved ? settings_.lookMatrix : Multiply(settings_.lookMatrix, kBt709ToBt2020);
        const double gain = (curved ? 1.0 : kInputGain) * settings_.highlightGain;
        for (std::size_t row = 0; row < constants.look.size(); ++row)
            constants.look[row] = Lane(look[row][0] * gain, look[row][1] * gain, look[row][2] * gain, 0.0);
        constants.look[0][3] = settings_.look ? 1.0F : 0.0F;
        constants.stage = Lane(settings_.saturationBalance, settings_.contrast, settings_.gainOffset,
            settings_.gatePower);
        constants.highlights =
            Lane(settings_.highlightHueSat, settings_.rollOff, weight_, settings_.shadowExponent);
        SetToneScaleLanes(constants);
        for (std::size_t index = 0; index < kGainSamples; ++index)
            constants.gain[index / 4U][index % 4U] = static_cast<float>(gain_[index]);
        constants.saturation = Lane(settings_.saturationBoost, settings_.preserveColor ? 1.0 : 0.0, 0.0, 0.0);
        const auto& threshold = settings_.gamutThreshold;
        const auto& scale = settings_.gamutScale;
        constants.gamut = {Lane(threshold[0], threshold[1], threshold[2], settings_.gamutCompression),
            Lane(scale[0], scale[1], scale[2], 0.0)};
        SetCurveLanes(constants);
        return constants;
    }

private:
    // Kinematic's and Dynamic's curve: the final step's ceiling over SDR white, the fit's
    // input scale, the tone scale's input over the fit's, 0 while the fit runs, and 1 for
    // Hill's fit; in HDR the fitted ACES 1.1 tone scale's value and slope at each knot, two
    // knots to a register.
    void SetToneScaleLanes(BasecurveShaderConstants& constants) const noexcept
    {
        const bool narkowicz = settings_.workflow == Workflow::kinematic;
        const bool toneScale = hdr_ && settings_.workflow != Workflow::cinematic;
        const double acesScale = narkowicz ? 1.0 / kNarkowiczAcesScale : 1.0;
        auto& lanes = constants.toneScale;
        lanes[0] = Lane(toneScale ? peak_ / kSdrWhiteNits : 1.0,
            kExposureBoost * (narkowicz ? 1.0 : kAcesExposureAdjust), toneScale ? acesScale : 0.0,
            narkowicz ? 0.0 : 1.0);
        if (toneScale) SetFittedKnots(toneScale_, std::span(lanes).subspan(1U));
    }

    // The curve's points, input, output and slope, one to a register, those past the last at
    // an input of 2, which no value under 1 reaches; then 1 while the curve applies, its
    // value at 1 and the power that continues it.
    void SetCurveLanes(BasecurveShaderConstants& constants) const noexcept
    {
        const auto& curve = settings_.curve;
        for (std::size_t point = 0; point < kMaximumBasecurvePoints; ++point)
            constants.curvePoints[point] = point < curve.count ?
                Lane(curve.inputs[point], curve.outputs[point], curve.slopes[point], 0.0) :
                Lane(2.0, 0.0, 0.0, 0.0);
        constants.curveTail = Lane(settings_.curved ? 1.0 : 0.0, curve.top, curve.power, 0.0);
    }

    // The final step: upstream's clip toward luminance, or with Kinematic's and Dynamic's
    // Preserve Color Ottosson's gamut clip, into BT.2020 in HDR and into
    // BT.709 in SDR, returned as BT.2020. Kinematic and Dynamic end at the peak in
    // HDR; Cinematic DRT ends at SDR white, which its gain then expands.
    [[nodiscard]] Vec3 Fit(const Vec3& picture) const noexcept
    {
        using oklab::Gamut;
        const double ceiling = hdr_ && settings_.workflow != Workflow::cinematic ? peak_ / kSdrWhiteNits : 1.0;
        if (!settings_.preserveColor) return ClipToCeiling(picture, ceiling);
        if (hdr_) return Scale(oklab::ProjectToCusp(Scale(picture, 1.0 / ceiling), Gamut::bt2020), ceiling);
        const LinearRgb bt709 = ConvertBt2020ToBt709({picture[0], picture[1], picture[2]});
        const Vec3 fitted = oklab::ProjectToCusp({bt709.red, bt709.green, bt709.blue}, Gamut::bt709);
        const LinearRgb bt2020 = ConvertBt709ToBt2020({fitted[0], fitted[1], fitted[2]});
        // BT.709 within [0, 1] lies within BT.2020's [0, 1]; the clamp drops rounding and the
        // small excess the step can leave near the blue primary, where the gamut folds.
        return {std::clamp(bt2020.red, 0.0, 1.0), std::clamp(bt2020.green, 0.0, 1.0), std::clamp(bt2020.blue, 0.0, 1.0)};
    }

    // Family A on the SDR picture's neutral ramp, read at each gain sample's exposure.
    [[nodiscard]] bool BuildGain(double headroom) noexcept
    {
        std::array<double, kRampSamples> ev{};
        std::array<double, kRampSamples> y{};
        for (std::size_t index = 0; index < kRampSamples; ++index)
        {
            const auto sample = static_cast<double>(index * kRampStride);
            ev[index] = kRampLowEv + (kRampHighEv - kRampLowEv) * sample / static_cast<double>(kRampProbeSamples - 1U);
            const double scene = kMiddleGray * std::exp2(ev[index]);
            const Vec3 picture = ClipToCeiling(Form({scene, scene, scene}, true), 1.0);
            y[index] = Dot(picture, kRec2020Luminance) * kSdrWhiteNits / kSceneReferenceWhiteNits;
        }
        std::array<double, kGainSamples> exposures{};
        for (std::size_t index = 0; index < kGainSamples; ++index)
            exposures[index] = kCinematicGainLowEv +
                (kCinematicGainHighEv - kCinematicGainLowEv) * static_cast<double>(index) /
                    static_cast<double>(kGainSamples - 1U);
        return film::BuildHdrExposureGains(ev, y, headroom, {exposures, gain_});
    }

    // The gain in stops at a scene luminance, read linearly as the shaders read it.
    [[nodiscard]] double GainStops(double luminance) const noexcept
    {
        const double ev = std::log2(std::max(luminance, 1e-30) / kMiddleGray);
        const double unit = (ev - kCinematicGainLowEv) / (kCinematicGainHighEv - kCinematicGainLowEv);
        const double position = std::clamp(unit, 0.0, 1.0) * static_cast<double>(kGainSamples - 1U);
        const auto low = std::min(static_cast<std::size_t>(position), kGainSamples - 2U);
        const double fraction = position - static_cast<double>(low);
        return (gain_[low] + fraction * (gain_[low + 1U] - gain_[low])) * weight_;
    }

    Settings settings_;
    bool hdr_{};
    double peak_{};
    aces1::FittedToneScale toneScale_{};
    std::array<double, kGainSamples> gain_{};
    // The SDR rendition and the table workflows show no gain.
    double weight_{};
};

void BasecurveTransformDeleter::operator()(const BasecurveTransform* transform) const noexcept
{
    delete transform;
}

BasecurveTransformHandle CreateBasecurveTransform(
    ProductionToneMapperAlgorithm algorithm, double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    Workflow workflow{};
    const bool valid = ToWorkflow(algorithm, workflow) && IsValidPeak(displayPeakNits);
    if (!valid || !ValidateToneMapperParameters(algorithm, parameters)) return {};
    std::unique_ptr<BasecurveTransform> transform(new (std::nothrow) BasecurveTransform());
    if (transform == nullptr) return {};
    transform->PrepareHdr(workflow, displayPeakNits, parameters.baseCurve);
    return BasecurveTransformHandle(transform.release());
}

BasecurveTransformHandle CreateSdrBasecurveTransform(
    ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& parameters) noexcept
{
    Workflow workflow{};
    if (!ToWorkflow(algorithm, workflow) || !ValidateSdrToneMapperParameters(algorithm, parameters)) return {};
    std::unique_ptr<BasecurveTransform> transform(new (std::nothrow) BasecurveTransform());
    if (transform == nullptr) return {};
    transform->PrepareSdr(workflow, parameters.baseCurve);
    return BasecurveTransformHandle(transform.release());
}

LinearRgb EvaluateBasecurveNits(const BasecurveTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

LinearRgb ClipBasecurveOutput(LinearRgb bt2020, double ceiling) noexcept
{
    const Vec3 clipped = ClipToCeiling({bt2020.red, bt2020.green, bt2020.blue}, ceiling);
    return {clipped[0], clipped[1], clipped[2]};
}

std::optional<BasecurveShaderConstants> ComputeBasecurveShaderConstants(
    ProductionToneMapperAlgorithm algorithm, double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateBasecurveTransform(algorithm, displayPeakNits, parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

std::optional<BasecurveShaderConstants> ComputeSdrBasecurveShaderConstants(
    ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateSdrBasecurveTransform(algorithm, parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

}  // namespace fo4hdr
