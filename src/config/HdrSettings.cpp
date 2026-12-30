// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>
#include <utility>

namespace fo4hdr {
namespace {
namespace detail {

std::size_t Utf8SequenceLength(unsigned char lead) noexcept
{
    if (lead >= 0xC2U && lead <= 0xDFU) return 2;
    if (lead >= 0xE0U && lead <= 0xEFU) return 3;
    if (lead >= 0xF0U && lead <= 0xF4U) return 4;
    return 0;
}

bool ValidUtf8Second(unsigned char lead, unsigned char second) noexcept
{
    unsigned char minimum = 0x80U;
    unsigned char maximum = 0xBFU;
    switch (lead)
    {
    case 0xE0U: minimum = 0xA0U; break;
    case 0xEDU: maximum = 0x9FU; break;
    case 0xF0U: minimum = 0x90U; break;
    case 0xF4U: maximum = 0x8FU; break;
    default: break;
    }
    return second >= minimum && second <= maximum;
}

std::size_t ValidUtf8Prefix(std::string_view text) noexcept
{
    const auto lead = static_cast<unsigned char>(text.front());
    const auto length = Utf8SequenceLength(lead);
    if (length == 0 || length > text.size()) return 0;
    if (!ValidUtf8Second(lead, static_cast<unsigned char>(text[1]))) return 0;
    const auto tail = text.substr(2, length - 2);
    if (!std::ranges::all_of(tail, [](unsigned char byte) {
            return (byte & 0xC0U) == 0x80U;
        })) return 0;
    return length;
}

char NormalizeGradeAscii(unsigned char byte) noexcept
{
    if (byte < 0x20U || byte == 0x7FU) return '\0';
    if (byte == '\\') return '/';
    if (byte >= 'A' && byte <= 'Z') return static_cast<char>(byte - 'A' + 'a');
    return static_cast<char>(byte);
}

bool ValidGradePathBounds(std::string_view path) noexcept
{
    return !path.empty() && path.size() <= kMaximumLutGradePathLength;
}

bool ValidGradePlugin(std::string_view plugin) noexcept
{
    if (plugin.empty()) return false;
    if (plugin.back() == ' ' || plugin.back() == '.') return false;
    constexpr std::array extensions{std::string_view{".esm"},
        std::string_view{".esp"}, std::string_view{".esl"}};
    if (!std::ranges::any_of(extensions, [plugin](auto extension) {
            return plugin.ends_with(extension);
        })) return false;
    return plugin.find_first_of("<>:\"/\\|?*") == std::string_view::npos;
}

bool ValidGradeFormId(std::string_view value) noexcept
{
    constexpr std::string_view digits{"0123456789abcdef"};
    return value.find_first_not_of(digits) == std::string_view::npos &&
        value.find_first_not_of('0') != std::string_view::npos;
}

}  // namespace detail
}  // namespace

[[nodiscard]] bool NormalizeLutGradePath(
    std::string_view path,
    std::array<char, kMaximumLutGradePathLength + 1>& normalized) noexcept
{
    normalized.fill('\0');
    if (!detail::ValidGradePathBounds(path)) return false;
    for (std::size_t index = 0; index < path.size();)
    {
        const auto byte = static_cast<unsigned char>(path[index]);
        if (byte <= 0x7FU)
        {
            const auto character = detail::NormalizeGradeAscii(byte);
            if (character == '\0') return false;
            normalized[index++] = character;
            continue;
        }
        const auto length = detail::ValidUtf8Prefix(path.substr(index));
        if (length == 0) return false;
        std::copy_n(path.data() + index, length, normalized.data() + index);
        index += length;
    }
    return true;
}

[[nodiscard]] bool NormalizeImageSpaceGradeKey(
    std::string_view key,
    std::array<char, kMaximumLutGradePathLength + 1>& normalized) noexcept
{
    if (!NormalizeLutGradePath(key, normalized) || key.size() < 12) return false;
    const std::string_view value(normalized.data(), key.size());
    const auto separator = value.size() - 7;
    if (value[separator] != '|') return false;
    return detail::ValidGradePlugin(value.substr(0, separator)) &&
        detail::ValidGradeFormId(value.substr(separator + 1));
}

namespace {

using Matrix3 = std::array<double, 9>;

constexpr Matrix3 kBt709ToXyz{
    0.4123907992659595, 0.35758433938387796, 0.1804807884018343,
    0.21263900587151036, 0.7151686787677559, 0.07219231536073371,
    0.01933081871559185, 0.11919477979462599, 0.9505321522496607};
constexpr Matrix3 kXyzToBt709{
    3.2409699419045226, -1.537383177570094, -0.4986107602930034,
    -0.9692436362808796, 1.8759675015077202, 0.04155505740717559,
    0.05563007969699366, -0.20397695888897652, 1.0569715142428786};
// CAT16 (Li et al. 2017, CAM16's chromatic adaptation) and its inverse. It keeps the
// luminance of saturated colors closer than Bradford: at Temperature +100 pure blue
// keeps 1.04 of its luminance where Bradford would keep 0.71.
constexpr Matrix3 kCat16{
    0.401288, 0.650173, -0.051461,
    -0.250268, 1.204414, 0.045854,
    -0.002079, 0.048952, 0.953127};
constexpr Matrix3 kCat16Inverse{
    1.8620678550872327, -1.0112546305316843, 0.14918677544445175,
    0.38752654323613711, 0.62144744193147528, -0.0089739851676125196,
    -0.015841498849333856, -0.034122938028515563, 1.0499644368778493};
constexpr std::array<double, 3> kD65Xyz{
    0.9504559270516716, 1.0, 1.0890577507598784};
constexpr std::array<double, 2> kD65Xy{0.3127, 0.3290};
constexpr double kD65Kelvin{6504.0};
// Tint's offset from the daylight locus in CIE 1960 uv per unit, the tint scale of
// Blender and Adobe's DNG SDK: +-1/30 at +-100.
constexpr double kTintDuvPerUnit{1.0 / 3000.0};

[[nodiscard]] constexpr Matrix3 Multiply(
    const Matrix3& left,
    const Matrix3& right) noexcept
{
    Matrix3 result{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t column = 0; column < 3; ++column)
            for (std::size_t inner = 0; inner < 3; ++inner)
                result[row * 3 + column] +=
                    left[row * 3 + inner] * right[inner * 3 + column];
    return result;
}

[[nodiscard]] constexpr std::array<double, 3> Multiply(
    const Matrix3& matrix,
    const std::array<double, 3>& vector) noexcept
{
    return {
        matrix[0] * vector[0] + matrix[1] * vector[1] +
            matrix[2] * vector[2],
        matrix[3] * vector[0] + matrix[4] * vector[1] +
            matrix[5] * vector[2],
        matrix[6] * vector[0] + matrix[7] * vector[1] +
            matrix[8] * vector[2]};
}

[[nodiscard]] constexpr bool InRange(
    double value,
    double minimum,
    double maximum) noexcept
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

// Grade Luminance and Color and both Fallback Grade amounts share one range.
[[nodiscard]] constexpr bool InGradingRange(double percent) noexcept
{
    return InRange(percent, kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent);
}

// The CIE daylight locus (CIE 15), valid from 4000 to 25000 K.
[[nodiscard]] std::array<double, 2> DaylightXy(double kelvin) noexcept
{
    const auto inverse = 1.0 / kelvin;
    const auto x = kelvin <= 7000.0 ?
        ((-4.6070e9 * inverse + 2.9678e6) * inverse + 0.09911e3) * inverse + 0.244063 :
        ((-2.0064e9 * inverse + 1.9018e6) * inverse + 0.24748e3) * inverse + 0.237040;
    return {x, -3.0 * x * x + 2.870 * x - 0.275};
}

[[nodiscard]] std::array<double, 2> UvFromXy(const std::array<double, 2>& xy) noexcept
{
    const auto denominator = -2.0 * xy[0] + 12.0 * xy[1] + 3.0;
    return {4.0 * xy[0] / denominator, 6.0 * xy[1] / denominator};
}

[[nodiscard]] std::array<double, 2> XyFromUv(const std::array<double, 2>& uv) noexcept
{
    const auto denominator = 2.0 * uv[0] - 8.0 * uv[1] + 4.0;
    return {3.0 * uv[0] / denominator, 2.0 * uv[1] / denominator};
}

[[nodiscard]] std::array<double, 3> XyzFromXy(const std::array<double, 2>& xy) noexcept
{
    return {xy[0] / xy[1], 1.0, (1.0 - xy[0] - xy[1]) / xy[1]};
}

// Krystek's (1985) Planckian locus in CIE 1960 uv: each coordinate is the ratio
// (a0 + a1 T + a2 T^2) / (1 + b1 T + b2 T^2) of temperature T.
constexpr std::array<double, 5> kKrystekU{
    0.860117757, 1.54118254e-4, 1.28641212e-7, 8.42420235e-4, 7.08145163e-7};
constexpr std::array<double, 5> kKrystekV{
    0.317398726, 4.22806245e-5, 4.20481691e-8, -2.89741816e-5, 1.61456053e-7};

[[nodiscard]] double KrystekRatio(double kelvin, const std::array<double, 5>& c) noexcept
{
    return (c[0] + (c[1] + c[2] * kelvin) * kelvin) / (1.0 + (c[3] + c[4] * kelvin) * kelvin);
}

// The ratio's rate of change with temperature.
[[nodiscard]] double KrystekSlope(double kelvin, const std::array<double, 5>& c) noexcept
{
    const auto numerator = c[0] + (c[1] + c[2] * kelvin) * kelvin;
    const auto denominator = 1.0 + (c[3] + c[4] * kelvin) * kelvin;
    const auto numeratorSlope = c[1] + 2.0 * c[2] * kelvin;
    const auto denominatorSlope = c[3] + 2.0 * c[4] * kelvin;
    return (numeratorSlope * denominator - numerator * denominatorSlope) /
        (denominator * denominator);
}

// The unit normal of the Planckian locus in CIE 1960 uv, its isotherm, pointing to
// the green side, where Duv is positive.
[[nodiscard]] std::array<double, 2> IsothermNormal(double kelvin) noexcept
{
    const auto uSlope = KrystekSlope(kelvin, kKrystekU);
    const auto vSlope = KrystekSlope(kelvin, kKrystekV);
    const auto length = std::hypot(uSlope, vSlope);
    return {vSlope / length, -uSlope / length};
}

// CIE 224:2017's reference illuminant: Planckian up to 4000 K, daylight from 5000 K and
// between them a mix of the two at equal luminance, so no step parts the two loci.
[[nodiscard]] std::array<double, 2> ReferenceIlluminantXy(double kelvin) noexcept
{
    const auto mix = std::clamp((kelvin - 4000.0) / 1000.0, 0.0, 1.0);
    const auto planckian =
        XyzFromXy(XyFromUv({KrystekRatio(kelvin, kKrystekU), KrystekRatio(kelvin, kKrystekV)}));
    const auto daylight = XyzFromXy(DaylightXy(kelvin));
    const auto x = std::lerp(planckian[0], daylight[0], mix);
    const auto z = std::lerp(planckian[2], daylight[2], mix);
    return {x / (x + 1.0 + z), 1.0 / (x + 1.0 + z)};
}

// The white at a point of a locus, shifted by what takes the locus's own D65 point to D65,
// then moved duv along the isotherm, positive toward green, which leaves the temperature
// alone.
[[nodiscard]] std::array<double, 3> LocusWhiteXyz(const std::array<double, 2>& point,
    const std::array<double, 2>& d65Point, double kelvin, double duv) noexcept
{
    const auto uv = UvFromXy(
        {kD65Xy[0] + point[0] - d65Point[0], kD65Xy[1] + point[1] - d65Point[1]});
    const auto normal = IsothermNormal(kelvin);
    return XyzFromXy(XyFromUv({uv[0] + duv * normal[0], uv[1] + duv * normal[1]}));
}

[[nodiscard]] bool LightNeutral(const HdrSettings& settings) noexcept
{
    return settings.lightTemperatureKelvin == kDefaultLightTemperatureKelvin &&
        settings.lightTint == 0.0;
}

// The gains that make the light neutral. The game multiplies a surface by its light per BT.709
// channel, so dividing by the light's color gives every surface its own color back, where an
// adaptation in cone space would only come close. A gain stops at 20, since the warmest lights
// have almost no blue in BT.709, or less than none.
[[nodiscard]] std::array<double, 3> LightGains(const HdrSettings& settings) noexcept
{
    constexpr double maximumGain{20.0};
    if (LightNeutral(settings)) return {1.0, 1.0, 1.0};
    const auto kelvin = settings.lightTemperatureKelvin;
    auto gains = Multiply(kXyzToBt709, LocusWhiteXyz(ReferenceIlluminantXy(kelvin),
        ReferenceIlluminantXy(kDefaultLightTemperatureKelvin), kelvin,
        settings.lightTint * kTintDuvPerUnit));
    for (auto& gain : gains) gain = 1.0 / std::max(gain, 1.0 / maximumGain);
    return gains;
}

struct WhiteShift
{
    double temperature;
    double tint;
};

// The white Temperature and Tint adapt D65 to. Temperature moves along the daylight locus
// evenly in mired, to 4000 K at +100 and 10000 K at -100, with its 6504 K point on D65, which
// keeps 0 exact. Tint is positive toward magenta.
[[nodiscard]] std::array<double, 3> AdaptedWhiteXyz(const WhiteShift& shift) noexcept
{
    constexpr double d65Mired = 1.0e6 / kD65Kelvin;
    const auto endMired = 1.0e6 / (shift.temperature >= 0.0 ? 4000.0 : 10000.0);
    const auto kelvin =
        1.0e6 / std::lerp(d65Mired, endMired, std::abs(shift.temperature) / 100.0);
    return LocusWhiteXyz(DaylightXy(kelvin), DaylightXy(kD65Kelvin), kelvin,
        -shift.tint * kTintDuvPerUnit);
}

// A von Kries adaptation in CAT16 cone space from D65 to the adapted white, both at
// luminance 1, as one BT.709 matrix. It changes the white point, never applying
// independent RGB gains.
[[nodiscard]] Matrix3 BuildColorAdaptationMatrix(const WhiteShift& shift) noexcept
{
    if (shift.temperature == 0.0 && shift.tint == 0.0)
        return {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};

    const auto sourceCone = Multiply(kCat16, kD65Xyz);
    const auto targetCone = Multiply(kCat16, AdaptedWhiteXyz(shift));
    Matrix3 coneScale{
        targetCone[0] / sourceCone[0], 0.0, 0.0,
        0.0, targetCone[1] / sourceCone[1], 0.0,
        0.0, 0.0, targetCone[2] / sourceCone[2]};
    const auto adaptation = Multiply(
        kCat16Inverse,
        Multiply(coneScale, kCat16));
    return Multiply(kXyzToBt709, Multiply(adaptation, kBt709ToXyz));
}

// White Balance as one matrix: the light's gains, then Temperature and Tint.
[[nodiscard]] Matrix3 BuildWhiteBalanceMatrix(const HdrSettings& settings) noexcept
{
    auto matrix = BuildColorAdaptationMatrix({settings.temperature, settings.tint});
    const auto gains = LightGains(settings);
    for (std::size_t entry = 0; entry < matrix.size(); ++entry) matrix[entry] *= gains[entry % 3];
    return matrix;
}

// The image controls' BT.709 luminance weights, as the shaders use them.
constexpr std::array<double, 3> kImageLuma{0.212500006, 0.715399981, 0.0720999986};

// Which channel takes the full and which the partial saturation in each 60-degree
// sextant of the hsv_to_rgb in utility-dctls' LGGO Temperature Tint, reimplemented from
// thatcherfreeman/utility-dctls@e78315c3600e23409f0f0cd7e1212af73323cbcb/Effects/LGGO Temperature Tint.dctl.
constexpr std::array<std::array<std::size_t, 2>, 6> kHueSextants{
    {{0, 1}, {1, 0}, {1, 2}, {2, 1}, {2, 0}, {0, 2}}};

// LGGO's hue-to-gain helper: an HSV color at value 1, divided by its luminance so a
// gray keeps its level. 0% is the exact identity.
[[nodiscard]] std::array<double, 3> SplitToneGain(
    double hueDegrees, double strengthPercent) noexcept
{
    if (!(strengthPercent > 0.0)) return {1.0, 1.0, 1.0};
    const double saturation = kSplitToneSaturationAt100 * strengthPercent / 100.0;
    const double hue = std::fmod(std::fmod(hueDegrees, 360.0) + 360.0, 360.0);
    const auto sextant = std::min(static_cast<std::size_t>(hue / 60.0), std::size_t{5});
    std::array<double, 3> gain{1.0 - saturation, 1.0 - saturation, 1.0 - saturation};
    gain[kHueSextants[sextant][0]] += saturation;
    gain[kHueSextants[sextant][1]] +=
        saturation * (1.0 - std::abs(std::fmod(hue / 60.0, 2.0) - 1.0));
    const double luminance =
        gain[0] * kImageLuma[0] + gain[1] * kImageLuma[1] + gain[2] * kImageLuma[2];
    for (auto& channel : gain) channel /= luminance;
    return gain;
}

// Amount 0% removes every tint, as three strengths of 0% do.
[[nodiscard]] bool SplitToneNeutral(const SplitToneSettings& split) noexcept
{
    return split.amountPercent == 0.0 || std::ranges::all_of(split.tints,
        [](const SplitToneTintSettings& tint) { return tint.strengthPercent == 0.0; });
}

// The tints as Amount applies them. Below 0 the shadows and the highlights trade hue and
// strength, while each Range stays with its tone.
[[nodiscard]] std::array<SplitToneTintSettings, kSplitToneTintCount> AppliedTints(
    const SplitToneSettings& split) noexcept
{
    auto tints = split.tints;
    if (split.amountPercent < 0.0)
    {
        std::swap(tints[0].hueDegrees, tints[2].hueDegrees);
        std::swap(tints[0].strengthPercent, tints[2].strengthPercent);
    }
    for (auto& tint : tints) tint.strengthPercent *= std::abs(split.amountPercent) / 100.0;
    return tints;
}

[[nodiscard]] std::array<double, 3> TintGain(const SplitToneTintSettings& tint, bool colorize) noexcept
{
    if (!colorize) return SplitToneGain(tint.hueDegrees, tint.strengthPercent);
    auto gain = SplitToneGain(tint.hueDegrees, 100.0);
    for (auto& channel : gain) channel *= tint.strengthPercent / 100.0;
    return gain;
}

void DeriveSplitTone(const SplitToneSettings& split, HdrSettingsMath& result) noexcept
{
    // The midtone tint covers half the crossover to each side, and never less than half a
    // stop, where it would draw an outline instead of a tone.
    constexpr double minimumMidtoneReach{0.5};
    const auto tints = AppliedTints(split);
    const auto crossover = 4.0 * std::exp2(split.smoothnessPercent / 50.0 - 1.0);
    result.splitTonePivot = 0.18 * std::exp2(2.0 * split.balance / 100.0);
    result.splitTonePreserveLuminance = split.preserveLuminance;
    result.splitToneFades = {0.5 + tints[0].rangeEv / crossover,
        1.0 / std::max(crossover / 2.0 + tints[1].rangeEv, minimumMidtoneReach),
        0.5 + tints[2].rangeEv / crossover, 1.0 / crossover};
    // Colorize without a tint would hold gains of 0, which are not the neutral ones.
    if (SplitToneNeutral(split)) return;
    result.splitToneColorize = split.colorize;
    result.splitToneShadowGain = TintGain(tints[0], split.colorize);
    result.splitToneMidtoneGain = TintGain(tints[1], split.colorize);
    result.splitToneHighlightGain = TintGain(tints[2], split.colorize);
}

void DeriveColorControls(const HdrSettings& settings, HdrSettingsMath& result) noexcept
{
    result.saturationMethod = settings.saturationMethod;
    result.colorBoost = settings.colorBoostPercent / 100.0;
    result.filmSaturation = settings.filmSaturationPercent / 100.0;
    result.neonColors = settings.neonColorsPercent / 100.0;
    result.densityExponent = 1.0 + settings.densityPercent / 100.0;
    result.densityRange = settings.densityRange / 100.0;
    result.densityPreserveLuminance = settings.densityPreserveLuminance;
    DeriveSplitTone(settings.splitTone, result);
    for (std::size_t channel = 0; channel < kColorBalanceChannelCount; ++channel)
    {
        const auto& balance = settings.colorBalance[channel];
        result.colorBalanceSlope[channel] = balance.slope;
        result.colorBalanceOffset[channel] = balance.offset;
        result.colorBalancePower[channel] = balance.power;
    }
}

}  // namespace

namespace {

bool ValidateAgxLook(const AgxLookParameters& parameters) noexcept
{
    return InRange(parameters.middleGrayEv,
                   kMinimumAgxMiddleGrayEv, kMaximumAgxMiddleGrayEv) &&
            InRange(parameters.contrast, kMinimumAgxContrast, kMaximumAgxContrast) &&
            InRange(parameters.hdrPurity,
                kMinimumAgxHdrPurity, kMaximumAgxHdrPurity) &&
            InRange(parameters.hdrShoulderPower,
                kMinimumAgxHdrShoulderPower,
                kMaximumAgxHdrShoulderPower) &&
            InRange(parameters.lookIntensity, kMinimumAgxLookIntensity, kMaximumAgxLookIntensity) &&
            InRange(parameters.shadowLift, kMinimumAgxShadowLift, kMaximumAgxShadowLift);
}

// Every look's settings stay valid, selected or not.
bool ValidateAgxParameters(const ToneMapperParameters& parameters) noexcept
{
    return static_cast<std::size_t>(parameters.agxLook) < kAgxLookCount &&
        ValidateAgxLook(StandardAgxParameters(parameters)) &&
        std::ranges::all_of(parameters.agxLooks, ValidateAgxLook);
}

// At the SDR white AgX can only lower middle gray, in every look.
bool AgxMiddleGrayFitsSdr(const ToneMapperParameters& parameters) noexcept
{
    return parameters.agxMiddleGrayEv <= kMaximumSdrAgxMiddleGrayEv &&
        std::ranges::all_of(parameters.agxLooks, [](const AgxLookParameters& look) {
            return look.middleGrayEv <= kMaximumSdrAgxMiddleGrayEv;
        });
}

bool ValidateGt7Parameters(const ToneMapperParameters& parameters,
    double minimumShoulderStart = kMinimumGt7ShoulderStart) noexcept
{
    return InRange(parameters.gt7ToeStrength,
                   kMinimumGt7ToeStrength, kMaximumGt7ToeStrength) &&
            InRange(parameters.gt7ShoulderStart,
                minimumShoulderStart, kMaximumGt7ShoulderStart) &&
            InRange(parameters.gt7ColorBlend,
                kMinimumGt7ColorBlend, kMaximumGt7ColorBlend) &&
            InRange(parameters.gt7ShoulderHardness,
                kMinimumGt7ShoulderHardness, kMaximumGt7ShoulderHardness) &&
            InRange(parameters.gt7ToeEnd, kMinimumGt7ToeEnd, kMaximumGt7ToeEnd) &&
            InRange(parameters.gt7FadeStart, kMinimumGt7Fade, kMaximumGt7Fade) &&
            InRange(parameters.gt7FadeEnd, kMinimumGt7Fade, kMaximumGt7Fade);
}

bool ValidateOpenDrtLook(const OpenDrtLookParameters& parameters) noexcept
{
    return InRange(parameters.middleGrayNits,
                   kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits) &&
            InRange(parameters.contrast, kMinimumOpenDrtContrast, kMaximumOpenDrtContrast) &&
            InRange(parameters.shadowToe, kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe) &&
            InRange(parameters.hdrPurity, kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity) &&
            InRange(parameters.lookIntensity, kMinimumOpenDrtLookIntensity, kMaximumOpenDrtLookIntensity);
}

// Every look's settings stay valid, selected or not.
bool ValidateOpenDrtParameters(const ToneMapperParameters& parameters) noexcept
{
    return static_cast<std::size_t>(parameters.openDrtLook) < kOpenDrtLookCount &&
        ValidateOpenDrtLook(StandardOpenDrtParameters(parameters)) &&
        std::ranges::all_of(parameters.openDrtLooks, ValidateOpenDrtLook);
}

[[nodiscard]] bool WithinMagnitude(double value, double maximum) noexcept
{
    return InRange(value, -maximum, maximum);
}

bool ValidateSpektrafilmFilm(const SpektrafilmParameters& parameters) noexcept
{
    return static_cast<std::size_t>(parameters.film) < kSpektrafilmFilmCount &&
        static_cast<std::size_t>(parameters.print) < kSpektrafilmPrintCount &&
        WithinMagnitude(parameters.filmExposureEv, kMaximumSpektrafilmFilmExposureEv) &&
        InRange(parameters.couplersAmount, 0.0, kMaximumSpektrafilmCouplersAmount) &&
        InRange(parameters.sameLayerInhibition, 0.0, kMaximumSpektrafilmSameLayerInhibition) &&
        InRange(parameters.interLayerInhibition, 0.0, kMaximumSpektrafilmInterLayerInhibition);
}

bool ValidateSpektrafilmPrint(const SpektrafilmParameters& parameters) noexcept
{
    return InRange(parameters.printExposure, kMinimumSpektrafilmPrintExposure, kMaximumSpektrafilmPrintExposure) &&
        WithinMagnitude(parameters.printYFilterCc, kMaximumSpektrafilmPrintFilterCc) &&
        WithinMagnitude(parameters.printMFilterCc, kMaximumSpektrafilmPrintFilterCc) &&
        InRange(parameters.preflashExposure, 0.0, kMaximumSpektrafilmPreflashExposure) &&
        WithinMagnitude(parameters.preflashYFilterCc, kMaximumSpektrafilmPreflashFilterCc) &&
        WithinMagnitude(parameters.preflashMFilterCc, kMaximumSpektrafilmPreflashFilterCc);
}

bool ValidateSpektrafilmChemistryAndScan(const SpektrafilmParameters& parameters) noexcept
{
    const std::array overall{parameters.gammaFactor, parameters.gammaFactorSlow};
    const std::array partial{parameters.gammaFactorFast, parameters.gammaFactorRed,
        parameters.gammaFactorGreen, parameters.gammaFactorBlue};
    const auto upTo = [](double maximum) noexcept {
        return [maximum](double gamma) noexcept {
            return InRange(gamma, kMinimumSpektrafilmGammaFactor, maximum);
        };
    };
    return std::ranges::all_of(overall, upTo(kMaximumSpektrafilmGammaFactor)) &&
        std::ranges::all_of(partial, upTo(kMaximumSpektrafilmFastAndChannelGammaFactor)) &&
        InRange(parameters.developerExhaustion, 0.0, kMaximumSpektrafilmDeveloperExhaustion) &&
        InRange(parameters.whiteLevel, kMinimumSpektrafilmWhiteLevel, kMaximumSpektrafilmWhiteLevel) &&
        InRange(parameters.blackLevel, 0.0, kMaximumSpektrafilmBlackLevel);
}

bool ValidateSpektrafilmParameters(const SpektrafilmParameters& parameters) noexcept
{
    return ValidateSpektrafilmFilm(parameters) && ValidateSpektrafilmPrint(parameters) &&
        ValidateSpektrafilmChemistryAndScan(parameters) &&
        InRange(parameters.hdrHeadroomEv, kMinimumSpektrafilmHdrHeadroomEv, kMaximumSpektrafilmHdrHeadroomEv);
}

bool ValidateAces2Parameters(const ToneMapperParameters& parameters) noexcept
{
    return InRange(parameters.acesLookIntensity, kMinimumAcesLookIntensity, kMaximumAcesLookIntensity) &&
        InRange(parameters.acesShadowLift, kMinimumAcesShadowLift, kMaximumAcesShadowLift);
}

bool ValidateSigmoidPrimaries(const SigmoidParameters& parameters) noexcept
{
    const auto attenuation = [](double value) noexcept {
        return InRange(value, 0.0, kMaximumSigmoidAttenuationPercent);
    };
    const auto rotation = [](double value) noexcept {
        return WithinMagnitude(value, kMaximumSigmoidRotationDegrees);
    };
    return std::ranges::all_of(parameters.attenuationPercent, attenuation) &&
        std::ranges::all_of(parameters.rotationDegrees, rotation) &&
        InRange(parameters.recoverPurityPercent, 0.0, kMaximumSigmoidRecoverPurityPercent);
}

bool ValidateSigmoidLook(const SigmoidParameters& parameters) noexcept
{
    return (parameters.channelMode == SigmoidChannelMode::perChannel ||
               parameters.channelMode == SigmoidChannelMode::rgbRatio) &&
        InRange(parameters.contrast, kMinimumSigmoidContrast, kMaximumSigmoidContrast) &&
        WithinMagnitude(parameters.skew, kMaximumSigmoidSkew) &&
        InRange(parameters.preserveHuePercent, 0.0, kMaximumSigmoidPreserveHuePercent) &&
        InRange(parameters.targetBlack, 0.0, kMaximumSigmoidTargetBlack) && ValidateSigmoidPrimaries(parameters);
}

// Every look's settings stay valid, selected or not.
bool ValidateSigmoidParameters(const ToneMapperParameters& parameters) noexcept
{
    return static_cast<std::size_t>(parameters.sigmoidLook) < kSigmoidLookCount &&
        ValidateSigmoidLook(parameters.sigmoid) &&
        std::ranges::all_of(parameters.sigmoidLooks, ValidateSigmoidLook);
}

// A flim setting's range, or each channel's for a red, green and blue setting.
template <class Value>
struct FlimRange
{
    Value FlimParameters::* member;
    double minimum;
    double maximum;
};

constexpr std::array kFlimRanges{
    FlimRange<double>{&FlimParameters::curveContrast, kMinimumFlimCurveContrast, kMaximumFlimCurveContrast},
    FlimRange<double>{&FlimParameters::targetBlack, 0.0, kMaximumFlimTargetBlack},
    FlimRange<double>{&FlimParameters::midtoneSaturationPercent, 0.0, kMaximumFlimMidtoneSaturationPercent},
    FlimRange<double>{&FlimParameters::hdrHeadroomEv, kMinimumFlimHdrHeadroomEv, kMaximumFlimHdrHeadroomEv},
    FlimRange<double>{&FlimParameters::preExposureEv, 0.0, kMaximumFlimPreExposureEv},
    FlimRange<double>{&FlimParameters::preFormationFilterStrengthPercent, 0.0, kMaximumFlimFilterStrengthPercent},
    FlimRange<double>{&FlimParameters::filmExposureEv, kMinimumFlimFilmExposureEv, kMaximumFlimFilmExposureEv},
    FlimRange<double>{&FlimParameters::filmDensity, kMinimumFlimFilmDensity, kMaximumFlimFilmDensity},
    FlimRange<double>{&FlimParameters::printExposureEv, kMinimumFlimPrintExposureEv, kMaximumFlimPrintExposureEv},
    FlimRange<double>{&FlimParameters::printDensity, kMinimumFlimPrintDensity, kMaximumFlimPrintDensity},
    FlimRange<double>{&FlimParameters::toeX, kMinimumFlimToeX, kMaximumFlimToeX},
    FlimRange<double>{&FlimParameters::toeY, kMinimumFlimToeY, kMaximumFlimToeY},
    FlimRange<double>{&FlimParameters::shoulderX, kMinimumFlimShoulderX, kMaximumFlimShoulderX},
    FlimRange<double>{&FlimParameters::shoulderY, kMinimumFlimShoulderY, kMaximumFlimShoulderY},
    FlimRange<double>{&FlimParameters::log2Minimum, kMinimumFlimLog2Minimum, kMaximumFlimLog2Minimum},
    FlimRange<double>{&FlimParameters::log2Maximum, kMinimumFlimLog2Maximum, kMaximumFlimLog2Maximum},
    FlimRange<double>{
        &FlimParameters::postFormationFilterStrengthPercent, 0.0, kMaximumFlimFilterStrengthPercent}};

using FlimChannels = std::array<double, 3>;
constexpr std::array kFlimChannelRanges{
    FlimRange<FlimChannels>{&FlimParameters::preFormationFilter, 0.0, 1.0},
    FlimRange<FlimChannels>{&FlimParameters::attenuationPercent, 0.0, kMaximumFlimAttenuationPercent},
    FlimRange<FlimChannels>{
        &FlimParameters::rotationDegrees, -kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees},
    FlimRange<FlimChannels>{&FlimParameters::multiplier, kMinimumFlimMultiplier, kMaximumFlimMultiplier},
    FlimRange<FlimChannels>{&FlimParameters::printBacklight, kMinimumFlimBacklight, kMaximumFlimBacklight},
    FlimRange<FlimChannels>{&FlimParameters::postFormationFilter, 0.0, 1.0},
    FlimRange<FlimChannels>{
        &FlimParameters::luminanceWeights, kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight}};

bool ValidateFlimLook(const FlimParameters& parameters) noexcept
{
    const auto inRange = [&parameters](const FlimRange<double>& range) noexcept {
        return InRange(parameters.*range.member, range.minimum, range.maximum);
    };
    const auto channelsInRange = [&parameters](const FlimRange<FlimChannels>& range) noexcept {
        return std::ranges::all_of(parameters.*range.member, [&range](double value) noexcept {
            return InRange(value, range.minimum, range.maximum);
        });
    };
    return std::ranges::all_of(kFlimRanges, inRange) && std::ranges::all_of(kFlimChannelRanges, channelsInRange);
}

// Every look's settings stay valid, selected or not.
bool ValidateFlimParameters(const ToneMapperParameters& parameters) noexcept
{
    return static_cast<std::size_t>(parameters.flimLook) < kFlimLookCount && ValidateFlimLook(parameters.flim) &&
        std::ranges::all_of(parameters.flimLooks, ValidateFlimLook);
}

// A setting's range, in the units the menu shows.
template <class Parameters>
struct PercentRange
{
    double Parameters::* member;
    double minimum;
    double maximum;
};

// Every field stays in range, including those only another workflow reads.
bool ValidateBasecurveParameters(const ToneMapperParameters& values) noexcept
{
    using Range = PercentRange<BasecurveParameters>;
    constexpr std::array ranges{Range{&BasecurveParameters::lookIntensityPercent, 0.0, 100.0},
        Range{&BasecurveParameters::saturationBoostPercent, -kMaximumBasecurveSaturationBoostPercent,
            kMaximumBasecurveSaturationBoostPercent},
        Range{&BasecurveParameters::saturationBalancePercent, -kMaximumBasecurveSaturationBalancePercent,
            kMaximumBasecurveSaturationBalancePercent},
        Range{&BasecurveParameters::highlightHueSatPercent, -kMaximumBasecurveHighlightHueSatPercent,
            kMaximumBasecurveHighlightHueSatPercent},
        Range{&BasecurveParameters::highlightRollOffPercent, 0.0, kMaximumBasecurveHighlightRollOffPercent},
        Range{&BasecurveParameters::shadowCorrectionPercent, -kMaximumBasecurveShadowCorrectionPercent,
            kMaximumBasecurveShadowCorrectionPercent},
        Range{&BasecurveParameters::contrastPercent, -kMaximumBasecurveContrastPercent,
            kMaximumBasecurveContrastPercent},
        Range{&BasecurveParameters::highlightGainPercent, -kMaximumBasecurveHighlightGainPercent,
            kMaximumBasecurveHighlightGainPercent},
        Range{&BasecurveParameters::gamutCompressionPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::cyanThresholdPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::magentaThresholdPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::yellowThresholdPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::cyanLimitPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::magentaLimitPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::yellowLimitPercent, 0.0, kMaximumBasecurveGamutPercent},
        Range{&BasecurveParameters::hdrHeadroomEv, kMinimumBasecurveHdrHeadroomEv, kMaximumBasecurveHdrHeadroomEv}};
    const auto& parameters = values.baseCurve;
    return static_cast<std::size_t>(parameters.workflow) < kBasecurveWorkflowCount &&
        static_cast<std::size_t>(parameters.look) < kBasecurveLookCount && IsValidBasecurveCurve(parameters) &&
        std::ranges::all_of(ranges, [&parameters](const Range& range) noexcept {
            return InRange(parameters.*range.member, range.minimum, range.maximum);
        });
}

bool ValidateDcfParameters(const ToneMapperParameters& values) noexcept
{
    using Range = PercentRange<DcfParameters>;
    constexpr std::array ranges{Range{&DcfParameters::lookIntensityPercent, 0.0, 100.0},
        Range{&DcfParameters::contrastPercent, -kMaximumDcfContrastPercent, kMaximumDcfContrastPercent},
        Range{&DcfParameters::curvePeakPercent, kMinimumDcfCurvePeakPercent, kMaximumDcfCurvePeakPercent},
        Range{&DcfParameters::highlightRollOffPercent, 0.0, 100.0},
        Range{&DcfParameters::toePowerPercent, kMinimumDcfCurvePowerPercent, kMaximumDcfCurvePowerPercent},
        Range{&DcfParameters::shoulderPowerPercent, kMinimumDcfCurvePowerPercent, kMaximumDcfCurvePowerPercent},
        Range{&DcfParameters::contrastPivotPercent, -kMaximumDcfContrastPivotPercent,
            kMaximumDcfContrastPivotPercent},
        Range{&DcfParameters::desaturationThresholdPercent, 0.0, 100.0},
        Range{&DcfParameters::chromaticBoostPercent, 0.0, 100.0},
        Range{&DcfParameters::highlightHueRotationPercent, -kMaximumDcfSignedPercent, kMaximumDcfSignedPercent},
        Range{&DcfParameters::gammaPercent, -kMaximumDcfSignedPercent, kMaximumDcfSignedPercent},
        Range{&DcfParameters::vibrancePercent, -kMaximumDcfVibrancePercent, kMaximumDcfVibrancePercent},
        Range{&DcfParameters::gamutKneePercent, 0.0, 100.0},
        Range{&DcfParameters::gamutSteepnessPercent, 0.0, 100.0}};
    const auto& parameters = values.dcf;
    return static_cast<std::size_t>(parameters.look) < kDcfLookCount &&
        std::ranges::all_of(ranges, [&parameters](const Range& range) noexcept {
            return InRange(parameters.*range.member, range.minimum, range.maximum);
        });
}

}  // namespace

double SpektrafilmHdrHeadroomEv(const SpektrafilmParameters& parameters, double displayPeakNits) noexcept
{
    if (!parameters.hdrHeadroomAuto) return parameters.hdrHeadroomEv;
    return std::clamp(std::log2(displayPeakNits / kSceneReferenceWhiteNits),
        kMinimumSpektrafilmHdrHeadroomEv, kMaximumSpektrafilmHdrHeadroomEv);
}

double FlimHdrHeadroomEv(const FlimParameters& parameters, double displayPeakNits) noexcept
{
    if (!parameters.hdrHeadroomAuto) return parameters.hdrHeadroomEv;
    return std::clamp(std::log2(displayPeakNits / kSceneReferenceWhiteNits), kMinimumFlimHdrHeadroomEv,
        kMaximumFlimHdrHeadroomEv);
}

double CinematicHdrHeadroomEv(const BasecurveParameters& parameters, double displayPeakNits) noexcept
{
    // Cinematic DRT's SDR picture keeps its white at 100 nits in HDR.
    constexpr double sdrWhiteNits = 100.0;
    if (!parameters.hdrHeadroomAuto) return parameters.hdrHeadroomEv;
    return std::clamp(
        std::log2(displayPeakNits / sdrWhiteNits), kMinimumBasecurveHdrHeadroomEv, kMaximumBasecurveHdrHeadroomEv);
}

bool IsValidBasecurveCurve(const BasecurveParameters& parameters) noexcept
{
    const auto count = parameters.curvePointCount;
    if (count < 2U || count > kMaximumBasecurvePoints) return false;
    const auto points = std::span(parameters.curvePoints).first(count);
    const auto inRange = [](const BasecurvePoint& point) noexcept {
        return InRange(point.inputPercent, 0.0, 100.0) && InRange(point.outputPercent, 0.0, 100.0);
    };
    // Inputs rise by at least the menu's gap, less a rounding's worth so its own stops pass.
    const auto tooClose = [](const BasecurvePoint& left, const BasecurvePoint& right) noexcept {
        return !(right.inputPercent - left.inputPercent >= kMinimumBasecurveInputGapPercent - 1e-9);
    };
    return points.front().inputPercent == 0.0 && points.back().inputPercent == 100.0 &&
        std::ranges::all_of(points, inRange) && std::ranges::adjacent_find(points, tooClose) == points.end();
}

bool ValidateToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    // Each operator's own rule; the Vanilla curve has none.
    using enum ProductionToneMapperAlgorithm;
    using Rule = bool (*)(const ToneMapperParameters&) noexcept;
    struct OperatorRule
    {
        ProductionToneMapperAlgorithm algorithm;
        Rule valid;
    };
    constexpr std::array rules{OperatorRule{aces2, ValidateAces2Parameters},
        OperatorRule{agX, ValidateAgxParameters},
        OperatorRule{gt7, [](const ToneMapperParameters& values) noexcept { return ValidateGt7Parameters(values); }},
        OperatorRule{openDrt, ValidateOpenDrtParameters},
        OperatorRule{spektrafilm,
            [](const ToneMapperParameters& values) noexcept {
                return ValidateSpektrafilmParameters(values.spektrafilm);
            }},
        OperatorRule{sigmoid, ValidateSigmoidParameters}, OperatorRule{flim, ValidateFlimParameters},
        OperatorRule{kinematic, ValidateBasecurveParameters}, OperatorRule{dynamic, ValidateBasecurveParameters},
        OperatorRule{cinematicDrt, ValidateBasecurveParameters},
        OperatorRule{dcf, ValidateDcfParameters}};
    const auto found = std::ranges::find(rules, algorithm, &OperatorRule::algorithm);
    return found != rules.end() && found->valid(parameters);
}

bool ValidateSdrToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    if (algorithm == ProductionToneMapperAlgorithm::gt7)
        return ValidateGt7Parameters(parameters, kMinimumSdrGt7ShoulderStart);
    return ValidateToneMapperParameters(algorithm, parameters) &&
        (algorithm != ProductionToneMapperAlgorithm::agX || AgxMiddleGrayFitsSdr(parameters));
}

namespace {

HdrSettingsValidationError ValidateColorGrading(const HdrSettings& settings) noexcept
{
    constexpr std::array methods{ColorGradingMethod::rgbRatio, ColorGradingMethod::affine};
    if (std::ranges::find(methods, settings.colorGradingMethod) == methods.end())
        return HdrSettingsValidationError::unsupportedColorGradingMethod;
    constexpr std::array curves{ColorGradingCurve::gamma22, ColorGradingCurve::srgb};
    if (std::ranges::find(curves, settings.colorGradingCurve) == curves.end())
        return HdrSettingsValidationError::unsupportedColorGradingCurve;
    return HdrSettingsValidationError::none;
}

// The selected looks must be offered, whichever operator is selected.
HdrSettingsValidationError ValidateLooks(const ToneMapperParameters& parameters, bool sdrProfile) noexcept
{
    if (!IsSelectableAgxLook(parameters.agxLook, sdrProfile)) return HdrSettingsValidationError::unsupportedAgxLook;
    if (!IsSelectableOpenDrtLook(parameters.openDrtLook, sdrProfile))
        return HdrSettingsValidationError::unsupportedOpenDrtLook;
    if (!IsSelectableSigmoidLook(parameters.sigmoidLook, sdrProfile))
        return HdrSettingsValidationError::unsupportedSigmoidLook;
    if (!IsSelectableFlimLook(parameters.flimLook, sdrProfile)) return HdrSettingsValidationError::unsupportedFlimLook;
    return HdrSettingsValidationError::none;
}

HdrSettingsValidationError ValidateToneMappers(
    const HdrSettings& settings, bool sdrProfile) noexcept
{
    constexpr std::array algorithms{ProductionToneMapperAlgorithm::aces2,
        ProductionToneMapperAlgorithm::agX, ProductionToneMapperAlgorithm::gt7,
        ProductionToneMapperAlgorithm::openDrt, ProductionToneMapperAlgorithm::spektrafilm,
        ProductionToneMapperAlgorithm::sigmoid, ProductionToneMapperAlgorithm::flim,
        ProductionToneMapperAlgorithm::kinematic, ProductionToneMapperAlgorithm::dynamic,
        ProductionToneMapperAlgorithm::cinematicDrt, ProductionToneMapperAlgorithm::dcf};
    const auto selected = settings.productionAlgorithm;
    const auto supported = sdrProfile ? IsSelectableSdrToneMapper(selected) :
        std::ranges::find(algorithms, selected) != algorithms.end();
    if (!supported) return HdrSettingsValidationError::unsupportedAlgorithm;
    if (const auto looks = ValidateLooks(settings.toneMapperParameters, sdrProfile);
        looks != HdrSettingsValidationError::none)
        return looks;
    // Every operator's settings stay valid, including those not selected.
    const auto validParameters = [&settings, sdrProfile](auto algorithm) {
        const auto& parameters = settings.toneMapperParameters;
        return sdrProfile ? ValidateSdrToneMapperParameters(algorithm, parameters) :
            ValidateToneMapperParameters(algorithm, parameters);
    };
    if (!std::ranges::all_of(algorithms, validParameters))
        return HdrSettingsValidationError::toneMapperParametersOutOfRange;
    if (!ValidColorProcessingSettings(settings.colorProcessing)) return HdrSettingsValidationError::colorProcessingOutOfRange;
    return ValidateColorGrading(settings);
}

struct HdrNumericRule
{
    double HdrSettings::* member;
    double minimum;
    double maximum;
    HdrSettingsValidationError error;
};

HdrSettingsValidationError ValidateNumericRules(
    const HdrSettings& settings, std::span<const HdrNumericRule> rules) noexcept
{
    for (const auto& rule : rules)
        if (!InRange(settings.*rule.member, rule.minimum, rule.maximum))
            return rule.error;
    return HdrSettingsValidationError::none;
}
HdrSettingsValidationError ValidateHdrLuminance(const HdrSettings& settings, bool sdrProfile) noexcept
{
    const HdrNumericRule rules[]{
        {&HdrSettings::displayPeakNits, kMinimumDisplayPeakNits, kMaximumDisplayPeakNits,
            HdrSettingsValidationError::displayPeakOutOfRange},
        {&HdrSettings::uiPaperWhiteNits, kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits,
            HdrSettingsValidationError::uiPaperWhiteOutOfRange},
        {&HdrSettings::videoWhiteNits, kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits,
            HdrSettingsValidationError::videoWhiteOutOfRange},
        {&HdrSettings::pipBoyBrightnessPercent, kMinimumPipBoyBrightnessPercent,
            sdrProfile ? kMaximumSdrPipBoyBrightnessPercent : kMaximumPipBoyBrightnessPercent,
            HdrSettingsValidationError::pipBoyBrightnessOutOfRange},
        {&HdrSettings::exposureEv, kMinimumSceneExposureEv, kMaximumSceneExposureEv,
            HdrSettingsValidationError::exposureOutOfRange},
    };
    return ValidateNumericRules(settings, rules);
}

HdrSettingsValidationError ValidateHdrImage(const HdrSettings& settings) noexcept
{
    constexpr HdrNumericRule rules[]{
        {&HdrSettings::autoExposureDarkPlacesPercent, 0.0, kMaximumAutoExposurePlacesPercent,
            HdrSettingsValidationError::autoExposureOutOfRange},
        {&HdrSettings::autoExposureBrightPlacesPercent, 0.0, kMaximumAutoExposurePlacesPercent,
            HdrSettingsValidationError::autoExposureOutOfRange},
        {&HdrSettings::autoExposureSpeedPercent, kMinimumAutoExposureSpeedPercent, kMaximumAutoExposureSpeedPercent,
            HdrSettingsValidationError::autoExposureOutOfRange},
        {&HdrSettings::contrast, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::contrastOutOfRange},
        {&HdrSettings::shadowContrast, kMinimumRangeContrast, kMaximumRangeContrast,
            HdrSettingsValidationError::shadowContrastOutOfRange},
        {&HdrSettings::highlightContrast, kMinimumRangeContrast, kMaximumRangeContrast,
            HdrSettingsValidationError::highlightContrastOutOfRange},
        {&HdrSettings::contrastMidpointEv, kMinimumContrastMidpointEv, kMaximumContrastMidpointEv,
            HdrSettingsValidationError::contrastMidpointOutOfRange},
        {&HdrSettings::blacks, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::blacksOutOfRange},
        {&HdrSettings::highlights, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::highlightsOutOfRange},
        {&HdrSettings::shadows, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::shadowsOutOfRange},
        {&HdrSettings::saturationPercent, kMinimumSaturationPercent, kMaximumSaturationPercent,
            HdrSettingsValidationError::saturationOutOfRange},
        {&HdrSettings::highlightSaturationPercent, kMinimumSaturationPercent,
            kMaximumSaturationPercent, HdrSettingsValidationError::highlightSaturationOutOfRange},
        {&HdrSettings::shadowSaturationPercent, kMinimumSaturationPercent,
            kMaximumSaturationPercent, HdrSettingsValidationError::shadowSaturationOutOfRange},
        {&HdrSettings::lightTemperatureKelvin, kMinimumLightTemperatureKelvin,
            kMaximumLightTemperatureKelvin, HdrSettingsValidationError::lightTemperatureOutOfRange},
        {&HdrSettings::lightTint, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::lightTintOutOfRange},
        {&HdrSettings::temperature, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::temperatureOutOfRange},
        {&HdrSettings::tint, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::tintOutOfRange},
    };
    return ValidateNumericRules(settings, rules);
}

struct BoundedValue
{
    double value;
    double minimum;
    double maximum;
};

[[nodiscard]] bool AllInRange(std::span<const BoundedValue> values) noexcept
{
    return std::ranges::all_of(values, [](const BoundedValue& bounded) {
        return InRange(bounded.value, bounded.minimum, bounded.maximum);
    });
}

[[nodiscard]] bool InTintRange(const SplitToneTintSettings& tint) noexcept
{
    return AllInRange(std::array{
        BoundedValue{tint.hueDegrees, 0.0, kMaximumHueDegrees},
        BoundedValue{tint.strengthPercent, kMinimumColorPercent, kMaximumColorPercent},
        BoundedValue{tint.rangeEv, kMinimumSplitToneRangeEv, kMaximumSplitToneRangeEv}});
}

[[nodiscard]] bool InSplitToneRange(const SplitToneSettings& split) noexcept
{
    return std::ranges::all_of(split.tints, InTintRange) && AllInRange(std::array{
        BoundedValue{split.amountPercent, kMinimumImageAdjustment, kMaximumImageAdjustment},
        BoundedValue{split.balance, kMinimumImageAdjustment, kMaximumImageAdjustment},
        BoundedValue{split.smoothnessPercent, kMinimumColorPercent, kMaximumColorPercent}});
}

[[nodiscard]] bool InColorBalanceRange(const ColorBalanceChannelSettings& channel) noexcept
{
    return AllInRange(std::array{
        BoundedValue{channel.offset, kMinimumColorBalanceOffset, kMaximumColorBalanceOffset},
        BoundedValue{channel.power, kMinimumColorBalanceScale, kMaximumColorBalanceScale},
        BoundedValue{channel.slope, kMinimumColorBalanceScale, kMaximumColorBalanceScale}});
}

HdrSettingsValidationError ValidateHdrColors(const HdrSettings& settings) noexcept
{
    constexpr std::array methods{SaturationMethod::luminance, SaturationMethod::perceptual};
    if (std::ranges::find(methods, settings.saturationMethod) == methods.end())
        return HdrSettingsValidationError::unsupportedSaturationMethod;
    constexpr HdrNumericRule rules[]{
        {&HdrSettings::colorBoostPercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::colorBoostOutOfRange},
        {&HdrSettings::filmSaturationPercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::filmSaturationOutOfRange},
        {&HdrSettings::neonColorsPercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::neonColorsOutOfRange},
        {&HdrSettings::autoWhiteBalancePercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::autoWhiteBalanceOutOfRange},
        {&HdrSettings::densityPercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::densityOutOfRange},
        {&HdrSettings::densityRange, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::densityRangeOutOfRange},
    };
    if (const auto error = ValidateNumericRules(settings, rules);
        error != HdrSettingsValidationError::none) return error;
    if (!InSplitToneRange(settings.splitTone))
        return HdrSettingsValidationError::splitToneOutOfRange;
    if (!std::ranges::all_of(settings.colorBalance, InColorBalanceRange))
        return HdrSettingsValidationError::colorBalanceOutOfRange;
    return HdrSettingsValidationError::none;
}

HdrSettingsValidationError ValidateHdrGrading(const HdrSettings& settings) noexcept
{
    if (!ValidatePerHueSettings(settings.perHue))
        return HdrSettingsValidationError::perHueOutOfRange;
    const std::array gradingPercents{settings.vanillaColorGradingLuminancePercent,
        settings.vanillaColorGradingColorPercent, settings.fallbackGradeLuminancePercent,
        settings.fallbackGradeColorPercent, settings.spektrafilmGradeSharePercent};
    if (!std::ranges::all_of(gradingPercents, InGradingRange))
        return HdrSettingsValidationError::vanillaColorGradingOutOfRange;
    if (!ValidateWeatherGradeResponseSettings(settings.weatherGradeResponse))
        return HdrSettingsValidationError::weatherGradeResponseInvalid;
    struct Strength { double percent; double minimum; double maximum; HdrSettingsValidationError error; };
    const std::array strengths{
        Strength{settings.bloomStrengthPercent, kMinimumBloomStrengthPercent, kMaximumBloomStrengthPercent,
            HdrSettingsValidationError::bloomStrengthOutOfRange},
        Strength{settings.bloomThresholdPercent, 0.0, kMaximumBloomThresholdPercent,
            HdrSettingsValidationError::bloomThresholdOutOfRange},
        Strength{settings.bloomSaturationPercent, 0.0, kMaximumBloomSaturationPercent,
            HdrSettingsValidationError::bloomSaturationOutOfRange},
        Strength{settings.softGlowPercent, 0.0, 100.0, HdrSettingsValidationError::softGlowOutOfRange},
        Strength{settings.softGlowSizePercent, kMinimumSoftGlowSizePercent, kMaximumSoftGlowSizePercent,
            HdrSettingsValidationError::softGlowSizeOutOfRange},
        Strength{settings.distanceBlurStrengthPercent, kMinimumDistanceBlurStrengthPercent,
            kMaximumDistanceBlurStrengthPercent, HdrSettingsValidationError::distanceBlurStrengthOutOfRange},
        Strength{settings.halationAmountPercent, 0.0, kMaximumHalationAmountPercent,
            HdrSettingsValidationError::halationOutOfRange}};
    const auto invalid = std::ranges::find_if(strengths, [](const Strength& strength) {
        return !InRange(strength.percent, strength.minimum, strength.maximum);
    });
    if (invalid != strengths.end()) return invalid->error;
    const std::array grainInRange{InRange(settings.filmGrainAmountPercent, 0.0, kMaximumFilmGrainAmountPercent),
        InRange(settings.filmGrainSizePercent, kMinimumFilmGrainSizePercent, kMaximumFilmGrainSizePercent),
        InRange(settings.filmGrainColorPercent, 0.0, kMaximumFilmGrainColorPercent)};
    if (std::ranges::find(grainInRange, false) != grainInRange.end())
        return HdrSettingsValidationError::filmGrainOutOfRange;
    const auto& local = settings.localToneMapping;
    const std::array localInRange{InRange(local.shadowExposureEv, 0.0, kMaximumLocalToneMappingShadowExposureEv),
        InRange(local.highlightExposureEv, 0.0, kMaximumLocalToneMappingHighlightExposureEv),
        InRange(local.middleGrayEv, kMinimumLocalToneMappingMiddleGrayEv, kMaximumLocalToneMappingMiddleGrayEv),
        InRange(local.shadowThresholdEv, 0.0, kMaximumLocalToneMappingThresholdEv),
        InRange(local.highlightThresholdEv, 0.0, kMaximumLocalToneMappingThresholdEv),
        InRange(local.regionalContrastPercent, 0.0, 100.0)};
    if (std::ranges::find(localInRange, false) != localInRange.end())
        return HdrSettingsValidationError::localToneMappingOutOfRange;
    return HdrSettingsValidationError::none;
}

[[nodiscard]] bool LightingInRange(const LightingSettings& lighting) noexcept
{
    const std::array inRange{InRange(lighting.lampBrightnessPercent, 0.0, kMaximumLampBrightnessPercent),
        InRange(lighting.highlightStrengthPercent, 0.0, kMaximumHighlightStrengthPercent),
        InRange(lighting.lightContrastPercent, kMinimumLightContrastPercent, kMaximumLightContrastPercent),
        InRange(lighting.lightEffectsPercent, 0.0, kMaximumLightEffectsPercent),
        InRange(lighting.neonBrightnessPercent, 0.0, kMaximumNeonBrightnessPercent),
        InRange(lighting.neonRoundnessPercent, 0.0, 100.0),
        InRange(lighting.neonSurfaceLightPercent, 0.0, 100.0),
        InRange(lighting.rimLightPercent, 0.0, kMaximumRimLightPercent),
        InRange(lighting.fillLightPercent, 0.0, kMaximumFillLightPercent)};
    return std::ranges::find(inRange, false) == inRange.end();
}

[[nodiscard]] bool WorldBrightnessInRange(double value) noexcept
{
    return InRange(value, kMinimumSceneExposureEv, kMaximumSceneExposureEv);
}

[[nodiscard]] bool WorldAdjustmentInRange(double value) noexcept
{
    return InRange(value, kMinimumImageAdjustment, kMaximumImageAdjustment);
}

[[nodiscard]] bool SkyInRange(const SkySettings& sky) noexcept
{
    const std::array inRange{WorldBrightnessInRange(sky.brightnessEv), WorldBrightnessInRange(sky.waterBrightnessEv),
        InRange(sky.saturationPercent, kMinimumSaturationPercent, kMaximumSaturationPercent),
        WorldAdjustmentInRange(sky.temperature), WorldAdjustmentInRange(sky.tint),
        WorldAdjustmentInRange(sky.waterTemperature), WorldAdjustmentInRange(sky.waterTint)};
    return std::ranges::find(inRange, false) == inRange.end();
}

[[nodiscard]] bool FogInRange(const FogSettings& fog) noexcept
{
    const std::array inRange{InRange(fog.fogPercent, 0.0, kMaximumFogPercent),
        InRange(fog.nearFogPercent, 0.0, kMaximumFogPercent), InRange(fog.groundFogPercent, 0.0, kMaximumFogPercent),
        InRange(fog.groundFogHeightMeters, kMinimumGroundFogHeightMeters, kMaximumGroundFogHeightMeters),
        InRange(fog.fogOnSkyPercent, 0.0, 100.0), WorldBrightnessInRange(fog.brightnessEv),
        InRange(fog.saturationPercent, kMinimumSaturationPercent, kMaximumSaturationPercent),
        WorldAdjustmentInRange(fog.temperature), WorldAdjustmentInRange(fog.tint),
        InRange(fog.sunGlowPercent, 0.0, kMaximumSunGlowPercent), InRange(fog.mistPercent, 0.0, kMaximumMistPercent),
        InRange(fog.godRaysPercent, 0.0, kMaximumGodRaysPercent)};
    return std::ranges::find(inRange, false) == inRange.end();
}

[[nodiscard]] HdrSettingsValidationError ValidateWorld(const HdrSettings& settings) noexcept
{
    if (!LightingInRange(settings.lighting)) return HdrSettingsValidationError::lightingOutOfRange;
    if (!SkyInRange(settings.sky)) return HdrSettingsValidationError::skyOutOfRange;
    return FogInRange(settings.fog) ? HdrSettingsValidationError::none : HdrSettingsValidationError::fogOutOfRange;
}

[[nodiscard]] Matrix3 BuildHueMatrix(double saturationPercent, const WhiteShift& white) noexcept
{
    Matrix3 saturate{};
    for (std::size_t entry = 0; entry < saturate.size(); ++entry)
        saturate[entry] = std::lerp(kImageLuma[entry % 3], entry % 4 == 0 ? 1.0 : 0.0, saturationPercent / 100.0);
    return Multiply(saturate, BuildColorAdaptationMatrix(white));
}

[[nodiscard]] ColorMatrix Brightened(const Matrix3& matrix, double ev) noexcept
{
    ColorMatrix brightened;
    std::ranges::transform(matrix, brightened.begin(),
        [gain = std::exp2(ev)](double weight) { return static_cast<float>(weight * gain); });
    return brightened;
}

}  // namespace

SkyChanges DeriveSkyChanges(const SkySettings& sky, const FogSettings& fog) noexcept
{
    const auto share = [](double percent) { return static_cast<float>(percent / 100.0); };
    // In the game's units, 70 a meter. Without ground fog no height must tell the defaults from no change.
    const double groundHeight = fog.groundFogPercent > 0.0 ? fog.groundFogHeightMeters * 70.0 : 0.0;
    SkyChanges changes{.fog = {.amount = share(fog.fogPercent), .closeBy = share(fog.nearFogPercent),
        .ground = share(fog.groundFogPercent), .groundHeight = static_cast<float>(groundHeight),
        .onSky = share(fog.fogOnSkyPercent), .sunGlow = share(fog.sunGlowPercent)}};

    const auto skyHue = BuildHueMatrix(sky.saturationPercent, {sky.temperature, sky.tint});
    const auto fogHue = BuildHueMatrix(fog.saturationPercent, {fog.temperature, fog.tint});
    const auto fogUnderSky = Multiply(fogHue, skyHue);
    changes.sky = Brightened(skyHue, sky.brightnessEv);
    // Not the fog's brightness: a darker horizon would be a dirty band across the sky.
    changes.horizon = Brightened(fogUnderSky, sky.brightnessEv);
    changes.fog.outdoors = Brightened(fogUnderSky, sky.brightnessEv + fog.brightnessEv);
    changes.fog.rooms = Brightened(fogHue, fog.brightnessEv);

    // The color that Temperature and Tint give white, since the water has only a gain per channel.
    const double waterGain = std::exp2(sky.waterBrightnessEv);
    const auto water = Multiply(BuildColorAdaptationMatrix({sky.waterTemperature, sky.waterTint}),
        std::array{waterGain, waterGain, waterGain});
    std::ranges::transform(water, changes.water.begin(), [](double weight) { return static_cast<float>(weight); });
    return changes;
}

HdrSettingsValidationError ValidateHdrSettings(const HdrSettings& settings) noexcept
{
    return ValidateProfileSettings(settings, false);
}

HdrSettingsValidationError ValidateProfileSettings(
    const HdrSettings& settings, bool sdrProfile) noexcept
{
    if (const auto error = ValidateToneMappers(settings, sdrProfile);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrLuminance(settings, sdrProfile);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrImage(settings);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrColors(settings);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrGrading(settings);
        error != HdrSettingsValidationError::none) return error;
    return ValidateWorld(settings);
}

HdrSettingsMath DeriveHdrSettingsMath(
    const HdrSettings& settings) noexcept
{
    HdrSettingsMath result{};
    // The math is profile-independent, and the curve cannot identify the
    // profile once SDR selects an operator; either profile's rules suffice.
    if (ValidateProfileSettings(settings, false) != HdrSettingsValidationError::none &&
        ValidateProfileSettings(settings, true) != HdrSettingsValidationError::none)
        return result;
    result.sceneExposureMultiplier = std::exp2(settings.exposureEv);
    // The full slider range maps to a reversible one-stop contrast slope.
    result.contrastSlope = std::exp2(settings.contrast / 100.0);
    result.contrastPerChannel = !settings.contrastPreserveColor;
    result.shadowContrastSlope = std::exp2(settings.shadowContrast / 100.0);
    result.highlightContrastSlope = std::exp2(settings.highlightContrast / 100.0);
    result.contrastPivot = 0.18 * std::exp2(settings.contrastMidpointEv);
    result.blacksStrength = settings.blacks * 0.0075;
    result.highlightsEv =
        settings.highlights / 100.0 * kMaximumSelectiveExposureEv;
    result.shadowsEv =
        settings.shadows / 100.0 * kMaximumSelectiveExposureEv;
    result.saturationScale = settings.saturationPercent / 100.0;
    result.highlightSaturationScale = settings.highlightSaturationPercent / 100.0;
    result.shadowSaturationScale = settings.shadowSaturationPercent / 100.0;
    // The grade methods run at full strength; Grade Luminance and Color share it out.
    const auto grade = EffectiveGrade(settings);
    const auto anyGrade = grade.luminancePercent > 0.0 || grade.colorPercent > 0.0;
    result.vanillaColorGradingBlend = anyGrade ? 1.0 : 0.0;
    result.gradeLuminanceRemoval = 1.0 - grade.luminancePercent / 100.0;
    result.gradeColorRemoval = 1.0 - grade.colorPercent / 100.0;
    const auto fallback = EffectiveFallbackGrade(settings);
    result.fallbackGradeLuminanceRemoval = 1.0 - fallback.luminancePercent / 100.0;
    result.fallbackGradeColorRemoval = 1.0 - fallback.colorPercent / 100.0;
    result.bloomMultiplier = settings.bloomStrengthPercent / 100.0;
    result.distanceBlurChange = settings.distanceBlurStrengthPercent / 100.0 - 1.0;
    result.colorAdaptationBt709 = BuildWhiteBalanceMatrix(settings);
    DeriveColorControls(settings, result);
    return result;
}

HdrSettings DefaultSdrSettings() noexcept
{
    HdrSettings settings{};
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    settings.toneMapperParameters = kDefaultSdrToneMapperParameters;
    settings.displayPeakAuto = false;
    settings.localToneMapping.highlightThresholdEv = 1.6;
    settings.weatherGradeResponse.enabled = false;
    settings.bloomStrengthPercent = 100.0;
    settings.sdrOperatorWeatherResponse.fill(true);
    return settings;
}

namespace {

// Whether the tone map has nothing to change for the Lighting page; the rest applies as the game draws.
[[nodiscard]] bool ToneMapLightingNeutral(LightingSettings lighting) noexcept
{
    lighting.lightEffectsPercent = LightingSettings{}.lightEffectsPercent;
    lighting.neonBrightnessPercent = LightingSettings{}.neonBrightnessPercent;
    lighting.neonRoundnessPercent = LightingSettings{}.neonRoundnessPercent;
    lighting.neonHidesOverlaps = LightingSettings{}.neonHidesOverlaps;
    lighting.neonSmoothsBends = LightingSettings{}.neonSmoothsBends;
    lighting.rimLightPercent = LightingSettings{}.rimLightPercent;
    lighting.fillLightPercent = LightingSettings{}.fillLightPercent;
    lighting.characterLightFades = LightingSettings{}.characterLightFades;
    return lighting == LightingSettings{};
}

}  // namespace

bool SdrSceneControlsNeutral(const HdrSettings& settings) noexcept
{
    // Auto Exposure's Speed and Steady Exposure act before the tone map, on the level it reads, as do Bloom Threshold
    // and Bloom Saturation on its bloom.
    // Contrast Midpoint, Preserve Color, the Saturation method, Film Saturation, Density
    // Range, all of Split Tone but its strengths and Amount, and both Preserve Luminance
    // switches only shape another control, so alone they change nothing.
    const std::array neutral{
        settings.productionAlgorithm == ProductionToneMapperAlgorithm::native,
        settings.pipBoyBrightnessPercent == 100.0, settings.exposureEv == 0.0,
        settings.autoExposureDarkPlacesPercent == 100.0, settings.autoExposureBrightPlacesPercent == 100.0,
        settings.bloomStrengthPercent == 100.0, settings.contrast == 0.0,
        settings.shadowContrast == 0.0, settings.highlightContrast == 0.0,
        settings.blacks == 0.0, settings.highlights == 0.0,
        settings.shadows == 0.0, settings.saturationPercent == 100.0,
        settings.highlightSaturationPercent == 100.0, settings.shadowSaturationPercent == 100.0,
        LightNeutral(settings), settings.temperature == 0.0, settings.tint == 0.0,
        settings.autoWhiteBalancePercent == 0.0,
        settings.colorBoostPercent == 0.0, settings.neonColorsPercent == 0.0,
        settings.densityPercent == 0.0,
        SplitToneNeutral(settings.splitTone),
        settings.colorBalance == HdrSettings{}.colorBalance,
        !IsPerHueEffective(settings.perHue), !LocalToneMappingActive(settings.localToneMapping),
        !HalationActive(settings), !SoftGlowActive(settings), ToneMapLightingNeutral(settings.lighting)};
    return std::ranges::find(neutral, false) == neutral.end();
}

bool SdrGradeControlsNeutral(const HdrSettings& settings) noexcept
{
    // With the response off, the Fallback Grade does not count. The grade as it
    // applies decides: below 100%, spektrafilm's Grade Share lowers a saved 100%.
    const auto grade = EffectiveGrade(settings);
    const std::array neutral{grade.luminancePercent == 100.0, grade.colorPercent == 100.0,
        !EffectiveWeatherGradeResponse(settings).enabled};
    return std::ranges::find(neutral, false) == neutral.end();
}

void LimitWhiteLevelsToPeak(HdrSettings& settings, double peakNits) noexcept
{
    settings.uiPaperWhiteNits = std::min(settings.uiPaperWhiteNits, peakNits);
    settings.videoWhiteNits = std::min(settings.videoWhiteNits, peakNits);
}

std::optional<double> UsableDisplayPeakNits(double peakNits, double fullFrameNits) noexcept
{
    const bool brightness = std::isfinite(peakNits) && peakNits > 0.0;
    const bool filledIn = std::round(peakNits) == 1499.0 && std::round(fullFrameNits) == 799.0;
    if (!brightness || filledIn) return std::nullopt;
    return std::clamp(std::round(peakNits), kMinimumDisplayPeakNits, kMaximumDisplayPeakNits);
}

double PeakNitsInUse(const HdrSettings& settings, std::optional<double> usablePeakNits) noexcept
{
    return settings.displayPeakAuto ? usablePeakNits.value_or(settings.displayPeakNits) : settings.displayPeakNits;
}

}  // namespace fo4hdr
