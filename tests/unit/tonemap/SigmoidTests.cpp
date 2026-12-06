// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"
#include "SigmoidOracle.generated.hpp"
#include "TestHarness.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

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

[[nodiscard]] SigmoidParameters OracleSettings(const oracle::Case& source) noexcept
{
    return {.colorProcessing =
                source.rgbRatio ? SigmoidColorProcessing::rgbRatio : SigmoidColorProcessing::perChannel,
        .contrast = Decimal(source.contrast),
        .skew = Decimal(source.skew),
        .preserveHuePercent = Decimal(source.preserveHuePercent),
        // Target Black is in hundredths of upstream's percent.
        .targetBlack = Decimal(source.targetBlackPercent) * 100.0};
}

// A zero peak is upstream's SDR output.
[[nodiscard]] SigmoidTransformHandle CreateAt(double peak, const SigmoidParameters& settings) noexcept
{
    auto parameters = peak == 0.0 ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    parameters.sigmoid = settings;
    return peak == 0.0 ? CreateSdrSigmoidTransform(parameters) : CreateSigmoidTransform(peak, parameters);
}

// Upstream's float pixel path against this double port, in relative units.
[[nodiscard]] bool MatchesOracle(double port, double source) noexcept
{
    return std::abs(port - source) <= 2e-5 * std::abs(source) + 1e-7;
}

[[nodiscard]] bool SameRgb(LinearRgb left, LinearRgb right) noexcept
{
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

// darktable sigmoid's own float32 code at each case's settings and peak, the
// curve fit's float rounding included.
void TestOracleVectors()
{
    std::array<SigmoidTransformHandle, oracle::kCases.size()> transforms;
    for (std::size_t index = 0; index < transforms.size(); ++index)
    {
        const auto& source = oracle::kCases[index];
        transforms[index] = CreateAt(source.peakNits, OracleSettings(source));
        FO4HDR_CHECK(transforms[index] != nullptr);
    }
    for (const auto& vector : oracle::kVectors)
    {
        const auto& transform = transforms[static_cast<std::size_t>(vector.caseIndex)];
        if (transform == nullptr) continue;
        const auto nits = EvaluateSigmoidLutNits(*transform, {vector.red, vector.green, vector.blue});
        FO4HDR_CHECK(MatchesOracle(nits.red / kSceneReferenceWhiteNits, vector.outRed));
        FO4HDR_CHECK(MatchesOracle(nits.green / kSceneReferenceWhiteNits, vector.outGreen));
        FO4HDR_CHECK(MatchesOracle(nits.blue / kSceneReferenceWhiteNits, vector.outBlue));
    }
}

constexpr std::array kPeaks{0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};

// Every settings corner in both color processing modes.
[[nodiscard]] SigmoidParameters Corner(unsigned corner) noexcept
{
    return {.colorProcessing = corner & 1U ? SigmoidColorProcessing::rgbRatio : SigmoidColorProcessing::perChannel,
        .contrast = corner & 2U ? kMaximumSigmoidContrast : kMinimumSigmoidContrast,
        .skew = corner & 4U ? kMaximumSigmoidSkew : -kMaximumSigmoidSkew,
        .preserveHuePercent = corner & 8U ? kMaximumSigmoidPreserveHuePercent : 0.0,
        .targetBlack = corner & 16U ? kMaximumSigmoidTargetBlack : 0.0};
}
constexpr unsigned kCornerCount{32};

// The fit keeps MIDDLE_GREY in place, neutral, in SDR and at every peak.
void TestMiddleGrey()
{
    for (unsigned corner = 0; corner <= kCornerCount; ++corner)
        for (const double peak : kPeaks)
        {
            const auto transform = CreateAt(peak, corner == kCornerCount ? SigmoidParameters{} : Corner(corner));
            FO4HDR_CHECK(transform != nullptr);
            if (transform == nullptr) continue;
            const auto grey = EvaluateSigmoidLutNits(*transform, {kMiddleGrey, kMiddleGrey, kMiddleGrey});
            const double expected = kMiddleGrey * kSceneReferenceWhiteNits;
            FO4HDR_CHECK(std::abs(grey.green - expected) <= 1e-5 * expected);
            FO4HDR_CHECK(std::abs(grey.red - grey.green) <= 1e-6 * expected);
            FO4HDR_CHECK(std::abs(grey.blue - grey.green) <= 1e-6 * expected);
        }
}

// The defaults also reach 99% of the target white, SDR white or "follow output
// peak", by the FP16 maximum; a low Contrast with a negative Skew approaches it
// more slowly, and a high Contrast meets it in double precision.
void CheckRamp(const SigmoidTransform& transform, double peak, double targetBlack, bool defaults)
{
    const double white = peak == 0.0 ? kSceneReferenceWhiteNits : peak;
    const double black = targetBlack / 10000.0 * kSceneReferenceWhiteNits;
    double previous = EvaluateSigmoidLutNits(transform, {}).green;
    FO4HDR_CHECK(std::abs(previous - black) <= 1e-6 * white);
    for (int stop = -24; stop <= 16; ++stop)
    {
        const double scene = std::ldexp(1.0, stop);
        const auto neutral = EvaluateSigmoidLutNits(transform, {scene, scene, scene});
        FO4HDR_CHECK(neutral.green > previous || neutral.green >= white * (1.0 - 1e-6));
        FO4HDR_CHECK(neutral.green < white * (1.0 + 1e-6));
        previous = neutral.green;
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0}})
        {
            const auto mapped = EvaluateSigmoidLutNits(transform, color);
            for (const double channel : {mapped.red, mapped.green, mapped.blue})
                FO4HDR_CHECK(std::isfinite(channel));
        }
    }
    if (defaults) FO4HDR_CHECK(EvaluateSigmoidLutNits(transform, {65504.0, 65504.0, 65504.0}).green > 0.99 * white);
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
            if (transform != nullptr) CheckRamp(*transform, peak, settings.targetBlack, corner == kCornerCount);
        }
    }
}

constexpr std::array kInputs{LinearRgb{}, LinearRgb{0.18, 0.18, 0.18}, LinearRgb{0.5, 0.3, 0.1},
    LinearRgb{0.01, 0.03, 0.25}, LinearRgb{2.5, 1.2, 0.3}, LinearRgb{40.0, 6.0, 1.0}};

[[nodiscard]] bool SameOutputs(const SigmoidTransform& left, const SigmoidTransform& right) noexcept
{
    return std::ranges::all_of(kInputs, [&](LinearRgb input) {
        return SameRgb(EvaluateSigmoidLutNits(left, input), EvaluateSigmoidLutNits(right, input));
    });
}

// Preserve Hue acts only on the per-channel path.
void TestPreserveHue()
{
    for (const auto mode : {SigmoidColorProcessing::perChannel, SigmoidColorProcessing::rgbRatio})
    {
        const auto kept = CreateAt(1000.0, {.colorProcessing = mode});
        const auto none = CreateAt(1000.0, {.colorProcessing = mode, .preserveHuePercent = 0.0});
        FO4HDR_CHECK(kept && none);
        if (kept && none) FO4HDR_CHECK(SameOutputs(*kept, *none) == (mode == SigmoidColorProcessing::rgbRatio));
    }
}

// Each setting's range is valid in both profiles, and nothing outside it is.
void TestSettingRanges()
{
    struct Range
    {
        double SigmoidParameters::* member;
        double minimum, maximum;
    };
    constexpr std::array ranges{Range{&SigmoidParameters::contrast, kMinimumSigmoidContrast, kMaximumSigmoidContrast},
        Range{&SigmoidParameters::skew, -kMaximumSigmoidSkew, kMaximumSigmoidSkew},
        Range{&SigmoidParameters::preserveHuePercent, 0.0, kMaximumSigmoidPreserveHuePercent},
        Range{&SigmoidParameters::targetBlack, 0.0, kMaximumSigmoidTargetBlack}};
    for (const auto& range : ranges)
        for (const double value : {range.minimum, range.maximum, range.minimum - 0.001, range.maximum + 0.001,
                 std::numeric_limits<double>::quiet_NaN()})
        {
            SigmoidParameters settings{};
            settings.*range.member = value;
            const bool valid = value >= range.minimum && value <= range.maximum;
            FO4HDR_CHECK((CreateAt(1000.0, settings) != nullptr) == valid);
            FO4HDR_CHECK((CreateAt(0.0, settings) != nullptr) == valid);
        }
    const SigmoidParameters unknown{.colorProcessing = static_cast<SigmoidColorProcessing>(2)};
    FO4HDR_CHECK(CreateAt(1000.0, unknown) == nullptr);
    FO4HDR_CHECK(CreateAt(0.0, unknown) == nullptr);
}

void TestInputsAndPeaks()
{
    const auto transform = CreateAt(1000.0, {});
    FO4HDR_CHECK(transform != nullptr);
    if (transform == nullptr) return;
    const auto black = EvaluateSigmoidLutNits(*transform, {});
    FO4HDR_CHECK(SameRgb(black, EvaluateSigmoidLutNits(*transform, {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0})));
    FO4HDR_CHECK(SameRgb(EvaluateSigmoidLutNits(*transform, {1e30, 1e30, 1e30}),
        EvaluateSigmoidLutNits(*transform, {65504.0, 65504.0, 65504.0})));
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), kMinimumDisplayPeakNits - 1.0,
             kMaximumDisplayPeakNits + 1.0, std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateSigmoidTransform(peak) == nullptr);
    FO4HDR_CHECK(CreateSigmoidTransform(kMinimumDisplayPeakNits) != nullptr);
    FO4HDR_CHECK(CreateSigmoidTransform(kMaximumDisplayPeakNits) != nullptr);
}

// Both tables bake at their color processing's edges, RGB Ratio's at the size
// cap, with only sigmoid's settings in their key, and their black keeps the target
// black by turning off the shader's black endpoint; at Target Black 0 the endpoint
// stays on and exact black stays black.
void TestOperatorTables()
{
    constexpr std::array<std::array<std::uint32_t, 2>, kSigmoidColorProcessingCount> measured{{{64, 45}, {96, 96}}};
    FO4HDR_CHECK(kSigmoidColorProcessingOperatorLutEdges == measured);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kSigmoid, OperatorLutTarget::hdr10, ToneMapperParameters{}) == 64U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kSigmoid, OperatorLutTarget::sdr, ToneMapperParameters{}) == 45U);
    auto parameters = ToneMapperParameters{};
    parameters.sigmoid = Corner(kCornerCount - 1U);
    parameters.openDrtContrast = kMinimumOpenDrtContrast;
    const auto hdr = BuildOperatorLut(kSigmoid, 1000.0, parameters);
    const auto sdr = BuildSdrOperatorLut(kSigmoid, parameters);
    FO4HDR_CHECK(hdr.IsValid());
    FO4HDR_CHECK(sdr.IsValid());
    FO4HDR_CHECK(hdr.edge == 96U && sdr.edge == 96U);
    FO4HDR_CHECK(hdr.toneMapperParameters == ActiveToneMapperParameters(kSigmoid, parameters));
    FO4HDR_CHECK(hdr.toneMapperParameters.sigmoid == parameters.sigmoid);
    FO4HDR_CHECK(hdr.toneMapperParameters.openDrtContrast == ToneMapperParameters{}.openDrtContrast);
    FO4HDR_CHECK(hdr.rgba16 != BuildOperatorLut(kSigmoid, 1000.0).rgba16);
    FO4HDR_CHECK(sdr.displayPeakNits == kSigmoidSdrPeakNits);
    FO4HDR_CHECK(SdrOperatorWhiteNits(kSigmoid) == kSigmoidSdrPeakNits);
    FO4HDR_CHECK(hdr.rgba16.size() > 3U && hdr.rgba16[3] == 0U);
    FO4HDR_CHECK(sdr.rgba16.size() > 3U && sdr.rgba16[3] == 0U);
    auto unlifted = ToneMapperParameters{};
    unlifted.sigmoid.targetBlack = 0.0;
    const auto hdrBlack = BuildOperatorLut(kSigmoid, 1000.0, unlifted);
    const auto sdrBlack = BuildSdrOperatorLut(kSigmoid, unlifted);
    FO4HDR_CHECK(hdrBlack.IsValid() && test::HalfToDouble(hdrBlack.rgba16[3]) == 1.0);
    FO4HDR_CHECK(sdrBlack.IsValid() && test::HalfToDouble(sdrBlack.rgba16[3]) == 1.0);
    if (hdrBlack.IsValid()) FO4HDR_CHECK(SameRgb(test::SampleOperatorLut(hdrBlack, {}), {}));
    const auto contained = ContainSdrOperatorOutput(kSigmoid, {1.2, 0.5, -0.1});
    FO4HDR_CHECK(contained.red == 1.0);
    FO4HDR_CHECK(contained.green == 0.5);
    FO4HDR_CHECK(contained.blue == 0.0);
}

}  // namespace

void RunSigmoidTests()
{
    TestOracleVectors();
    TestMiddleGrey();
    TestNeutralRamp();
    TestPreserveHue();
    TestSettingRanges();
    TestInputsAndPeaks();
    TestOperatorTables();
}

}  // namespace fo4hdr::tests
