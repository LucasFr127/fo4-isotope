// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Jed Smith
// Upstream: jedypod/open-display-transform@d6e81ea69be2bea68ad93fc08bf4b711d1460395/display-transforms/opendrt/OpenDRT.dctl
// Modified by FO4Isotope on 2026-11-25 and 2026-11-26: a double-precision C++
// adaptation of OpenDRT v1.1.0's transform for linear Rec.709 input and its look
// presets other than Base: Standard, Arriba, Sylvan, Colorful, Aery, Dystopic
// and Umbra. Two display presets: Rec.2100 PQ / Rec.2020 (P3 Limited) at the
// display peak, returned in absolute nits, and sRGB Display / Rec.709 at 100
// nits. Both stop before the preset's clamp and display encoding, and the
// constraint constants are prepared once per transform instead of per pixel.
// Display Grey Luminance and HDR Purity are settings, as in upstream's preset
// mode, and so are each look's Contrast and Toe, as in its stickshift mode. A
// project-authored Look Intensity, which upstream lacks, blends each look other
// than Standard from Standard's values to its own. The Base look, the tonescale
// and creative-white presets, input gamuts and transfer functions, the other
// stickshift parameters and the tonescale overlay are omitted. The CommonLib
// exceptions do not apply to this file.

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

// Upstream's CAT02 adaptation from D65 to a creative white, with the factor
// that keeps that white within the peak in the Rec.709 and in the P3 display
// gamut.
struct CreativeWhite
{
    Matrix adaptation;
    double rec709Normalization;
    double p3Normalization;
};
constexpr CreativeWhite kD75White{{{
    {0.981001079082489014, -0.0116619253531098366, 0.0265614092350006104},
    {-0.00843488052487373352, 0.996506094932556152, 0.0105696544051170349},
    {0.000552809564396739006, 0.00179840810596942902, 1.12374722957611084}}},
    0.873470832146, 0.884054083328};
constexpr CreativeWhite kD60White{{{
    {1.01182246208190918, 0.00778879318386316299, -0.0157783031463623047},
    {0.00561682833358645439, 1.00150644779205322, -0.00628517568111419678},
    {-0.000335735734552145004, -0.0010509500280022619, 0.927366673946380615}}},
    0.955936992163, 0.964320186739};
constexpr CreativeWhite kD50White{{{
    {1.04257404804229736, 0.03089117631316185, -0.052812620997428894},
    {0.0221935361623764038, 1.00185668468475342, -0.0210737623274326324},
    {-0.00116488314233720303, -0.00342052709311246915, 0.761789083480834961}}},
    0.850004385027, 0.876572837784};

// Every look's Shoulder Clip and Creative White Limit, and HDR Grey Boost's default.
constexpr double kShoulderClip = 0.5;         // tn_sh
constexpr double kCreativeWhiteLimit = 0.25;  // cwp_lm
constexpr double kGreyBoost = 0.13;           // tn_gb

// A display encoding preset: its peak, surround (0 dark, 2 bright) and gamut.
struct DisplayPreset
{
    double peakNits;
    int surround;
    bool rec709;
};
constexpr DisplayPreset kSdrDisplay{kOpenDrtSdrPeakNits, 2, true};

// Contrast Low (tn_lcon, tn_lcon_w) and Contrast High (tn_hcon, tn_hcon_pv,
// tn_hcon_st). An amount of 0 leaves the norm unchanged, as a disabled module does.
struct ContrastLow
{
    double amount, width;
};
struct ContrastHigh
{
    double amount, pivot, strength;
};

// The rendering space's strength and luminance weights (rs_sa, rs_rw, rs_bw).
struct RenderSpace
{
    double strength;
    Vector weights;
};

[[nodiscard]] constexpr Vector RenderWeights(double red, double blue) noexcept
{
    return {red, 1.0 - red - blue, blue};
}

// Post Brilliance has no range or strength.
struct Brilliance
{
    double base, red, green, blue, range{}, strength{};
};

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

// Hue Contrast R (hc_r, hc_r_rng).
struct HueContrast
{
    double red, range;
};

// Hue Shift amounts, signed as upstream applies them, and ranges: hs_r, -hs_g,
// -hs_b and -hs_c, hs_m, hs_y, each with its _rng.
struct HueShift
{
    Vector amount, range;
};

// Purity Limit Low and High (pt_lml*, pt_lmh*), Mid Purity (ptm_*) and the
// Purity Softclip widths (ptl_c/m/y).
struct Purity
{
    double low, lowRed, lowGreen, lowBlue, high, highRed, highBlue;
    double midLow, midLowRange, midLowStrength, midHigh, midHighRange, midHighStrength;
    Vector softclip;
};

// One look preset's values, except its Contrast and Toe, which are settings.
// Every look turns on upstream's purity, brilliance, hue-contrast and hue-shift
// modules. Contrast Low is off in Standard and Contrast High in every look but
// Dystopic; an amount of 0 stands for an off module.
struct LookValues
{
    double offset;  // tn_off
    ContrastLow contrastLow;
    ContrastHigh contrastHigh;
    const CreativeWhite* white;  // cwp; none for D65
    RenderSpace renderSpace;
    Purity purity;
    Brilliance brilliance;      // brl*
    Brilliance postBrilliance;  // brlp*
    HueContrast hueContrast;
    HueShift rgbShift;
    HueShift cmyShift;
    // How much of the creative white applies: the look's intensity.
    double whiteStrength{1.0};
};

// Upstream's look presets in OpenDrtLook order, as its look_preset assigns them.
constexpr std::array<LookValues, kOpenDrtLookCount> kLooks{{
    // Standard
    {0.005, {0.0, 0.5}, {0.0, 1.0, 4.0}, nullptr,
        {0.35, RenderWeights(0.25, 0.55)},
        {0.25, 0.5, 0.0, 0.1, 0.25, 0.5, 0.0,
            0.4, 0.25, 0.5, -0.8, 0.35, 0.4, {0.06, 0.08, 0.06}},
        {0.0, -2.5, -1.5, -1.5, 0.5, 0.35}, {-0.5, -1.25, -1.25, -0.25},
        {1.0, 0.3},
        {{0.6, -0.35, -0.66}, {0.6, 1.0, 1.0}}, {{-0.25, 0.0, 0.0}, {1.0, 1.0, 1.0}}},
    // Arriba
    {0.01, {1.5, 0.2}, {0.0, 1.0, 4.0}, nullptr,
        {0.35, RenderWeights(0.25, 0.55)},
        {0.25, 0.45, 0.0, 0.1, 0.25, 0.25, 0.0,
            1.0, 0.4, 0.5, -0.8, 0.66, 0.6, {0.06, 0.08, 0.06}},
        {0.0, -2.5, -1.5, -1.5, 0.5, 0.35}, {0.0, -1.7, -2.0, -0.5},
        {1.0, 0.3},
        {{0.6, -0.35, -0.66}, {0.8, 1.0, 1.0}}, {{-0.15, 0.0, 0.0}, {1.0, 1.0, 1.0}}},
    // Sylvan
    {0.01, {0.25, 0.75}, {0.0, 1.0, 4.0}, nullptr,
        {0.25, RenderWeights(0.25, 0.55)},
        {0.15, 0.5, 0.15, 0.1, 0.25, 0.15, 0.15,
            0.5, 0.5, 0.5, -0.8, 0.5, 0.5, {0.05, 0.08, 0.05}},
        {-1.0, -2.0, -2.0, 0.0, 0.25, 0.25}, {-1.0, -0.5, -0.25, -0.25},
        {1.0, 0.4},
        {{0.6, -0.8, -0.6}, {1.15, 1.25, 1.0}}, {{-0.25, 0.25, 0.35}, {0.25, 0.5, 0.5}}},
    // Colorful
    {0.003, {0.4, 0.5}, {0.0, 1.0, 4.0}, nullptr,
        {0.35, RenderWeights(0.25, 0.55)},
        {0.5, 1.0, 0.0, 0.5, 0.15, 0.15, 0.15,
            0.8, 0.5, 0.4, -0.8, 0.4, 0.4, {0.05, 0.06, 0.05}},
        {0.0, -1.25, -1.25, -0.25, 0.3, 0.5}, {-0.5, -1.25, -1.25, -0.5},
        {1.0, 0.4},
        {{0.5, -0.35, -0.5}, {0.8, 1.0, 1.0}}, {{-0.25, 0.0, 0.25}, {1.0, 1.0, 1.0}}},
    // Aery
    {0.006, {0.5, 2.0}, {0.0, 0.0, 0.5}, &kD75White,
        {0.25, RenderWeights(0.2, 0.5)},
        {0.0, 0.5, 0.15, 0.1, 0.0, 0.1, 0.0,
            0.8, 0.35, 0.5, -0.9, 0.5, 0.3, {0.05, 0.08, 0.05}},
        {-3.0, 0.0, 0.0, 1.0, 0.8, 0.15}, {-1.0, -1.0, -1.0, 0.0},
        {0.5, 0.25},
        {{0.6, -0.35, -0.5}, {1.0, 2.0, 1.5}}, {{-0.35, 0.25, 0.35}, {1.0, 1.0, 0.5}}},
    // Dystopic
    {0.008, {1.0, 0.75}, {0.25, 0.0, 1.0}, &kD60White,
        {0.2, RenderWeights(0.25, 0.55)},
        {0.15, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
            0.25, 0.25, 0.8, -0.8, 0.6, 0.25, {0.05, 0.08, 0.05}},
        {-2.0, -2.0, -2.0, 0.0, 0.35, 0.35}, {0.0, -1.0, -1.0, -1.0},
        {1.0, 0.25},
        {{0.7, -1.0, -0.75}, {1.33, 2.0, 2.0}}, {{-1.0, 1.0, 1.0}, {0.5, 1.0, 0.765}}},
    // Umbra
    {0.015, {1.0, 1.0}, {0.0, 1.0, 4.0}, &kD50White,
        {0.35, RenderWeights(0.25, 0.55)},
        {0.0, 0.5, 0.0, 0.15, 0.25, 0.25, 0.0,
            0.4, 0.35, 0.66, -0.6, 0.45, 0.45, {0.05, 0.06, 0.05}},
        {-2.0, -4.5, -3.0, -4.0, 0.35, 0.3}, {0.0, -2.0, -1.0, -0.5},
        {1.0, 0.35},
        {{0.66, -0.5, -0.85}, {1.0, 2.0, 2.0}}, {{0.0, 0.25, 0.66}, {1.0, 1.0, 0.66}}}}};

// Look Intensity's blend from one value to another, exact at both ends.
class LookBlend
{
public:
    explicit LookBlend(double intensity) noexcept : intensity_(intensity) {}

    [[nodiscard]] double Intensity() const noexcept { return intensity_; }

    [[nodiscard]] double Mix(double from, double to) const noexcept
    {
        return std::lerp(from, to, intensity_);
    }

    [[nodiscard]] Vector Mix(const Vector& from, const Vector& to) const noexcept
    {
        return {Mix(from[0], to[0]), Mix(from[1], to[1]), Mix(from[2], to[2])};
    }

    [[nodiscard]] Brilliance Mix(const Brilliance& from, const Brilliance& to) const noexcept
    {
        return {Mix(from.base, to.base), Mix(from.red, to.red), Mix(from.green, to.green),
            Mix(from.blue, to.blue), Mix(from.range, to.range), Mix(from.strength, to.strength)};
    }

    [[nodiscard]] HueShift Mix(const HueShift& from, const HueShift& to) const noexcept
    {
        return {Mix(from.amount, to.amount), Mix(from.range, to.range)};
    }

    [[nodiscard]] Purity Mix(const Purity& from, const Purity& to) const noexcept
    {
        return {Mix(from.low, to.low), Mix(from.lowRed, to.lowRed), Mix(from.lowGreen, to.lowGreen),
            Mix(from.lowBlue, to.lowBlue), Mix(from.high, to.high), Mix(from.highRed, to.highRed),
            Mix(from.highBlue, to.highBlue), Mix(from.midLow, to.midLow),
            Mix(from.midLowRange, to.midLowRange), Mix(from.midLowStrength, to.midLowStrength),
            Mix(from.midHigh, to.midHigh), Mix(from.midHighRange, to.midHighRange),
            Mix(from.midHighStrength, to.midHighStrength), Mix(from.softclip, to.softclip)};
    }

private:
    double intensity_;
};

// A look at an intensity: each value from Standard's toward the look's. The
// modules Standard leaves off, Contrast Low and High and the creative white,
// fade in by their amount at the look's own shape.
[[nodiscard]] LookValues BlendLook(const LookValues& look, const LookBlend& blend) noexcept
{
    const auto& standard = kLooks.front();
    const auto& high = look.contrastHigh;
    return {blend.Mix(standard.offset, look.offset),
        {blend.Mix(0.0, look.contrastLow.amount), look.contrastLow.width},
        {blend.Mix(0.0, high.amount), high.pivot, high.strength},
        look.white,
        {blend.Mix(standard.renderSpace.strength, look.renderSpace.strength),
            blend.Mix(standard.renderSpace.weights, look.renderSpace.weights)},
        blend.Mix(standard.purity, look.purity),
        blend.Mix(standard.brilliance, look.brilliance),
        blend.Mix(standard.postBrilliance, look.postBrilliance),
        {blend.Mix(standard.hueContrast.red, look.hueContrast.red),
            blend.Mix(standard.hueContrast.range, look.hueContrast.range)},
        blend.Mix(standard.rgbShift, look.rgbShift),
        blend.Mix(standard.cmyShift, look.cmyShift),
        blend.Intensity()};
}

// The selected look at its Look Intensity; Standard has none.
[[nodiscard]] LookValues LookAt(const ToneMapperParameters& parameters) noexcept
{
    const auto look = parameters.openDrtLook;
    const auto& values = kLooks[static_cast<std::size_t>(look)];
    if (!IsOpenDrtLookSlot(look)) return values;
    return BlendLook(values, LookBlend{SelectedOpenDrtParameters(parameters).lookIntensity});
}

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

// Contrast Low's constants: lcon_cnst_sc, lcon_m and lcon_w.
struct PreparedContrastLow
{
    double scale, minimum, width;
};

// Contrast High's constants: from its start x0 a power p with offset o and gain
// s0, which turns linear at x1 with slope k1 through y1.
struct PreparedContrastHigh
{
    double power, start, offset, gain, end, slope, endValue;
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

[[nodiscard]] double CubicToe(double value, double minimum, double width) noexcept
{
    const double squared = value * value;
    return value * (squared + minimum * width) / (squared + width);
}

[[nodiscard]] double InverseCubicToe(double value, double minimum, double width) noexcept
{
    const double squared = value * value;
    const double p0 = squared - 3.0 * minimum * width;
    const double p1 = 2.0 * squared + 27.0 * width - 9.0 * minimum * width;
    const double p2 = std::pow(
        std::sqrt(squared * p1 * p1 - 4.0 * p0 * p0 * p0) / 2.0 + value * p1 / 2.0, 1.0 / 3.0);
    return p0 / (3.0 * p2) + p2 / 3.0 + value / 3.0;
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
[[nodiscard]] Vector PuritySoftclip(Vector rgb, const Vector& widths) noexcept
{
    for (std::size_t index = 0; index < rgb.size(); ++index)
    {
        const double scale = widths[index];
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
// come from the look's settings, the offset from the look.
[[nodiscard]] Tonescale PrepareTonescale(const DisplayPreset& display,
    const OpenDrtLookParameters& settings, double offset) noexcept
{
    const double contrast = settings.contrast;
    const double toe = settings.shadowToe;
    const double gray = settings.middleGrayNits / 100.0;
    const double x1 = std::pow(2.0, 6.0 * kShoulderClip + 4.0);
    const double y1 = display.peakNits / 100.0;
    const double x0 = 0.18 + offset;
    const double y0 = gray * (1.0 + kGreyBoost * std::log2(y1));
    const double s0 = InverseQuadraticToe(y0, toe);
    const double s10 = x0 * (std::pow(s0, -1.0 / contrast) - 1.0);
    const double m1 = y1 / std::pow(x1 / (x1 + s10), contrast);
    const double m2 = InverseQuadraticToe(m1, toe);
    const double scale = x0 * (std::pow(s0 / m2, -1.0 / contrast) - 1.0);
    // Purity and hue shift follow the 100-nit scale up to 1000 nits by HDR Purity.
    const double purityBlend =
        settings.hdrPurity * std::min(1.0, (display.peakNits - 100.0) / 900.0);
    const double constantScale = x0 * (std::pow(gray, -1.0 / contrast) - 1.0);
    return {contrast / (1.0 + display.surround * 0.05), scale,
        scale * purityBlend + constantScale * (1.0 - purityBlend), constantScale, m2, toe};
}

// Normalized so that middle gray plus the offset keeps its place.
[[nodiscard]] PreparedContrastLow PrepareContrastLow(const ContrastLow& contrast, double offset) noexcept
{
    const double minimum = std::pow(2.0, -contrast.amount);
    const double width = contrast.width / 4.0 * (contrast.width / 4.0);
    if (minimum == 1.0) return {1.0, minimum, width};
    const double gray = 0.18 + offset;
    return {InverseCubicToe(gray, minimum, width) / gray, minimum, width};
}

[[nodiscard]] PreparedContrastHigh PrepareContrastHigh(const ContrastHigh& contrast) noexcept
{
    const double power = std::pow(2.0, contrast.amount);
    const double start = 0.18 * std::pow(2.0, contrast.pivot);
    const double gain = std::pow(start, 1.0 - power) / power;
    const double end = start * std::pow(2.0, contrast.strength);
    const double offset = start - start / power;
    return {power, start, offset, gain, end, power * gain * std::pow(end, power) / end,
        gain * std::pow(end, power) + offset};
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
[[nodiscard]] Pixel FormRatios(LinearRgb sceneLinear, const LookValues& look) noexcept
{
    auto rgb = Multiply(kXyzToP3d65, Multiply(kRec709ToXyz, SanitizeScene(sceneLinear)));
    const auto& space = look.renderSpace;
    const double renderLuminance = Dot(rgb, space.weights);
    for (auto& channel : rgb)
        channel = renderLuminance * space.strength + channel * (1.0 - space.strength) + look.offset;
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

void ApplyBrilliance(Pixel& pixel, const Brilliance& brilliance) noexcept
{
    const double toneFactor = std::pow(pixel.norm / (pixel.norm + 1.0), 1.0 - brilliance.range);
    const double exponent = BrillianceExponent(brilliance, pixel.rgbHue) *
        std::pow(pixel.achromatic, 1.0 / brilliance.strength);
    pixel.norm *= std::pow(2.0, exponent * (exponent < 0.0 ? toneFactor : 1.0 - toneFactor));
}

void ApplyContrastLow(Pixel& pixel, const PreparedContrastLow& contrast) noexcept
{
    if (contrast.minimum == 1.0) return;
    pixel.norm = CubicToe(pixel.norm * contrast.scale, contrast.minimum, contrast.width);
}

void ApplyContrastHigh(Pixel& pixel, const PreparedContrastHigh& contrast) noexcept
{
    const double value = pixel.norm;
    if (value < contrast.start || contrast.power == 1.0) return;
    pixel.norm = value > contrast.end ? contrast.slope * (value - contrast.end) + contrast.endValue :
        contrast.gain * std::pow(value, contrast.power) + contrast.offset;
}

void CompressTone(Pixel& pixel, const Tonescale& tonescale) noexcept
{
    pixel.purityNorm = HyperbolicCompression(pixel.norm, tonescale.purityScale, tonescale);
    pixel.constantNorm = HyperbolicCompression(pixel.norm, tonescale.constantScale, tonescale);
    pixel.norm = HyperbolicCompression(pixel.norm, tonescale.scale, tonescale);
}

// Hue Contrast R: biased by the tonescale, limited by purity at both ends.
void ApplyHueContrast(Pixel& pixel, const HueContrast& hueContrast) noexcept
{
    double tone = 1.0 - pixel.constantNorm;
    const double achromatic = pixel.achromatic;
    double contrast = tone * (1.0 - achromatic) + achromatic * (1.0 - tone);
    contrast *= achromatic * pixel.rgbHue[0];
    tone = std::pow(tone, 1.0 / hueContrast.range);
    const double factor = hueContrast.red * (contrast - 2.0 * contrast * tone) + 1.0;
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
void ShiftHue(Pixel& pixel, const LookValues& look) noexcept
{
    const auto rgb = HueShiftOffsets(pixel, look.rgbShift, pixel.rgbShiftHue, pixel.purityNorm);
    const auto cmy = HueShiftOffsets(pixel, look.cmyShift, pixel.cmyHue, 1.0 - pixel.purityNorm);
    for (std::size_t index = 0; index < pixel.rgb.size(); ++index)
        pixel.rgb[index] += rgb[index] + cmy[index];
}

[[nodiscard]] double PurityFactor(const Pixel& pixel, const Purity& purity) noexcept
{
    const auto& hue = pixel.rgbShiftHue;
    const double achromatic = pixel.achromatic;
    const double lowPower = 1.0 + 4.0 * (1.0 - pixel.purityNorm) * (purity.low +
        purity.lowRed * hue[0] + purity.lowGreen * hue[1] + purity.lowBlue * hue[2]);
    const double highPower = (1.0 - achromatic * (purity.highRed * hue[0] +
        purity.highBlue * hue[2])) * (1.0 - purity.high * achromatic);
    const double factor = std::pow(1.0 - std::pow(pixel.purityNorm, lowPower), highPower);
    // Mid-range purity rises at the low end and falls at the high end.
    const double neutral = -2.0 * achromatic * achromatic;
    const double midLow = 1.0 + purity.midLow * std::exp(neutral / purity.midLowStrength) *
        std::pow(1.0 - pixel.constantNorm, 1.0 / purity.midLowRange);
    const double midHigh = 1.0 + purity.midHigh * std::exp(neutral / purity.midHighStrength) *
        std::pow(pixel.purityNorm, 1.0 / (4.0 * purity.midHighRange));
    return factor * midLow * midHigh;
}

// Lerps the ratios toward peak achromatic, then leaves the rendering space.
void CompressPurity(Pixel& pixel, const LookValues& look) noexcept
{
    const double factor = PurityFactor(pixel, look.purity);
    for (auto& channel : pixel.rgb) channel = channel * factor + 1.0 - factor;
    const auto& space = look.renderSpace;
    const double renderLuminance = Dot(pixel.rgb, space.weights);
    for (auto& channel : pixel.rgb)
        channel = (renderLuminance * space.strength - channel) / (space.strength - 1.0);
}

// The display gamut, with the look's creative white mixed in as the 100-nit
// tonescale rises and normalized to stay within the peak. D65 leaves only the
// gamut conversion.
[[nodiscard]] Vector ToDisplayGamut(const Vector& p3d65, const DisplayPreset& display,
    const LookValues& look, double constantNorm) noexcept
{
    auto xyz = Multiply(kP3d65ToXyz, p3d65);
    double normalization = 1.0;
    if (const auto* white = look.white; white != nullptr)
    {
        const double weight =
            look.whiteStrength * std::pow(constantNorm, 2.0 * kCreativeWhiteLimit);
        const auto adapted = Multiply(white->adaptation, xyz);
        for (std::size_t index = 0; index < xyz.size(); ++index)
            xyz[index] = adapted[index] * weight + xyz[index] * (1.0 - weight);
        const double peak = display.rec709 ? white->rec709Normalization : white->p3Normalization;
        normalization = peak * weight + 1.0 - weight;
    }
    auto rgb = Multiply(display.rec709 ? kXyzToRec709 : kXyzToP3d65, xyz);
    for (auto& channel : rgb) channel *= normalization;
    return rgb;
}

// Post Brilliance, measured in the display gamut, then Purity Softclip.
[[nodiscard]] Vector FinishPurity(Vector rgb, const Pixel& pixel, const LookValues& look) noexcept
{
    double distance = Length(ToOpponent(rgb)) / 4.0;
    distance = 1.1 * (distance * distance / (distance + 0.1));
    const Vector hue{pixel.achromatic * pixel.rgbHue[0], pixel.achromatic * pixel.rgbHue[1],
        pixel.achromatic * pixel.rgbHue[2]};
    const double gain = std::pow(2.0,
        BrillianceExponent(look.postBrilliance, hue) * distance * pixel.norm);
    for (auto& channel : rgb) channel *= gain;
    return PuritySoftclip(rgb, look.purity.softclip);
}

[[nodiscard]] bool IsValidPeak(double peakNits) noexcept
{
    return std::isfinite(peakNits) && peakNits >= kOpenDrtSdrPeakNits && peakNits <= kMaximumPeakNits;
}

}  // namespace

class OpenDrtTransform
{
public:
    // Creation has validated the look and its settings.
    OpenDrtTransform(const DisplayPreset& display, const ToneMapperParameters& parameters) noexcept :
        display_(display), look_(LookAt(parameters)),
        tonescale_(PrepareTonescale(display, SelectedOpenDrtParameters(parameters), look_.offset)),
        contrastLow_(PrepareContrastLow(look_.contrastLow, look_.offset)),
        contrastHigh_(PrepareContrastHigh(look_.contrastHigh))
    {}

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept;

private:
    DisplayPreset display_;
    LookValues look_;
    Tonescale tonescale_;
    PreparedContrastLow contrastLow_;
    PreparedContrastHigh contrastHigh_;
};

LinearRgb OpenDrtTransform::Evaluate(LinearRgb sceneLinear) const noexcept
{
    auto pixel = FormRatios(sceneLinear, look_);
    MeasureHue(pixel);
    ApplyBrilliance(pixel, look_.brilliance);
    ApplyContrastLow(pixel, contrastLow_);
    ApplyContrastHigh(pixel, contrastHigh_);
    CompressTone(pixel, tonescale_);
    ApplyHueContrast(pixel, look_.hueContrast);
    ShiftHue(pixel, look_);
    CompressPurity(pixel, look_);
    auto rgb = FinishPurity(
        ToDisplayGamut(pixel.rgb, display_, look_, pixel.constantNorm), pixel, look_);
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
