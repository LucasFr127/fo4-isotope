// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "Aces1Fit.hpp"
#include "Aces1FitOracle.generated.hpp"
#include "BasecurveOracle.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>

namespace fo4hdr::tests {
namespace {

namespace oracle = basecurve_oracle;

using Algorithm = ProductionToneMapperAlgorithm;
constexpr std::array kWorkflows{Algorithm::kinematic, Algorithm::dynamic, Algorithm::cinematicDrt};
constexpr std::array kPeaks{kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};
constexpr double kMiddleGray{0.18};
// The port against upstream's own code built in double: float literals and the
// float-rounded working matrix leave about 1.3e-6 of white, and up to 3.7e-6 where
// Saturation Boost +100% doubles the chroma before the final clip. Upstream's float32
// build differs from its double build by up to 1.2e-3 (Kinematic and Dynamic, in JzAzBz's
// powers) and 1.8e-4 (Cinematic DRT).
constexpr double kOracleTolerance{4e-6};

[[nodiscard]] double Luminance(const LinearRgb& bt2020) noexcept
{
    return 0.2627 * bt2020.red + 0.678 * bt2020.green + 0.0593 * bt2020.blue;
}

[[nodiscard]] double Neutral(const BasecurveTransform& transform, double scene) noexcept
{
    return Luminance(EvaluateBasecurveNits(transform, {scene, scene, scene}));
}

// Upstream's float parameters in the menu's units, rounded where float leaves 1e-6 over
// a range end.
[[nodiscard]] double Percent(double value, double offset = 0.0) noexcept
{
    return std::round((value * 100.0 + offset) * 1e4) / 1e4;
}

[[nodiscard]] ToneMapperParameters OracleParameters(const oracle::Case& source) noexcept
{
    auto parameters = kDefaultSdrToneMapperParameters;
    auto& workflow = parameters.baseCurve;
    workflow.look = static_cast<BasecurveLook>(source.look);
    workflow.lookIntensityPercent = Percent(source.lookIntensity);
    workflow.contrastPercent = Percent(source.contrast * 4.0, -400.0);
    workflow.highlightGainPercent = Percent(source.highlightGain, -100.0);
    workflow.saturationBalancePercent = Percent(source.saturationBalance);
    workflow.shadowCorrectionPercent = Percent(source.shadowCorrection, -100.0);
    workflow.highlightHueSatPercent = Percent(source.highlightHueSat);
    workflow.highlightRollOffPercent = Percent(source.highlightRollOff);
    workflow.saturationBoostPercent = Percent(source.saturationBoost);
    workflow.gamutCompressionPercent = Percent(source.gamutStrength);
    workflow.cyanThresholdPercent = Percent(source.gamutThreshold[0]);
    workflow.magentaThresholdPercent = Percent(source.gamutThreshold[1]);
    workflow.yellowThresholdPercent = Percent(source.gamutThreshold[2]);
    workflow.cyanLimitPercent = Percent(source.gamutLimit[0]);
    workflow.magentaLimitPercent = Percent(source.gamutLimit[1]);
    workflow.yellowLimitPercent = Percent(source.gamutLimit[2]);
    workflow.curvePoints = {};
    workflow.curvePointCount = static_cast<std::size_t>(source.curvePoints);
    for (std::size_t point = 0; point < workflow.curvePointCount; ++point)
        workflow.curvePoints[point] = {Percent(source.curveInput[point]), Percent(source.curveOutput[point])};
    // Upstream's final clip.
    workflow.preserveColor = false;
    return parameters;
}

// One oracle case's vectors: SDR, relative BT.2020 after upstream's final clip.
void CheckOracleCase(std::size_t index)
{
    const auto& source = oracle::kCases[index];
    const auto algorithm = kWorkflows[static_cast<std::size_t>(source.workflow - 1)];
    const auto transform = CreateSdrBasecurveTransform(algorithm, OracleParameters(source));
    FO4HDR_CHECK(transform != nullptr);
    if (transform == nullptr) return;
    const auto ofCase = [index](const oracle::Vector& vector) { return vector.caseIndex == static_cast<int>(index); };
    std::size_t matched{};
    for (const auto& vector : oracle::kVectors | std::views::filter(ofCase))
    {
        ++matched;
        const auto nits = EvaluateBasecurveNits(*transform, {vector.red, vector.green, vector.blue});
        FO4HDR_CHECK(std::abs(nits.red / 100.0 - vector.outRed) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(nits.green / 100.0 - vector.outGreen) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(nits.blue / 100.0 - vector.outBlue) <= kOracleTolerance);
    }
    FO4HDR_CHECK(matched > 0);
}

// basecurve.c's scene workflows at each case's settings.
void TestOracleVectors()
{
    for (std::size_t index = 0; index < oracle::kCases.size(); ++index) CheckOracleCase(index);
}

// 0.18 held at 15 nits, white at the peak, NaN at the foot, and a curve that only rises.
void CheckToneScaleAtPeak(double peak)
{
    const auto curve = aces1::FitToneScale(peak);
    FO4HDR_CHECK(std::abs(aces1::ToneScale(kMiddleGray, curve) - 15.0) <= 1e-5);
    FO4HDR_CHECK(std::abs(aces1::ToneScale(1e6, curve) - peak) <= 1e-9 * peak);
    FO4HDR_CHECK(aces1::ToneScale(std::numeric_limits<double>::quiet_NaN(), curve) == aces1::ToneScale(0.0, curve));
    double previous{};
    for (double stops = -20.0; stops <= 20.0; stops += 1.0 / 16.0)
    {
        const double nits = aces1::ToneScale(kMiddleGray * std::exp2(stops), curve);
        FO4HDR_CHECK(nits >= previous);
        previous = nits;
    }
}

// The fit against the ACES 1.1 Output Transform tone scale it replaces: within 0.0083
// stops from 0.01 nits up, and 6e-5 nits below, where the fit holds its foot.
void TestToneScale()
{
    for (const auto& [peak, aces, nits] : aces1_fit_oracle::kVectors)
    {
        const double fitted = aces1::ToneScale(aces, aces1::FitToneScale(peak));
        const bool visible = nits >= 0.01;
        FO4HDR_CHECK(visible ? std::abs(std::log2(fitted / nits)) <= 0.0083 : std::abs(fitted - nits) <= 6e-5);
    }
    for (const double peak : {400.0, 700.0, 1000.0, 1400.0, 2000.0}) CheckToneScaleAtPeak(peak);
    // Peaks outside the fitted range take its nearest end, and a NaN peak its lowest.
    FO4HDR_CHECK(aces1::FitToneScale(std::numeric_limits<double>::quiet_NaN()).values == aces1::FitToneScale(1.0).values);
    FO4HDR_CHECK(aces1::FitToneScale(1e5).values == aces1::FitToneScale(1e4).values);
}

// A workflow's middle gray and where white reaches the peak, at -0.7 EV.
struct Levels
{
    Algorithm algorithm;
    double sdrGray;
    std::array<double, 3> hdrGray;
    std::array<double, 3> whiteNits;
};

void CheckHdrLevels(const Levels& levels, std::size_t index)
{
    const auto hdr = CreateBasecurveTransform(levels.algorithm, kPeaks[index]);
    FO4HDR_CHECK(hdr != nullptr);
    if (hdr == nullptr) return;
    FO4HDR_CHECK(std::abs(Neutral(*hdr, kMiddleGray) - levels.hdrGray[index]) <= 0.01);
    FO4HDR_CHECK(std::abs(Neutral(*hdr, 65504.0) - levels.whiteNits[index]) <= 1e-6 * levels.whiteNits[index]);
}

void CheckLevels(const Levels& levels)
{
    const auto sdr = CreateSdrBasecurveTransform(levels.algorithm);
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr != nullptr) FO4HDR_CHECK(std::abs(Neutral(*sdr, kMiddleGray) / 100.0 - levels.sdrGray) <= 1e-4);
    for (std::size_t index = 0; index < kPeaks.size(); ++index) CheckHdrLevels(levels, index);
}

// Kinematic's and Dynamic's tone scale at the peak, and Cinematic DRT's SDR picture with
// its gain, whose headroom stops at 16 times its 100-nit white.
void TestLevels()
{
    constexpr std::array levels{
        Levels{Algorithm::kinematic, 0.1824, {19.31, 19.51, 19.62}, {400.0, 1000.0, 2000.0}},
        Levels{Algorithm::dynamic, 0.1802, {24.13, 24.68, 24.99}, {400.0, 1000.0, 2000.0}},
        Levels{Algorithm::cinematicDrt, 0.2251, {22.51, 22.51, 22.51}, {400.0, 1000.0, 1600.0}}};
    for (const auto& level : levels) CheckLevels(level);
}

// Dynamic's SDR shadows keep their gradation down to black: Hill's fit alone made every
// neutral from 6.34 stops under middle gray black, and with its value at 0 taken to 0 they
// rise from black and stay within 0.1 stops of Kinematic's, whose fit has no such offset.
void TestDynamicShadows()
{
    const auto dynamic = CreateSdrBasecurveTransform(Algorithm::dynamic);
    const auto kinematic = CreateSdrBasecurveTransform(Algorithm::kinematic);
    FO4HDR_CHECK(dynamic != nullptr && kinematic != nullptr);
    if (dynamic == nullptr || kinematic == nullptr) return;
    FO4HDR_CHECK(Neutral(*dynamic, 0.0) == 0.0);
    double previous{};
    for (double stops = -16.0; stops <= -2.0; stops += 1.0 / 16.0)
    {
        const double scene = kMiddleGray * std::exp2(stops);
        const double luminance = Neutral(*dynamic, scene);
        FO4HDR_CHECK(luminance > previous);
        FO4HDR_CHECK(std::abs(std::log2(luminance / Neutral(*kinematic, scene))) <= 0.1);
        previous = luminance;
    }
}

// Every channel finite and within [0, ceiling].
[[nodiscard]] bool InRange(const LinearRgb& nits, double ceiling) noexcept
{
    const auto inRange = [ceiling](double channel) {
        return std::isfinite(channel) && channel >= 0.0 && channel <= ceiling * (1.0 + 1e-12);
    };
    return inRange(nits.red) && inRange(nits.green) && inRange(nits.blue);
}

// The neutral ramp only rises, short of an allowed dip, and stays within the output range.
void CheckRamp(const BasecurveTransform& transform, double ceiling, double dip)
{
    double previous{};
    for (double stops = -14.0; stops <= 12.0; stops += 1.0 / 16.0)
    {
        const double scene = kMiddleGray * std::exp2(stops);
        const auto nits = EvaluateBasecurveNits(transform, {scene, scene, scene});
        const double luminance = Luminance(nits);
        FO4HDR_CHECK(luminance >= previous * (1.0 - dip));
        previous = std::max(previous, luminance);
        FO4HDR_CHECK(InRange(nits, ceiling));
    }
}

// One workflow at one Highlight Hue/Sat and Roll-off, in SDR and at every peak.
// Upstream's own quirk: Cinematic DRT's negative Highlight Hue/Sat dips neutral highlights,
// by 0.76% at -100%. Highlight Hue/Sat at its ends tints neutral highlights in Kinematic and
// Dynamic, and Ottosson's projection toward the cusp darkens a tinted color over white, by up
// to 2.2% at -100% in SDR.
void CheckRampCase(Algorithm algorithm, const std::array<double, 2>& highlights)
{
    auto parameters = ToneMapperParameters{};
    auto& workflow = parameters.baseCurve;
    workflow.highlightHueSatPercent = highlights[0];
    workflow.highlightRollOffPercent = highlights[1];
    auto sdrParameters = kDefaultSdrToneMapperParameters;
    sdrParameters.baseCurve = workflow;
    const bool cinematic = algorithm == Algorithm::cinematicDrt;
    double dip = 1e-6;
    if (cinematic && highlights[0] < 0.0) dip = 0.008;
    if (!cinematic && highlights[0] != 0.0) dip = 0.023;
    const auto sdr = CreateSdrBasecurveTransform(algorithm, sdrParameters);
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr != nullptr) CheckRamp(*sdr, 100.0, dip);
    for (const double peak : kPeaks)
    {
        const auto hdr = CreateBasecurveTransform(algorithm, peak, parameters);
        FO4HDR_CHECK(hdr != nullptr);
        if (hdr != nullptr) CheckRamp(*hdr, peak, dip);
    }
}

// The defaults and the highlight settings' ends.
void TestRamps()
{
    constexpr std::array<std::array<double, 2>, 6> highlights{
        {{0.0, 0.0}, {0.0, 100.0}, {-100.0, 0.0}, {-100.0, 100.0}, {100.0, 0.0}, {100.0, 100.0}}};
    for (const auto algorithm : kWorkflows)
        for (const auto& setting : highlights) CheckRampCase(algorithm, setting);
}

// NaN, infinities and negatives take the operator input's domain, and black stays black.
void CheckInputs(Algorithm algorithm)
{
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    constexpr double infinity = std::numeric_limits<double>::infinity();
    const auto hdr = CreateBasecurveTransform(algorithm, 1000.0);
    FO4HDR_CHECK(hdr != nullptr);
    if (hdr == nullptr) return;
    for (const LinearRgb input : {LinearRgb{nan, 0.18, 0.18}, LinearRgb{infinity, -1.0, 0.5},
             LinearRgb{-infinity, nan, infinity}, LinearRgb{0.0, 0.0, 0.0}})
        FO4HDR_CHECK(InRange(EvaluateBasecurveNits(*hdr, input), 1000.0));
    const auto black = EvaluateBasecurveNits(*hdr, {0.0, 0.0, 0.0});
    FO4HDR_CHECK(Luminance(black) == 0.0);
    FO4HDR_CHECK(std::max({black.red, black.green, black.blue}) == 0.0);
}

void TestInputs()
{
    for (const auto algorithm : kWorkflows) CheckInputs(algorithm);
}

// Upstream's clip pulls toward luminance, which it clamps to the ceiling, and keeps a
// color in range.
void TestClip()
{
    const auto clipped = ClipBasecurveOutput({2.0, 0.5, -0.1}, 1.0);
    FO4HDR_CHECK(std::max({clipped.red, clipped.green, clipped.blue}) <= 1.0 + 1e-12);
    FO4HDR_CHECK(std::min({clipped.red, clipped.green, clipped.blue}) >= -1e-12);
    FO4HDR_CHECK(std::abs(Luminance(clipped) - Luminance({2.0, 0.5, -0.1})) <= 1e-12);
    const auto kept = ClipBasecurveOutput({0.9, 0.5, 0.1}, 1.0);
    FO4HDR_CHECK(kept.red == 0.9);
    FO4HDR_CHECK(kept.green == 0.5);
    FO4HDR_CHECK(kept.blue == 0.1);
}

[[nodiscard]] double Purity(const LinearRgb& rgb) noexcept
{
    const double maximum = std::max({rgb.red, rgb.green, rgb.blue});
    return maximum > 0.0 ? (maximum - std::max(std::min({rgb.red, rgb.green, rgb.blue}), 0.0)) / maximum : 0.0;
}

// A workflow at its defaults with Preserve Color on (kept) and off (clipped).
struct Endings
{
    BasecurveTransformHandle kept;
    BasecurveTransformHandle clipped;
};

// In SDR (peak 0) or at an HDR peak.
[[nodiscard]] Endings MakeEndings(Algorithm algorithm, double peak)
{
    auto parameters = peak == 0.0 ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    const auto make = [&](bool preserveColor) {
        parameters.baseCurve.preserveColor = preserveColor;
        return peak == 0.0 ? CreateSdrBasecurveTransform(algorithm, parameters) :
                             CreateBasecurveTransform(algorithm, peak, parameters);
    };
    return {make(true), make(false)};
}

// SDR output as the shader contains it: BT.709 with white at 1.
[[nodiscard]] LinearRgb SdrOutput(Algorithm containment, const BasecurveTransform& transform, const LinearRgb& scene)
{
    const auto nits = ConvertBt2020ToBt709(EvaluateBasecurveNits(transform, scene));
    return ContainSdrOperatorOutput(containment, {nits.red / 100.0, nits.green / 100.0, nits.blue / 100.0});
}

// A dim color within range passes either final step, in SDR and HDR.
void CheckInRangeEndings(Algorithm algorithm)
{
    const LinearRgb dim{0.12, 0.06, 0.03};
    for (const double peak : {0.0, 1000.0})
    {
        const auto [kept, clipped] = MakeEndings(algorithm, peak);
        const bool prepared = kept != nullptr && clipped != nullptr;
        FO4HDR_CHECK(prepared);
        if (!prepared) continue;
        const auto ours = EvaluateBasecurveNits(*kept, dim);
        const auto theirs = EvaluateBasecurveNits(*clipped, dim);
        FO4HDR_CHECK(std::abs(ours.red - theirs.red) <= 1e-9);
        FO4HDR_CHECK(std::abs(ours.blue - theirs.blue) <= 1e-9);
    }
}

// The final step at one setting: a picture within range passes either ending, Cinematic DRT
// keeps upstream's clip whatever Preserve Color holds, and with it a bright red light keeps
// its color in Kinematic and Dynamic, whose SDR upstream's clip and BT.709 fit whiten.
void CheckFinalStep(Algorithm algorithm)
{
    CheckInRangeEndings(algorithm);
    const auto [kept, clipped] = MakeEndings(algorithm, 0.0);
    const bool prepared = kept != nullptr && clipped != nullptr;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    const LinearRgb red{8.0, 0.32, 0.32};
    const auto output = SdrOutput(algorithm, *kept, red);
    // Without Preserve Color, Kinematic and Dynamic end as Cinematic DRT does.
    const auto upstream = SdrOutput(Algorithm::cinematicDrt, *clipped, red);
    if (algorithm == Algorithm::cinematicDrt)
    {
        FO4HDR_CHECK(output.red == upstream.red && output.green == upstream.green && output.blue == upstream.blue);
        return;
    }
    FO4HDR_CHECK(Purity(upstream) <= 0.15);
    FO4HDR_CHECK(Purity(output) >= 0.6);
    FO4HDR_CHECK(std::abs(std::max({output.red, output.green, output.blue}) - 1.0) <= 1e-6);
}

// In HDR at 400 nits a red far over the peak: upstream's clip, at the peak rather than at SDR
// white, turns it white at the peak, and Preserve Color keeps its color there.
void CheckHdrEndings(Algorithm algorithm)
{
    const auto [kept, clipped] = MakeEndings(algorithm, kMinimumDisplayPeakNits);
    const bool prepared = kept != nullptr && clipped != nullptr;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    const LinearRgb red{64.0, 2.56, 2.56};
    for (const auto* transform : {kept.get(), clipped.get()})
    {
        const auto nits = EvaluateBasecurveNits(*transform, red);
        FO4HDR_CHECK(std::abs(std::max({nits.red, nits.green, nits.blue}) - kMinimumDisplayPeakNits) <= 1e-6 * kMinimumDisplayPeakNits);
    }
    FO4HDR_CHECK(Purity(EvaluateBasecurveNits(*kept, red)) >= 0.5);
    FO4HDR_CHECK(Purity(EvaluateBasecurveNits(*clipped, red)) <= 0.1);
}

void TestFinalStep()
{
    for (const auto algorithm : kWorkflows) CheckFinalStep(algorithm);
    for (const auto algorithm : {Algorithm::kinematic, Algorithm::dynamic}) CheckHdrEndings(algorithm);
}

[[nodiscard]] bool Near(float actual, double expected) noexcept
{
    return std::abs(actual - expected) <= 1e-6 * std::max(1.0, std::abs(expected));
}

// The look's rows from scene Rec.709, with the input gain, no look in force.
void CheckLookRows(const BasecurveShaderConstants& constants)
{
    constexpr std::array<std::array<double, 3>, 3> bt709ToBt2020{{{0.627403895934699, 0.329283038377884,
        0.043313065687417}, {0.069097289358232, 0.919540395075459, 0.011362315566309},
        {0.016391438875150, 0.088013307877226, 0.895595253247624}}};
    const double gain = std::exp2(-0.7);
    for (std::size_t index = 0; index < 9U; ++index)
        FO4HDR_CHECK(Near(constants.look[index / 3U][index % 3U], bt709ToBt2020[index / 3U][index % 3U] * gain));
    FO4HDR_CHECK(constants.look[0][3] == 0.0F);
}

// Cinematic DRT's stage values, HDR weight and gain table; Kinematic's Shadow Correction
// exponent and empty gain table.
void CheckWorkflowLanes(const BasecurveShaderConstants& kinematic, const BasecurveShaderConstants& cinematic)
{
    FO4HDR_CHECK(Near(cinematic.stage[0], 0.2));
    FO4HDR_CHECK(cinematic.stage[1] == 1.0F);
    FO4HDR_CHECK(Near(cinematic.stage[2], 2.189));
    FO4HDR_CHECK(Near(cinematic.stage[3], 0.5));
    FO4HDR_CHECK(cinematic.highlights[2] == 1.0F);
    FO4HDR_CHECK(kinematic.highlights[2] == 0.0F);
    FO4HDR_CHECK(kinematic.highlights[3] == 1.0F);
    FO4HDR_CHECK(kinematic.gain[0][0] == 0.0F);
    FO4HDR_CHECK(kinematic.gain[63][3] == 0.0F);
    // Below its knee the gain is 0; at its top, the headroom's stops.
    FO4HDR_CHECK(cinematic.gain[0][0] == 0.0F);
    FO4HDR_CHECK(Near(cinematic.gain[63][3], std::log2(1000.0 / 100.0)));
}

// One workflow's constants at settings changed by one edit.
template <class Edit>
[[nodiscard]] std::optional<BasecurveShaderConstants> EditedConstants(Algorithm algorithm, double peak, Edit edit)
{
    auto parameters = ToneMapperParameters{};
    edit(parameters.baseCurve);
    return ComputeBasecurveShaderConstants(algorithm, peak, parameters);
}

// Shadow Correction's exponent, a look's flag, and a manual headroom past the display's
// own, which shares its stops out.
void CheckEditedLanes()
{
    const auto lifted = EditedConstants(Algorithm::kinematic, 1000.0, [](BasecurveParameters& workflow) {
        workflow.shadowCorrectionPercent = -kMaximumBasecurveShadowCorrectionPercent;
    });
    FO4HDR_CHECK(lifted.has_value());
    if (lifted) FO4HDR_CHECK(Near(lifted->highlights[3], 1.75));
    const auto soft = EditedConstants(
        Algorithm::dynamic, 1000.0, [](BasecurveParameters& workflow) { workflow.look = BasecurveLook::soft; });
    FO4HDR_CHECK(soft.has_value());
    if (soft) FO4HDR_CHECK(soft->look[0][3] == 1.0F);
    const auto wide =
        EditedConstants(Algorithm::cinematicDrt, kMinimumDisplayPeakNits, [](BasecurveParameters& workflow) {
        workflow.hdrHeadroomAuto = false;
        workflow.hdrHeadroomEv = kMaximumBasecurveHdrHeadroomEv;
    });
    FO4HDR_CHECK(wide.has_value());
    if (wide) FO4HDR_CHECK(Near(wide->highlights[2], std::log2(kMinimumDisplayPeakNits / 100.0) / 4.0));
    const auto clipped = EditedConstants(
        Algorithm::kinematic, 1000.0, [](BasecurveParameters& workflow) { workflow.preserveColor = false; });
    FO4HDR_CHECK(clipped.has_value());
    if (clipped) FO4HDR_CHECK(clipped->saturation[1] == 0.0F);
}

// The lanes at the defaults and at edited settings.
void TestShaderConstants()
{
    const auto kinematic = ComputeBasecurveShaderConstants(Algorithm::kinematic, 1000.0, ToneMapperParameters{});
    const auto cinematic = ComputeBasecurveShaderConstants(Algorithm::cinematicDrt, 1000.0, ToneMapperParameters{});
    const auto sdr = ComputeSdrBasecurveShaderConstants(Algorithm::cinematicDrt, kDefaultSdrToneMapperParameters);
    const bool computed = kinematic.has_value() && cinematic.has_value() && sdr.has_value();
    FO4HDR_CHECK(computed);
    if (!computed) return;
    CheckLookRows(*kinematic);
    CheckLookRows(*cinematic);
    CheckWorkflowLanes(*kinematic, *cinematic);
    FO4HDR_CHECK(sdr->highlights[2] == 0.0F);
    // Preserve Color, on by default, ends Kinematic; Cinematic DRT keeps upstream's clip.
    FO4HDR_CHECK(kinematic->saturation[1] == 1.0F);
    FO4HDR_CHECK(cinematic->saturation[1] == 0.0F);
    CheckEditedLanes();
}

// Kinematic's HDR lanes: the final clip at the peak over SDR white, Narkowicz's fit reading
// ACES x 0.6, and the fitted ACES 1.1 tone scale at the peak, two knots to a register.
void CheckHdrToneScaleLanes(const BasecurveShaderConstants& constants)
{
    const auto curve = aces1::FitToneScale(1000.0);
    const auto& lanes = constants.toneScale;
    FO4HDR_CHECK(lanes[0][0] == 10.0F);
    FO4HDR_CHECK(Near(lanes[0][1], std::exp2(0.25)));
    FO4HDR_CHECK(Near(lanes[0][2], 1.0 / 0.6));
    FO4HDR_CHECK(lanes[0][3] == 0.0F);
    for (std::size_t knot = 0; knot < aces1::kFitKnots; ++knot)
    {
        const auto& lane = lanes[1U + knot / 2U];
        FO4HDR_CHECK(Near(lane[2U * (knot % 2U)], curve.values[knot]));
        FO4HDR_CHECK(Near(lane[2U * (knot % 2U) + 1U], curve.slopes[knot]));
    }
}

// Without a tone scale, the fit alone and the clip at white: Dynamic's SDR, with Hill's fit
// on its own input scale, and Cinematic DRT's HDR, its SDR picture times its gain.
void CheckFitOnlyLanes(const BasecurveShaderConstants& dynamic, const BasecurveShaderConstants& cinematic)
{
    FO4HDR_CHECK(Near(dynamic.toneScale[0][1], 2.0 * std::exp2(0.25)));
    FO4HDR_CHECK(dynamic.toneScale[0][3] == 1.0F);
    for (const auto* constants : {&dynamic, &cinematic})
    {
        FO4HDR_CHECK(constants->toneScale[0][0] == 1.0F);
        FO4HDR_CHECK(constants->toneScale[0][2] == 0.0F);
        FO4HDR_CHECK(constants->toneScale[1][0] == 0.0F);
    }
}

void TestToneScaleLanes()
{
    const auto kinematic = ComputeBasecurveShaderConstants(Algorithm::kinematic, 1000.0, ToneMapperParameters{});
    const auto dynamic = ComputeSdrBasecurveShaderConstants(Algorithm::dynamic, kDefaultSdrToneMapperParameters);
    const auto cinematic = ComputeBasecurveShaderConstants(Algorithm::cinematicDrt, 1000.0, ToneMapperParameters{});
    const bool computed = kinematic.has_value() && dynamic.has_value() && cinematic.has_value();
    FO4HDR_CHECK(computed);
    if (!computed) return;
    CheckHdrToneScaleLanes(*kinematic);
    CheckFitOnlyLanes(*dynamic, *cinematic);
}

void TestInvalid()
{
    FO4HDR_CHECK(CreateBasecurveTransform(Algorithm::aces2, 1000.0) == nullptr);
    FO4HDR_CHECK(CreateSdrBasecurveTransform(Algorithm::flim) == nullptr);
    FO4HDR_CHECK(CreateBasecurveTransform(Algorithm::kinematic, kMinimumDisplayPeakNits - 1.0) == nullptr);
    FO4HDR_CHECK(CreateBasecurveTransform(Algorithm::dynamic, std::numeric_limits<double>::quiet_NaN()) == nullptr);
    auto invalid = ToneMapperParameters{};
    invalid.baseCurve.shadowCorrectionPercent = kMaximumBasecurveShadowCorrectionPercent + 1.0;
    FO4HDR_CHECK(CreateBasecurveTransform(Algorithm::kinematic, 1000.0, invalid) == nullptr);
    invalid = ToneMapperParameters{};
    invalid.baseCurve.look = static_cast<BasecurveLook>(kBasecurveLookCount);
    FO4HDR_CHECK(!ComputeBasecurveShaderConstants(Algorithm::cinematicDrt, 1000.0, invalid));
    // Every workflow runs per pixel: none has a table.
    for (const auto algorithm : kWorkflows)
    {
        FO4HDR_CHECK(OperatorLutEdge(algorithm) == 0U);
        FO4HDR_CHECK(SdrOperatorWhiteNits(algorithm) == 0.0);
    }
}

}  // namespace

void RunBasecurveTests()
{
    TestOracleVectors();
    TestToneScale();
    TestLevels();
    TestDynamicShadows();
    TestRamps();
    TestInputs();
    TestClip();
    TestFinalStep();
    TestShaderConstants();
    TestToneScaleLanes();
    TestInvalid();
}

}  // namespace fo4hdr::tests
