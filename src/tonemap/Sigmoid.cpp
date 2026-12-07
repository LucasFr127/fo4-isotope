// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: darktable developers
// Upstream: darktable-org/darktable@71da58bafcb96a4309f6d40055c706daf8af0560/src/iop/sigmoid.c
// Upstream: darktable-org/darktable@71da58bafcb96a4309f6d40055c706daf8af0560/src/common/custom_primaries.c
// Upstream: darktable-org/darktable@71da58bafcb96a4309f6d40055c706daf8af0560/src/common/colorspaces.c
// Modified by FO4Isotope on 2026-12-06 and 2026-12-07: a C++ adaptation of the sigmoid
// module's curve fit, primaries matrices and per-pixel path for linear Rec.709 input in
// darktable's default linear Rec.2020 working space, which also serves as the base
// primaries, at upstream's defaults for every parameter it does not expose. The curve
// fit, _compute_curve, and the primaries matrices run in float as upstream computes
// them, except that the 3x3 inverse is the plain adjugate, whose determinant can round
// one ulp apart from upstream's; the per-channel and RGB-ratio paths run in double.
// "Follow output peak" scales the target white by the display's headroom over
// darktable's 203-nit reference white, and the result returns in absolute nits. The
// base-primaries choice, the target white control, GUI and OpenCL kernel are omitted,
// and the presets' values are looks in HdrSettings.hpp; the shaders evaluate the same
// constants through shaders/tonemap/Sigmoid.hlsli.
// The CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Sigmoid.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <new>

namespace fo4hdr {
namespace {

using Rgb = std::array<double, 3>;
using Matrix3 = std::array<std::array<float, 3>, 3>;
using Xy = std::array<float, 2>;

// MIDDLE_GREY, the gray the curve keeps.
constexpr float kMiddleGrey{0.1845F};
// The slider's 1600%, where _pipe_data caps the target white.
constexpr float kMaximumWhiteTarget{16.0F};
constexpr double kMaximumSceneValue{65504.0};
// DT_ONE_THIRD, the float nearest to 1/3, and the RGB-ratio path's float epsilon.
constexpr double kOneThird{static_cast<double>(0x1.555556p-2F)};
constexpr double kEpsilon{static_cast<double>(1e-6F)};
// M_PI_F, for deg2radf.
constexpr float kPi{3.14159265358979323846F};

// --- darktable's linear Rec.2020 profile -------------------------------------------------

using DoubleMatrix3 = std::array<std::array<double, 3>, 3>;

[[nodiscard]] constexpr DoubleMatrix3 Multiply(const DoubleMatrix3& a, const DoubleMatrix3& b) noexcept
{
    DoubleMatrix3 result{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t column = 0; column < 3; ++column)
            result[row][column] =
                a[row][0] * b[0][column] + a[row][1] * b[1][column] + a[row][2] * b[2][column];
    return result;
}

[[nodiscard]] constexpr DoubleMatrix3 Inverse(const DoubleMatrix3& a) noexcept
{
    const double c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    const double c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    const double c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    const double inverseDeterminant = 1.0 / (a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02);
    return {{{c00 * inverseDeterminant, (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * inverseDeterminant,
                 (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * inverseDeterminant},
        {c01 * inverseDeterminant, (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * inverseDeterminant,
            (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * inverseDeterminant},
        {c02 * inverseDeterminant, (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * inverseDeterminant,
            (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * inverseDeterminant}}};
}

[[nodiscard]] constexpr std::array<double, 3> Apply(const DoubleMatrix3& m, const std::array<double, 3>& v) noexcept
{
    return {m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2], m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
        m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]};
}

// The base primaries as darktable reads its built-in linear Rec.2020 profile, which
// LittleCMS builds from the Rec.2020 primaries at darktable's D65 (0.31271, 0.32902)
// and stores Bradford-adapted to the D50 connection space, with D50 as its white.
struct BaseProfile
{
    std::array<Xy, 3> primaries;
    Xy whitepoint;
    // XYZ to RGB, transposed as darktable stores it.
    Matrix3 matrixOutTransposed;
};

[[nodiscard]] constexpr DoubleMatrix3 Rec2020ColorantsAtD50() noexcept
{
    constexpr double whiteX{0.31271};
    constexpr double whiteY{0.32902};
    constexpr std::array<std::array<double, 2>, 3> primaries{{{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}}};
    DoubleMatrix3 chromaticities{};
    for (std::size_t c = 0; c < 3; ++c)
    {
        chromaticities[0][c] = primaries[c][0];
        chromaticities[1][c] = primaries[c][1];
        chromaticities[2][c] = 1.0 - primaries[c][0] - primaries[c][1];
    }
    const std::array<double, 3> white{whiteX / whiteY, 1.0, (1.0 - whiteX - whiteY) / whiteY};
    const auto scale = Apply(Inverse(chromaticities), white);
    DoubleMatrix3 colorants{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t c = 0; c < 3; ++c) colorants[row][c] = scale[c] * chromaticities[row][c];
    constexpr DoubleMatrix3 bradford{{{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
    constexpr std::array<double, 3> d50{0.9642, 1.0, 0.8249};
    const auto source = Apply(bradford, white);
    const auto destination = Apply(bradford, d50);
    const DoubleMatrix3 cone{{{destination[0] / source[0], 0.0, 0.0}, {0.0, destination[1] / source[1], 0.0},
        {0.0, 0.0, destination[2] / source[2]}}};
    return Multiply(Multiply(Inverse(bradford), Multiply(cone, bradford)), colorants);
}

[[nodiscard]] constexpr Xy ChromaticityOf(const std::array<float, 3>& xyz) noexcept
{
    const float sum = xyz[0] + xyz[1] + xyz[2];
    return {xyz[0] / sum, xyz[1] / sum};
}

// --- float matrix helpers, as darktable stores its padded matrices -------------------------

[[nodiscard]] constexpr Matrix3 Transpose(const Matrix3& m) noexcept
{
    return {{{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}}};
}

// The 3x3 inverse by the adjugate, the determinant expanded along the first row;
// false, leaving inverse untouched, when the determinant is below upstream's 1e-7 or
// NaN, which upstream would invert.
[[nodiscard]] constexpr bool Invert(const Matrix3& a, Matrix3& inverse) noexcept
{
    const float c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    const float c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    const float c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    const float determinant = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    if (!(determinant >= 1e-7F || determinant <= -1e-7F)) return false;
    const float inverseDeterminant = 1.0F / determinant;
    inverse = {{{c00 * inverseDeterminant, (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * inverseDeterminant,
                    (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * inverseDeterminant},
        {c01 * inverseDeterminant, (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * inverseDeterminant,
            (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * inverseDeterminant},
        {c02 * inverseDeterminant, (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * inverseDeterminant,
            (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * inverseDeterminant}}};
    return true;
}

[[nodiscard]] constexpr Matrix3 Multiply(const Matrix3& a, const Matrix3& b) noexcept
{
    Matrix3 result{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t column = 0; column < 3; ++column)
            result[row][column] =
                a[row][0] * b[0][column] + a[row][1] * b[1][column] + a[row][2] * b[2][column];
    return result;
}

// dt_apply_transposed_color_matrix: the column vector times a transposed matrix.
template <class Value>
[[nodiscard]] constexpr std::array<Value, 3> ApplyTransposed(
    const Matrix3& transposed, const std::array<Value, 3>& in) noexcept
{
    std::array<Value, 3> out{};
    for (std::size_t r = 0; r < 3; ++r)
        out[r] = static_cast<Value>(transposed[0][r]) * in[0] + static_cast<Value>(transposed[1][r]) * in[1] +
            static_cast<Value>(transposed[2][r]) * in[2];
    return out;
}

[[nodiscard]] constexpr BaseProfile MakeRec2020BaseProfile() noexcept
{
    const auto colorants = Rec2020ColorantsAtD50();
    Matrix3 matrixIn{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t c = 0; c < 3; ++c) matrixIn[row][c] = static_cast<float>(colorants[row][c]);
    BaseProfile profile{};
    for (std::size_t c = 0; c < 3; ++c)
        profile.primaries[c] = ChromaticityOf({matrixIn[0][c], matrixIn[1][c], matrixIn[2][c]});
    profile.whitepoint = ChromaticityOf({0.9642F, 1.0F, 0.8249F});
    Matrix3 matrixOut{};
    (void)Invert(matrixIn, matrixOut);
    profile.matrixOutTransposed = Transpose(matrixOut);
    return profile;
}

constexpr BaseProfile kRec2020Base{MakeRec2020BaseProfile()};

// --- custom_primaries.c --------------------------------------------------------------------

struct Segment
{
    Xy from;
    Xy to;
};

[[nodiscard]] Xy Difference(const Xy& a, const Xy& b) noexcept
{
    return {a[0] - b[0], a[1] - b[1]};
}

// determinant(u.x, v.x, u.y, v.y), in upstream's operation order.
[[nodiscard]] float Determinant(const Xy& u, const Xy& v) noexcept
{
    return u[0] * v[1] - v[0] * u[1];
}

// _intersect_line_segments: how far along the ray the edge's line lies, in units of
// the ray's length; FLT_MAX when parallel or behind.
[[nodiscard]] float IntersectLineSegments(const Segment& ray, const Segment& edge) noexcept
{
    const Xy edgeDirection = Difference(edge.from, edge.to);
    const float denominator = Determinant(Difference(ray.from, ray.to), edgeDirection);
    if (denominator == 0.0F) return FLT_MAX;
    const float t = Determinant(Difference(ray.from, edge.from), edgeDirection) / denominator;
    return t >= 0.0F ? t : FLT_MAX;
}

// _find_distance_to_edge from the white point along a unit direction.
[[nodiscard]] float DistanceToEdge(const BaseProfile& profile, const Xy& direction) noexcept
{
    const Xy& white = profile.whitepoint;
    const Segment ray{white, {white[0] + direction[0], white[1] + direction[1]}};
    float distanceToEdge = FLT_MAX;
    for (std::size_t i = 0; i < 3; ++i)
        distanceToEdge = std::min(
            distanceToEdge, IntersectLineSegments(ray, {profile.primaries[i], profile.primaries[(i + 1) % 3]}));
    return distanceToEdge;
}

struct PrimaryShift
{
    float scaling;
    float rotation;
};

// dt_rotate_and_scale_primary: the primary turned about the white point and moved to
// scaling times the distance to the gamut's edge in its new direction.
[[nodiscard]] Xy RotateAndScalePrimary(const BaseProfile& profile, const Xy& primary, PrimaryShift shift) noexcept
{
    const float dx = primary[0] - profile.whitepoint[0];
    const float dy = primary[1] - profile.whitepoint[1];
    const float angle = std::atan2(dy, dx) + shift.rotation;
    const Xy direction{std::cos(angle), std::sin(angle)};
    const float distanceToEdge = DistanceToEdge(profile, direction);
    return {shift.scaling * distanceToEdge * direction[0] + profile.whitepoint[0],
        shift.scaling * distanceToEdge * direction[1] + profile.whitepoint[1]};
}

// --- colorspaces.c -------------------------------------------------------------------------

[[nodiscard]] float SanitizeY(float y) noexcept
{
    if (y < FLT_EPSILON && y >= 0.0F) return FLT_EPSILON;
    if (y < 0.0F && y > -FLT_EPSILON) return -FLT_EPSILON;
    return y;
}

// dt_make_transposed_matrices_from_primaries_and_whitepoint: RGB to XYZ for these
// primaries and white, transposed. A singular set of primaries gives zeros.
[[nodiscard]] Matrix3 TransposedRgbToXyz(const std::array<Xy, 3>& primaries, const Xy& whitepoint) noexcept
{
    Matrix3 primariesMatrix{};
    for (std::size_t i = 0; i < 3; ++i)
    {
        const float y = SanitizeY(primaries[i][1]);
        primariesMatrix[i] = {primaries[i][0] / y, 1.0F, (1.0F - primaries[i][0] - y) / y};
    }
    Matrix3 primariesInverse{};
    (void)Invert(primariesMatrix, primariesInverse);
    const float y = SanitizeY(whitepoint[1]);
    const std::array<float, 3> xyzWhite{whitepoint[0] / y, 1.0F, (1.0F - whitepoint[0] - y) / y};
    const auto scale = ApplyTransposed(primariesInverse, xyzWhite);
    Matrix3 transposed{};
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j) transposed[i][j] = scale[i] * primariesMatrix[i][j];
    return transposed;
}

// --- sigmoid.c -----------------------------------------------------------------------------

// _calculate_adjusted_primaries with the base primaries the working space: the inset
// and rotated primaries before the curve and, after it, the inverse of the primaries
// rotated and inset by (1 - purity) of the attenuation. Both transposed.
struct AdjustedPrimaries
{
    Matrix3 baseToRendering;
    Matrix3 renderingToBase;
};

[[nodiscard]] std::optional<AdjustedPrimaries> AdjustPrimaries(const SigmoidParameters& parameters) noexcept
{
    std::array<Xy, 3> inset{};
    std::array<Xy, 3> outset{};
    const auto purity = static_cast<float>(parameters.recoverPurityPercent / 100.0);
    for (std::size_t i = 0; i < 3; ++i)
    {
        const auto attenuation = static_cast<float>(parameters.attenuationPercent[i] / 100.0);
        // deg2radf
        const auto rotation = static_cast<float>(parameters.rotationDegrees[i]) * kPi / 180.0F;
        const auto& primary = kRec2020Base.primaries[i];
        inset[i] = RotateAndScalePrimary(kRec2020Base, primary, {1.0F - attenuation, rotation});
        outset[i] = RotateAndScalePrimary(kRec2020Base, primary, {1.0F - purity * attenuation, rotation});
    }
    AdjustedPrimaries adjusted{};
    adjusted.baseToRendering =
        Multiply(TransposedRgbToXyz(inset, kRec2020Base.whitepoint), kRec2020Base.matrixOutTransposed);
    const auto outsetToBase =
        Multiply(TransposedRgbToXyz(outset, kRec2020Base.whitepoint), kRec2020Base.matrixOutTransposed);
    if (!Invert(outsetToBase, adjusted.renderingToBase)) return std::nullopt;
    return adjusted;
}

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

// commit_params and, past a headroom of 1, _pipe_data's refit at the target white
// times the headroom, capped at 16.
[[nodiscard]] Curve Fit(const SigmoidParameters& parameters, float headroom) noexcept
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

[[nodiscard]] float HuePreservation(const SigmoidParameters& parameters) noexcept
{
    return std::fmin(std::fmax(0.01F * static_cast<float>(parameters.preserveHuePercent), 0.0F), 1.0F);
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

// process_loglogistic_per_channel: the curve on each channel of the inset primaries,
// hue restored, then back through the outset.
[[nodiscard]] Rgb ProcessPerChannel(
    const Rgb& in, const Curve& curve, double huePreservation, const AdjustedPrimaries& primaries) noexcept
{
    const auto rendering = ApplyTransposed(primaries.baseToRendering, DesaturateNegativeValues(in));
    Rgb perChannel{};
    for (std::size_t c = 0; c < perChannel.size(); ++c) perChannel[c] = Sigmoid(rendering[c], curve);
    return ApplyTransposed(primaries.renderingToBase,
        PreserveHueAndEnergy(rendering, perChannel, PixelChannelOrder(rendering), huePreservation));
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

// dt_ioppr_profile_headroom: the peak over the 203-nit reference white, in float.
[[nodiscard]] float HeadroomAt(double displayPeakNits) noexcept
{
    return std::fmax(1.0F, static_cast<float>(displayPeakNits) / static_cast<float>(kSceneReferenceWhiteNits));
}

[[nodiscard]] std::array<float, 4> Row(const Matrix3& transposed, std::size_t row) noexcept
{
    return {transposed[0][row], transposed[1][row], transposed[2][row], 0.0F};
}

[[nodiscard]] std::optional<SigmoidShaderConstants> ShaderConstants(
    const SigmoidParameters& parameters, float headroom) noexcept
{
    const auto primaries = AdjustPrimaries(parameters);
    if (!primaries) return std::nullopt;
    const auto curve = Fit(parameters, headroom);
    SigmoidShaderConstants constants{
        .curve0 = {curve.whiteTarget, curve.blackTarget, curve.paperExposure, curve.filmFog},
        .curve1 = {curve.filmPower, curve.paperPower, HuePreservation(parameters),
            parameters.colorProcessing == SigmoidColorProcessing::rgbRatio ? 1.0F : 0.0F}};
    for (std::size_t row = 0; row < 3; ++row)
    {
        constants.baseToRendering[row] = Row(primaries->baseToRendering, row);
        constants.renderingToBase[row] = Row(primaries->renderingToBase, row);
    }
    return constants;
}

}  // namespace

class SigmoidTransform
{
public:
    // Creation has validated the settings. A headroom of 1 is upstream's SDR output.
    SigmoidTransform(const SigmoidParameters& parameters, float headroom, const AdjustedPrimaries& primaries) noexcept :
        rgbRatio_(parameters.colorProcessing == SigmoidColorProcessing::rgbRatio),
        huePreservation_(HuePreservation(parameters)), curve_(Fit(parameters, headroom)), primaries_(primaries)
    {}

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const auto working = ConvertBt709ToBt2020(Sanitize(sceneLinear));
        const Rgb in{working.red, working.green, working.blue};
        const auto out =
            rgbRatio_ ? ProcessRgbRatio(in, curve_) : ProcessPerChannel(in, curve_, huePreservation_, primaries_);
        return {out[0] * kSceneReferenceWhiteNits, out[1] * kSceneReferenceWhiteNits,
            out[2] * kSceneReferenceWhiteNits};
    }

private:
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
    AdjustedPrimaries primaries_;
};

void SigmoidTransformDeleter::operator()(const SigmoidTransform* transform) const noexcept
{
    delete transform;
}

namespace {

[[nodiscard]] SigmoidTransformHandle CreateAt(const ToneMapperParameters& parameters, float headroom) noexcept
{
    const auto& selected = SelectedSigmoidParameters(parameters);
    const auto primaries = AdjustPrimaries(selected);
    if (!primaries) return {};
    return SigmoidTransformHandle(new (std::nothrow) SigmoidTransform(selected, headroom, *primaries));
}

}  // namespace

SigmoidTransformHandle CreateSigmoidTransform(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) ||
        !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return {};
    return CreateAt(parameters, HeadroomAt(displayPeakNits));
}

SigmoidTransformHandle CreateSdrSigmoidTransform(const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return {};
    return CreateAt(parameters, 1.0F);
}

LinearRgb EvaluateSigmoidNits(const SigmoidTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

std::optional<SigmoidShaderConstants> ComputeSigmoidShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) ||
        !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return std::nullopt;
    return ShaderConstants(SelectedSigmoidParameters(parameters), HeadroomAt(displayPeakNits));
}

std::optional<SigmoidShaderConstants> ComputeSdrSigmoidShaderConstants(
    const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::sigmoid, parameters)) return std::nullopt;
    return ShaderConstants(SelectedSigmoidParameters(parameters), 1.0F);
}

}  // namespace fo4hdr
