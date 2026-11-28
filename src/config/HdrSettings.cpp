// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace fo4hdr {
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
constexpr Matrix3 kBradford{
    0.8951, 0.2664, -0.1614,
    -0.7502, 1.7135, 0.0367,
    0.0389, -0.0685, 1.0296};
constexpr Matrix3 kBradfordInverse{
    0.9869929054667123, -0.14705425642099013, 0.15996265166373122,
    0.4323052697233945, 0.5183602715367776, 0.0492912282128556,
    -0.008528664575177328, 0.04004282165408487, 0.9684866957875502};
constexpr std::array<double, 3> kD65Xyz{
    0.9504559270516716, 1.0, 1.0890577507598784};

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

[[nodiscard]] std::array<double, 2> PlanckianXy(
    double kelvin) noexcept
{
    const auto inverse = 1000.0 / kelvin;
    const auto inverse2 = inverse * inverse;
    const auto inverse3 = inverse2 * inverse;
    double x{};
    if (kelvin <= 4000.0)
        x = -0.2661239 * inverse3 - 0.2343589 * inverse2 +
            0.8776956 * inverse + 0.179910;
    else
        x = -3.0258469 * inverse3 + 2.1070379 * inverse2 +
            0.2226347 * inverse + 0.240390;

    double y{};
    if (kelvin <= 2222.0)
        y = -1.1063814 * x * x * x - 1.34811020 * x * x +
            2.18555832 * x - 0.20219683;
    else if (kelvin <= 4000.0)
        y = -0.9549476 * x * x * x - 1.37418593 * x * x +
            2.09137015 * x - 0.16748867;
    else
        y = 3.0817580 * x * x * x - 5.87338670 * x * x +
            3.75112997 * x - 0.37001483;
    return {x, y};
}

[[nodiscard]] Matrix3 BuildColorAdaptationMatrix(
    double temperature,
    double tint) noexcept
{
    if (temperature == 0.0 && tint == 0.0)
        return {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};

    constexpr double d65X = 0.3127;
    constexpr double d65Y = 0.3290;
    const auto normalizedTemperature = temperature / 100.0;
    const auto endpoint = PlanckianXy(
        normalizedTemperature >= 0.0 ? 4000.0 : 10000.0);
    const auto amount = std::abs(normalizedTemperature);
    const auto targetX = std::lerp(d65X, endpoint[0], amount);
    // Positive Tint is magenta and negative Tint is green. The bounded 0.02
    // xy displacement is deliberately modest and is applied to the target
    // white before Bradford adaptation, never as independent RGB gains.
    const auto targetY = std::clamp(
        std::lerp(d65Y, endpoint[1], amount) - tint * 0.0002,
        0.25,
        0.40);
    const std::array<double, 3> targetXyz{
        targetX / targetY,
        1.0,
        (1.0 - targetX - targetY) / targetY};
    const auto sourceCone = Multiply(kBradford, kD65Xyz);
    const auto targetCone = Multiply(kBradford, targetXyz);
    Matrix3 coneScale{
        targetCone[0] / sourceCone[0], 0.0, 0.0,
        0.0, targetCone[1] / sourceCone[1], 0.0,
        0.0, 0.0, targetCone[2] / sourceCone[2]};
    const auto adaptation = Multiply(
        kBradfordInverse,
        Multiply(coneScale, kBradford));
    return Multiply(kXyzToBt709, Multiply(adaptation, kBt709ToXyz));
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

// The Colors page's controls, in the units the shaders take.
void DeriveColorControls(const HdrSettings& settings, HdrSettingsMath& result) noexcept
{
    result.saturationMethod = settings.saturationMethod;
    result.colorBoost = settings.colorBoostPercent / 100.0;
    result.densityExponent = 1.0 + settings.densityPercent / 100.0;
    result.densityRange = settings.densityRange / 100.0;
    const auto& split = settings.splitTone;
    result.splitTonePivot = 0.18 * std::exp2(2.0 * split.balance / 100.0);
    result.splitToneSmoothness = split.smoothnessPercent / 50.0 - 1.0;
    result.splitToneShadowGain = SplitToneGain(split.shadowHueDegrees, split.shadowStrengthPercent);
    result.splitToneHighlightGain =
        SplitToneGain(split.highlightHueDegrees, split.highlightStrengthPercent);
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
                kMinimumGt7ColorBlend, kMaximumGt7ColorBlend);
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

}  // namespace

bool ValidateToneMapperParameters(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::aces2:
        return InRange(parameters.acesLookIntensity,
                       kMinimumAcesLookIntensity, kMaximumAcesLookIntensity) &&
                InRange(parameters.acesShadowLift, kMinimumAcesShadowLift, kMaximumAcesShadowLift);
    case ProductionToneMapperAlgorithm::agX:
        return ValidateAgxParameters(parameters);
    case ProductionToneMapperAlgorithm::gt7:
        return ValidateGt7Parameters(parameters);
    case ProductionToneMapperAlgorithm::openDrt:
        return ValidateOpenDrtParameters(parameters);
    default:
        return false;
    }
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

HdrSettingsValidationError ValidateToneMappers(
    const HdrSettings& settings, bool sdrProfile) noexcept
{
    constexpr std::array algorithms{ProductionToneMapperAlgorithm::aces2,
        ProductionToneMapperAlgorithm::agX, ProductionToneMapperAlgorithm::gt7,
        ProductionToneMapperAlgorithm::openDrt};
    const auto selected = settings.productionAlgorithm;
    const auto supported = sdrProfile ? IsSelectableSdrToneMapper(selected) :
        std::ranges::find(algorithms, selected) != algorithms.end();
    if (!supported) return HdrSettingsValidationError::unsupportedAlgorithm;
    // The selected looks must be offered, whichever operator is selected.
    if (!IsSelectableAgxLook(settings.toneMapperParameters.agxLook, sdrProfile))
        return HdrSettingsValidationError::unsupportedAgxLook;
    if (!IsSelectableOpenDrtLook(settings.toneMapperParameters.openDrtLook, sdrProfile))
        return HdrSettingsValidationError::unsupportedOpenDrtLook;
    // Every operator's settings stay valid, including those not selected.
    const auto validParameters = [&settings, sdrProfile](auto algorithm) {
        const auto& parameters = settings.toneMapperParameters;
        return sdrProfile ? ValidateSdrToneMapperParameters(algorithm, parameters) :
            ValidateToneMapperParameters(algorithm, parameters);
    };
    if (!std::ranges::all_of(algorithms, validParameters))
        return HdrSettingsValidationError::toneMapperParametersOutOfRange;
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
HdrSettingsValidationError ValidateHdrLuminance(const HdrSettings& settings) noexcept
{
    constexpr HdrNumericRule rules[]{
        {&HdrSettings::displayPeakNits, kMinimumDisplayPeakNits, kMaximumDisplayPeakNits,
            HdrSettingsValidationError::displayPeakOutOfRange},
        {&HdrSettings::uiPaperWhiteNits, kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits,
            HdrSettingsValidationError::uiPaperWhiteOutOfRange},
        {&HdrSettings::videoWhiteNits, kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits,
            HdrSettingsValidationError::videoWhiteOutOfRange},
        {&HdrSettings::exposureEv, kMinimumSceneExposureEv, kMaximumSceneExposureEv,
            HdrSettingsValidationError::exposureOutOfRange},
    };
    return ValidateNumericRules(settings, rules);
}

HdrSettingsValidationError ValidateHdrImage(const HdrSettings& settings) noexcept
{
    constexpr HdrNumericRule rules[]{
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
        {&HdrSettings::temperature, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::temperatureOutOfRange},
        {&HdrSettings::tint, kMinimumImageAdjustment, kMaximumImageAdjustment,
            HdrSettingsValidationError::tintOutOfRange},
    };
    return ValidateNumericRules(settings, rules);
}

// A value with its inclusive range.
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

[[nodiscard]] bool InSplitToneRange(const SplitToneSettings& split) noexcept
{
    return AllInRange(std::array{
        BoundedValue{split.shadowHueDegrees, 0.0, kMaximumHueDegrees},
        BoundedValue{split.highlightHueDegrees, 0.0, kMaximumHueDegrees},
        BoundedValue{split.shadowStrengthPercent, kMinimumColorPercent, kMaximumColorPercent},
        BoundedValue{split.highlightStrengthPercent, kMinimumColorPercent, kMaximumColorPercent},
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

// The Colors page's Saturation method, Color Boost, Density, Split Tone and Color Balance.
HdrSettingsValidationError ValidateHdrColors(const HdrSettings& settings) noexcept
{
    constexpr std::array methods{SaturationMethod::luminance, SaturationMethod::perceptual};
    if (std::ranges::find(methods, settings.saturationMethod) == methods.end())
        return HdrSettingsValidationError::unsupportedSaturationMethod;
    constexpr HdrNumericRule rules[]{
        {&HdrSettings::colorBoostPercent, kMinimumColorPercent, kMaximumColorPercent,
            HdrSettingsValidationError::colorBoostOutOfRange},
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
        settings.fallbackGradeColorPercent};
    if (!std::ranges::all_of(gradingPercents, InGradingRange))
        return HdrSettingsValidationError::vanillaColorGradingOutOfRange;
    if (!ValidateWeatherGradeResponseSettings(settings.weatherGradeResponse))
        return HdrSettingsValidationError::weatherGradeResponseInvalid;
    if (!InRange(settings.bloomStrengthPercent,
            kMinimumBloomStrengthPercent, kMaximumBloomStrengthPercent))
        return HdrSettingsValidationError::bloomStrengthOutOfRange;
    return HdrSettingsValidationError::none;
}

}  // namespace

HdrSettingsValidationError ValidateHdrSettings(const HdrSettings& settings) noexcept
{
    return ValidateProfileSettings(settings, false);
}

HdrSettingsValidationError ValidateProfileSettings(
    const HdrSettings& settings, bool sdrProfile) noexcept
{
    if (const auto error = ValidateToneMappers(settings, sdrProfile);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrLuminance(settings);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrImage(settings);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrColors(settings);
        error != HdrSettingsValidationError::none) return error;
    if (const auto error = ValidateHdrGrading(settings);
        error != HdrSettingsValidationError::none) return error;
    return HdrSettingsValidationError::none;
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
    // The grade methods run at full strength; Grade Luminance and Color share it out.
    const auto anyGrade = settings.vanillaColorGradingLuminancePercent > 0.0 ||
        settings.vanillaColorGradingColorPercent > 0.0;
    result.vanillaColorGradingBlend = anyGrade ? 1.0 : 0.0;
    result.gradeLuminanceRemoval = 1.0 - settings.vanillaColorGradingLuminancePercent / 100.0;
    result.gradeColorRemoval = 1.0 - settings.vanillaColorGradingColorPercent / 100.0;
    const auto fallback = EffectiveFallbackGrade(settings);
    result.fallbackGradeLuminanceRemoval = 1.0 - fallback.luminancePercent / 100.0;
    result.fallbackGradeColorRemoval = 1.0 - fallback.colorPercent / 100.0;
    result.bloomMultiplier = settings.bloomStrengthPercent / 100.0;
    result.colorAdaptationBt709 =
        BuildColorAdaptationMatrix(settings.temperature, settings.tint);
    DeriveColorControls(settings, result);
    return result;
}

HdrSettings DefaultSdrSettings() noexcept
{
    HdrSettings settings{};
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    settings.toneMapperParameters = kDefaultSdrToneMapperParameters;
    // The Fallback Grade counts only while the weather response is on, so the
    // vanilla defaults stay neutral.
    settings.fallbackGradeLuminancePercent = 87.0;
    settings.fallbackGradeColorPercent = 87.0;
    settings.weatherGradeResponse.enabled = false;
    settings.bloomStrengthPercent = 100.0;
    settings.sdrOperatorWeatherResponse = true;
    return settings;
}

bool SdrSceneControlsNeutral(const HdrSettings& settings) noexcept
{
    // Contrast Midpoint, the Saturation method, Density Range, the Split Tone hues,
    // Balance and Smoothness only shape another control, so alone they change nothing.
    const auto& split = settings.splitTone;
    const std::array neutral{
        settings.productionAlgorithm == ProductionToneMapperAlgorithm::native,
        settings.exposureEv == 0.0,
        settings.bloomStrengthPercent == 100.0, settings.contrast == 0.0,
        settings.shadowContrast == 0.0, settings.highlightContrast == 0.0,
        settings.blacks == 0.0, settings.highlights == 0.0,
        settings.shadows == 0.0, settings.saturationPercent == 100.0,
        settings.highlightSaturationPercent == 100.0, settings.temperature == 0.0, settings.tint == 0.0,
        settings.colorBoostPercent == 0.0, settings.densityPercent == 0.0,
        split.shadowStrengthPercent == 0.0, split.highlightStrengthPercent == 0.0,
        settings.colorBalance == HdrSettings{}.colorBalance,
        !IsPerHueEffective(settings.perHue)};
    return std::ranges::find(neutral, false) == neutral.end();
}

bool SdrGradeControlsNeutral(const HdrSettings& settings) noexcept
{
    // With the response off, the Fallback Grade does not count.
    const std::array neutral{settings.vanillaColorGradingLuminancePercent == 100.0,
        settings.vanillaColorGradingColorPercent == 100.0,
        !EffectiveWeatherGradeResponse(settings).enabled};
    return std::ranges::find(neutral, false) == neutral.end();
}

void LimitWhiteLevelsToPeak(HdrSettings& settings) noexcept
{
    settings.uiPaperWhiteNits = std::min(settings.uiPaperWhiteNits, settings.displayPeakNits);
    settings.videoWhiteNits = std::min(settings.videoWhiteNits, settings.displayPeakNits);
}

}  // namespace fo4hdr
