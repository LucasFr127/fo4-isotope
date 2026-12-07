// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include "SigmoidOracle.generated.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string_view>

namespace fo4hdr::tests {
namespace {

namespace oracle = sigmoid_oracle;

constexpr auto kSigmoid = ProductionToneMapperAlgorithm::sigmoid;
// darktable's MIDDLE_GREY, which the fit keeps in place.
constexpr double kMiddleGrey{0.1845};

// The oracle's float settings as the decimal values the INI holds.
[[nodiscard]] double Decimal(double value) noexcept
{
    return std::round(value * 1e6) / 1e6;
}

[[nodiscard]] std::array<double, 3> Decimals(const std::array<double, 3>& values) noexcept
{
    return {Decimal(values[0]), Decimal(values[1]), Decimal(values[2])};
}

[[nodiscard]] SigmoidParameters OracleSettings(const oracle::Case& source) noexcept
{
    return {.colorProcessing =
                source.rgbRatio ? SigmoidColorProcessing::rgbRatio : SigmoidColorProcessing::perChannel,
        .contrast = Decimal(source.contrast),
        .skew = Decimal(source.skew),
        .preserveHuePercent = Decimal(source.preserveHuePercent),
        // Target Black is in hundredths of upstream's percent.
        .targetBlack = Decimal(source.targetBlackPercent) * 100.0,
        .attenuationPercent = Decimals(source.attenuationPercent),
        .rotationDegrees = Decimals(source.rotationDegrees),
        .recoverPurityPercent = Decimal(source.purityPercent)};
}

// The settings as Standard's; a zero peak is upstream's SDR output.
[[nodiscard]] ToneMapperParameters ParametersAt(double peak, const SigmoidParameters& settings) noexcept
{
    auto parameters = peak == 0.0 ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    parameters.sigmoid = settings;
    return parameters;
}

[[nodiscard]] SigmoidTransformHandle CreateAt(double peak, const SigmoidParameters& settings) noexcept
{
    const auto parameters = ParametersAt(peak, settings);
    return peak == 0.0 ? CreateSdrSigmoidTransform(parameters) : CreateSigmoidTransform(peak, parameters);
}

// Upstream's float pixel path against this double port, in relative units, within
// 2e-5 of the pixel's largest channel plus 1e-7: the primaries matrices mix the
// channels, so a channel near zero carries the others' rounding.
[[nodiscard]] bool MatchesOracle(const LinearRgb& nits, const oracle::Vector& source) noexcept
{
    const std::array port{nits.red / kSceneReferenceWhiteNits, nits.green / kSceneReferenceWhiteNits,
        nits.blue / kSceneReferenceWhiteNits};
    const std::array expected{source.outRed, source.outGreen, source.outBlue};
    const double largest = std::max({std::abs(expected[0]), std::abs(expected[1]), std::abs(expected[2])});
    for (std::size_t channel = 0; channel < expected.size(); ++channel)
        if (std::abs(port[channel] - expected[channel]) > 2e-5 * largest + 1e-7) return false;
    return true;
}

[[nodiscard]] bool SameRgb(LinearRgb left, LinearRgb right) noexcept
{
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

// Every vector of one oracle case; an unknown case has none, which fails.
void CheckOracleVectors(const SigmoidTransform& transform, int caseIndex)
{
    std::size_t matched{};
    for (const auto& vector : oracle::kVectors)
        if (vector.caseIndex == caseIndex)
        {
            ++matched;
            FO4HDR_CHECK(MatchesOracle(EvaluateSigmoidNits(transform, {vector.red, vector.green, vector.blue}), vector));
        }
    FO4HDR_CHECK(matched > 0);
}

// darktable sigmoid's own float32 code at each case's settings and peak, the
// curve fit's float rounding and the primaries matrices included.
void TestOracleVectors()
{
    for (std::size_t index = 0; index < oracle::kCases.size(); ++index)
    {
        const auto& source = oracle::kCases[index];
        const auto transform = CreateAt(source.peakNits, OracleSettings(source));
        FO4HDR_CHECK(transform != nullptr);
        if (transform != nullptr) CheckOracleVectors(*transform, static_cast<int>(index));
    }
}

// Within 1e-5 of the matrix's largest entry, at least 1: an inverse's float rounding
// grows with its entries.
[[nodiscard]] bool SameRows(const std::array<std::array<float, 4>, 3>& port, const oracle::Rows& source) noexcept
{
    double largest{1.0};
    for (const auto& row : source) largest = std::max({largest, std::abs(row[0]), std::abs(row[1]), std::abs(row[2])});
    for (std::size_t index = 0; index < 9; ++index)
        if (std::abs(port[index / 3][index % 3] - source[index / 3][index % 3]) > 1e-5 * largest) return false;
    return port[0][3] == 0.0F && port[1][3] == 0.0F && port[2][3] == 0.0F;
}

// The fitted curve within 1e-6 of upstream's values.
[[nodiscard]] bool SameCurve(const SigmoidShaderConstants& port, const oracle::Case& source) noexcept
{
    const std::array actual{port.curve0[0], port.curve0[1], port.curve0[2], port.curve0[3], port.curve1[0],
        port.curve1[1]};
    const std::array expected{source.whiteTarget, source.blackTarget, source.paperExposure, source.filmFog,
        source.filmPower, source.paperPower};
    for (std::size_t index = 0; index < expected.size(); ++index)
        if (std::abs(actual[index] - expected[index]) > 1e-6 * std::abs(expected[index]) + 1e-12) return false;
    return true;
}

// The shaders' constants are upstream's fitted curve and primaries matrices.
void TestShaderConstants()
{
    for (const auto& source : oracle::kCases)
    {
        const auto parameters = ParametersAt(source.peakNits, OracleSettings(source));
        const auto constants = source.peakNits == 0.0 ? ComputeSdrSigmoidShaderConstants(parameters) :
            ComputeSigmoidShaderConstants(source.peakNits, parameters);
        FO4HDR_CHECK(constants.has_value());
        if (!constants) continue;
        FO4HDR_CHECK(SameCurve(*constants, source));
        FO4HDR_CHECK(constants->curve1[2] == static_cast<float>(source.preserveHuePercent / 100.0));
        FO4HDR_CHECK(constants->curve1[3] == (source.rgbRatio ? 1.0F : 0.0F));
        FO4HDR_CHECK(SameRows(constants->baseToRendering, source.baseToRendering));
        FO4HDR_CHECK(SameRows(constants->renderingToBase, source.renderingToBase));
    }
    FO4HDR_CHECK(!ComputeSigmoidShaderConstants(kMinimumDisplayPeakNits - 1.0, ToneMapperParameters{}));
    FO4HDR_CHECK(!ComputeSigmoidShaderConstants(std::numeric_limits<double>::quiet_NaN(), ToneMapperParameters{}));
    auto invalid = ToneMapperParameters{};
    invalid.sigmoid.contrast = kMaximumSigmoidContrast + 1.0;
    FO4HDR_CHECK(!ComputeSigmoidShaderConstants(1000.0, invalid));
    FO4HDR_CHECK(!ComputeSdrSigmoidShaderConstants(invalid));
}

// The selected look renders its own settings: each upstream preset matches the
// oracle's case of the same name.
void TestLooks()
{
    struct LookCase
    {
        SigmoidLook look;
        const char* sdrCase;
        const char* hdrCase;
        double peak;
    };
    constexpr std::array looks{
        LookCase{SigmoidLook::aces100NitLike, "aces 100-nit like SDR", "aces 100-nit like 1000", 1000.0},
        LookCase{SigmoidLook::neutralGray, "neutral gray SDR", "neutral gray 2000", 2000.0},
        LookCase{SigmoidLook::reinhard, "reinhard SDR", "reinhard 1000", 1000.0},
        LookCase{SigmoidLook::smooth, "smooth SDR", "smooth 1000", 1000.0}};
    const auto caseIndex = [](std::string_view name) {
        const auto found =
            std::ranges::find_if(oracle::kCases, [name](const oracle::Case& c) { return c.name == name; });
        return static_cast<int>(found - oracle::kCases.begin());
    };
    // Upstream's presets have one set of values for every output.
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.sigmoidLooks == kDefaultSigmoidLooks);
    for (const auto& entry : looks)
    {
        auto hdr = ToneMapperParameters{};
        hdr.sigmoidLook = entry.look;
        auto sdr = kDefaultSdrToneMapperParameters;
        sdr.sigmoidLook = entry.look;
        const auto hdrTransform = CreateSigmoidTransform(entry.peak, hdr);
        const auto sdrTransform = CreateSdrSigmoidTransform(sdr);
        FO4HDR_CHECK(hdrTransform != nullptr && sdrTransform != nullptr);
        if (hdrTransform != nullptr) CheckOracleVectors(*hdrTransform, caseIndex(entry.hdrCase));
        if (sdrTransform != nullptr) CheckOracleVectors(*sdrTransform, caseIndex(entry.sdrCase));
    }
}

constexpr std::array kPeaks{0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};

constexpr unsigned kFirstPrimariesCorner{32};

// The primaries' extremes per channel, at both Preserve Hue ends, with and without
// Recover Purity.
[[nodiscard]] SigmoidParameters PrimariesCorner(unsigned corner) noexcept
{
    const double sign = corner & 1U ? 1.0 : -1.0;
    return {.preserveHuePercent = corner & 2U ? kMaximumSigmoidPreserveHuePercent : 0.0,
        .attenuationPercent = {kMaximumSigmoidAttenuationPercent, 0.0, kMaximumSigmoidAttenuationPercent},
        .rotationDegrees = {sign * kMaximumSigmoidRotationDegrees, -sign * kMaximumSigmoidRotationDegrees,
            sign * kMaximumSigmoidRotationDegrees},
        .recoverPurityPercent = corner & 4U ? kMaximumSigmoidRecoverPurityPercent : 0.0};
}

// Every curve-settings corner in both color processing modes, then the primaries'
// extremes per channel.
[[nodiscard]] SigmoidParameters Corner(unsigned corner) noexcept
{
    if (corner >= kFirstPrimariesCorner) return PrimariesCorner(corner);
    return {.colorProcessing = corner & 1U ? SigmoidColorProcessing::rgbRatio : SigmoidColorProcessing::perChannel,
        .contrast = corner & 2U ? kMaximumSigmoidContrast : kMinimumSigmoidContrast,
        .skew = corner & 4U ? kMaximumSigmoidSkew : -kMaximumSigmoidSkew,
        .preserveHuePercent = corner & 8U ? kMaximumSigmoidPreserveHuePercent : 0.0,
        .targetBlack = corner & 16U ? kMaximumSigmoidTargetBlack : 0.0};
}
constexpr unsigned kCornerCount{40};

// The fit keeps MIDDLE_GREY in place, neutral, in SDR and at every peak; the
// primaries matrices keep white within their float rounding, as upstream's.
void TestMiddleGrey()
{
    for (unsigned corner = 0; corner <= kCornerCount; ++corner)
        for (const double peak : kPeaks)
        {
            const auto transform = CreateAt(peak, corner == kCornerCount ? SigmoidParameters{} : Corner(corner));
            FO4HDR_CHECK(transform != nullptr);
            if (transform == nullptr) continue;
            const auto grey = EvaluateSigmoidNits(*transform, {kMiddleGrey, kMiddleGrey, kMiddleGrey});
            const double expected = kMiddleGrey * kSceneReferenceWhiteNits;
            const double neutral = corner >= kFirstPrimariesCorner && corner < kCornerCount ? 1e-5 : 1e-6;
            FO4HDR_CHECK(std::abs(grey.green - expected) <= 1e-5 * expected);
            FO4HDR_CHECK(std::abs(grey.red - grey.green) <= neutral * expected);
            FO4HDR_CHECK(std::abs(grey.blue - grey.green) <= neutral * expected);
        }
}

struct RampCase
{
    double peak;
    double targetBlack;
    bool defaults;
};

// The defaults also reach 99% of the target white, SDR white or "follow output
// peak", by the FP16 maximum; a low Contrast with a negative Skew approaches it
// more slowly, and a high Contrast meets it in double precision.
void CheckRamp(const SigmoidTransform& transform, const RampCase& ramp)
{
    const double white = ramp.peak == 0.0 ? kSceneReferenceWhiteNits : ramp.peak;
    const double black = ramp.targetBlack / 10000.0 * kSceneReferenceWhiteNits;
    double previous = EvaluateSigmoidNits(transform, {}).green;
    FO4HDR_CHECK(std::abs(previous - black) <= 1e-6 * white);
    for (int stop = -24; stop <= 16; ++stop)
    {
        const double scene = std::ldexp(1.0, stop);
        const auto neutral = EvaluateSigmoidNits(transform, {scene, scene, scene});
        FO4HDR_CHECK(neutral.green > previous || neutral.green >= white * (1.0 - 1e-6));
        FO4HDR_CHECK(neutral.green < white * (1.0 + 1e-6));
        previous = neutral.green;
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0}})
        {
            const auto mapped = EvaluateSigmoidNits(transform, color);
            for (const double channel : {mapped.red, mapped.green, mapped.blue})
                FO4HDR_CHECK(std::isfinite(channel));
        }
    }
    if (ramp.defaults) FO4HDR_CHECK(EvaluateSigmoidNits(transform, {65504.0, 65504.0, 65504.0}).green > 0.99 * white);
}

// Neutrals rise from the target black to the target white at every corner, and
// saturated colors stay finite.
void TestNeutralRamp()
{
    for (unsigned corner = 0; corner <= kCornerCount; ++corner)
    {
        const auto settings = corner == kCornerCount ? SigmoidParameters{} : Corner(corner);
        for (const double peak : kPeaks)
        {
            const auto transform = CreateAt(peak, settings);
            FO4HDR_CHECK(transform != nullptr);
            if (transform != nullptr) CheckRamp(*transform, {peak, settings.targetBlack, corner == kCornerCount});
        }
    }
}

constexpr std::array kInputs{LinearRgb{}, LinearRgb{0.18, 0.18, 0.18}, LinearRgb{0.5, 0.3, 0.1},
    LinearRgb{0.01, 0.03, 0.25}, LinearRgb{2.5, 1.2, 0.3}, LinearRgb{40.0, 6.0, 1.0}};

[[nodiscard]] bool SameOutputs(const SigmoidTransform& left, const SigmoidTransform& right) noexcept
{
    return std::ranges::all_of(kInputs, [&](LinearRgb input) {
        return SameRgb(EvaluateSigmoidNits(left, input), EvaluateSigmoidNits(right, input));
    });
}

// Preserve Hue and the primaries act only on the per-channel path.
void TestPerChannelOnly()
{
    const SigmoidParameters primaries{.attenuationPercent = {20.0, 10.0, 30.0},
        .rotationDegrees = {5.0, -3.0, 8.0}, .recoverPurityPercent = 50.0};
    for (const auto mode : {SigmoidColorProcessing::perChannel, SigmoidColorProcessing::rgbRatio})
    {
        const auto rgbRatio = mode == SigmoidColorProcessing::rgbRatio;
        const auto kept = CreateAt(1000.0, {.colorProcessing = mode});
        const auto none = CreateAt(1000.0, {.colorProcessing = mode, .preserveHuePercent = 0.0});
        auto adjusted = primaries;
        adjusted.colorProcessing = mode;
        const auto inset = CreateAt(1000.0, adjusted);
        const bool created = kept && none && inset;
        FO4HDR_CHECK(created);
        if (!created) continue;
        FO4HDR_CHECK(SameOutputs(*kept, *none) == rgbRatio);
        FO4HDR_CHECK(SameOutputs(*kept, *inset) == rgbRatio);
    }
}

// Each setting's range is valid in both profiles, and nothing outside it is.
void TestSettingRanges()
{
    struct Range
    {
        double& (*field)(SigmoidParameters&) noexcept;
        double minimum, maximum;
    };
    constexpr std::array ranges{
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.contrast; }, kMinimumSigmoidContrast,
            kMaximumSigmoidContrast},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.skew; }, -kMaximumSigmoidSkew,
            kMaximumSigmoidSkew},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.preserveHuePercent; }, 0.0,
            kMaximumSigmoidPreserveHuePercent},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.targetBlack; }, 0.0,
            kMaximumSigmoidTargetBlack},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.attenuationPercent[0]; }, 0.0,
            kMaximumSigmoidAttenuationPercent},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.attenuationPercent[2]; }, 0.0,
            kMaximumSigmoidAttenuationPercent},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.rotationDegrees[1]; },
            -kMaximumSigmoidRotationDegrees, kMaximumSigmoidRotationDegrees},
        Range{[](SigmoidParameters& p) noexcept -> double& { return p.recoverPurityPercent; }, 0.0,
            kMaximumSigmoidRecoverPurityPercent}};
    for (const auto& range : ranges)
        for (const double value : {range.minimum, range.maximum, range.minimum - 0.001, range.maximum + 0.001,
                 std::numeric_limits<double>::quiet_NaN()})
        {
            SigmoidParameters settings{};
            range.field(settings) = value;
            const bool valid = value >= range.minimum && value <= range.maximum;
            FO4HDR_CHECK((CreateAt(1000.0, settings) != nullptr) == valid);
            FO4HDR_CHECK((CreateAt(0.0, settings) != nullptr) == valid);
        }
    const SigmoidParameters unknown{.colorProcessing = static_cast<SigmoidColorProcessing>(2)};
    FO4HDR_CHECK(CreateAt(1000.0, unknown) == nullptr);
    FO4HDR_CHECK(CreateAt(0.0, unknown) == nullptr);
    auto unknownLook = ToneMapperParameters{};
    unknownLook.sigmoidLook = static_cast<SigmoidLook>(kSigmoidLookCount);
    FO4HDR_CHECK(CreateSigmoidTransform(1000.0, unknownLook) == nullptr);
}

void TestInputsAndPeaks()
{
    const auto transform = CreateAt(1000.0, {});
    FO4HDR_CHECK(transform != nullptr);
    if (transform == nullptr) return;
    const auto black = EvaluateSigmoidNits(*transform, {});
    FO4HDR_CHECK(
        SameRgb(black, EvaluateSigmoidNits(*transform, {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0})));
    FO4HDR_CHECK(SameRgb(EvaluateSigmoidNits(*transform, {1e30, 1e30, 1e30}),
        EvaluateSigmoidNits(*transform, {65504.0, 65504.0, 65504.0})));
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), kMinimumDisplayPeakNits - 1.0,
             kMaximumDisplayPeakNits + 1.0, std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateSigmoidTransform(peak) == nullptr);
    FO4HDR_CHECK(CreateSigmoidTransform(kMinimumDisplayPeakNits) != nullptr);
    FO4HDR_CHECK(CreateSigmoidTransform(kMaximumDisplayPeakNits) != nullptr);
}

// sigmoid runs per pixel: it has no table, no edge and no SDR table white.
void TestNoOperatorTable()
{
    FO4HDR_CHECK(OperatorLutEdge(kSigmoid) == 0U);
    FO4HDR_CHECK(SdrOperatorLutEdge(kSigmoid) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kSigmoid, OperatorLutTarget::hdr10, ToneMapperParameters{}) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kSigmoid, OperatorLutTarget::sdr, kDefaultSdrToneMapperParameters) == 0U);
    FO4HDR_CHECK(SdrOperatorWhiteNits(kSigmoid) == 0.0);
    FO4HDR_CHECK(!BuildOperatorLut(kSigmoid, 1000.0).IsValid());
    FO4HDR_CHECK(!BuildSdrOperatorLut(kSigmoid, kDefaultSdrToneMapperParameters).IsValid());
}

}  // namespace

void RunSigmoidTests()
{
    TestOracleVectors();
    TestShaderConstants();
    TestLooks();
    TestMiddleGrey();
    TestNeutralRamp();
    TestPerChannelOnly();
    TestSettingRanges();
    TestInputsAndPeaks();
    TestNoOperatorTable();
}

}  // namespace fo4hdr::tests
