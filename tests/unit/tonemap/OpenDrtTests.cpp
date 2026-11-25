// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OpenDrt.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace fo4hdr::tests {
namespace {

struct UpstreamVector
{
    LinearRgb input;
    LinearRgb output;
};

// The pinned OpenDRT.dctl compiled as C++ float, preset mode with the Standard
// look and linear Rec.709 input, returning just before its clamp and display
// encoding. Outputs are nits: PQ's 1 is 10000 nits, the sRGB preset's 1 is 100.
constexpr std::array<UpstreamVector, 12> kHdr1000{{
    {{0, 0, 0}, {0.00505366302, 0.00505366188, 0.00505366131}},
    {{0.00999999978, 0.00999999978, 0.00999999978}, {0.117461714, 0.117461677, 0.117461677}},
    {{0.180000007, 0.180000007, 0.180000007}, {14.3185048, 14.3185048, 14.3185013}},
    {{1, 1, 1}, {147.738568, 147.738568, 147.73855}},
    {{16, 16, 16}, {813.021511, 813.021511, 813.021436}},
    {{1000, 1000, 1000}, {1001.61709, 1001.61709, 1001.61701}},
    {{0.180000007, 0.0199999996, 0.00999999978}, {4.82018309, 0.870356671, 0.261260575}},
    {{0.0199999996, 0.150000006, 0.0299999993}, {2.95046542, 7.08749052, 1.76942442}},
    {{0.00999999978, 0.0299999993, 0.25}, {1.34752729, 1.48010527, 13.9214704}},
    {{2.5, 1.20000005, 0.300000012}, {262.274928, 202.878583, 81.50056}},
    {{0.400000006, 0.899999976, 3}, {122.743556, 174.631365, 347.099192}},
    {{40, 6, 1}, {880.127624, 699.44717, 383.771174}}}};
constexpr std::array<UpstreamVector, 6> kHdrPeaks{{
    {{0.180000007, 0.180000007, 0.180000007}, {12.060455, 12.0604527, 12.0604527}},
    {{2.5, 1.20000005, 0.300000012}, {139.081823, 116.512328, 54.2557612}},
    {{40, 6, 1}, {288.689714, 253.436845, 178.441927}},
    {{0.180000007, 0.180000007, 0.180000007}, {16.9185025, 16.918499, 16.9184979}},
    {{2.5, 1.20000005, 0.300000012}, {429.09015, 319.422185, 122.657334}},
    {{40, 6, 1}, {2833.96751, 1967.20466, 795.162842}}}};
constexpr std::array<UpstreamVector, 8> kSdr{{
    {{0, 0, 0}, {0.018127868, 0.0181278694, 0.0181278694}},
    {{0.00999999978, 0.00999999978, 0.00999999978}, {0.249827118, 0.249827094, 0.249827094}},
    {{0.180000007, 0.180000007, 0.180000007}, {12.3731948, 12.3731829, 12.3731859}},
    {{16, 16, 16}, {95.7080066, 95.7080126, 95.7080126}},
    {{0.180000007, 0.0199999996, 0.00999999978}, {8.83599296, 0.558489282, 0.231534871}},
    {{0.00999999978, 0.0299999993, 0.25}, {0.346842315, 1.80594344, 15.08324}},
    {{2.5, 1.20000005, 0.300000012}, {80.7752609, 60.8014464, 27.0541847}},
    {{40, 6, 1}, {111.104393, 89.9849355, 63.9648438}}}};

[[nodiscard]] constexpr ToneMapperParameters OpenDrtSettings(
    double middleGrayNits, double contrast, double shadowToe, double hdrPurity) noexcept
{
    ToneMapperParameters parameters{};
    parameters.openDrtMiddleGrayNits = middleGrayNits;
    parameters.openDrtContrast = contrast;
    parameters.openDrtShadowToe = shadowToe;
    parameters.openDrtHdrPurity = hdrPurity;
    return parameters;
}

// The same source with Display Grey Luminance and HDR Purity set and the look's
// Contrast and Toe replaced after its presets, as stickshift mode sets them. A
// zero peak is the sRGB Display preset.
struct SliderCase
{
    double peak;
    ToneMapperParameters parameters;
    std::array<UpstreamVector, 6> vectors;
};
constexpr std::array<SliderCase, 4> kSliderCases{{
    {1000.0, OpenDrtSettings(25.0, 1.25, 0.05, 1.0), {{
        {{0, 0, 0}, {0.0429727515, 0.042972747, 0.0429727424}},
        {{0.180000007, 0.180000007, 0.180000007}, {35.7962702, 35.7962586, 35.7962539}},
        {{16, 16, 16}, {849.50313, 849.50313, 849.503055}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {15.0094577, 3.38442129, 1.36031973}},
        {{2.5, 1.20000005, 0.300000012}, {378.024764, 292.368326, 118.226679}},
        {{40, 6, 1}, {943.8546, 726.85793, 368.886627}}}}},
    {4000.0, OpenDrtSettings(3.0, 2.0, 0.0, 0.0), {{
        {{0, 0, 0}, {0.00397707481, 0.00397707481, 0.00397707453}},
        {{0.180000007, 0.180000007, 0.180000007}, {5.07555204, 5.07555145, 5.07554971}},
        {{16, 16, 16}, {2337.83901, 2337.83916, 2337.83886}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {1.27065359, 0.211882616, 0.0558946977}},
        {{2.5, 1.20000005, 0.300000012}, {226.847511, 172.390528, 67.2916789}},
        {{40, 6, 1}, {2258.26994, 1858.21414, 1115.63236}}}}},
    {0.0, OpenDrtSettings(16.0, 1.25, 0.0, 0.5), {{
        {{0, 0, 0}, {0.416401541, 0.416401448, 0.416401494}},
        {{0.180000007, 0.180000007, 0.180000007}, {18.9107999, 18.910794, 18.9107955}},
        {{16, 16, 16}, {96.3479042, 96.3479102, 96.3479102}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {18.1903929, 1.54728349, 0.705156848}},
        {{2.5, 1.20000005, 0.300000012}, {84.9540532, 66.9410884, 33.0310553}},
        {{40, 6, 1}, {110.556889, 91.7336643, 67.8978086}}}}},
    {0.0, OpenDrtSettings(4.0, 2.0, 0.1, 0.5), {{
        {{0, 0, 0}, {7.45468355e-05, 7.45468412e-05, 7.45468412e-05}},
        {{0.180000007, 0.180000007, 0.180000007}, {5.66869639, 5.66869602, 5.66869639}},
        {{16, 16, 16}, {95.0488269, 95.0488329, 95.0488329}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {1.39064854, 0.0684350438, 0.0254290935}},
        {{2.5, 1.20000005, 0.300000012}, {78.8828909, 52.7109087, 18.973361}},
        {{40, 6, 1}, {114.820409, 85.8945549, 53.4486234}}}}}}};

// Every combination of the four settings' limits.
[[nodiscard]] ToneMapperParameters CornerSettings(unsigned corner) noexcept
{
    return OpenDrtSettings(
        corner & 1U ? kMaximumOpenDrtMiddleGrayNits : kMinimumOpenDrtMiddleGrayNits,
        corner & 2U ? kMaximumOpenDrtContrast : kMinimumOpenDrtContrast,
        corner & 4U ? kMaximumOpenDrtShadowToe : kMinimumOpenDrtShadowToe,
        corner & 8U ? kMaximumOpenDrtHdrPurity : kMinimumOpenDrtHdrPurity);
}
constexpr unsigned kCornerCount{16};

// The float source against this double port.
[[nodiscard]] bool MatchesUpstream(double actual, double expected) noexcept
{
    return std::abs(actual - expected) <= 2e-5 * std::abs(expected) + 1e-5;
}

void CheckUpstream(const OpenDrtTransform& transform, const UpstreamVector& vector)
{
    const auto actual = EvaluateOpenDrtLutNits(transform, vector.input);
    FO4HDR_CHECK(MatchesUpstream(actual.red, vector.output.red));
    FO4HDR_CHECK(MatchesUpstream(actual.green, vector.output.green));
    FO4HDR_CHECK(MatchesUpstream(actual.blue, vector.output.blue));
}

void TestUpstreamVectors()
{
    const auto hdr1000 = CreateOpenDrtTransform(1000.0);
    FO4HDR_CHECK(hdr1000 != nullptr);
    for (const auto& vector : kHdr1000) CheckUpstream(*hdr1000, vector);
    // The first three vectors are at 300 nits, the others at 4000.
    const auto hdr300 = CreateOpenDrtTransform(300.0);
    const auto hdr4000 = CreateOpenDrtTransform(4000.0);
    FO4HDR_CHECK(hdr300 != nullptr);
    FO4HDR_CHECK(hdr4000 != nullptr);
    for (std::size_t index = 0; index < kHdrPeaks.size(); ++index)
        CheckUpstream(index < 3 ? *hdr300 : *hdr4000, kHdrPeaks[index]);
    const auto sdr = CreateSdrOpenDrtTransform();
    FO4HDR_CHECK(sdr != nullptr);
    for (const auto& vector : kSdr) CheckUpstream(*sdr, vector);
}

void TestUpstreamSliderVectors()
{
    for (const auto& slider : kSliderCases)
    {
        const auto transform = slider.peak == 0.0 ? CreateSdrOpenDrtTransform(slider.parameters) :
            CreateOpenDrtTransform(slider.peak, slider.parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        for (const auto& vector : slider.vectors) CheckUpstream(*transform, vector);
    }
}

// In the dark surround of the PQ preset the tonescale meets its grey target
// exactly, whatever its contrast and toe: Middle Gray boosted by 0.13 of itself
// per stop of peak above 100 nits.
void TestHdrMiddleGray()
{
    for (const auto& parameters : {ToneMapperParameters{}, CornerSettings(0), CornerSettings(kCornerCount - 1)})
        for (const double peak : {300.0, 1000.0, 2000.0, 4000.0})
        {
            const auto transform = CreateOpenDrtTransform(peak, parameters);
            FO4HDR_CHECK(transform != nullptr);
            if (transform == nullptr) continue;
            const auto gray = EvaluateOpenDrtLutNits(*transform, {0.18, 0.18, 0.18});
            const double expected =
                parameters.openDrtMiddleGrayNits * (1.0 + 0.13 * std::log2(peak / 100.0));
            FO4HDR_CHECK(std::abs(gray.green - expected) <= 1e-9 * expected);
            FO4HDR_CHECK(std::abs(gray.red - gray.green) <= 1e-9 * expected);
            FO4HDR_CHECK(std::abs(gray.blue - gray.green) <= 1e-9 * expected);
        }
}

constexpr std::array kPurityColors{LinearRgb{0.18, 0.02, 0.01}, LinearRgb{2.5, 1.2, 0.3},
    LinearRgb{40.0, 6.0, 1.0}, LinearRgb{0.01, 0.03, 0.25}};

// The purity colors' outputs at the defaults with this HDR Purity, at an HDR
// peak or, at a zero peak, in the sRGB Display preset; none when creation fails.
[[nodiscard]] std::vector<LinearRgb> PurityOutputs(double peak, double hdrPurity)
{
    const auto parameters = OpenDrtSettings(10.0, 1.66, 0.003, hdrPurity);
    const auto transform = peak == 0.0 ? CreateSdrOpenDrtTransform(parameters) :
        CreateOpenDrtTransform(peak, parameters);
    std::vector<LinearRgb> outputs;
    if (transform == nullptr) return outputs;
    for (const auto color : kPurityColors) outputs.push_back(EvaluateOpenDrtLutNits(*transform, color));
    return outputs;
}

[[nodiscard]] bool SameRgb(LinearRgb left, LinearRgb right) noexcept
{
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

// HDR Purity moves purity toward the peak's own tonescale only above 100 nits,
// so the SDR preset ignores it while HDR does not.
void TestPurity()
{
    const auto sdrLow = PurityOutputs(0.0, kMinimumOpenDrtHdrPurity);
    const auto sdrHigh = PurityOutputs(0.0, kMaximumOpenDrtHdrPurity);
    const auto hdrLow = PurityOutputs(1000.0, kMinimumOpenDrtHdrPurity);
    const auto hdrHigh = PurityOutputs(1000.0, kMaximumOpenDrtHdrPurity);
    for (const auto* outputs : {&sdrLow, &sdrHigh, &hdrLow, &hdrHigh})
        FO4HDR_CHECK(outputs->size() == kPurityColors.size());
    FO4HDR_CHECK(std::ranges::equal(sdrLow, sdrHigh, SameRgb));
    FO4HDR_CHECK(!std::ranges::equal(hdrLow, hdrHigh, SameRgb));
}

// Each setting's range is valid in both presets, and nothing outside it is.
void TestSettingRanges()
{
    struct Range
    {
        double ToneMapperParameters::* member;
        double minimum, maximum;
    };
    constexpr std::array ranges{
        Range{&ToneMapperParameters::openDrtMiddleGrayNits,
            kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits},
        Range{&ToneMapperParameters::openDrtContrast, kMinimumOpenDrtContrast, kMaximumOpenDrtContrast},
        Range{&ToneMapperParameters::openDrtShadowToe, kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe},
        Range{&ToneMapperParameters::openDrtHdrPurity, kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity}};
    for (const auto& range : ranges)
        for (const double value : {range.minimum, range.maximum, range.minimum - 0.001,
                 range.maximum + 0.001, std::numeric_limits<double>::quiet_NaN()})
        {
            ToneMapperParameters parameters{};
            parameters.*range.member = value;
            const bool valid = value >= range.minimum && value <= range.maximum;
            FO4HDR_CHECK((CreateOpenDrtTransform(1000.0, parameters) != nullptr) == valid);
            FO4HDR_CHECK((CreateSdrOpenDrtTransform(parameters) != nullptr) == valid);
        }
}

void CheckChannels(LinearRgb mapped, double limit)
{
    for (const double channel : {mapped.red, mapped.green, mapped.blue})
    {
        FO4HDR_CHECK(std::isfinite(channel));
        FO4HDR_CHECK(channel >= 0.0);
        FO4HDR_CHECK(channel <= limit);
    }
}

// Neutrals rise monotonically from the lifted black, and every channel stays
// finite and nonnegative before the LUT's containment: at the defaults at most
// 5% over the HDR peak and 20% over SDR white, and at every settings corner, as
// upstream reaches 7% and 23% with bright pure red before its clamp, 10% and 25%.
void CheckRampAndRange(const OpenDrtTransform& transform, double limit)
{
    double previous = 0.0;
    for (int stop = -24; stop <= 16; ++stop)
    {
        const double scene = std::ldexp(1.0, stop);
        const auto neutral = EvaluateOpenDrtLutNits(transform, {scene, scene, scene});
        FO4HDR_CHECK(neutral.green > previous);
        previous = neutral.green;
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0}})
            CheckChannels(EvaluateOpenDrtLutNits(transform, color), limit);
    }
}

void TestRangeAndNeutralRamp()
{
    const auto hdr = CreateOpenDrtTransform(1000.0);
    const auto sdr = CreateSdrOpenDrtTransform();
    FO4HDR_CHECK(hdr != nullptr);
    FO4HDR_CHECK(sdr != nullptr);
    if (hdr == nullptr || sdr == nullptr) return;
    CheckRampAndRange(*hdr, 1050.0);
    CheckRampAndRange(*sdr, 120.0);
    for (unsigned corner = 0; corner < kCornerCount; ++corner)
    {
        const auto parameters = CornerSettings(corner);
        for (const double peak : {300.0, 4000.0})
        {
            const auto transform = CreateOpenDrtTransform(peak, parameters);
            FO4HDR_CHECK(transform != nullptr);
            if (transform != nullptr) CheckRampAndRange(*transform, 1.1 * peak);
        }
        const auto sdrCorner = CreateSdrOpenDrtTransform(parameters);
        FO4HDR_CHECK(sdrCorner != nullptr);
        if (sdrCorner != nullptr) CheckRampAndRange(*sdrCorner, 125.0);
    }
}

void TestInputs()
{
    const auto transform = CreateOpenDrtTransform(1000.0);
    FO4HDR_CHECK(transform != nullptr);
    const auto black = EvaluateOpenDrtLutNits(*transform, {});
    const auto sanitized = EvaluateOpenDrtLutNits(*transform,
        {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0});
    FO4HDR_CHECK(black.green > 0.0);
    FO4HDR_CHECK(sanitized.red == black.red);
    FO4HDR_CHECK(sanitized.green == black.green);
    FO4HDR_CHECK(sanitized.blue == black.blue);
    const auto top = EvaluateOpenDrtLutNits(*transform, {1e30, 1e30, 1e30});
    const auto endpoint = EvaluateOpenDrtLutNits(*transform, {65504.0, 65504.0, 65504.0});
    FO4HDR_CHECK(top.green == endpoint.green);
}

void TestPeaks()
{
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), 99.0, 10001.0,
             std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateOpenDrtTransform(peak) == nullptr);
    FO4HDR_CHECK(CreateOpenDrtTransform(100.0) != nullptr);
}

// Both tables bake at their edges with only OpenDRT's settings in their key,
// and their black keeps OpenDRT's lifted black by turning off the shader's
// black endpoint.
void TestOperatorTables()
{
    constexpr auto openDrt = ProductionToneMapperAlgorithm::openDrt;
    auto parameters = CornerSettings(kCornerCount - 1);
    parameters.gt7ColorBlend = kMinimumGt7ColorBlend;
    const auto hdr = BuildOperatorLut(openDrt, 1000.0, parameters);
    const auto sdr = BuildSdrOperatorLut(openDrt, parameters);
    FO4HDR_CHECK(hdr.IsValid());
    FO4HDR_CHECK(sdr.IsValid());
    FO4HDR_CHECK(hdr.edge == kOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(sdr.edge == kSdrOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(hdr.toneMapperParameters == ActiveToneMapperParameters(openDrt, parameters));
    FO4HDR_CHECK(hdr.toneMapperParameters.openDrtMiddleGrayNits == kMaximumOpenDrtMiddleGrayNits);
    FO4HDR_CHECK(hdr.toneMapperParameters.gt7ColorBlend == ToneMapperParameters{}.gt7ColorBlend);
    FO4HDR_CHECK(hdr.rgba16 != BuildOperatorLut(openDrt, 1000.0).rgba16);
    FO4HDR_CHECK(sdr.displayPeakNits == kOpenDrtSdrPeakNits);
    FO4HDR_CHECK(SdrOperatorWhiteNits(openDrt) == kOpenDrtSdrPeakNits);
    FO4HDR_CHECK(hdr.rgba16.size() > 3U);
    FO4HDR_CHECK(sdr.rgba16.size() > 3U);
    FO4HDR_CHECK(hdr.rgba16[3] == 0U);
    FO4HDR_CHECK(sdr.rgba16[3] == 0U);
    const auto contained = ContainSdrOperatorOutput(openDrt, {1.2, 0.5, -0.1});
    FO4HDR_CHECK(contained.red == 1.0);
    FO4HDR_CHECK(contained.green == 0.5);
    FO4HDR_CHECK(contained.blue == 0.0);
}

}  // namespace

void RunOpenDrtTests()
{
    TestUpstreamVectors();
    TestUpstreamSliderVectors();
    TestHdrMiddleGray();
    TestPurity();
    TestSettingRanges();
    TestRangeAndNeutralRamp();
    TestInputs();
    TestPeaks();
    TestOperatorTables();
}

}  // namespace fo4hdr::tests
