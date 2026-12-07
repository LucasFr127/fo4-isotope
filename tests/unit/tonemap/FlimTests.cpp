// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Flim.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FlimOracle.generated.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string_view>

namespace fo4hdr::tests {
namespace {

namespace oracle = flim_oracle;

constexpr auto kFlim = ProductionToneMapperAlgorithm::flim;
constexpr double kMiddleGray{0.18};
// The port matches upstream's float64 code to its rounding; main.py's presets differ
// from the looks' three-decimal defaults by at most 5.2e-5 of white.
constexpr double kPortTolerance{1e-9};
constexpr double kPresetTolerance{1e-4};
constexpr std::array kPeaks{0.0, kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits};

using Rgb = std::array<double, 3>;

// The settings as Standard's; a zero peak is the SDR picture.
[[nodiscard]] FlimTransformHandle CreateAt(double peak, const FlimParameters& settings) noexcept
{
    auto parameters = peak == 0.0 ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    parameters.flim = settings;
    return peak == 0.0 ? CreateSdrFlimTransform(parameters) : CreateFlimTransform(peak, parameters);
}

// The output back in display-linear BT.709, 1 at 203 nits.
[[nodiscard]] Rgb Picture(const FlimTransform& transform, const LinearRgb& scene) noexcept
{
    const auto bt709 = ConvertBt2020ToBt709(EvaluateFlimNits(transform, scene));
    return {bt709.red / kSceneReferenceWhiteNits, bt709.green / kSceneReferenceWhiteNits,
        bt709.blue / kSceneReferenceWhiteNits};
}

[[nodiscard]] double Luminance(const Rgb& rgb) noexcept
{
    return 0.2126390058715104 * rgb[0] + 0.7151686787677559 * rgb[1] + 0.0721923153607337 * rgb[2];
}

[[nodiscard]] double Neutral(const FlimTransform& transform, double scene) noexcept
{
    return Luminance(Picture(transform, {scene, scene, scene}));
}

[[nodiscard]] int CaseIndex(std::string_view name) noexcept
{
    const auto found = std::ranges::find_if(oracle::kCases, [name](const oracle::Case& c) { return c.name == name; });
    return static_cast<int>(found - oracle::kCases.begin());
}

struct OracleCheck
{
    int caseIndex;
    double tolerance;
};

// Every vector of one case, but where upstream skips its black offset, which the port
// applies at any luminance above 0; an unknown case has none, which fails.
void CheckOracleVectors(const FlimTransform& transform, const OracleCheck& check)
{
    std::size_t matched{};
    for (const auto& vector : oracle::kVectors)
    {
        if (vector.caseIndex != check.caseIndex || vector.guard) continue;
        ++matched;
        const auto port = Picture(transform, {vector.red, vector.green, vector.blue});
        const Rgb expected{vector.outRed, vector.outGreen, vector.outBlue};
        for (std::size_t channel = 0; channel < expected.size(); ++channel)
            FO4HDR_CHECK(std::abs(port[channel] - expected[channel]) <= check.tolerance);
    }
    FO4HDR_CHECK(matched > 0);
}

// flim's own transform_rgb at each case's settings: the looks, every setting's range
// ends on Standard, and main.py's presets, which the looks' defaults round.
void TestOracleVectors()
{
    for (std::size_t index = 0; index < oracle::kCases.size(); ++index)
    {
        const auto& source = oracle::kCases[index];
        const auto transform = CreateAt(0.0, source.parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        CheckOracleVectors(*transform,
            {static_cast<int>(index), source.upstreamPreset ? kPresetTolerance : kPortTolerance});
    }
}

// The looks' defaults are the oracle's, the same in both profiles, except Nostalgia's
// Target Black, which is Silver's; the selected look renders its own settings.
void TestLooks()
{
    FO4HDR_CHECK(FlimParameters{} == oracle::kCases[CaseIndex("standard")].parameters);
    FO4HDR_CHECK(ToneMapperParameters{}.flimLooks == kDefaultFlimLooks);
    FO4HDR_CHECK(kDefaultSdrToneMapperParameters.flimLooks == kDefaultFlimLooks);
    const double silverBlack = oracle::kCases[CaseIndex("silver")].parameters.targetBlack;
    for (const auto look : {FlimLook::nostalgia, FlimLook::silver})
    {
        const auto name = look == FlimLook::nostalgia ? "nostalgia" : "silver";
        const auto& preset = oracle::kCases[CaseIndex(name)].parameters;
        auto expected = preset;
        expected.targetBlack = silverBlack;
        FO4HDR_CHECK(kDefaultFlimLooks[FlimLookSlot(look)] == expected);
        auto parameters = kDefaultSdrToneMapperParameters;
        parameters.flimLook = look;
        parameters.flimLooks[FlimLookSlot(look)] = preset;
        const auto transform = CreateSdrFlimTransform(parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform != nullptr) CheckOracleVectors(*transform, {CaseIndex(name), kPortTolerance});
    }
}

[[nodiscard]] bool Near(float actual, double expected, double relative) noexcept
{
    return std::abs(actual - expected) <= relative * std::abs(expected) + 1e-12;
}

// Standard's folded constants, as flim's default preset gives them: its extended gamut's
// first row, its white and auto black, its films and its curve.
void CheckStandardConstants(const FlimShaderConstants& constants)
{
    constexpr double slope{(0.779 - 0.28) / (0.591 - 0.44)};
    FO4HDR_CHECK(Near(constants.inset[0][0], 0.90647482, 1e-5) && Near(constants.inset[0][1], 0.0503597122, 1e-4));
    FO4HDR_CHECK(Near(constants.whiteInverse[1], 4.39980493, 1e-6));
    FO4HDR_CHECK(Near(constants.weights[3], 0.000483139704, 1e-4));
    FO4HDR_CHECK(Near(constants.preGain[0], std::exp2(4.3), 1e-7));
    FO4HDR_CHECK((constants.stages == std::array{64.0F, 5.0F, 64.0F, 27.5F}));
    FO4HDR_CHECK(Near(constants.range[0], std::exp2(-10.0), 1e-7) && constants.range[1] == -10.0F);
    FO4HDR_CHECK(Near(constants.range[2], 1.0 / 32.0, 1e-7) && Near(constants.range[3], 1.02, 1e-7));
    FO4HDR_CHECK(Near(constants.toe[2], slope * 0.44 / 0.28, 1e-6) && constants.toe[3] == 0.44F);
    FO4HDR_CHECK(Near(constants.shoulder[2], slope * 0.409 / 0.221, 1e-6) && constants.shoulder[3] == 0.591F);
    FO4HDR_CHECK(Near(constants.straight[0], slope, 1e-6) && Near(constants.straight[1], 0.28 - slope * 0.44, 1e-6));
}

// The HDR gain table rises from 0 below the knee to the headroom's stops.
void CheckGainTable(const FlimShaderConstants& constants, double headroomEv)
{
    float previous{};
    for (const auto& lane : constants.gain)
        for (const float gain : lane)
        {
            FO4HDR_CHECK(gain >= previous && gain <= headroomEv + 1e-6);
            previous = gain;
        }
    FO4HDR_CHECK(constants.gain[0][0] == 0.0F && previous > 0.9 * headroomEv);
}

// SDR shows no gain; HDR's display weight is 1 within the display's headroom.
void TestShaderConstants()
{
    const auto sdr = ComputeSdrFlimShaderConstants(kDefaultSdrToneMapperParameters);
    const auto hdr = ComputeFlimShaderConstants(1000.0, ToneMapperParameters{});
    FO4HDR_CHECK(sdr.has_value() && hdr.has_value());
    if (!sdr || !hdr) return;
    CheckStandardConstants(*sdr);
    CheckStandardConstants(*hdr);
    FO4HDR_CHECK(sdr->straight[2] == 0.0F && hdr->straight[2] == 1.0F);
    FO4HDR_CHECK(std::ranges::all_of(sdr->gain, [](const auto& lane) { return lane == std::array<float, 4>{}; }));
    CheckGainTable(*hdr, std::log2(1000.0 / kSceneReferenceWhiteNits));
    // Past the display's own headroom the weight shares the gain out.
    auto manual = ToneMapperParameters{};
    manual.flim.hdrHeadroomAuto = false;
    manual.flim.hdrHeadroomEv = kMaximumFlimHdrHeadroomEv;
    const auto wide = ComputeFlimShaderConstants(kMinimumDisplayPeakNits, manual);
    FO4HDR_CHECK(wide.has_value());
    if (!wide) return;
    CheckGainTable(*wide, kMaximumFlimHdrHeadroomEv);
    FO4HDR_CHECK(Near(wide->straight[2], std::log2(kMinimumDisplayPeakNits / kSceneReferenceWhiteNits) / 4.0, 1e-6));
    FO4HDR_CHECK(!ComputeFlimShaderConstants(kMinimumDisplayPeakNits - 1.0, ToneMapperParameters{}));
    FO4HDR_CHECK(!ComputeFlimShaderConstants(std::numeric_limits<double>::quiet_NaN(), ToneMapperParameters{}));
    auto invalid = ToneMapperParameters{};
    invalid.flim.printDensity = kMaximumFlimPrintDensity + 1.0;
    FO4HDR_CHECK(!ComputeFlimShaderConstants(1000.0, invalid));
    FO4HDR_CHECK(!ComputeSdrFlimShaderConstants(invalid));
}

// HDR shows the SDR picture below the knee and brightens highlights up to the peak.
void TestHdrExpansion()
{
    const auto sdr = CreateAt(0.0, {});
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr == nullptr) return;
    for (const double peak : {kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits})
    {
        const auto hdr = CreateAt(peak, {});
        FO4HDR_CHECK(hdr != nullptr);
        if (hdr == nullptr) continue;
        for (int stop = -8; stop <= 0; ++stop)
        {
            const double scene = kMiddleGray * std::ldexp(1.0, stop);
            FO4HDR_CHECK(std::abs(Neutral(*hdr, scene) - Neutral(*sdr, scene)) <= 1e-12);
        }
        const double white = EvaluateFlimNits(*hdr, {65504.0, 65504.0, 65504.0}).green;
        FO4HDR_CHECK(white > 1.5 * Neutral(*sdr, 65504.0) * kSceneReferenceWhiteNits);
        FO4HDR_CHECK(white <= peak * (1.0 + 1e-12));
    }
}

// Where family A refuses the curve, HDR keeps the SDR picture: with both exposures at
// their maxima, middle gray sits near white.
void TestRefusedCurve()
{
    auto parameters = ToneMapperParameters{};
    parameters.flim = {.preExposureEv = kMaximumFlimPreExposureEv, .filmExposureEv = kMaximumFlimFilmExposureEv};
    const auto& bright = parameters.flim;
    const auto constants = ComputeFlimShaderConstants(1000.0, parameters);
    const auto sdr = CreateAt(0.0, bright);
    const auto hdr = CreateAt(1000.0, bright);
    const bool prepared = constants.has_value() && sdr != nullptr && hdr != nullptr;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    FO4HDR_CHECK(std::ranges::all_of(constants->gain, [](const auto& lane) { return lane == std::array<float, 4>{}; }));
    for (const double scene : {0.01, kMiddleGray, 4.0, 65504.0})
        FO4HDR_CHECK(std::abs(Neutral(*hdr, scene) - Neutral(*sdr, scene)) <= 1e-12);
}

// The curve's mean slope over the stop either side of middle gray. Silver's slope at
// gray itself flattens between Curve Contrast -0.75 and -1.5.
[[nodiscard]] double GrayContrast(const FlimTransform& transform) noexcept
{
    return std::log2(Neutral(transform, kMiddleGray * 2.0) / Neutral(transform, kMiddleGray / 2.0)) / 2.0;
}

// Curve Contrast keeps each look's middle gray and steepens the curve around it.
void TestCurveContrast()
{
    for (const auto& look : {FlimParameters{}, kDefaultFlimLooks[0], kDefaultFlimLooks[1]})
    {
        const auto base = CreateAt(0.0, look);
        FO4HDR_CHECK(base != nullptr);
        if (base == nullptr) continue;
        const double gray = Neutral(*base, kMiddleGray);
        double previous{};
        for (const double contrast : {kMinimumFlimCurveContrast, -0.75, 0.0, 0.5, kMaximumFlimCurveContrast})
        {
            auto settings = look;
            settings.curveContrast = contrast;
            const auto transform = CreateAt(0.0, settings);
            FO4HDR_CHECK(transform != nullptr);
            if (transform == nullptr) continue;
            FO4HDR_CHECK(std::abs(Neutral(*transform, kMiddleGray) - gray) <= 1e-9 * gray);
            const double slope = GrayContrast(*transform);
            FO4HDR_CHECK(slope > previous);
            previous = slope;
        }
    }
}

// Target Black 0 keeps exact black. A lift L raises Standard's neutral black to
// L / (1 - b), b being the print's own black minus L, within the print's black of 5e-4.
void TestTargetBlack()
{
    for (const auto& look : {FlimParameters{}, kDefaultFlimLooks[0], kDefaultFlimLooks[1]})
    {
        auto settings = look;
        settings.targetBlack = 0.0;
        const auto transform = CreateAt(0.0, settings);
        FO4HDR_CHECK(transform != nullptr);
        if (transform != nullptr) FO4HDR_CHECK((Picture(*transform, {}) == Rgb{}));
    }
    for (const double lift : {1.0, 10.0, kMaximumFlimTargetBlack})
    {
        const auto transform = CreateAt(0.0, {.targetBlack = lift});
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        const auto black = Picture(*transform, {});
        const double share = lift * 1e-4;
        FO4HDR_CHECK(std::abs(black[1] * (1.0 + share) / share - 1.0) < 1e-3);
        FO4HDR_CHECK(std::abs(black[0] - black[1]) <= 1e-12 && std::abs(black[2] - black[1]) <= 1e-12);
    }
}

// One setting at one of its range ends.
struct RangeEnd
{
    double& (*field)(FlimParameters&) noexcept;
    double minimum;
    double maximum;
};

constexpr std::array kRangeEnds{
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.curveContrast; }, kMinimumFlimCurveContrast,
        kMaximumFlimCurveContrast},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.targetBlack; }, 0.0, kMaximumFlimTargetBlack},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.midtoneSaturationPercent; }, 0.0,
        kMaximumFlimMidtoneSaturationPercent},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.preExposureEv; }, 0.0, kMaximumFlimPreExposureEv},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.preFormationFilter[0]; }, 0.0, 1.0},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.preFormationFilter[2]; }, 0.0, 1.0},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.preFormationFilterStrengthPercent; }, 0.0,
        kMaximumFlimFilterStrengthPercent},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.attenuationPercent[0]; }, 0.0,
        kMaximumFlimAttenuationPercent},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.attenuationPercent[1]; }, 0.0,
        kMaximumFlimAttenuationPercent},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.rotationDegrees[0]; },
        -kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.rotationDegrees[2]; },
        -kMaximumFlimRotationDegrees, kMaximumFlimRotationDegrees},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.multiplier[0]; }, kMinimumFlimMultiplier,
        kMaximumFlimMultiplier},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.multiplier[2]; }, kMinimumFlimMultiplier,
        kMaximumFlimMultiplier},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.filmExposureEv; }, kMinimumFlimFilmExposureEv,
        kMaximumFlimFilmExposureEv},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.filmDensity; }, kMinimumFlimFilmDensity,
        kMaximumFlimFilmDensity},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.printExposureEv; }, kMinimumFlimPrintExposureEv,
        kMaximumFlimPrintExposureEv},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.printDensity; }, kMinimumFlimPrintDensity,
        kMaximumFlimPrintDensity},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.printBacklight[0]; }, kMinimumFlimBacklight,
        kMaximumFlimBacklight},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.printBacklight[1]; }, kMinimumFlimBacklight,
        kMaximumFlimBacklight},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.toeX; }, kMinimumFlimToeX, kMaximumFlimToeX},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.toeY; }, kMinimumFlimToeY, kMaximumFlimToeY},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.shoulderX; }, kMinimumFlimShoulderX,
        kMaximumFlimShoulderX},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.shoulderY; }, kMinimumFlimShoulderY,
        kMaximumFlimShoulderY},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.log2Minimum; }, kMinimumFlimLog2Minimum,
        kMaximumFlimLog2Minimum},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.log2Maximum; }, kMinimumFlimLog2Maximum,
        kMaximumFlimLog2Maximum},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.postFormationFilter[1]; }, 0.0, 1.0},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.postFormationFilterStrengthPercent; }, 0.0,
        kMaximumFlimFilterStrengthPercent},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.luminanceWeights[0]; },
        kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight},
    RangeEnd{[](FlimParameters& p) noexcept -> double& { return p.luminanceWeights[2]; },
        kMinimumFlimLuminanceWeight, kMaximumFlimLuminanceWeight}};

// Neutrals rise without a jump, an eighth of a stop at a time: at most a stop on a
// floor of 1e-4 of white, where upstream's black guard jumped 5.6 stops. A tinted look's
// BT.709 luminance may dip by up to 1e-4 of white a step, the feasibility study's bound:
// where a channel clips and the extended gamut's inverse mixes the others, as upstream's
// does, and above Nostalgia's black where Target Black lifts it: that black follows its
// print's own color and sinks 4% of itself at Target Black's maximum. Saturated colors
// stay finite.
void CheckSdrResponse(const FlimTransform& transform)
{
    double previous = Neutral(transform, 0.0);
    for (int step = -20 * 8; step <= 16 * 8; ++step)
    {
        const double scene = kMiddleGray * std::exp2(step / 8.0);
        const double current = Neutral(transform, scene);
        FO4HDR_CHECK(current >= previous - 1e-4 && std::log2((current + 1e-4) / (previous + 1e-4)) <= 1.0);
        previous = current;
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0}})
            for (const double channel : Picture(transform, color)) FO4HDR_CHECK(std::isfinite(channel));
    }
}

// Curve Contrast at both its ends keeps the settings' middle gray: the re-timed
// exposure stays inside the bisection's span, and no range end lifts the contrasted
// picture's black over the gray it holds.
void CheckGrayHeld(const FlimParameters& settings, double gray)
{
    for (const double contrast : {kMinimumFlimCurveContrast, kMaximumFlimCurveContrast})
    {
        auto contrasted = settings;
        contrasted.curveContrast = contrast;
        const auto transform = CreateAt(0.0, contrasted);
        FO4HDR_CHECK(transform != nullptr);
        if (transform != nullptr)
            FO4HDR_CHECK(std::abs(Neutral(*transform, kMiddleGray) - gray) <= 1e-9 * gray);
    }
}

// Each look, alone at each end of every range: the SDR response holds, Curve Contrast
// keeps middle gray and the HDR curve builds.
void CheckRangeEnds(const FlimParameters& look)
{
    for (const auto& range : kRangeEnds)
        for (const double value : {range.minimum, range.maximum})
        {
            auto settings = look;
            range.field(settings) = value;
            const auto sdr = CreateAt(0.0, settings);
            auto parameters = ToneMapperParameters{};
            parameters.flim = settings;
            const auto hdr = ComputeFlimShaderConstants(1000.0, parameters);
            FO4HDR_CHECK(sdr != nullptr && hdr.has_value());
            if (sdr != nullptr) CheckSdrResponse(*sdr);
            if (sdr != nullptr && settings.curveContrast == 0.0)
                CheckGrayHeld(settings, Neutral(*sdr, kMiddleGray));
            if (hdr) FO4HDR_CHECK(hdr->gain[kFlimGainRegisters - 1][3] > 0.0F);
        }
}

void TestRangeEnds()
{
    for (const auto& look : {FlimParameters{}, kDefaultFlimLooks[0], kDefaultFlimLooks[1]})
    {
        const auto transform = CreateAt(0.0, look);
        FO4HDR_CHECK(transform != nullptr);
        if (transform != nullptr) CheckSdrResponse(*transform);
        CheckRangeEnds(look);
    }
}

// Each setting's range is valid in both profiles, and nothing outside it is.
void TestSettingRanges()
{
    for (const auto& range : kRangeEnds)
        for (const double value : {range.minimum, range.maximum, range.minimum - 0.001, range.maximum + 0.001,
                 std::numeric_limits<double>::quiet_NaN()})
        {
            FlimParameters settings{};
            range.field(settings) = value;
            const bool valid = value >= range.minimum && value <= range.maximum;
            FO4HDR_CHECK((CreateAt(1000.0, settings) != nullptr) == valid);
            FO4HDR_CHECK((CreateAt(0.0, settings) != nullptr) == valid);
        }
    for (const double headroom : {kMinimumFlimHdrHeadroomEv - 0.001, kMaximumFlimHdrHeadroomEv + 0.001})
        FO4HDR_CHECK(CreateAt(1000.0, {.hdrHeadroomEv = headroom}) == nullptr);
    auto unknownLook = ToneMapperParameters{};
    unknownLook.flimLook = static_cast<FlimLook>(kFlimLookCount);
    FO4HDR_CHECK(CreateFlimTransform(1000.0, unknownLook) == nullptr);
    FO4HDR_CHECK(CreateSdrFlimTransform(unknownLook) == nullptr);
}

[[nodiscard]] bool SameRgb(LinearRgb left, LinearRgb right) noexcept
{
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

void TestInputsAndPeaks()
{
    for (const double peak : kPeaks)
    {
        const auto transform = CreateAt(peak, {});
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        const auto black = EvaluateFlimNits(*transform, {});
        FO4HDR_CHECK(
            SameRgb(black, EvaluateFlimNits(*transform, {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0})));
        FO4HDR_CHECK(SameRgb(EvaluateFlimNits(*transform, {1e30, 1e30, 1e30}),
            EvaluateFlimNits(*transform, {65504.0, 65504.0, 65504.0})));
    }
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), kMinimumDisplayPeakNits - 1.0,
             kMaximumDisplayPeakNits + 1.0, std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateFlimTransform(peak) == nullptr);
}

// flim runs per pixel: it has no table, no edge and no SDR table white.
void TestNoOperatorTable()
{
    FO4HDR_CHECK(OperatorLutEdge(kFlim) == 0U);
    FO4HDR_CHECK(SdrOperatorLutEdge(kFlim) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kFlim, OperatorLutTarget::hdr10, ToneMapperParameters{}) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(kFlim, OperatorLutTarget::sdr, kDefaultSdrToneMapperParameters) == 0U);
    FO4HDR_CHECK(SdrOperatorWhiteNits(kFlim) == 0.0);
    FO4HDR_CHECK(!BuildOperatorLut(kFlim, 1000.0).IsValid());
    FO4HDR_CHECK(!BuildSdrOperatorLut(kFlim, kDefaultSdrToneMapperParameters).IsValid());
}

}  // namespace

void RunFlimTests()
{
    TestOracleVectors();
    TestLooks();
    TestShaderConstants();
    TestHdrExpansion();
    TestRefusedCurve();
    TestCurveContrast();
    TestTargetBlack();
    TestRangeEnds();
    TestSettingRanges();
    TestInputsAndPeaks();
    TestNoOperatorTable();
}

}  // namespace fo4hdr::tests
