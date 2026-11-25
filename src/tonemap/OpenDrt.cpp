// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Jed Smith
// Upstream: jedypod/open-display-transform@d6e81ea69be2bea68ad93fc08bf4b711d1460395/display-transforms/opendrt/OpenDRT.dctl
// Modified by FO4Isotope on 2026-11-25: a double-precision C++ adaptation of
// OpenDRT v1.1.0's transform for its Standard look and linear Rec.709 input, with two display
// presets: Rec.2100 PQ / Rec.2020 (P3 Limited) at the display peak, returned in
// absolute nits, and sRGB Display / Rec.709 at 100 nits. Both stop before the
// preset's clamp and display encoding, and the constraint constants are prepared
// once per transform instead of per pixel. Display Grey Luminance and HDR Purity
// are settings, as in upstream's preset mode, and so are the look's Contrast and
// Toe, as in its stickshift mode. Other looks and presets, input gamuts and
// transfer functions, the other stickshift parameters and the tonescale overlay
// are omitted. The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/OpenDrt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <new>
#include <numbers>

namespace fo4hdr {
namespace {

using Vector = std::array<double, 3>;
using Matrix = std::array<Vector, 3>;

constexpr double kPi = std::numbers::pi;
constexpr double kMaximumSceneValue = 65504.0;
constexpr double kMaximumPeakNits = 10000.0;

// Upstream's matrices, in its row order.
constexpr Matrix kRec709ToXyz{{
    {0.412390799265959229, 0.357584339383878125, 0.180480788401834347},
    {0.212639005871510217, 0.71516867876775625, 0.0721923153607337414},
    {0.0193308187155918181, 0.119194779794626018, 0.950532152249661033}}};
constexpr Matrix kXyzToRec709{{
    {3.24096994190452348, -1.53738317757009435, -0.498610760293003552},
    {-0.969243636280879506, 1.87596750150771996, 0.0415550574071755843},
    {0.0556300796969936354, -0.20397695888897649, 1.05697151424287816}}};
constexpr Matrix kP3d65ToXyz{{
    {0.486570948648216151, 0.265667693169093, 0.198217285234362467},
    {0.228974564069748754, 0.691738521836506193, 0.079286914093744984},
    {-4.00000000000000029e-17, 0.0451133818589026167, 1.04394436890097575}}};
constexpr Matrix kXyzToP3d65{{
    {2.49349691194142542, -0.93138361791912383, -0.402710784450716841},
    {-0.829488969561574696, 1.76266406031834655, 0.0236246858419435941},
    {0.0358458302437844531, -0.0761723892680418041, 0.956884524007687309}}};
constexpr Matrix kP3d65ToRec2020{{
    {0.753833034361722221, 0.198597369052616435, 0.0475695965856618441},
    {0.0457438489653582137, 0.9417772198116936, 0.0124789312229481135},
    {-0.0012103403545183941, 0.0176017173010899926, 0.983608623053428777}}};

// The Standard look's (look_preset 0) other values and HDR Grey Boost's default.
constexpr double kShoulderClip = 0.5;   // tn_sh
constexpr double kOffset = 0.005;       // tn_off
constexpr double kGreyBoost = 0.13;     // tn_gb
constexpr double kRenderStrength = 0.35;  // rs_sa
constexpr Vector kRenderWeights{0.25, 1.0 - 0.25 - 0.55, 0.55};  // rs_rw, rs_bw

// A display encoding preset: its peak, surround (0 dark, 2 bright) and gamut.
struct DisplayPreset
{
    double peakNits;
    int surround;
    bool rec709;
};
constexpr DisplayPreset kSdrDisplay{kOpenDrtSdrPeakNits, 2, true};

struct Brilliance
{
    double base, red, green, blue, range, strength;
};
constexpr Brilliance kBrilliance{0.0, -2.5, -1.5, -1.5, 0.5, 0.35};  // brl*
constexpr Brilliance kPostBrilliance{-0.5, -1.25, -1.25, -0.25, 0.0, 0.0};  // brlp*

// Upstream's Gaussian hue windows: center and width.
struct HueWindow
{
    double center, width;
};
using HueWindows = std::array<HueWindow, 3>;
constexpr HueWindows kRgbWindows{{{0.1, 0.66}, {4.3, 0.66}, {2.3, 0.66}}};
// Red shifted toward orange; green shares the RGB window.
constexpr HueWindows kRgbShiftWindows{{{-0.4, 0.66}, {4.3, 0.66}, {2.5, 0.66}}};
constexpr HueWindows kCmyWindows{{{3.3, 0.5}, {1.3, 0.5}, {-1.15, 0.5}}};

// Hue Shift amounts, signed as upstream applies them, and ranges: hs_r, -hs_g,
// -hs_b and -hs_c, hs_m, hs_y, each with its _rng.
struct HueShift
{
    Vector amount, range;
};
constexpr HueShift kRgbShift{{0.6, -0.35, -0.66}, {0.6, 1.0, 1.0}};
constexpr HueShift kCmyShift{{-0.25, 0.0, 0.0}, {1.0, 1.0, 1.0}};

// Purity Limit Low and High (pt_lml*, pt_lmh*), Mid Purity (ptm_*) and the
// Purity Softclip widths (ptl_c/m/y).
struct Purity
{
    double low, lowRed, lowGreen, lowBlue, high, highRed, highBlue;
    double midLow, midLowRange, midLowStrength, midHigh, midHighRange, midHighStrength;
    Vector softclip;
};
constexpr Purity kPurity{0.25, 0.5, 0.0, 0.1, 0.25, 0.5, 0.0,
    0.4, 0.25, 0.5, -0.8, 0.35, 0.4, {0.06, 0.08, 0.06}};

constexpr double kHueContrastRed = 1.0;    // hc_r
constexpr double kHueContrastRange = 0.3;  // hc_r_rng

// The tonescale constraint constants; upstream solves them per pixel.
struct Tonescale
{
    double power;          // ts_p
    double scale;          // ts_s
    double purityScale;    // ts_s1
    double constantScale;  // s_Lp100
    double normalization;  // ts_m2
    double toe;            // tn_toe
};

[[nodiscard]] Vector Multiply(const Matrix& matrix, const Vector& value) noexcept
{
    Vector result{};
    for (std::size_t row = 0; row < result.size(); ++row)
        result[row] = matrix[row][0] * value[0] + matrix[row][1] * value[1] +
            matrix[row][2] * value[2];
    return result;
}

[[nodiscard]] double Dot(const Vector& left, const Vector& right) noexcept
{
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

// Every base the tonescale and toe raise here is positive, so upstream's spowf
// pass-through of nonpositive bases never applies.
[[nodiscard]] double HyperbolicCompression(double value, double scale,
    const Tonescale& tonescale) noexcept
{
    return std::pow(value / (value + scale), tonescale.power);
}

// Upstream returns the value unchanged without a toe.
[[nodiscard]] double QuadraticToe(double value, double toe) noexcept
{
    if (toe == 0.0) return value;
    return value * value / (value + toe);
}

[[nodiscard]] double InverseQuadraticToe(double value, double toe) noexcept
{
    if (toe == 0.0) return value;
    return (value + std::sqrt(value * (4.0 * toe + value))) / 2.0;
}

// C fmod, as upstream, so a window centered above pi does not wrap across the
// red hue line.
[[nodiscard]] Vector WindowWeights(double hue, const HueWindows& windows) noexcept
{
    Vector weights{};
    for (std::size_t index = 0; index < weights.size(); ++index)
    {
        const double offset = std::fmod(hue - windows[index].center + kPi, 2.0 * kPi) - kPi;
        weights[index] = std::exp(-offset * offset / windows[index].width);
    }
    return weights;
}

// Purity Softclip: a per-channel softplus, the identity well above its width.
[[nodiscard]] Vector PuritySoftclip(Vector rgb) noexcept
{
    for (std::size_t index = 0; index < rgb.size(); ++index)
    {
        const double scale = kPurity.softclip[index];
        if (rgb[index] > 10.0 * scale || scale < 1e-4) continue;
        rgb[index] = scale * std::log(std::max(0.0, 1.0 + std::exp(rgb[index] / scale)));
    }
    return rgb;
}

struct Opponent
{
    double x, y;
};

// Cyan-yellow and green-magenta axes for achromatic distance and hue.
[[nodiscard]] Opponent ToOpponent(const Vector& rgb) noexcept
{
    return {rgb[0] - rgb[2], rgb[1] - (rgb[0] + rgb[2]) / 2.0};
}

[[nodiscard]] double Length(Opponent value) noexcept
{
    return std::sqrt(std::max(0.0, value.x * value.x + value.y * value.y));
}

// Rotates three per-channel shifts into upstream's zero-sum hue offsets.
[[nodiscard]] Vector RotateShift(const Vector& shift) noexcept
{
    return {shift[2] - shift[1], shift[0] - shift[2], shift[1] - shift[0]};
}

// The LUT's input contract: NaN and negatives to zero, the FP16 maximum at most.
[[nodiscard]] Vector SanitizeScene(LinearRgb scene) noexcept
{
    Vector rgb{scene.red, scene.green, scene.blue};
    for (auto& channel : rgb)
        channel = channel > 0.0 ? std::min(channel, kMaximumSceneValue) : 0.0;
    return rgb;
}

// Display Grey Luminance (tn_Lg), Contrast (tn_con), Toe and HDR Purity (pt_hdr)
// come from the settings.
[[nodiscard]] Tonescale PrepareTonescale(const DisplayPreset& display,
    const ToneMapperParameters& parameters) noexcept
{
    const double contrast = parameters.openDrtContrast;
    const double toe = parameters.openDrtShadowToe;
    const double gray = parameters.openDrtMiddleGrayNits / 100.0;
    const double x1 = std::pow(2.0, 6.0 * kShoulderClip + 4.0);
    const double y1 = display.peakNits / 100.0;
    const double x0 = 0.18 + kOffset;
    const double y0 = gray * (1.0 + kGreyBoost * std::log2(y1));
    const double s0 = InverseQuadraticToe(y0, toe);
    const double s10 = x0 * (std::pow(s0, -1.0 / contrast) - 1.0);
    const double m1 = y1 / std::pow(x1 / (x1 + s10), contrast);
    const double m2 = InverseQuadraticToe(m1, toe);
    const double scale = x0 * (std::pow(s0 / m2, -1.0 / contrast) - 1.0);
    // Purity and hue shift follow the 100-nit scale up to 1000 nits by HDR Purity.
    const double purityBlend =
        parameters.openDrtHdrPurity * std::min(1.0, (display.peakNits - 100.0) / 900.0);
    const double constantScale = x0 * (std::pow(gray, -1.0 / contrast) - 1.0);
    return {contrast / (1.0 + display.surround * 0.05), scale,
        scale * purityBlend + constantScale * (1.0 - purityBlend), constantScale, m2, toe};
}

// One pixel between stages, named after upstream's variables.
struct Pixel
{
    Vector rgb{};           // RGB ratios
    double norm{};          // tsn
    double achromatic{};    // ach_d
    Vector rgbHue{};        // ha_rgb
    Vector rgbShiftHue{};   // ha_rgb_hs
    Vector cmyHue{};        // ha_cmy
    double purityNorm{};    // tsn_pt
    double constantNorm{};  // tsn_const
};

// Input gamut to P3-D65, the rendering space, the offset, the norm and the ratios.
[[nodiscard]] Pixel FormRatios(LinearRgb sceneLinear) noexcept
{
    auto rgb = Multiply(kXyzToP3d65, Multiply(kRec709ToXyz, SanitizeScene(sceneLinear)));
    const double renderLuminance = Dot(rgb, kRenderWeights);
    for (auto& channel : rgb)
        channel = renderLuminance * kRenderStrength + channel * (1.0 - kRenderStrength) + kOffset;
    Pixel pixel;
    pixel.norm = std::sqrt(std::max(0.0, Dot(rgb, rgb))) / std::numbers::sqrt3;
    for (std::size_t index = 0; index < rgb.size(); ++index)
        pixel.rgb[index] = pixel.norm == 0.0 ? 0.0 : rgb[index] / pixel.norm;
    return pixel;
}

void MeasureHue(Pixel& pixel) noexcept
{
    const auto opponent = ToOpponent(pixel.rgb);
    // Upstream's quadratic toe of width 0.25, scaled so that 1 stays 1.
    const double distance = Length(opponent) / 2.0;
    pixel.achromatic = 1.25 * distance * distance / (distance + 0.25);
    // Rotated so that red is 0.
    const double hue = std::fmod(std::atan2(opponent.x, opponent.y) + kPi + 1.10714931, 2.0 * kPi);
    pixel.rgbHue = WindowWeights(hue, kRgbWindows);
    pixel.rgbShiftHue = WindowWeights(hue, kRgbShiftWindows);
    pixel.cmyHue = WindowWeights(hue, kCmyWindows);
}

[[nodiscard]] double BrillianceExponent(const Brilliance& brilliance, const Vector& hue) noexcept
{
    return brilliance.base + brilliance.red * hue[0] + brilliance.green * hue[1] +
        brilliance.blue * hue[2];
}

void ApplyBrilliance(Pixel& pixel) noexcept
{
    const double toneFactor = std::pow(pixel.norm / (pixel.norm + 1.0), 1.0 - kBrilliance.range);
    const double exponent = BrillianceExponent(kBrilliance, pixel.rgbHue) *
        std::pow(pixel.achromatic, 1.0 / kBrilliance.strength);
    pixel.norm *= std::pow(2.0, exponent * (exponent < 0.0 ? toneFactor : 1.0 - toneFactor));
}

void CompressTone(Pixel& pixel, const Tonescale& tonescale) noexcept
{
    pixel.purityNorm = HyperbolicCompression(pixel.norm, tonescale.purityScale, tonescale);
    pixel.constantNorm = HyperbolicCompression(pixel.norm, tonescale.constantScale, tonescale);
    pixel.norm = HyperbolicCompression(pixel.norm, tonescale.scale, tonescale);
}

// Hue Contrast R: biased by the tonescale, limited by purity at both ends.
void ApplyHueContrast(Pixel& pixel) noexcept
{
    double tone = 1.0 - pixel.constantNorm;
    const double achromatic = pixel.achromatic;
    double contrast = tone * (1.0 - achromatic) + achromatic * (1.0 - tone);
    contrast *= achromatic * pixel.rgbHue[0];
    tone = std::pow(tone, 1.0 / kHueContrastRange);
    const double factor = kHueContrastRed * (contrast - 2.0 * contrast * tone) + 1.0;
    pixel.rgb[1] *= factor;
    pixel.rgb[2] *= factor;
}

[[nodiscard]] Vector HueShiftOffsets(const Pixel& pixel, const HueShift& shift,
    const Vector& hue, double tone) noexcept
{
    Vector offsets{};
    for (std::size_t index = 0; index < offsets.size(); ++index)
        offsets[index] = hue[index] * pixel.achromatic *
            std::pow(tone, 1.0 / shift.range[index]) * shift.amount[index];
    return RotateShift(offsets);
}

// RGB hues shift more as intensity rises, CMY hues less.
void ShiftHue(Pixel& pixel) noexcept
{
    const auto rgb = HueShiftOffsets(pixel, kRgbShift, pixel.rgbShiftHue, pixel.purityNorm);
    const auto cmy = HueShiftOffsets(pixel, kCmyShift, pixel.cmyHue, 1.0 - pixel.purityNorm);
    for (std::size_t index = 0; index < pixel.rgb.size(); ++index)
        pixel.rgb[index] += rgb[index] + cmy[index];
}

[[nodiscard]] double PurityFactor(const Pixel& pixel) noexcept
{
    const auto& hue = pixel.rgbShiftHue;
    const double achromatic = pixel.achromatic;
    const double lowPower = 1.0 + 4.0 * (1.0 - pixel.purityNorm) * (kPurity.low +
        kPurity.lowRed * hue[0] + kPurity.lowGreen * hue[1] + kPurity.lowBlue * hue[2]);
    const double highPower = (1.0 - achromatic * (kPurity.highRed * hue[0] +
        kPurity.highBlue * hue[2])) * (1.0 - kPurity.high * achromatic);
    const double factor = std::pow(1.0 - std::pow(pixel.purityNorm, lowPower), highPower);
    // Mid-range purity rises at the low end and falls at the high end.
    const double neutral = -2.0 * achromatic * achromatic;
    const double midLow = 1.0 + kPurity.midLow * std::exp(neutral / kPurity.midLowStrength) *
        std::pow(1.0 - pixel.constantNorm, 1.0 / kPurity.midLowRange);
    const double midHigh = 1.0 + kPurity.midHigh * std::exp(neutral / kPurity.midHighStrength) *
        std::pow(pixel.purityNorm, 1.0 / (4.0 * kPurity.midHighRange));
    return factor * midLow * midHigh;
}

// Lerps the ratios toward peak achromatic, then leaves the rendering space.
void CompressPurity(Pixel& pixel) noexcept
{
    const double factor = PurityFactor(pixel);
    for (auto& channel : pixel.rgb) channel = channel * factor + 1.0 - factor;
    const double renderLuminance = Dot(pixel.rgb, kRenderWeights);
    for (auto& channel : pixel.rgb)
        channel = (renderLuminance * kRenderStrength - channel) / (kRenderStrength - 1.0);
}

// With the Standard look's D65 creative white, upstream's adaptation, range mix
// and normalization are identities, so only the gamut conversion remains.
[[nodiscard]] Vector ToDisplayGamut(const Vector& p3d65, const DisplayPreset& display) noexcept
{
    return Multiply(display.rec709 ? kXyzToRec709 : kXyzToP3d65, Multiply(kP3d65ToXyz, p3d65));
}

// Post Brilliance, measured in the display gamut, then Purity Softclip.
[[nodiscard]] Vector FinishPurity(Vector rgb, const Pixel& pixel) noexcept
{
    double distance = Length(ToOpponent(rgb)) / 4.0;
    distance = 1.1 * (distance * distance / (distance + 0.1));
    const Vector hue{pixel.achromatic * pixel.rgbHue[0], pixel.achromatic * pixel.rgbHue[1],
        pixel.achromatic * pixel.rgbHue[2]};
    const double gain = std::pow(2.0, BrillianceExponent(kPostBrilliance, hue) * distance * pixel.norm);
    for (auto& channel : rgb) channel *= gain;
    return PuritySoftclip(rgb);
}

[[nodiscard]] bool IsValidPeak(double peakNits) noexcept
{
    return std::isfinite(peakNits) && peakNits >= kOpenDrtSdrPeakNits && peakNits <= kMaximumPeakNits;
}

}  // namespace

class OpenDrtTransform
{
public:
    OpenDrtTransform(const DisplayPreset& display, const ToneMapperParameters& parameters) noexcept :
        display_(display), tonescale_(PrepareTonescale(display, parameters))
    {}

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept;

private:
    DisplayPreset display_;
    Tonescale tonescale_;
};

LinearRgb OpenDrtTransform::Evaluate(LinearRgb sceneLinear) const noexcept
{
    auto pixel = FormRatios(sceneLinear);
    MeasureHue(pixel);
    ApplyBrilliance(pixel);
    CompressTone(pixel, tonescale_);
    ApplyHueContrast(pixel);
    ShiftHue(pixel);
    CompressPurity(pixel);
    auto rgb = FinishPurity(ToDisplayGamut(pixel.rgb, display_), pixel);
    // The tonescale's 1 is 100 nits; upstream rescales it for its encoding instead.
    const double nits = 100.0 * QuadraticToe(pixel.norm * tonescale_.normalization, tonescale_.toe);
    for (auto& channel : rgb) channel *= nits;
    if (display_.rec709) return {rgb[0], rgb[1], rgb[2]};
    // Rec.2020 (P3 Limited): limit to P3 before the container conversion.
    for (auto& channel : rgb) channel = std::max(channel, 0.0);
    const auto rec2020 = Multiply(kP3d65ToRec2020, rgb);
    return {rec2020[0], rec2020[1], rec2020[2]};
}

void OpenDrtTransformDeleter::operator()(const OpenDrtTransform* transform) const noexcept
{
    delete transform;
}

OpenDrtTransformHandle CreateOpenDrtTransform(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) ||
        !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::openDrt, parameters)) return {};
    return OpenDrtTransformHandle(
        new (std::nothrow) OpenDrtTransform({displayPeakNits, 0, false}, parameters));
}

OpenDrtTransformHandle CreateSdrOpenDrtTransform(const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::openDrt, parameters)) return {};
    return OpenDrtTransformHandle(new (std::nothrow) OpenDrtTransform(kSdrDisplay, parameters));
}

LinearRgb EvaluateOpenDrtLutNits(
    const OpenDrtTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

}  // namespace fo4hdr
