// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "DcfOracle.generated.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Dcf.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <ranges>

namespace fo4hdr::tests {
namespace {

namespace oracle = dcf_oracle;

constexpr double kMiddleGray{0.18};
constexpr std::array kPeaks{kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};
// The port against upstream's own code built in double leaves under 1e-6 of white.
// Upstream's float32 build differs from it by up to 1.4e-2 on saturated colors: its chroma
// contrast at the default 0 is the identity, with a gain of 1e-4 that float32 resolves
// poorly. The port skips that identity.
constexpr double kOracleTolerance{2e-6};

[[nodiscard]] double Luminance(const LinearRgb& bt2020) noexcept
{
    return 0.2627 * bt2020.red + 0.678 * bt2020.green + 0.0593 * bt2020.blue;
}

[[nodiscard]] double Neutral(const DcfTransform& transform, double scene) noexcept
{
    return Luminance(EvaluateDcfNits(transform, {scene, scene, scene}));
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
    auto& dcf = parameters.dcf;
    dcf.look = static_cast<DcfLook>(source.look);
    dcf.lookIntensityPercent = Percent(source.lookOpacity);
    dcf.contrastPercent = Percent(source.contrast / 2.0, -112.5);
    dcf.curvePeakPercent = source.peakLuminance;
    dcf.highlightRollOffPercent = Percent(source.highlightRollOff);
    dcf.desaturationThresholdPercent = Percent(source.threshold);
    dcf.toePowerPercent = Percent(source.toePower, -100.0);
    dcf.shoulderPowerPercent = Percent(source.shoulderPower, -100.0);
    dcf.contrastPivotPercent = Percent(source.contrastPivot, -50.0);
    dcf.chromaticBoostPercent = Percent(source.chromaticBoost);
    dcf.highlightHueRotationPercent = Percent(source.rotation);
    dcf.gammaPercent = Percent(source.gamma);
    dcf.vibrancePercent = Percent(source.vibrance, -100.0);
    dcf.gamutKneePercent = Percent(source.gamutKnee);
    dcf.gamutSteepnessPercent = Percent(source.gamutSteepness);
    // Upstream's st_gamut_compress and st_output_gamut_protect.
    dcf.preserveColor = false;
    return parameters;
}

// One oracle case's vectors: SDR, working Rec.2020 with white at 1.
void CheckOracleCase(std::size_t index)
{
    const auto transform = CreateSdrDcfTransform(OracleParameters(oracle::kCases[index]));
    FO4HDR_CHECK(transform != nullptr);
    if (transform == nullptr) return;
    const auto ofCase = [index](const oracle::Vector& vector) { return vector.caseIndex == static_cast<int>(index); };
    std::size_t matched{};
    for (const auto& vector : oracle::kVectors | std::views::filter(ofCase))
    {
        ++matched;
        const auto nits = EvaluateDcfNits(*transform, {vector.red, vector.green, vector.blue});
        FO4HDR_CHECK(std::abs(nits.red / 100.0 - vector.outRed) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(nits.green / 100.0 - vector.outGreen) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(nits.blue / 100.0 - vector.outBlue) <= kOracleTolerance);
    }
    FO4HDR_CHECK(matched > 0);
}

// 3dcf.c's per-pixel path at each case's settings for the sRGB target.
void TestOracleVectors()
{
    for (std::size_t index = 0; index < oracle::kCases.size(); ++index) CheckOracleCase(index);
}

// Middle gray and white at one peak. White's tiny tint, which Ottosson's projection takes
// back under the peak, leaves 1e-6 of it.
void CheckHdrLevels(std::size_t index, double gray)
{
    const auto hdr = CreateDcfTransform(kPeaks[index]);
    FO4HDR_CHECK(hdr != nullptr);
    if (hdr == nullptr) return;
    FO4HDR_CHECK(std::abs(Neutral(*hdr, kMiddleGray) - gray) <= 0.01);
    FO4HDR_CHECK(std::abs(Neutral(*hdr, 65504.0) - kPeaks[index]) <= 1e-6 * kPeaks[index]);
}

// Middle gray at -0.7 EV and white at the peak: the tone scale at twice the peak,
// normalized by the peak.
void TestLevels()
{
    const auto sdr = CreateSdrDcfTransform();
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr != nullptr) FO4HDR_CHECK(std::abs(Neutral(*sdr, kMiddleGray) / 100.0 - 0.1236) <= 1e-4);
    constexpr std::array gray{22.07, 25.90, 28.81};
    for (std::size_t index = 0; index < kPeaks.size(); ++index) CheckHdrLevels(index, gray[index]);
}

// Every channel finite and within [0, ceiling].
[[nodiscard]] bool InRange(const LinearRgb& nits, double ceiling) noexcept
{
    const auto inRange = [ceiling](double channel) {
        return std::isfinite(channel) && channel >= 0.0 && channel <= ceiling;
    };
    return inRange(nits.red) && inRange(nits.green) && inRange(nits.blue);
}

// The neutral ramp only rises, and every channel stays finite within 1.5 times the output
// range before the peak's clamp.
void CheckRamp(const DcfTransform& transform, double ceiling)
{
    double previous{};
    for (double stops = -14.0; stops <= 12.0; stops += 1.0 / 16.0)
    {
        const double scene = kMiddleGray * std::exp2(stops);
        const auto nits = EvaluateDcfNits(transform, {scene, scene, scene});
        const double luminance = Luminance(nits);
        FO4HDR_CHECK(luminance >= previous * (1.0 - 1e-6));
        previous = std::max(previous, luminance);
        FO4HDR_CHECK(InRange(nits, ceiling * 1.5));
    }
}

// One setting's ramps in SDR and at every peak.
void CheckRampCase(const ToneMapperParameters& parameters)
{
    auto sdrParameters = kDefaultSdrToneMapperParameters;
    sdrParameters.dcf = parameters.dcf;
    const auto sdr = CreateSdrDcfTransform(sdrParameters);
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr != nullptr) CheckRamp(*sdr, 100.0);
    for (const double peak : kPeaks)
    {
        const auto hdr = CreateDcfTransform(peak, parameters);
        FO4HDR_CHECK(hdr != nullptr);
        if (hdr != nullptr) CheckRamp(*hdr, peak);
    }
}

// SDR's own defaults, upstream's and the tone settings' ends.
void TestRamps()
{
    struct Setting
    {
        double DcfParameters::* field;
        double value;
    };
    constexpr std::array settings{Setting{&DcfParameters::contrastPercent, -kMaximumDcfContrastPercent},
        Setting{&DcfParameters::contrastPercent, kMaximumDcfContrastPercent},
        Setting{&DcfParameters::curvePeakPercent, kMinimumDcfCurvePeakPercent},
        Setting{&DcfParameters::curvePeakPercent, kMaximumDcfCurvePeakPercent},
        Setting{&DcfParameters::toePowerPercent, kMinimumDcfCurvePowerPercent},
        Setting{&DcfParameters::shoulderPowerPercent, kMaximumDcfCurvePowerPercent},
        Setting{&DcfParameters::contrastPivotPercent, -kMaximumDcfContrastPivotPercent},
        Setting{&DcfParameters::contrastPivotPercent, kMaximumDcfContrastPivotPercent},
        Setting{&DcfParameters::gammaPercent, -kMaximumDcfSignedPercent},
        Setting{&DcfParameters::gammaPercent, kMaximumDcfSignedPercent},
        Setting{&DcfParameters::highlightRollOffPercent, 100.0}};
    const auto sdr = CreateSdrDcfTransform();
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr != nullptr) CheckRamp(*sdr, 100.0);
    CheckRampCase(ToneMapperParameters{});
    for (const auto& [field, value] : settings)
    {
        auto parameters = ToneMapperParameters{};
        parameters.dcf.*field = value;
        CheckRampCase(parameters);
    }
}

// NaN, infinities and negatives take the operator input's domain, and black stays black.
void TestInputs()
{
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    constexpr double infinity = std::numeric_limits<double>::infinity();
    const auto hdr = CreateDcfTransform(1000.0);
    FO4HDR_CHECK(hdr != nullptr);
    if (hdr == nullptr) return;
    for (const LinearRgb input : {LinearRgb{nan, 0.18, 0.18}, LinearRgb{infinity, -1.0, 0.5},
             LinearRgb{-infinity, nan, infinity}, LinearRgb{0.0, 0.0, 0.0}, LinearRgb{0.0, 0.0, 65504.0}})
        FO4HDR_CHECK(InRange(EvaluateDcfNits(*hdr, input), 1000.0));
    const auto black = EvaluateDcfNits(*hdr, {0.0, 0.0, 0.0});
    FO4HDR_CHECK(std::max({black.red, black.green, black.blue}) == 0.0);
}

[[nodiscard]] double Purity(const LinearRgb& rgb) noexcept
{
    const double maximum = std::max({rgb.red, rgb.green, rgb.blue});
    return maximum > 0.0 ? (maximum - std::max(std::min({rgb.red, rgb.green, rgb.blue}), 0.0)) / maximum : 0.0;
}

// 3DCF at upstream's settings with Preserve Color on (kept) and off (clipped).
struct Endings
{
    DcfTransformHandle kept;
    DcfTransformHandle clipped;
};

// In SDR (peak 0) or at an HDR peak.
[[nodiscard]] Endings MakeEndings(double peak)
{
    auto parameters = peak == 0.0 ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    parameters.dcf = DcfParameters{};
    const auto make = [&](bool preserveColor) {
        parameters.dcf.preserveColor = preserveColor;
        return peak == 0.0 ? CreateSdrDcfTransform(parameters) : CreateDcfTransform(peak, parameters);
    };
    return {make(true), make(false)};
}

// SDR output as the shader saturates it: BT.709 with white at 1.
[[nodiscard]] LinearRgb SdrOutput(const DcfTransform& transform, const LinearRgb& scene)
{
    const auto bt709 = ConvertBt2020ToBt709(EvaluateDcfNits(transform, scene));
    return {std::clamp(bt709.red / 100.0, 0.0, 1.0), std::clamp(bt709.green / 100.0, 0.0, 1.0),
        std::clamp(bt709.blue / 100.0, 0.0, 1.0)};
}

// A dim color within range passes either final step, in SDR and HDR.
void CheckInRangeEndings()
{
    const LinearRgb dim{0.12, 0.06, 0.03};
    for (const double peak : {0.0, 1000.0})
    {
        const auto [kept, clipped] = MakeEndings(peak);
        const bool prepared = kept != nullptr && clipped != nullptr;
        FO4HDR_CHECK(prepared);
        if (!prepared) continue;
        const auto ours = EvaluateDcfNits(*kept, dim);
        const auto theirs = EvaluateDcfNits(*clipped, dim);
        FO4HDR_CHECK(std::abs(ours.red - theirs.red) <= 1e-9);
        FO4HDR_CHECK(std::abs(ours.blue - theirs.blue) <= 1e-9);
    }
}

// In HDR at 400 nits a red far over the peak: upstream's ending nearly whitens it within the
// peak, and Preserve Color keeps its color at the peak.
void CheckHdrEndings()
{
    const auto [kept, clipped] = MakeEndings(kMinimumDisplayPeakNits);
    const bool prepared = kept != nullptr && clipped != nullptr;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    const LinearRgb red{64.0, 2.56, 2.56};
    const auto ours = EvaluateDcfNits(*kept, red);
    const auto theirs = EvaluateDcfNits(*clipped, red);
    FO4HDR_CHECK(std::abs(std::max({ours.red, ours.green, ours.blue}) - kMinimumDisplayPeakNits) <= 1e-6 * kMinimumDisplayPeakNits);
    FO4HDR_CHECK(std::max({theirs.red, theirs.green, theirs.blue}) <= kMinimumDisplayPeakNits * (1.0 + 1e-9));
    FO4HDR_CHECK(Purity(ours) >= 0.5);
    FO4HDR_CHECK(Purity(theirs) <= 0.2);
}

// The final step: a picture within range passes either ending, and with Preserve Color a
// bright red light keeps its color in SDR, where upstream's ending whitens it, and in HDR.
void TestFinalStep()
{
    CheckInRangeEndings();
    CheckHdrEndings();
    const auto [kept, clipped] = MakeEndings(0.0);
    const bool prepared = kept != nullptr && clipped != nullptr;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    const LinearRgb red{8.0, 0.32, 0.32};
    const auto upstream = SdrOutput(*clipped, red);
    const auto output = SdrOutput(*kept, red);
    FO4HDR_CHECK(Purity(upstream) <= 0.3);
    FO4HDR_CHECK(Purity(output) >= 0.6);
    FO4HDR_CHECK(std::abs(std::max({output.red, output.green, output.blue}) - 1.0) <= 1e-6);
}

[[nodiscard]] bool Near(float actual, double expected) noexcept
{
    return std::abs(actual - expected) <= 1e-6 * std::max(1.0, std::abs(expected));
}

// Four lanes against their expected values.
void CheckLanes(const std::array<float, 4>& lanes, const std::array<double, 4>& expected)
{
    for (std::size_t index = 0; index < lanes.size(); ++index) FO4HDR_CHECK(Near(lanes[index], expected[index]));
}

// SDR normalizes by its 100-nit white, HDR by the peak with its tone scale at twice the
// peak; Preserve Color off and no look. HDR's curve and grade are upstream's defaults and
// SDR's its own; the roll-off is upstream's in both.
void CheckDefaultLanes(const DcfShaderConstants& sdr, const DcfShaderConstants& hdr)
{
    CheckLanes(sdr.output, {1.0, 1.0, 0.0, 0.0});
    CheckLanes(hdr.output, {0.1, 1000.0, 0.0, 0.0});
    FO4HDR_CHECK(sdr.toneScale[2] == 1.15F);
    FO4HDR_CHECK(sdr.toneScale[3] == 0.04F);
    FO4HDR_CHECK(hdr.toneScale[1] > sdr.toneScale[1]);
    CheckLanes(hdr.curve, {2.25, 0.5, 1.0, 1.0});
    CheckLanes(hdr.grade, {1.0, 1.0, 0.0, 0.0});
    CheckLanes(sdr.curve, {2.25, 0.53, 0.88, 0.7});
    CheckLanes(sdr.grade, {std::exp2(0.156), 1.0, 0.0, 0.0});
    for (const auto& lanes : {sdr, hdr}) CheckLanes(lanes.rollOff, {0.25, 0.5, 0.2, 0.5});
    FO4HDR_CHECK(sdr.look[0][3] == 0.0F);
}

// A look's rows and flag; Monochrome's flag in place of rows.
void CheckLookLanes()
{
    auto looked = ToneMapperParameters{};
    looked.dcf.look = DcfLook::vibrant;
    const auto vibrant = ComputeDcfShaderConstants(1000.0, looked);
    FO4HDR_CHECK(vibrant.has_value());
    if (vibrant)
    {
        FO4HDR_CHECK(vibrant->look[0][3] == 1.0F);
        FO4HDR_CHECK(Near(vibrant->look[0][0], 1.074));
    }
    looked.dcf.look = DcfLook::monochrome;
    const auto monochrome = ComputeDcfShaderConstants(1000.0, looked);
    FO4HDR_CHECK(monochrome.has_value());
    if (monochrome)
    {
        FO4HDR_CHECK(monochrome->output[2] == 1.0F);
        FO4HDR_CHECK(monochrome->look[0][3] == 0.0F);
    }
}

void TestShaderConstants()
{
    const auto sdr = ComputeSdrDcfShaderConstants(kDefaultSdrToneMapperParameters);
    const auto hdr = ComputeDcfShaderConstants(1000.0, ToneMapperParameters{});
    const bool computed = sdr.has_value() && hdr.has_value();
    FO4HDR_CHECK(computed);
    if (computed) CheckDefaultLanes(*sdr, *hdr);
    CheckLookLanes();
    auto kept = ToneMapperParameters{};
    kept.dcf.preserveColor = true;
    const auto ottosson = ComputeDcfShaderConstants(1000.0, kept);
    FO4HDR_CHECK(ottosson.has_value());
    if (ottosson) FO4HDR_CHECK(ottosson->output[3] == 1.0F);
}

void TestInvalid()
{
    FO4HDR_CHECK(CreateDcfTransform(kMinimumDisplayPeakNits - 1.0) == nullptr);
    FO4HDR_CHECK(CreateDcfTransform(std::numeric_limits<double>::quiet_NaN()) == nullptr);
    auto invalid = ToneMapperParameters{};
    invalid.dcf.curvePeakPercent = kMinimumDcfCurvePeakPercent - 1.0;
    FO4HDR_CHECK(CreateDcfTransform(1000.0, invalid) == nullptr);
    invalid = ToneMapperParameters{};
    invalid.dcf.look = static_cast<DcfLook>(kDcfLookCount);
    FO4HDR_CHECK(!ComputeDcfShaderConstants(1000.0, invalid));
    // 3DCF runs per pixel and has no table.
    FO4HDR_CHECK(OperatorLutEdge(ProductionToneMapperAlgorithm::dcf) == 0U);
    FO4HDR_CHECK(!BuildOperatorLut(ProductionToneMapperAlgorithm::dcf, 1000.0).IsValid());
}

}  // namespace

void RunDcfTests()
{
    TestOracleVectors();
    TestLevels();
    TestRamps();
    TestInputs();
    TestFinalStep();
    TestShaderConstants();
    TestInvalid();
}

}  // namespace fo4hdr::tests
