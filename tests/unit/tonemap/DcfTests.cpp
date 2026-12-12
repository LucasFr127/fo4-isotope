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
#include <utility>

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
    return parameters;
}

// The share of the way to the anchor that brings one channel into [0, 1].
[[nodiscard]] double ExcessShare(double channel, double anchor) noexcept
{
    if (channel < 0.0) return anchor - channel > 1e-6 ? -channel / (anchor - channel) : 1.0;
    if (channel > 1.0) return channel - anchor > 1e-6 ? (channel - 1.0) / (channel - anchor) : 1.0;
    return 0.0;
}

// st_gamut_compress for the sRGB target: toward the BT.709 luma until every channel fits.
[[nodiscard]] LinearRgb CompressTowardLuma(const LinearRgb& rgb) noexcept
{
    const double luma = 0.2126 * rgb.red + 0.7152 * rgb.green + 0.0722 * rgb.blue;
    const double anchor = luma > 1e-4 ? luma : 1.0;
    const double blend = std::min(1.0, std::max({ExcessShare(rgb.red, anchor), ExcessShare(rgb.green, anchor),
        ExcessShare(rgb.blue, anchor)}));
    const auto toward = [blend, anchor](double channel) { return (1.0 - blend) * channel + blend * anchor; };
    return {toward(rgb.red), toward(rgb.green), toward(rgb.blue)};
}

// st_output_gamut_protect for the sRGB target, then the clamp at 0.
[[nodiscard]] LinearRgb ProtectOutput(const LinearRgb& rgb) noexcept
{
    const auto bt709 = ConvertBt2020ToBt709(rgb);
    const auto bt2020 =
        ConvertBt709ToBt2020({std::max(bt709.red, 0.0), std::max(bt709.green, 0.0), std::max(bt709.blue, 0.0)});
    return {std::max(bt2020.red, 0.0), std::max(bt2020.green, 0.0), std::max(bt2020.blue, 0.0)};
}

// The color look's rows, clamped at 0, while a look applies.
[[nodiscard]] LinearRgb ApplyLook(const LinearRgb& rgb, const DcfShaderConstants& constants) noexcept
{
    if (!(constants.look[0][3] > 0.5F)) return rgb;
    const auto row = [&rgb, &constants](std::size_t index) {
        const auto& look = constants.look[index];
        return std::max(0.0, look[0] * rgb.red + look[1] * rgb.green + look[2] * rgb.blue);
    };
    return {row(0U), row(1U), row(2U)};
}

// Upstream's ending for the sRGB target, which FO4Isotope replaces with Ottosson's projection
// toward the cusp: st_gamut_compress toward the BT.709 luma, st_output_gamut_protect, the
// clamp at 0 and the color look. Monochrome ends before it.
[[nodiscard]] LinearRgb UpstreamEnding(const LinearRgb& picture, const DcfShaderConstants& constants) noexcept
{
    if (constants.output[2] > 0.5F) return picture;
    return ApplyLook(ProtectOutput(CompressTowardLuma(picture)), constants);
}

// One oracle case's vectors: SDR, working Rec.2020 with white at 1, which the port's picture
// reaches through upstream's ending.
void CheckOracleCase(std::size_t index)
{
    const auto parameters = OracleParameters(oracle::kCases[index]);
    const auto transform = CreateSdrDcfTransform(parameters);
    const auto constants = ComputeSdrDcfShaderConstants(parameters);
    FO4HDR_CHECK(transform != nullptr && constants.has_value());
    if (transform == nullptr || !constants) return;
    const auto ofCase = [index](const oracle::Vector& vector) { return vector.caseIndex == static_cast<int>(index); };
    std::size_t matched{};
    for (const auto& vector : oracle::kVectors | std::views::filter(ofCase))
    {
        ++matched;
        const auto ended =
            UpstreamEnding(EvaluateDcfPicture(*transform, {vector.red, vector.green, vector.blue}), *constants);
        FO4HDR_CHECK(std::abs(ended.red - vector.outRed) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(ended.green - vector.outGreen) <= kOracleTolerance);
        FO4HDR_CHECK(std::abs(ended.blue - vector.outBlue) <= kOracleTolerance);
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
    if (sdr != nullptr) FO4HDR_CHECK(std::abs(Neutral(*sdr, kMiddleGray) / 100.0 - 0.1690) <= 1e-4);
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

// The defaults and the tone settings' ends.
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

// The final step: a picture within range passes in SDR and HDR, and a bright red light keeps
// its color in SDR, where upstream's ending whitens it.
void TestFinalStep()
{
    const auto sdr = CreateSdrDcfTransform();
    const auto hdr = CreateDcfTransform(1000.0);
    const auto constants = ComputeSdrDcfShaderConstants(kDefaultSdrToneMapperParameters);
    const bool prepared = sdr != nullptr && hdr != nullptr && constants.has_value();
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    const LinearRgb dim{0.12, 0.06, 0.03};
    for (const auto& [transform, scale] : {std::pair{sdr.get(), 100.0}, std::pair{hdr.get(), 1000.0}})
    {
        const auto picture = EvaluateDcfPicture(*transform, dim);
        const auto nits = EvaluateDcfNits(*transform, dim);
        FO4HDR_CHECK(std::abs(nits.red - scale * picture.red) <= 1e-9);
        FO4HDR_CHECK(std::abs(nits.blue - scale * picture.blue) <= 1e-9);
    }
    // SDR output saturates BT.709 at white, as the shader does.
    const auto displayed = [](const LinearRgb& bt2020, double white) {
        const auto bt709 = ConvertBt2020ToBt709(bt2020);
        return LinearRgb{std::clamp(bt709.red / white, 0.0, 1.0), std::clamp(bt709.green / white, 0.0, 1.0),
            std::clamp(bt709.blue / white, 0.0, 1.0)};
    };
    const LinearRgb red{8.0, 0.32, 0.32};
    const auto upstream = displayed(UpstreamEnding(EvaluateDcfPicture(*sdr, red), *constants), 1.0);
    const auto output = displayed(EvaluateDcfNits(*sdr, red), 100.0);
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
// peak; the curve, grade and roll-off at upstream's defaults, and no look.
void CheckDefaultLanes(const DcfShaderConstants& sdr, const DcfShaderConstants& hdr)
{
    CheckLanes(sdr.output, {1.0, 1.0, 0.0, 0.0});
    CheckLanes(hdr.output, {0.1, 1000.0, 0.0, 0.0});
    FO4HDR_CHECK(sdr.toneScale[2] == 1.15F);
    FO4HDR_CHECK(sdr.toneScale[3] == 0.04F);
    FO4HDR_CHECK(hdr.toneScale[1] > sdr.toneScale[1]);
    CheckLanes(sdr.curve, {2.25, 0.5, 1.0, 1.0});
    CheckLanes(sdr.grade, {1.0, 1.0, 0.0, 0.0});
    CheckLanes(sdr.rollOff, {0.25, 0.5, 0.2, 0.5});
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
