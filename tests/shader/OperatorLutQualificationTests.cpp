// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "OperatorLutCaseRunner.hpp"
#include "OperatorLutLattice.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <execution>
#include <format>
#include <functional>
#include <iostream>
#include <numeric>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// Opt-in LUT-size qualification.
// None runs in the default suite; each prints its measurements for the record.
namespace {

using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
using Parameters = fo4hdr::ToneMapperParameters;
using fo4hdr::OperatorLutTarget;

void CheckPolicy(bool condition, const char *failure)
{
    if (!condition)
        throw std::runtime_error(failure);
}

// One control swept on its tick grid, its displayed precision or, in spektrafilm's
// sections, the sweep step, the others at their defaults. A
// switch has a flag instead of a field and two ticks, off and on. A base, when
// given, first sets the settings the control acts through, such as a preflash
// for its filters.
struct SweepControl
{
    Algorithm algorithm;
    const char *name;
    double &(*field)(Parameters &);
    double minimum, maximum, ticksPerUnit;
    bool &(*flag)(Parameters &) = nullptr;
    void (*base)(Parameters &) = nullptr;
};

constexpr std::array<SweepControl, 13> kHdrSweepControls{{
    {Algorithm::aces2, "Look Intensity", [](Parameters &p) -> double & { return p.acesLookIntensity; },
     fo4hdr::kMinimumAcesLookIntensity, fo4hdr::kMaximumAcesLookIntensity, 100.0},
    {Algorithm::aces2, "Shadow Lift", [](Parameters &p) -> double & { return p.acesShadowLift; },
     fo4hdr::kMinimumAcesShadowLift, fo4hdr::kMaximumAcesShadowLift, 100.0},
    {Algorithm::agX, "Middle Gray", [](Parameters &p) -> double & { return p.agxMiddleGrayEv; },
     fo4hdr::kMinimumAgxMiddleGrayEv, fo4hdr::kMaximumAgxMiddleGrayEv, 100.0},
    {Algorithm::agX, "Curve Contrast", [](Parameters &p) -> double & { return p.agxContrast; },
     fo4hdr::kMinimumAgxContrast, fo4hdr::kMaximumAgxContrast, 100.0},
    {Algorithm::agX, "Highlight Shoulder", [](Parameters &p) -> double & { return p.agxHdrShoulderPower; },
     fo4hdr::kMinimumAgxHdrShoulderPower, fo4hdr::kMaximumAgxHdrShoulderPower, 100.0},
    {Algorithm::agX, "Purity", [](Parameters &p) -> double & { return p.agxHdrPurity; },
     fo4hdr::kMinimumAgxHdrPurity, fo4hdr::kMaximumAgxHdrPurity, 100.0},
    {Algorithm::gt7, "Shadow Toe", [](Parameters &p) -> double & { return p.gt7ToeStrength; },
     fo4hdr::kMinimumGt7ToeStrength, fo4hdr::kMaximumGt7ToeStrength, 100.0},
    {Algorithm::gt7, "Shoulder Start", [](Parameters &p) -> double & { return p.gt7ShoulderStart; },
     fo4hdr::kMinimumGt7ShoulderStart, fo4hdr::kMaximumGt7ShoulderStart, 1000.0},
    {Algorithm::gt7, "Color Blend", [](Parameters &p) -> double & { return p.gt7ColorBlend; },
     fo4hdr::kMinimumGt7ColorBlend, fo4hdr::kMaximumGt7ColorBlend, 100.0},
    {Algorithm::openDrt, "Middle Gray", [](Parameters &p) -> double & { return p.openDrtMiddleGrayNits; },
     fo4hdr::kMinimumOpenDrtMiddleGrayNits, fo4hdr::kMaximumOpenDrtMiddleGrayNits, 10.0},
    {Algorithm::openDrt, "Curve Contrast", [](Parameters &p) -> double & { return p.openDrtContrast; },
     fo4hdr::kMinimumOpenDrtContrast, fo4hdr::kMaximumOpenDrtContrast, 100.0},
    {Algorithm::openDrt, "Shadow Toe", [](Parameters &p) -> double & { return p.openDrtShadowToe; },
     fo4hdr::kMinimumOpenDrtShadowToe, fo4hdr::kMaximumOpenDrtShadowToe, 1000.0},
    {Algorithm::openDrt, "Purity", [](Parameters &p) -> double & { return p.openDrtHdrPurity; },
     fo4hdr::kMinimumOpenDrtHdrPurity, fo4hdr::kMaximumOpenDrtHdrPurity, 100.0},
}};

// SDR has no Highlight Shoulder or OpenDRT Purity, keeps AgX Middle Gray at or
// below neutral and lets GT7's shoulder start where its toe ends.
constexpr std::array<SweepControl, 11> kSdrSweepControls{{
    kHdrSweepControls[0],
    kHdrSweepControls[1],
    {Algorithm::agX, "Middle Gray", [](Parameters &p) -> double & { return p.agxMiddleGrayEv; },
     fo4hdr::kMinimumAgxMiddleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv, 100.0},
    kHdrSweepControls[3],
    kHdrSweepControls[5],
    kHdrSweepControls[6],
    {Algorithm::gt7, "Shoulder Start", [](Parameters &p) -> double & { return p.gt7ShoulderStart; },
     fo4hdr::kMinimumSdrGt7ShoulderStart, fo4hdr::kMaximumGt7ShoulderStart, 1000.0},
    kHdrSweepControls[8],
    kHdrSweepControls[9],
    kHdrSweepControls[10],
    kHdrSweepControls[11],
}};

// spektrafilm's controls, at their menu steps, in both targets.
using Film = fo4hdr::SpektrafilmParameters;
template <double Film::*Field> double &FilmField(Parameters &parameters)
{
    return parameters.spektrafilm.*Field;
}
template <bool Film::*Flag> bool &FilmFlag(Parameters &parameters)
{
    return parameters.spektrafilm.*Flag;
}
template <bool Film::*Flag> constexpr SweepControl FilmSwitch(const char *name)
{
    return {Algorithm::spektrafilm, name, nullptr, 0.0, 1.0, 1.0, &FilmFlag<Flag>};
}
// The preflash filters act only through a preflash, so they sweep with its most.
void WithPreflash(Parameters &parameters)
{
    parameters.spektrafilm.preflashExposure = fo4hdr::kMaximumSpektrafilmPreflashExposure;
}

// The controls SDR lacks, last in the list: it has no expansion.
constexpr std::size_t kSpektrafilmHdrOnlyControls{2};
constexpr std::array<SweepControl, 25> kSpektrafilmSweepControls{{
    {Algorithm::spektrafilm, "Film Exposure", &FilmField<&Film::filmExposureEv>,
     -fo4hdr::kMaximumSpektrafilmFilmExposureEv, fo4hdr::kMaximumSpektrafilmFilmExposureEv, 4.0},
    FilmSwitch<&Film::couplersEnabled>("Couplers Enabled"),
    {Algorithm::spektrafilm, "Couplers Amount", &FilmField<&Film::couplersAmount>, 0.0,
     fo4hdr::kMaximumSpektrafilmCouplersAmount, 20.0},
    {Algorithm::spektrafilm, "Same-Layer Inhibition", &FilmField<&Film::sameLayerInhibition>, 0.0,
     fo4hdr::kMaximumSpektrafilmSameLayerInhibition, 20.0},
    {Algorithm::spektrafilm, "Inter-Layer Inhibition", &FilmField<&Film::interLayerInhibition>, 0.0,
     fo4hdr::kMaximumSpektrafilmInterLayerInhibition, 20.0},
    FilmSwitch<&Film::printAutoCompensation>("Print Auto Compensation"),
    {Algorithm::spektrafilm, "Print Exposure", &FilmField<&Film::printExposure>,
     fo4hdr::kMinimumSpektrafilmPrintExposure, fo4hdr::kMaximumSpektrafilmPrintExposure, 50.0},
    {Algorithm::spektrafilm, "Print Y Filter", &FilmField<&Film::printYFilterCc>,
     -fo4hdr::kMaximumSpektrafilmPrintFilterCc, fo4hdr::kMaximumSpektrafilmPrintFilterCc, 1.0},
    {Algorithm::spektrafilm, "Print M Filter", &FilmField<&Film::printMFilterCc>,
     -fo4hdr::kMaximumSpektrafilmPrintFilterCc, fo4hdr::kMaximumSpektrafilmPrintFilterCc, 1.0},
    {Algorithm::spektrafilm, "Preflash Exposure", &FilmField<&Film::preflashExposure>, 0.0,
     fo4hdr::kMaximumSpektrafilmPreflashExposure, 200.0},
    {Algorithm::spektrafilm, "Preflash Y Filter", &FilmField<&Film::preflashYFilterCc>,
     -fo4hdr::kMaximumSpektrafilmPreflashFilterCc, fo4hdr::kMaximumSpektrafilmPreflashFilterCc, 1.0, nullptr,
     WithPreflash},
    {Algorithm::spektrafilm, "Preflash M Filter", &FilmField<&Film::preflashMFilterCc>,
     -fo4hdr::kMaximumSpektrafilmPreflashFilterCc, fo4hdr::kMaximumSpektrafilmPreflashFilterCc, 1.0, nullptr,
     WithPreflash},
    {Algorithm::spektrafilm, "Gamma Factor", &FilmField<&Film::gammaFactor>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmGammaFactor, 20.0},
    {Algorithm::spektrafilm, "Gamma Factor Fast", &FilmField<&Film::gammaFactorFast>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmFastAndChannelGammaFactor, 20.0},
    {Algorithm::spektrafilm, "Gamma Factor Slow", &FilmField<&Film::gammaFactorSlow>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmGammaFactor, 20.0},
    {Algorithm::spektrafilm, "Gamma Factor R", &FilmField<&Film::gammaFactorRed>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmFastAndChannelGammaFactor, 50.0},
    {Algorithm::spektrafilm, "Gamma Factor G", &FilmField<&Film::gammaFactorGreen>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmFastAndChannelGammaFactor, 50.0},
    {Algorithm::spektrafilm, "Gamma Factor B", &FilmField<&Film::gammaFactorBlue>,
     fo4hdr::kMinimumSpektrafilmGammaFactor, fo4hdr::kMaximumSpektrafilmFastAndChannelGammaFactor, 50.0},
    {Algorithm::spektrafilm, "Developer Exhaustion", &FilmField<&Film::developerExhaustion>, 0.0,
     fo4hdr::kMaximumSpektrafilmDeveloperExhaustion, 50.0},
    FilmSwitch<&Film::whiteCorrection>("White Correction"),
    {Algorithm::spektrafilm, "White Level", &FilmField<&Film::whiteLevel>, fo4hdr::kMinimumSpektrafilmWhiteLevel,
     fo4hdr::kMaximumSpektrafilmWhiteLevel, 200.0},
    FilmSwitch<&Film::blackCorrection>("Black Correction"),
    {Algorithm::spektrafilm, "Black Level", &FilmField<&Film::blackLevel>, 0.0,
     fo4hdr::kMaximumSpektrafilmBlackLevel, 200.0},
    {Algorithm::spektrafilm, "HDR Headroom", &FilmField<&Film::hdrHeadroomEv>,
     fo4hdr::kMinimumSpektrafilmHdrHeadroomEv, fo4hdr::kMaximumSpektrafilmHdrHeadroomEv, 10.0},
    FilmSwitch<&Film::hdrHeadroomAuto>("Auto HDR Headroom"),
}};

// sigmoid's controls, at their menu steps, in both targets and both color
// processing modes; Preserve Hue acts only per channel. Target Black sweeps
// whole hundredths of a percent from 0, its default lying between them.
using Sigmoid = fo4hdr::SigmoidParameters;
template <double Sigmoid::*Field> double &SigmoidField(Parameters &parameters)
{
    return parameters.sigmoid.*Field;
}
void WithRgbRatio(Parameters &parameters)
{
    parameters.sigmoid.colorProcessing = fo4hdr::SigmoidColorProcessing::rgbRatio;
}
void WithoutBlack(Parameters &parameters)
{
    parameters.sigmoid.targetBlack = 0.0;
}
void WithRgbRatioWithoutBlack(Parameters &parameters)
{
    WithRgbRatio(parameters);
    WithoutBlack(parameters);
}
constexpr SweepControl SigmoidControl(const char *name, double &(*field)(Parameters &), double minimum,
                                      double maximum, double ticksPerUnit, void (*base)(Parameters &) = nullptr)
{
    return {Algorithm::sigmoid, name, field, minimum, maximum, ticksPerUnit, nullptr, base};
}
constexpr std::size_t kSigmoidRgbRatioControls{3};
constexpr std::array<SweepControl, 7> kSigmoidSweepControls{{
    SigmoidControl("Contrast", &SigmoidField<&Sigmoid::contrast>, fo4hdr::kMinimumSigmoidContrast,
                   fo4hdr::kMaximumSigmoidContrast, 100.0),
    SigmoidControl("Skew", &SigmoidField<&Sigmoid::skew>, -fo4hdr::kMaximumSigmoidSkew, fo4hdr::kMaximumSigmoidSkew,
                   100.0),
    SigmoidControl("Preserve Hue", &SigmoidField<&Sigmoid::preserveHuePercent>, 0.0,
                   fo4hdr::kMaximumSigmoidPreserveHuePercent, 1.0),
    SigmoidControl("Target Black", &SigmoidField<&Sigmoid::targetBlack>, 0.0, fo4hdr::kMaximumSigmoidTargetBlack, 1.0,
                   &WithoutBlack),
    SigmoidControl("RGB Ratio Contrast", &SigmoidField<&Sigmoid::contrast>, fo4hdr::kMinimumSigmoidContrast,
                   fo4hdr::kMaximumSigmoidContrast, 100.0, &WithRgbRatio),
    SigmoidControl("RGB Ratio Skew", &SigmoidField<&Sigmoid::skew>, -fo4hdr::kMaximumSigmoidSkew,
                   fo4hdr::kMaximumSigmoidSkew, 100.0, &WithRgbRatio),
    SigmoidControl("RGB Ratio Target Black", &SigmoidField<&Sigmoid::targetBlack>, 0.0,
                   fo4hdr::kMaximumSigmoidTargetBlack, 1.0, &WithRgbRatioWithoutBlack),
}};

using fo4hdr::AgxLook;
using fo4hdr::AgxLookParameters;
using fo4hdr::OpenDrtLook;
using fo4hdr::OpenDrtLookParameters;
using fo4hdr::SpektrafilmFilm;
using fo4hdr::SpektrafilmPrint;

// The AgX and OpenDRT looks qualified here.
constexpr std::array kQualifiedAgxLooks{AgxLook::punchy};
constexpr std::array kQualifiedOpenDrtLooks{OpenDrtLook::arriba, OpenDrtLook::sylvan, OpenDrtLook::colorful,
                                            OpenDrtLook::aery, OpenDrtLook::dystopic, OpenDrtLook::umbra};

// A table's look: AgX's or OpenDRT's, or spektrafilm's film and print; the
// standard one, and the default pair, for every other operator.
struct LookId
{
    AgxLook agx{AgxLook::standard};
    OpenDrtLook openDrt{OpenDrtLook::standard};
    SpektrafilmFilm film{Film{}.film};
    SpektrafilmPrint print{Film{}.print};
    fo4hdr::SigmoidColorProcessing sigmoid{fo4hdr::SigmoidColorProcessing::perChannel};

    [[nodiscard]] bool DefaultPair() const { return film == Film{}.film && print == Film{}.print; }
    [[nodiscard]] bool Standard() const
    {
        return agx == AgxLook::standard && openDrt == OpenDrtLook::standard && DefaultPair() &&
            sigmoid == fo4hdr::SigmoidColorProcessing::perChannel;
    }
};

// Every spektrafilm pair but the default, film by film in profile order.
std::vector<LookId> SpektrafilmPairs()
{
    std::vector<LookId> pairs;
    for (std::size_t film = 0; film < fo4hdr::kSpektrafilmFilmCount; ++film)
        for (std::size_t print = 0; print < fo4hdr::kSpektrafilmPrintCount; ++print) {
            const LookId pair{.film = static_cast<SpektrafilmFilm>(film),
                              .print = static_cast<SpektrafilmPrint>(print)};
            if (!pair.DefaultPair())
                pairs.push_back(pair);
        }
    return pairs;
}

// Whether a run limited to a film or a print covers this pair; neither covers
// every pair.
bool SelectedPair(const QualificationScope &scope, const LookId &pair)
{
    const bool film =
        scope.film.empty() || fo4hdr::kSpektrafilmFilmIds[static_cast<std::size_t>(pair.film)] == scope.film;
    return film && (scope.print.empty() ||
                    fo4hdr::kSpektrafilmPrintIds[static_cast<std::size_t>(pair.print)] == scope.print);
}

template <AgxLook Look, double AgxLookParameters::*Field> double &LookField(Parameters &parameters)
{
    return parameters.agxLooks[fo4hdr::AgxLookSlot(Look)].*Field;
}

// A look's own controls, at the standard look's ranges, its intensity and its
// shadow lift.
template <AgxLook Look>
constexpr std::array<SweepControl, 6> kLookHdrControls{{
    {Algorithm::agX, "Look Intensity", &LookField<Look, &AgxLookParameters::lookIntensity>,
     fo4hdr::kMinimumAgxLookIntensity, fo4hdr::kMaximumAgxLookIntensity, 100.0},
    {Algorithm::agX, "Shadow Lift", &LookField<Look, &AgxLookParameters::shadowLift>,
     fo4hdr::kMinimumAgxShadowLift, fo4hdr::kMaximumAgxShadowLift, 100.0},
    {Algorithm::agX, "Middle Gray", &LookField<Look, &AgxLookParameters::middleGrayEv>,
     fo4hdr::kMinimumAgxMiddleGrayEv, fo4hdr::kMaximumAgxMiddleGrayEv, 100.0},
    {Algorithm::agX, "Curve Contrast", &LookField<Look, &AgxLookParameters::contrast>,
     fo4hdr::kMinimumAgxContrast, fo4hdr::kMaximumAgxContrast, 100.0},
    {Algorithm::agX, "Highlight Shoulder", &LookField<Look, &AgxLookParameters::hdrShoulderPower>,
     fo4hdr::kMinimumAgxHdrShoulderPower, fo4hdr::kMaximumAgxHdrShoulderPower, 100.0},
    {Algorithm::agX, "Purity", &LookField<Look, &AgxLookParameters::hdrPurity>,
     fo4hdr::kMinimumAgxHdrPurity, fo4hdr::kMaximumAgxHdrPurity, 100.0},
}};

template <AgxLook Look>
constexpr std::array<SweepControl, 5> kLookSdrControls{{
    kLookHdrControls<Look>[0],
    kLookHdrControls<Look>[1],
    {Algorithm::agX, "Middle Gray", &LookField<Look, &AgxLookParameters::middleGrayEv>,
     fo4hdr::kMinimumAgxMiddleGrayEv, fo4hdr::kMaximumSdrAgxMiddleGrayEv, 100.0},
    kLookHdrControls<Look>[3],
    kLookHdrControls<Look>[5],
}};

template <OpenDrtLook Look, double OpenDrtLookParameters::*Field> double &OpenDrtLookField(Parameters &parameters)
{
    return parameters.openDrtLooks[fo4hdr::OpenDrtLookSlot(Look)].*Field;
}

// An OpenDRT look's intensity and own controls, at the standard look's ranges and
// ticks; SDR takes the first four, without Purity.
template <OpenDrtLook Look> constexpr std::array<SweepControl, 5> OpenDrtLookControlsOf()
{
    return {{
        {Algorithm::openDrt, "Look Intensity", &OpenDrtLookField<Look, &OpenDrtLookParameters::lookIntensity>,
         fo4hdr::kMinimumOpenDrtLookIntensity, fo4hdr::kMaximumOpenDrtLookIntensity, 100.0},
        {Algorithm::openDrt, "Middle Gray", &OpenDrtLookField<Look, &OpenDrtLookParameters::middleGrayNits>,
         fo4hdr::kMinimumOpenDrtMiddleGrayNits, fo4hdr::kMaximumOpenDrtMiddleGrayNits, 10.0},
        {Algorithm::openDrt, "Curve Contrast", &OpenDrtLookField<Look, &OpenDrtLookParameters::contrast>,
         fo4hdr::kMinimumOpenDrtContrast, fo4hdr::kMaximumOpenDrtContrast, 100.0},
        {Algorithm::openDrt, "Shadow Toe", &OpenDrtLookField<Look, &OpenDrtLookParameters::shadowToe>,
         fo4hdr::kMinimumOpenDrtShadowToe, fo4hdr::kMaximumOpenDrtShadowToe, 1000.0},
        {Algorithm::openDrt, "Purity", &OpenDrtLookField<Look, &OpenDrtLookParameters::hdrPurity>,
         fo4hdr::kMinimumOpenDrtHdrPurity, fo4hdr::kMaximumOpenDrtHdrPurity, 100.0},
    }};
}

// Each OpenDRT look's controls in look order, after the standard one.
constexpr std::array<std::array<SweepControl, 5>, fo4hdr::kOpenDrtLookCount - 1> kOpenDrtLookControls{
    OpenDrtLookControlsOf<OpenDrtLook::arriba>(),   OpenDrtLookControlsOf<OpenDrtLook::sylvan>(),
    OpenDrtLookControlsOf<OpenDrtLook::colorful>(), OpenDrtLookControlsOf<OpenDrtLook::aery>(),
    OpenDrtLookControlsOf<OpenDrtLook::dystopic>(), OpenDrtLookControlsOf<OpenDrtLook::umbra>()};

std::string LookName(LookId look)
{
    if (look.agx == AgxLook::punchy)
        return "Punchy";
    if (look.openDrt != OpenDrtLook::standard)
        return std::string(fo4hdr::ToString(look.openDrt));
    if (look.sigmoid == fo4hdr::SigmoidColorProcessing::rgbRatio)
        return "RGB Ratio";
    if (!look.DefaultPair())
        return std::format("{}/{}", fo4hdr::kSpektrafilmFilmIds[static_cast<std::size_t>(look.film)],
                           fo4hdr::kSpektrafilmPrintIds[static_cast<std::size_t>(look.print)]);
    return "Standard";
}

// The peaks every HDR sweep tick runs at.
constexpr std::array kRecommendationPeaks{500.0, 1000.0, 2000.0};

// Default size qualification: the display peak range in 100-nit steps plus 430.
std::vector<double> QualificationPeaks()
{
    std::vector<double> peaks{430.0};
    for (double peak = fo4hdr::kMinimumDisplayPeakNits; peak <= fo4hdr::kMaximumDisplayPeakNits; peak += 100.0)
        peaks.push_back(peak);
    std::ranges::sort(peaks);
    return peaks;
}

// The settings a table is qualified at, which for spektrafilm are its own, both
// scanner corrections off.
Parameters Defaults(OperatorLutTarget target, LookId look = {})
{
    auto defaults = fo4hdr::test::OperatorLutQualificationDefaults(target);
    defaults.agxLook = look.agx;
    defaults.openDrtLook = look.openDrt;
    defaults.sigmoid.colorProcessing = look.sigmoid;
    defaults.spektrafilm.film = look.film;
    defaults.spektrafilm.print = look.print;
    return defaults;
}

double CasePeak(Algorithm algorithm, OperatorLutTarget target, double peak)
{
    return target == OperatorLutTarget::sdr ? fo4hdr::SdrOperatorWhiteNits(algorithm) : peak;
}

template <AgxLook Look> std::span<const SweepControl> LookControls(OperatorLutTarget target)
{
    if (target == OperatorLutTarget::sdr)
        return kLookSdrControls<Look>;
    return kLookHdrControls<Look>;
}

std::span<const SweepControl> SweepControls(OperatorLutTarget target, LookId look = {})
{
    if (look.agx == AgxLook::punchy)
        return LookControls<AgxLook::punchy>(target);
    if (fo4hdr::IsOpenDrtLookSlot(look.openDrt)) {
        const std::span<const SweepControl> controls{kOpenDrtLookControls[fo4hdr::OpenDrtLookSlot(look.openDrt)]};
        return target == OperatorLutTarget::sdr ? controls.first(4) : controls;
    }
    if (target == OperatorLutTarget::sdr)
        return kSdrSweepControls;
    return kHdrSweepControls;
}

// sigmoid's controls for the table's color processing, RGB Ratio's last.
std::span<const SweepControl> SigmoidSweepControls(LookId look)
{
    const std::span<const SweepControl> controls{kSigmoidSweepControls};
    return look.sigmoid == fo4hdr::SigmoidColorProcessing::rgbRatio
               ? controls.last(kSigmoidRgbRatioControls)
               : controls.first(controls.size() - kSigmoidRgbRatioControls);
}

// The controls a table is swept over: spektrafilm's on every pair, without the
// HDR-only ones in SDR, sigmoid's own, and every other operator's by look.
std::span<const SweepControl> SubjectSweepControls(Algorithm algorithm, OperatorLutTarget target, LookId look)
{
    if (algorithm == Algorithm::sigmoid)
        return SigmoidSweepControls(look);
    if (algorithm != Algorithm::spektrafilm)
        return SweepControls(target, look);
    const std::span<const SweepControl> controls{kSpektrafilmSweepControls};
    return target == OperatorLutTarget::sdr ? controls.first(controls.size() - kSpektrafilmHdrOnlyControls)
                                            : controls;
}

// Whether a run limited to one operator name covers this operator; empty covers all.
bool Selected(std::string_view only, Algorithm algorithm)
{
    return only.empty() || only == OperatorLutName(algorithm);
}

// The entries of a control list that belong to the selected operator.
auto ControlsOf(std::span<const SweepControl> controls, std::string_view only)
{
    return controls |
           std::views::filter([only](const SweepControl &control) { return Selected(only, control.algorithm); });
}

// The integer tick grid of one control and the default's position on it.
struct TickGrid
{
    long first, last, defaultTick;
    double defaultValue;
};

// The settings a control's sweep starts from.
Parameters SweepBase(const SweepControl &control, const Parameters &defaults)
{
    auto base = defaults;
    if (control.base != nullptr)
        control.base(base);
    return base;
}

TickGrid Ticks(const SweepControl &control, const Parameters &defaults)
{
    auto base = SweepBase(control, defaults);
    const auto defaultValue = control.flag != nullptr ? (control.flag(base) ? 1.0 : 0.0) : control.field(base);
    const TickGrid grid{std::lround(control.minimum * control.ticksPerUnit),
                        std::lround(control.maximum * control.ticksPerUnit),
                        std::lround(defaultValue * control.ticksPerUnit), defaultValue};
    CheckPolicy(static_cast<double>(grid.defaultTick) / control.ticksPerUnit == defaultValue,
                "Swept defaults must lie on the tick grid");
    return grid;
}

Parameters AtTick(const SweepControl &control, const Parameters &defaults, long tick)
{
    auto parameters = SweepBase(control, defaults);
    if (control.flag != nullptr)
        control.flag(parameters) = tick != 0;
    else
        control.field(parameters) = static_cast<double>(tick) / control.ticksPerUnit;
    return parameters;
}

// Sweeps measure every fifth tick, counted from the default, and both ends.
constexpr long kSweepTickStride{5};

bool IsGridEnd(const TickGrid &grid, long tick)
{
    return tick == grid.first || tick == grid.last;
}

std::vector<long> SweptTicks(const TickGrid &grid)
{
    std::vector<long> ticks;
    for (auto tick = grid.first; tick <= grid.last; ++tick)
        if ((tick - grid.defaultTick) % kSweepTickStride == 0 || IsGridEnd(grid, tick))
            ticks.push_back(tick);
    return ticks;
}

struct PassingRun
{
    std::size_t first, last;
    bool found;
};

// The contiguous passing run containing the default; a failed default has none.
PassingRun DefaultPassingRun(const std::vector<bool> &passes, std::size_t defaultIndex)
{
    if (defaultIndex >= passes.size() || !passes[defaultIndex])
        return {};
    auto first = defaultIndex, last = defaultIndex;
    while (first > 0 && passes[first - 1])
        --first;
    while (last + 1 < passes.size() && passes[last + 1])
        ++last;
    return {first, last, true};
}

void CheckPassingRunPolicy()
{
    const std::vector<bool> passes{true, false, true, true, true, false, true};
    const auto run = DefaultPassingRun(passes, 3);
    CheckPolicy(run.found && run.first == 2 && run.last == 4, "A passing run must not bridge failed ticks");
    CheckPolicy(!DefaultPassingRun(passes, 5).found, "A failed default must have no passing run");
}

// One control's sweep: its target, the look whose settings it moves and its peaks,
// or the SDR white's 0.
struct SweepCase
{
    OperatorLutTarget target;
    LookId look;
    std::span<const double> peaks;
};

// One control's sweep of one case: its tick grid and the ticks it measures.
struct SweptControl
{
    const SweepControl &control;
    const SweepCase &sweep;
    TickGrid grid;
    std::vector<long> ticks;
};

// One peak's line: the ticks that pass and the passing run around the default.
void PrintSweepRun(const SweptControl &swept, double peak, const std::vector<bool> &passes)
{
    const auto &[control, sweep, grid, ticks] = swept;
    const auto defaultIndex = static_cast<std::size_t>(std::ranges::find(ticks, grid.defaultTick) - ticks.begin());
    const auto run = DefaultPassingRun(passes, defaultIndex);
    const auto value = [&](std::size_t index) { return static_cast<double>(ticks[index]) / control.ticksPerUnit; };
    const auto sdr = sweep.target == OperatorLutTarget::sdr;
    std::cout << (sdr ? "sdr_recommendation" : "hdr_recommendation") << " operator="
              << OperatorLutName(control.algorithm);
    if (!sweep.look.Standard())
        std::cout << " look=" << LookName(sweep.look);
    if (!sdr)
        std::cout << " peak=" << peak;
    std::cout << " control=\"" << control.name << "\" default=" << grid.defaultValue
              << " passed_ticks=" << std::count(passes.begin(), passes.end(), true) << '/' << passes.size();
    if (run.found)
        std::cout << " minimum=" << value(run.first) << " maximum=" << value(run.last) << '\n';
    else
        std::cout << " recommendation=none\n";
}

// Every tick at every peak of the case, peak by peak.
std::vector<OperatorLutCaseRequest> SweepRequests(const SweptControl &swept, const Parameters &defaults)
{
    std::vector<OperatorLutCaseRequest> requests;
    const auto algorithm = swept.control.algorithm;
    const auto target = swept.sweep.target;
    for (const auto peak : swept.sweep.peaks)
        std::ranges::transform(swept.ticks, std::back_inserter(requests), [&](long tick) {
            return OperatorLutCaseRequest{algorithm, CasePeak(algorithm, target, peak),
                                          AtTick(swept.control, defaults, tick), target};
        });
    return requests;
}

// Sweeps one control at every peak of the case on CPU and GPU, in one batch so a
// tick's peaks share what their bakes share, and prints each peak's run.
int SweepControlAtPeaks(ID3D11Device &device, ID3D11DeviceContext &context, const SweepControl &control,
                        const SweepCase &sweep)
{
    const auto defaults = Defaults(sweep.target, sweep.look);
    const auto grid = Ticks(control, defaults);
    const SweptControl swept{control, sweep, grid, SweptTicks(grid)};
    const auto outcomes = MeasureOperatorLutCases(device, context, SweepRequests(swept, defaults));
    int failures{};
    for (std::size_t peak = 0; peak < sweep.peaks.size(); ++peak) {
        const auto first = outcomes.begin() + static_cast<std::ptrdiff_t>(peak * swept.ticks.size());
        const std::span peakOutcomes{first, swept.ticks.size()};
        std::vector<bool> passes;
        for (const auto &outcome : peakOutcomes) {
            failures += outcome.failures;
            passes.push_back(outcome.qualifies);
        }
        PrintSweepRun(swept, sweep.peaks[peak], passes);
    }
    return failures;
}

// A configuration an edge must qualify on CPU, and the swept control it moves.
struct EdgeConfiguration
{
    double peak;
    Parameters parameters;
    const char *control{};
    double value{};
};

// The operator and look whose table an edge search sizes.
struct EdgeSubject
{
    Algorithm algorithm;
    OperatorLutTarget target;
    LookId look;
};

// The tables of one target a run covers: each selected operator, then AgX's and
// OpenDRT's looks, sigmoid's RGB Ratio and spektrafilm's other pairs.
std::vector<EdgeSubject> SelectedSubjects(OperatorLutTarget target, const QualificationScope &scope)
{
    std::vector<EdgeSubject> subjects;
    const auto add = [&](Algorithm algorithm, const LookId &look) {
        const bool pairSelected = algorithm != Algorithm::spektrafilm || SelectedPair(scope, look);
        if (Selected(scope.operatorName, algorithm) && pairSelected)
            subjects.push_back({algorithm, target, look});
    };
    for (const auto algorithm : {Algorithm::aces2, Algorithm::agX, Algorithm::gt7, Algorithm::openDrt,
                                 Algorithm::spektrafilm, Algorithm::sigmoid})
        add(algorithm, {});
    for (const auto look : kQualifiedAgxLooks)
        add(Algorithm::agX, {.agx = look});
    for (const auto look : kQualifiedOpenDrtLooks)
        add(Algorithm::openDrt, {.openDrt = look});
    add(Algorithm::sigmoid, {.sigmoid = fo4hdr::SigmoidColorProcessing::rgbRatio});
    for (const auto &pair : SpektrafilmPairs())
        add(Algorithm::spektrafilm, pair);
    return subjects;
}

// The defaults at each size peak, or at the SDR white.
std::vector<EdgeConfiguration> DefaultConfigurations(const EdgeSubject &subject)
{
    const auto defaults = Defaults(subject.target, subject.look);
    if (subject.target == OperatorLutTarget::sdr)
        return {{fo4hdr::SdrOperatorWhiteNits(subject.algorithm), defaults}};
    std::vector<EdgeConfiguration> configurations;
    for (const auto peak : QualificationPeaks())
        configurations.push_back({peak, defaults});
    return configurations;
}

// A sweep configuration and its tick's distance from the default, relative to
// the farther end of the control's range.
using RankedConfiguration = std::pair<double, EdgeConfiguration>;

void AppendControlSweep(std::vector<RankedConfiguration> &ranked, const SweepControl &control,
                        const Parameters &defaults, std::span<const double> peaks)
{
    const auto grid = Ticks(control, defaults);
    const auto span = static_cast<double>(std::max({grid.defaultTick - grid.first, grid.last - grid.defaultTick, 1L}));
    for (const auto tick : SweptTicks(grid))
        for (const auto peak : peaks)
            ranked.push_back({std::abs(tick - grid.defaultTick) / span,
                              {peak, AtTick(control, defaults, tick), control.name, tick / control.ticksPerUnit}});
}

// Each sweep tick at each sweep peak, or at the SDR white. The ticks farthest
// from their default, which fail first, lead.
std::vector<EdgeConfiguration> SweepConfigurations(const EdgeSubject &subject)
{
    const auto [algorithm, target, look] = subject;
    const auto defaults = Defaults(target, look);
    std::vector<double> peaks(kRecommendationPeaks.begin(), kRecommendationPeaks.end());
    if (target == OperatorLutTarget::sdr)
        peaks = {fo4hdr::SdrOperatorWhiteNits(algorithm)};
    std::vector<RankedConfiguration> ranked;
    for (const auto &control : SubjectSweepControls(algorithm, target, look))
        if (control.algorithm == algorithm)
            AppendControlSweep(ranked, control, defaults, peaks);
    std::ranges::stable_sort(ranked, std::ranges::greater{}, &RankedConfiguration::first);
    std::vector<EdgeConfiguration> configurations;
    for (const auto &entry : ranked)
        configurations.push_back(entry.second);
    return configurations;
}

// The gates a configuration meets beyond the shared size gates: every neutral
// bound for the defaults, the gray tint bound alone for every other tick.
enum class SizeGates
{
    defaults,
    tick
};

using fo4hdr::test::OperatorLutPreparedReference;

// Each configuration's exact response, mapped once for a whole edge search since
// no edge changes it. The table that names a configuration to its reference is
// baked at the smallest edge, the cheapest; a configuration whose reference fails
// to prepare is measured against its response directly.
std::vector<OperatorLutPreparedReference> PrepareReferences(const EdgeSubject &subject,
                                                            std::span<const EdgeConfiguration> configurations)
{
    std::vector<OperatorLutPreparedReference> references(configurations.size());
    std::for_each(std::execution::par, configurations.begin(), configurations.end(),
                  [&](const EdgeConfiguration &configuration) {
                      const auto lut = fo4hdr::BuildOperatorLutAtEdge({subject.algorithm, subject.target,
                          configuration.peak, configuration.parameters, fo4hdr::kMinimumOperatorLutEdge});
                      const auto index = static_cast<std::size_t>(&configuration - configurations.data());
                      (void)references[index].Prepare(lut);
                  });
    return references;
}

fo4hdr::test::OperatorLutQuality MeasureQuality(const fo4hdr::OperatorLutData &lut,
                                                const OperatorLutPreparedReference *reference,
                                                fo4hdr::OperatorLutCancellation cancellation = {})
{
    return reference != nullptr && reference->Serves(lut)
               ? fo4hdr::test::EvaluateOperatorLutQuality(lut, *reference, cancellation)
               : fo4hdr::test::EvaluateOperatorLutQuality(lut, cancellation);
}

fo4hdr::test::OperatorLutNeutralStatistics MeasureNeutrals(const fo4hdr::OperatorLutData &lut,
                                                           const OperatorLutPreparedReference *reference)
{
    return reference != nullptr ? fo4hdr::test::EvaluateOperatorLutNeutrals(lut, *reference)
                                : fo4hdr::test::EvaluateOperatorLutNeutrals(lut);
}

// The configurations' tables at one edge.
std::vector<fo4hdr::OperatorLutLatticeRequest> EdgeRequests(const EdgeSubject &subject,
                                                            std::span<const EdgeConfiguration> configurations,
                                                            std::uint32_t edge)
{
    std::vector<fo4hdr::OperatorLutLatticeRequest> requests;
    for (const auto &configuration : configurations)
        requests.push_back({subject.algorithm, subject.target, configuration.peak, configuration.parameters, edge});
    return requests;
}

struct EvaluatedTable
{
    fo4hdr::OperatorLutData lut;
    fo4hdr::test::OperatorLutQuality quality;
};

// One configuration list's tables at one edge, measured against prepared
// references where the list has them. Cancel stops the evaluations in flight;
// the tables they leave behind are incomplete, not failing.
class EdgeEvaluation
{
public:
    EdgeEvaluation(const EdgeSubject &subject, std::span<const EdgeConfiguration> configurations, std::uint32_t edge,
                   std::span<const OperatorLutPreparedReference> references, std::uint32_t threads = 1U)
        : configurations_(configurations), references_(references),
          bakes_(EdgeRequests(subject, configurations, edge), threads), edge_(edge)
    {
    }

    [[nodiscard]] std::span<const EdgeConfiguration> Configurations() const { return configurations_; }
    [[nodiscard]] std::uint32_t Edge() const { return edge_; }
    [[nodiscard]] bool Cancelled() const { return Cancellation().IsCancelled(); }
    void Cancel() { generation_.store(1U, std::memory_order_release); }

    [[nodiscard]] EvaluatedTable Evaluate(std::size_t index)
    {
        auto lut = bakes_.Bake(index, Cancellation());
        if (!lut.IsValid())
            return {std::move(lut), {}};
        const auto quality = MeasureQuality(lut, Reference(index), Cancellation());
        return {std::move(lut), quality};
    }

    [[nodiscard]] bool NeutralsPass(std::size_t index, const fo4hdr::OperatorLutData &lut) const
    {
        return MeasureNeutrals(lut, Reference(index)).Passes();
    }

    [[nodiscard]] bool TintPasses(std::size_t index, const fo4hdr::OperatorLutData &lut) const
    {
        return MeasureNeutrals(lut, Reference(index)).TintPasses();
    }

    [[nodiscard]] fo4hdr::test::OperatorLutNeutralStatistics Neutrals(std::size_t index,
                                                                     const fo4hdr::OperatorLutData &lut) const
    {
        return MeasureNeutrals(lut, Reference(index));
    }

private:
    [[nodiscard]] fo4hdr::OperatorLutCancellation Cancellation() const { return {&generation_, 0U}; }
    [[nodiscard]] const OperatorLutPreparedReference *Reference(std::size_t index) const
    {
        return index < references_.size() ? &references_[index] : nullptr;
    }

    std::span<const EdgeConfiguration> configurations_;
    std::span<const OperatorLutPreparedReference> references_;
    OperatorLutBakes bakes_;
    std::uint32_t edge_;
    std::atomic<std::uint64_t> generation_{};
};

bool MeetsSizeGates(EdgeEvaluation &evaluation, std::size_t index, SizeGates gates)
{
    const auto [lut, quality] = evaluation.Evaluate(index);
    if (!lut.IsValid() || !quality.MeetsPracticalLimit(evaluation.Edge()))
        return false;
    return gates == SizeGates::tick ? evaluation.TintPasses(index, lut) : evaluation.NeutralsPass(index, lut);
}

// A configuration whose CPU approximation misses its size gates at this edge, or
// none. The first failure stops the rest, so the index is any failing one.
std::size_t FailingConfiguration(EdgeEvaluation &evaluation, SizeGates gates)
{
    const auto configurations = evaluation.Configurations();
    std::atomic<std::size_t> failing{configurations.size()};
    std::for_each(std::execution::par, configurations.begin(), configurations.end(),
                  [&](const EdgeConfiguration &configuration) {
                      const auto index = static_cast<std::size_t>(&configuration - configurations.data());
                      if (evaluation.Cancelled() || MeetsSizeGates(evaluation, index, gates))
                          return;
                      // A configuration stopped by an earlier failure has not failed itself.
                      auto expected = configurations.size();
                      if (!evaluation.Cancelled() && failing.compare_exchange_strong(expected, index))
                          evaluation.Cancel();
                  });
    return failing.load();
}

const char *TargetName(OperatorLutTarget target)
{
    return target == OperatorLutTarget::sdr ? "sdr" : "hdr10";
}

void PrintSweepFailure(const EdgeSubject &subject, std::uint32_t edge, const EdgeConfiguration &failing)
{
    std::cout << "lut_edge_sweep_failure look=" << LookName(subject.look) << " target=" << TargetName(subject.target)
              << " edge=" << edge << " control=\"" << failing.control << "\" value=" << failing.value
              << " peak=" << failing.peak << '\n';
}

// How far a failing default misses the size gates.
void PrintDefaultsFailure(const EdgeSubject &subject, const EdgeConfiguration &failing, std::uint32_t edge,
                          const OperatorLutPreparedReference &reference)
{
    const auto lut = fo4hdr::BuildOperatorLutAtEdge(
        {subject.algorithm, subject.target, failing.peak, failing.parameters, edge},
        {.threads = fo4hdr::OperatorLutBakeThreadCount()});
    const auto quality = MeasureQuality(lut, &reference);
    std::cout << "lut_edge_defaults_failure look=" << LookName(subject.look) << " target="
              << TargetName(subject.target) << " edge=" << edge << " peak=" << failing.peak
              << " max_delta_e_itp=" << quality.maximumDeltaEItp << " broad_p99=" << quality.broadP99DeltaEItp
              << " holdout_p99=" << quality.holdoutP99DeltaEItp << " broad_p999=" << quality.broadP999DeltaEItp
              << " holdout_p999=" << quality.holdoutP999DeltaEItp
              << " neutral_tint_codes=" << MeasureNeutrals(lut, &reference).maximumTintCodes << '\n';
}

double MillisecondsSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// The defaults' measurements at one edge, the worst over their configurations.
struct DefaultsRecord
{
    double maximum{}, broadP99{}, holdoutP99{}, broadP999{}, holdoutP999{}, tint{}, jitter{}, drawdown{};

    void Include(const fo4hdr::test::OperatorLutQuality &quality,
                 const fo4hdr::test::OperatorLutNeutralStatistics &neutrals)
    {
        maximum = std::max(maximum, quality.maximumDeltaEItp);
        broadP99 = std::max(broadP99, quality.broadP99DeltaEItp);
        holdoutP99 = std::max(holdoutP99, quality.holdoutP99DeltaEItp);
        broadP999 = std::max(broadP999, quality.broadP999DeltaEItp);
        holdoutP999 = std::max(holdoutP999, quality.holdoutP999DeltaEItp);
        tint = std::max(tint, neutrals.maximumTintCodes);
        jitter = std::max(jitter, neutrals.maximumAdjacentDecreaseCodes);
        drawdown = std::max(drawdown, neutrals.maximumDrawdownCodes);
    }
};

// What a table's selected edge ships with, for the record.
void PrintSelectedDefaults(const EdgeSubject &subject, std::uint32_t edge, const DefaultsRecord &record)
{
    std::cout << "lut_edge_selected operator=" << OperatorLutName(subject.algorithm) << " look="
              << LookName(subject.look) << " target=" << TargetName(subject.target) << " edge=" << edge
              << " max_delta_e_itp=" << record.maximum << " broad_p99=" << record.broadP99
              << " holdout_p99=" << record.holdoutP99 << " broad_p999=" << record.broadP999
              << " holdout_p999=" << record.holdoutP999 << " neutral_tint_codes=" << record.tint
              << " neutral_jitter_codes=" << record.jitter << " neutral_drawdown_codes=" << record.drawdown << '\n';
}

// The edge at which the defaults qualify and the one at which every control also
// keeps its full range, zero when none does up to the size cap.
struct EdgeResult
{
    std::uint32_t defaults{};
    std::uint32_t fullRange{};

    // A table whose sweep keeps its full range at no edge is reported at the edge
    // its defaults qualify at; the shipping edge is chosen separately.
    [[nodiscard]] std::uint32_t SelectedEdge() const { return fullRange != 0U ? fullRange : defaults; }
};

// Whether a subject's defaults qualify at one edge, and a failing default.
struct DefaultsOutcome
{
    bool qualifies{};
    std::size_t failing{};
};

// Wall time spent in each part of one edge search.
struct SearchTimes
{
    double referencesMs{}, defaultsMs{}, sweepMs{};
};

// One subject's edge search. Its defaults' exact responses are mapped once for
// every edge. Defaults that cannot spread over the cores, a single configuration
// as each SDR table has or peaks that share one print bake, are evaluated at
// several edges at once; the edges are then considered in order, with the same
// outcome as one at a time. The defaults' bakes take the renderer's helper
// threads for the cores those evaluations leave idle, while a print bake keeps
// its peaks waiting or a last wave of peaks runs, as do the few sweep ticks that
// failed at smaller edges, measured first. The whole sweep fills every core and
// bakes on one thread each: helpers made spektrafilm's default pair 13% slower.
class EdgeSearch
{
public:
    EdgeSearch(const EdgeSubject &subject, std::uint32_t start)
        : subject_(subject), start_(start), defaults_(DefaultConfigurations(subject)),
          sweep_(SweepConfigurations(subject))
    {
        const auto begin = std::chrono::steady_clock::now();
        references_ = PrepareReferences(subject_, defaults_);
        times_.referencesMs = MillisecondsSince(begin);
    }

    [[nodiscard]] EdgeResult Run() { return SearchLimitEdges(); }

    [[nodiscard]] std::size_t DefaultCount() const { return defaults_.size(); }
    [[nodiscard]] std::size_t SweepCount() const { return sweep_.size(); }
    [[nodiscard]] const SearchTimes &Times() const { return times_; }

    // The defaults' worst measurements at an edge.
    [[nodiscard]] DefaultsRecord MeasureDefaults(std::uint32_t edge)
    {
        EdgeEvaluation evaluation(subject_, defaults_, edge, references_, fo4hdr::OperatorLutBakeThreadCount());
        std::vector<std::pair<fo4hdr::test::OperatorLutQuality, fo4hdr::test::OperatorLutNeutralStatistics>>
            measured(defaults_.size());
        std::for_each(std::execution::par, defaults_.begin(), defaults_.end(),
                      [&](const EdgeConfiguration &configuration) {
                          const auto index = static_cast<std::size_t>(&configuration - defaults_.data());
                          const auto [lut, quality] = evaluation.Evaluate(index);
                          measured[index] = {quality, evaluation.Neutrals(index, lut)};
                      });
        DefaultsRecord worst;
        for (const auto &[quality, neutrals] : measured)
            worst.Include(quality, neutrals);
        return worst;
    }

private:
    // The smallest edges from the start up to the size cap. Each edge whose
    // defaults pass but whose sweep fails names one failing tick.
    [[nodiscard]] EdgeResult SearchLimitEdges()
    {
        EdgeResult result;
        auto edge = start_;
        while (edge <= fo4hdr::test::kOperatorLutSizeCapEdge && result.fullRange == 0U)
            edge = ConsiderFrom(edge, result);
        return result;
    }

    // The edges whose defaults are evaluated together from this one, in order,
    // until one keeps its full range; the next edge to evaluate.
    [[nodiscard]] std::uint32_t ConsiderFrom(std::uint32_t edge, EdgeResult &result)
    {
        for (const auto &outcome : DefaultsFrom(edge)) {
            Consider(edge++, outcome, result);
            if (result.fullRange != 0U)
                break;
        }
        return edge;
    }

    // Failing defaults are reported at the first and last edge searched.
    void Consider(std::uint32_t edge, const DefaultsOutcome &outcome, EdgeResult &result)
    {
        if (!outcome.qualifies) {
            if (edge == start_ || edge == fo4hdr::test::kOperatorLutSizeCapEdge)
                PrintDefaultsFailure(subject_, defaults_[outcome.failing], edge, references_[outcome.failing]);
            return;
        }
        if (result.defaults == 0U)
            result.defaults = edge;
        if (SweepQualifies(edge))
            result.fullRange = edge;
    }

    // How many edges' defaults to evaluate at once: one per hardware thread for a
    // single default configuration, a quarter as many for spektrafilm's HDR
    // defaults, whose peaks wait on their edge's one print bake, and one otherwise.
    [[nodiscard]] std::uint32_t EdgesAtOnce() const
    {
        const auto threads = std::max(1U, std::thread::hardware_concurrency());
        if (defaults_.size() == 1U)
            return threads;
        const bool sharesPrints =
            subject_.algorithm == Algorithm::spektrafilm && subject_.target == OperatorLutTarget::hdr10;
        return sharesPrints ? std::max(1U, threads / 4U) : 1U;
    }

    // The defaults' outcome at this edge and the edges evaluated with it, up to
    // the size cap.
    [[nodiscard]] std::vector<DefaultsOutcome> DefaultsFrom(std::uint32_t edge)
    {
        const auto begin = std::chrono::steady_clock::now();
        const auto remaining = fo4hdr::test::kOperatorLutSizeCapEdge - edge + 1U;
        const auto width = std::min(remaining, EdgesAtOnce());
        std::vector<std::uint32_t> edges(width);
        std::iota(edges.begin(), edges.end(), edge);
        std::vector<DefaultsOutcome> outcomes(width);
        std::for_each(std::execution::par, edges.begin(), edges.end(), [&](std::uint32_t current) {
            EdgeEvaluation evaluation(subject_, defaults_, current, references_, fo4hdr::OperatorLutBakeThreadCount());
            const auto failing = FailingConfiguration(evaluation, SizeGates::defaults);
            outcomes[current - edge] = {failing == defaults_.size(), failing};
        });
        times_.defaultsMs += MillisecondsSince(begin);
        return outcomes;
    }

    // Whether every sweep tick meets the size gates at this edge; names one
    // failing tick otherwise. A tick that failed at a smaller edge mostly fails
    // here too, so those go first, alone: any failing tick fails the edge, so
    // the search finds the same edge, sooner.
    [[nodiscard]] bool SweepQualifies(std::uint32_t edge)
    {
        const auto begin = std::chrono::steady_clock::now();
        auto failing = FailingRecentTick(edge);
        if (failing == sweep_.size()) {
            EdgeEvaluation evaluation(subject_, sweep_, edge, {});
            failing = FailingConfiguration(evaluation, SizeGates::tick);
        }
        times_.sweepMs += MillisecondsSince(begin);
        if (failing == sweep_.size())
            return true;
        RememberFailure(failing);
        PrintSweepFailure(subject_, edge, sweep_[failing]);
        return false;
    }

    // A tick that failed at a smaller edge and fails at this one, measured on the
    // bake threads; the sweep's size when none does.
    [[nodiscard]] std::size_t FailingRecentTick(std::uint32_t edge)
    {
        if (recentFailures_.empty())
            return sweep_.size();
        std::vector<EdgeConfiguration> recent;
        for (const auto index : recentFailures_)
            recent.push_back(sweep_[index]);
        EdgeEvaluation evaluation(subject_, recent, edge, {}, fo4hdr::OperatorLutBakeThreadCount());
        const auto failing = FailingConfiguration(evaluation, SizeGates::tick);
        return failing == recent.size() ? sweep_.size() : recentFailures_[failing];
    }

    // The last distinct failing ticks, newest first.
    void RememberFailure(std::size_t index)
    {
        constexpr std::size_t kRecentFailures{8};
        std::erase(recentFailures_, index);
        recentFailures_.insert(recentFailures_.begin(), index);
        if (recentFailures_.size() > kRecentFailures)
            recentFailures_.pop_back();
    }

    const EdgeSubject subject_;
    std::uint32_t start_;
    std::vector<EdgeConfiguration> defaults_;
    std::vector<EdgeConfiguration> sweep_;
    std::vector<OperatorLutPreparedReference> references_;
    std::vector<std::size_t> recentFailures_;
    SearchTimes times_;
};

void SearchEdges(const EdgeSubject &subject, std::uint32_t start)
{
    const auto [algorithm, target, look] = subject;
    const auto begin = std::chrono::steady_clock::now();
    EdgeSearch search(subject, start);
    const auto result = search.Run();
    std::cout << "lut_edge operator=" << OperatorLutName(algorithm) << " look=" << LookName(look)
              << " target=" << TargetName(target) << " start=" << start
              << " configurations=" << search.DefaultCount() << '+' << search.SweepCount()
              << " defaults_edge=" << result.defaults << " full_range_edge=" << result.fullRange
              << " selected_edge=" << result.SelectedEdge()
              << " qualified_edge=" << fo4hdr::QualifiedOperatorLutEdge(algorithm, target, Defaults(target, look))
              << '\n';
    // No edge up to the size cap qualifies: the shipping edge is chosen separately.
    if (result.fullRange == 0U)
        std::cout << "lut_edge_unqualified operator=" << OperatorLutName(algorithm) << " look=" << LookName(look)
                  << " target=" << TargetName(target) << " failing=" << (result.defaults == 0U ? "defaults" : "sweep")
                  << '\n';
    if (result.SelectedEdge() != 0U)
        PrintSelectedDefaults(subject, result.SelectedEdge(), search.MeasureDefaults(result.SelectedEdge()));
    const auto &times = search.Times();
    std::cout << "lut_edge_time operator=" << OperatorLutName(algorithm) << " look=" << LookName(look)
              << " target=" << TargetName(target)
              << std::format(" references_ms={:.0f} defaults_ms={:.0f} sweep_ms={:.0f} total_ms={:.0f}\n",
                             times.referencesMs, times.defaultsMs, times.sweepMs, MillisecondsSince(begin));
}

// The defaults of one operator or look at the size peaks.
int VerifyPeaks(ID3D11Device &device, ID3D11DeviceContext &context, Algorithm algorithm, LookId look)
{
    int failures{};
    double cpuMaximum{}, gpuMaximum{};
    const auto peaks = QualificationPeaks();
    std::vector<OperatorLutCaseRequest> requests;
    for (const auto peak : peaks)
        requests.push_back({algorithm, peak, Defaults(OperatorLutTarget::hdr10, look)});
    for (const auto &outcome : MeasureOperatorLutCases(device, context, requests)) {
        failures += outcome.failures;
        cpuMaximum = std::max(cpuMaximum, outcome.cpuMaximumDeltaEItp);
        gpuMaximum = std::max(gpuMaximum, outcome.gpuMaximumDeltaEItp);
    }
    std::cout << "lut_peaks operator=" << OperatorLutName(algorithm) << " look=" << LookName(look)
              << " peaks=" << peaks.size() << " cpu_lut_max_delta_e_itp=" << cpuMaximum
              << " gpu_total_max_delta_e_itp=" << gpuMaximum << '\n';
    return failures;
}

} // namespace

int SearchOperatorLutEdges(const QualificationScope &scope)
{
    // Every HDR and SDR table searches from the same smallest edge.
    for (const auto target : {OperatorLutTarget::hdr10, OperatorLutTarget::sdr})
        for (const auto &subject : SelectedSubjects(target, scope))
            SearchEdges(subject, 32U);
    return 0;
}

int VerifyOperatorLutPeaks(ID3D11Device &device, ID3D11DeviceContext &context, const QualificationScope &scope)
{
    int failures{};
    for (const auto &subject : SelectedSubjects(OperatorLutTarget::hdr10, scope))
        failures += VerifyPeaks(device, context, subject.algorithm, subject.look);
    return failures;
}

namespace {

// The SDR white's peak, which CasePeak replaces.
constexpr std::array kSdrWhitePeak{0.0};

} // namespace

int SweepHdrOperatorRecommendations(ID3D11Device &device, ID3D11DeviceContext &context,
                                    const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    int failures{};
    for (const auto &control : ControlsOf(kHdrSweepControls, scope.operatorName))
        failures += SweepControlAtPeaks(device, context, control, {OperatorLutTarget::hdr10, {}, kRecommendationPeaks});
    return failures;
}

int SweepSdrOperatorRecommendations(ID3D11Device &device, ID3D11DeviceContext &context,
                                    const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    int failures{};
    for (const auto &control : ControlsOf(kSdrSweepControls, scope.operatorName))
        failures += SweepControlAtPeaks(device, context, control, {OperatorLutTarget::sdr, {}, kSdrWhitePeak});
    return failures;
}

namespace {

// One table's controls at the sweep peaks and at its SDR white.
int SweepLook(ID3D11Device &device, ID3D11DeviceContext &context, Algorithm algorithm, LookId look)
{
    int failures{};
    for (const auto &control : SubjectSweepControls(algorithm, OperatorLutTarget::hdr10, look))
        failures += SweepControlAtPeaks(device, context, control, {OperatorLutTarget::hdr10, look, kRecommendationPeaks});
    for (const auto &control : SubjectSweepControls(algorithm, OperatorLutTarget::sdr, look))
        failures += SweepControlAtPeaks(device, context, control, {OperatorLutTarget::sdr, look, kSdrWhitePeak});
    return failures;
}

} // namespace

int SweepAgxLookRecommendations(ID3D11Device &device, ID3D11DeviceContext &context, const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    int failures{};
    if (!Selected(scope.operatorName, Algorithm::agX))
        return failures;
    for (const auto look : kQualifiedAgxLooks)
        failures += SweepLook(device, context, Algorithm::agX, {.agx = look});
    return failures;
}

int SweepOpenDrtLookRecommendations(ID3D11Device &device, ID3D11DeviceContext &context,
                                    const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    int failures{};
    if (!Selected(scope.operatorName, Algorithm::openDrt))
        return failures;
    for (const auto look : kQualifiedOpenDrtLooks)
        failures += SweepLook(device, context, Algorithm::openDrt, {.openDrt = look});
    return failures;
}

// sigmoid's controls in both color processing modes.
int SweepSigmoidRecommendations(ID3D11Device &device, ID3D11DeviceContext &context,
                                const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    if (!Selected(scope.operatorName, Algorithm::sigmoid))
        return 0;
    return SweepLook(device, context, Algorithm::sigmoid, {}) +
           SweepLook(device, context, Algorithm::sigmoid, {.sigmoid = fo4hdr::SigmoidColorProcessing::rgbRatio});
}

int SweepSpektrafilmPairRecommendations(ID3D11Device &device, ID3D11DeviceContext &context,
                                        const QualificationScope &scope)
{
    CheckPassingRunPolicy();
    int failures{};
    if (!Selected(scope.operatorName, Algorithm::spektrafilm))
        return failures;
    auto pairs = SpektrafilmPairs();
    pairs.insert(pairs.begin(), LookId{});
    for (const auto &pair : pairs)
        if (SelectedPair(scope, pair))
            failures += SweepLook(device, context, Algorithm::spektrafilm, pair);
    return failures;
}
