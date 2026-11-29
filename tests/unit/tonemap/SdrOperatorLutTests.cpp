// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>

namespace fo4hdr::tests {
namespace {

constexpr std::array kSdrAlgorithms{ProductionToneMapperAlgorithm::aces2,
    ProductionToneMapperAlgorithm::agX, ProductionToneMapperAlgorithm::gt7};

[[nodiscard]] bool IsContained(LinearRgb value)
{
    return std::ranges::all_of(std::array{value.red, value.green, value.blue},
        [](double channel) { return std::isfinite(channel) && channel >= 0.0 && channel <= 1.0; });
}

[[nodiscard]] double Bt709Luminance(LinearRgb value)
{
    return 0.2126 * value.red + 0.7152 * value.green + 0.0722 * value.blue;
}

[[nodiscard]] bool ApproxRgb(LinearRgb actual, LinearRgb expected, double tolerance)
{
    return test::Approx(actual.red, expected.red, tolerance) &&
        test::Approx(actual.green, expected.green, tolerance) &&
        test::Approx(actual.blue, expected.blue, tolerance);
}

void CheckSdrContainment(ProductionToneMapperAlgorithm algorithm)
{
    // GT7's BT.2020 round trip may move an in-range neutral by rounding only.
    FO4HDR_CHECK(ApproxRgb(ContainSdrOperatorOutput(algorithm, {0.18, 0.18, 0.18}),
        {0.18, 0.18, 0.18}, 1.0e-12));
    for (const auto& value : {LinearRgb{-0.2, 0.5, 0.3}, LinearRgb{1.4, 0.2, 0.1},
             LinearRgb{2.0, 2.0, 2.0}, LinearRgb{-1.0, -1.0, -1.0}})
        FO4HDR_CHECK(IsContained(ContainSdrOperatorOutput(algorithm, value)));
    FO4HDR_CHECK(ApproxRgb(ContainSdrOperatorOutput(
        algorithm, {std::numeric_limits<double>::quiet_NaN(), 0.5, 0.5}), {}, 0.0));
}

// ACES2 clamps each channel like its preset. AgX lifts a negative channel to
// zero and returns to the color's BT.709 luminance, so the other channels keep
// their ratio instead of contracting toward that luminance; luminance at or
// above white becomes white.
void CheckAces2AndAgxContainment()
{
    FO4HDR_CHECK(ApproxRgb(ContainSdrOperatorOutput(ProductionToneMapperAlgorithm::aces2,
        {-0.2, 0.5, 1.4}), {0.0, 0.5, 1.0}, 0.0));
    const LinearRgb negative{-0.01, 0.01, 0.17};
    const auto lifted = ContainSdrOperatorOutput(ProductionToneMapperAlgorithm::agX, negative);
    FO4HDR_CHECK(IsContained(lifted) && lifted.red == 0.0);
    FO4HDR_CHECK(test::Approx(Bt709Luminance(lifted), Bt709Luminance(negative), 1.0e-12));
    FO4HDR_CHECK(test::Approx(lifted.green * negative.blue, negative.green * lifted.blue,
        1.0e-12));
    FO4HDR_CHECK(ApproxRgb(ContainSdrOperatorOutput(ProductionToneMapperAlgorithm::agX,
        {1.3, 1.0, 0.6}), {1.0, 1.0, 1.0}, 0.0));
}

// A color that still exceeds BT.709 white, after GT7's BT.2020 clip or as AgX's
// output, keeps its luminance and chroma direction while chroma contracts into
// range, instead of losing a channel. Colors well inside BT.709 are unchanged.
void CheckLuminanceFit(ProductionToneMapperAlgorithm algorithm, LinearRgb input,
    LinearRgb overWhite)
{
    const auto fitted = ContainSdrOperatorOutput(algorithm, input);
    FO4HDR_CHECK(IsContained(fitted));
    FO4HDR_CHECK(overWhite.red > 1.0);
    const auto luminance = Bt709Luminance(overWhite);
    FO4HDR_CHECK(test::Approx(Bt709Luminance(fitted), luminance, 1.0e-12));
    const auto scale = (fitted.red - luminance) / (overWhite.red - luminance);
    FO4HDR_CHECK(scale > 0.0 && scale < 1.0);
    const auto toward = [=](double channel) { return luminance + scale * (channel - luminance); };
    FO4HDR_CHECK(ApproxRgb(fitted,
        {toward(overWhite.red), toward(overWhite.green), toward(overWhite.blue)}, 1.0e-12));
    FO4HDR_CHECK(ApproxRgb(ContainSdrOperatorOutput(algorithm, {0.5, 0.3, 0.2}),
        {0.5, 0.3, 0.2}, 1.0e-12));
}

void TestSdrContainment()
{
    for (const auto algorithm : kSdrAlgorithms)
        CheckSdrContainment(algorithm);
    CheckAces2AndAgxContainment();
    // GT7 first clips each BT.2020 channel at white like its official sample.
    CheckLuminanceFit(ProductionToneMapperAlgorithm::gt7, ConvertBt2020ToBt709({1.3, 0.4, 0.2}),
        ConvertBt2020ToBt709({1.0, 0.4, 0.2}));
    CheckLuminanceFit(ProductionToneMapperAlgorithm::agX, {1.4, 0.6, 0.5}, {1.4, 0.6, 0.5});
}

// Tint, adjacent jitter and running drawdown against the response, in the 8-bit
// gamma 2.2 codes SDR is shown in, against the CPU bounds.
void CheckSdrNeutral(const OperatorLutData& lut)
{
    const auto statistics = test::EvaluateOperatorLutNeutrals(lut);
    std::fprintf(stdout, "neutral SDR LUT CPU algorithm=%u look=%u samples=%zu "
        "tint_max_codes=%.9f/%.2f adjacent_jitter_max_codes=%.9f/%.2f "
        "running_max_drawdown_codes=%.9f/%.2f\n",
        static_cast<unsigned>(lut.algorithm), static_cast<unsigned>(lut.toneMapperParameters.agxLook),
        test::kOperatorLutNeutralSampleCount, statistics.maximumTintCodes, test::kOperatorLutNeutralTintCodes,
        statistics.maximumAdjacentDecreaseCodes, test::kOperatorLutNeutralJitterCodes,
        statistics.maximumDrawdownCodes, test::kOperatorLutNeutralDrawdownCodes);
    FO4HDR_CHECK(statistics.Passes());
}

// SDR gray bounds count the 8-bit gamma 2.2 codes of the contained output, and HDR
// ones the 10-bit PQ codes of its nits; a prepared reference counts the same.
void TestNeutralDisplayCodes()
{
    using enum ProductionToneMapperAlgorithm;
    const auto sdr = BuildSdrOperatorLut(gt7);
    FO4HDR_CHECK(sdr.IsValid());
    if (!sdr.IsValid()) return;
    const auto codes = test::OperatorLutDisplayCodes(sdr, {0.0, 0.18, 1.0});
    FO4HDR_CHECK(codes[0] == 0.0 && codes[2] == 255.0);
    FO4HDR_CHECK(test::Approx(codes[1], 255.0 * std::pow(0.18, 1.0 / 2.2), 1.0e-12));
    FO4HDR_CHECK(test::OperatorLutDisplayCodes(sdr, {-0.1, 1.2, 1.0}) == (std::array{0.0, 255.0, 255.0}));
    const auto hdr = BuildOperatorLut(gt7, 1000.0, {});
    FO4HDR_CHECK(test::OperatorLutDisplayCodes(hdr, {203.0, 203.0, 203.0})[1] == 1023.0 * EncodeSt2084Pq(203.0));

    test::OperatorLutPreparedReference reference;
    FO4HDR_CHECK(reference.Prepare(sdr));
    const auto direct = test::EvaluateOperatorLutNeutrals(sdr);
    const auto prepared = test::EvaluateOperatorLutNeutrals(sdr, reference);
    FO4HDR_CHECK(prepared.maximumTintCodes == direct.maximumTintCodes);
    FO4HDR_CHECK(prepared.maximumAdjacentDecreaseCodes == direct.maximumAdjacentDecreaseCodes);
    FO4HDR_CHECK(prepared.maximumDrawdownCodes == direct.maximumDrawdownCodes);
    FO4HDR_CHECK(prepared.maximumErrorNits == direct.maximumErrorNits);
}

// Drawdown counts only what a table adds to its response's own fall, and the
// tint bound is the recorded table's: 3 codes in spektrafilm's HDR tables.
void TestNeutralBoundsFollowTheResponse()
{
    using enum ProductionToneMapperAlgorithm;
    const auto sdr = BuildSdrOperatorLut(gt7);
    FO4HDR_CHECK(sdr.IsValid());
    if (!sdr.IsValid()) return;
    // Grays whose response rises to 0.5 and falls back to 0.4.
    constexpr std::array response{0.2, 0.5, 0.4};
    constexpr std::array fallsFurther{0.2, 0.5, 0.3};
    test::OperatorLutNeutralStatistics follows;
    test::OperatorLutNeutralStatistics further;
    for (std::size_t index = 0; index < response.size(); ++index)
    {
        const LinearRgb gray{response[index], response[index], response[index]};
        follows.Record(sdr, gray, gray, index);
        further.Record(sdr, gray, {fallsFurther[index], fallsFurther[index], fallsFurther[index]}, index);
    }
    const auto code = [&sdr](double gray) { return test::OperatorLutDisplayCodes(sdr, {gray, gray, gray})[0]; };
    FO4HDR_CHECK(follows.maximumDrawdownCodes == 0.0);
    FO4HDR_CHECK(test::Approx(further.maximumDrawdownCodes, code(0.4) - code(0.3), 1.0e-12));

    OperatorLutData film;
    film.algorithm = spektrafilm;
    FO4HDR_CHECK(test::OperatorLutNeutralTintCodes(film) == test::kSpektrafilmHdrNeutralTintCodes);
    film.target = OperatorLutTarget::sdr;
    FO4HDR_CHECK(test::OperatorLutNeutralTintCodes(film) == test::kOperatorLutNeutralTintCodes);
    FO4HDR_CHECK(follows.tintLimitCodes == test::kOperatorLutNeutralTintCodes);
    test::OperatorLutNeutralStatistics tinted;
    tinted.maximumTintCodes = 2.5;
    FO4HDR_CHECK(!tinted.TintPasses());
    tinted.tintLimitCodes = test::kSpektrafilmHdrNeutralTintCodes;
    FO4HDR_CHECK(tinted.TintPasses());
}

// Recorded exceptions are spektrafilm pairs at one target each, and every one
// ships at the size cap.
void TestRecordedExceptions()
{
    OperatorLutData table;
    table.algorithm = ProductionToneMapperAlgorithm::spektrafilm;
    std::size_t recorded{};
    for (const auto target : {OperatorLutTarget::hdr10, OperatorLutTarget::sdr})
        for (std::size_t film = 0; film < kSpektrafilmFilmCount; ++film)
            for (std::size_t print = 0; print < kSpektrafilmPrintCount; ++print)
            {
                table.target = target;
                table.toneMapperParameters.spektrafilm.film = static_cast<SpektrafilmFilm>(film);
                table.toneMapperParameters.spektrafilm.print = static_cast<SpektrafilmPrint>(print);
                if (!test::IsRecordedOperatorLutException(table)) continue;
                ++recorded;
                FO4HDR_CHECK(QualifiedOperatorLutEdge(table.algorithm, target, table.toneMapperParameters) ==
                    test::kOperatorLutSizeCapEdge);
            }
    FO4HDR_CHECK(recorded == 17U);
    table.toneMapperParameters = {};
    table.toneMapperParameters.spektrafilm.film = SpektrafilmFilm::kodakPortra800Push2;
    table.toneMapperParameters.spektrafilm.print = SpektrafilmPrint::kodak2383;
    table.target = OperatorLutTarget::hdr10;
    FO4HDR_CHECK(test::IsRecordedOperatorLutException(table));
    table.algorithm = ProductionToneMapperAlgorithm::gt7;
    FO4HDR_CHECK(!test::IsRecordedOperatorLutException(table));
}

void CheckSdrOperatorLut(ProductionToneMapperAlgorithm algorithm)
{
    const auto lut = BuildSdrOperatorLut(algorithm);
    FO4HDR_CHECK(lut.IsValid());
    if (!lut.IsValid()) return;
    FO4HDR_CHECK(lut.target == OperatorLutTarget::sdr);
    FO4HDR_CHECK(lut.displayPeakNits == SdrOperatorWhiteNits(algorithm));
    FO4HDR_CHECK(lut.edge == SdrOperatorLutEdge(algorithm));
    FO4HDR_CHECK(lut.edge >= 32U);
    const auto shaper = OperatorLutShaperParameters(algorithm, lut.displayPeakNits);
    FO4HDR_CHECK(std::isfinite(shaper[0]) && shaper[0] > 0.0F && shaper[0] < 1.0F);
    // An SDR table is never valid as an HDR table or at another white.
    auto relabeled = lut;
    relabeled.target = OperatorLutTarget::hdr10;
    FO4HDR_CHECK(!relabeled.IsValid());
    relabeled = lut;
    relabeled.displayPeakNits = 1000.0;
    FO4HDR_CHECK(!relabeled.IsValid());

    const auto black = test::SampleOperatorLut(lut, {});
    FO4HDR_CHECK(black.red == 0.0 && black.green == 0.0 && black.blue == 0.0);
    bool contained{true};
    for (const auto scene : test::BuildOperatorLutCorpus(lut.displayPeakNits))
        contained = contained && IsContained(test::SampleOperatorLut(lut, scene));
    FO4HDR_CHECK(contained);

    const auto quality = test::EvaluateOperatorLutQuality(lut);
    std::fprintf(stdout, "SDR operator LUT CPU quality algorithm=%u white=%.0f samples=%u "
        "max_delta_e_itp=%.9f broad_p99_delta_e_itp=%.9f holdout_p99_delta_e_itp=%.9f\n",
        static_cast<unsigned>(algorithm), lut.displayPeakNits, quality.sampleCount,
        quality.maximumDeltaEItp, quality.broadP99DeltaEItp, quality.holdoutP99DeltaEItp);
    FO4HDR_CHECK(quality.MeetsPracticalLimit(lut));
    CheckSdrNeutral(lut);
}

// SDR AgX gives the logarithmic shaper term 0.5 of the coordinate; HDR gives 0.4.
void TestSdrAgxShaperWeight()
{
    constexpr auto agx = ProductionToneMapperAlgorithm::agX;
    const auto logSpan = std::log2(kOperatorLutSceneMaximum + OperatorLutInputOffset(agx)) + 16.0;
    FO4HDR_CHECK(test::Approx(OperatorLutShaperParameters(agx, SdrOperatorWhiteNits(agx))[3],
        0.5 / logSpan, 1.0e-8));
    FO4HDR_CHECK(test::Approx(OperatorLutShaperParameters(agx, 1000.0)[3], 0.4 / logSpan, 1.0e-8));
}

// The ACES2 arctangent spans width 3 at its SDR white and 2 at HDR peaks; the
// shaper minimum at the 2^-16 input offset exposes it.
void TestSdrAces2ShaperWidth()
{
    constexpr auto aces2 = ProductionToneMapperAlgorithm::aces2;
    FO4HDR_CHECK(test::Approx(OperatorLutInputShaperMinimum(aces2, SdrOperatorWhiteNits(aces2)),
        std::atan((-16.0 - 2.4) / 3.0), 1.0e-12));
    for (const auto peak : {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits})
        FO4HDR_CHECK(test::Approx(OperatorLutInputShaperMinimum(aces2, peak),
            std::atan((-16.0 - 2.4) / 2.0), 1.0e-12));
}

void TestSdrBuildRequests()
{
    FO4HDR_CHECK(SdrOperatorWhiteNits(ProductionToneMapperAlgorithm::native) == 0.0);
    FO4HDR_CHECK(SdrOperatorLutEdge(ProductionToneMapperAlgorithm::native) == 0U);
    FO4HDR_CHECK(!BuildSdrOperatorLut(ProductionToneMapperAlgorithm::native).IsValid());
    FO4HDR_CHECK(!BuildSdrOperatorLut(ProductionToneMapperAlgorithm::agX,
        {.agxContrast = kMaximumAgxContrast + 0.1}).IsValid());
    FO4HDR_CHECK(!BuildSdrOperatorLut(ProductionToneMapperAlgorithm::agX,
        {.agxMiddleGrayEv = 0.1}).IsValid());
    FO4HDR_CHECK(!BuildSdrOperatorLut(ProductionToneMapperAlgorithm::gt7,
        {.gt7ShoulderStart = kMinimumSdrGt7ShoulderStart - 0.001}).IsValid());
}

}  // namespace

void RunSdrOperatorLutTests()
{
    TestSdrContainment();
    TestSdrAgxShaperWeight();
    TestSdrAces2ShaperWidth();
    TestSdrBuildRequests();
    TestNeutralDisplayCodes();
    TestNeutralBoundsFollowTheResponse();
    TestRecordedExceptions();
    for (const auto algorithm : kSdrAlgorithms)
        CheckSdrOperatorLut(algorithm);
    // Each AgX look's own SDR table meets the same neutral bounds at its own defaults.
    auto punchy = kDefaultSdrToneMapperParameters;
    punchy.agxLook = AgxLook::punchy;
    const auto punchyLut = BuildSdrOperatorLut(ProductionToneMapperAlgorithm::agX, punchy);
    FO4HDR_CHECK(punchyLut.IsValid());
    if (punchyLut.IsValid()) CheckSdrNeutral(punchyLut);
    // OpenDRT lifts black too; its table meets the same neutral bounds.
    const auto openDrtLut = BuildSdrOperatorLut(ProductionToneMapperAlgorithm::openDrt);
    FO4HDR_CHECK(openDrtLut.IsValid());
    if (openDrtLut.IsValid()) CheckSdrNeutral(openDrtLut);
}

}  // namespace fo4hdr::tests
