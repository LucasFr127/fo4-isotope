// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "OperatorLutLattice.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <execution>
#include <functional>
#include <iostream>
#include <limits>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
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

// One control swept at its displayed precision, the others at their defaults.
struct SweepControl
{
    Algorithm algorithm;
    const char *name;
    double &(*field)(Parameters &);
    double minimum, maximum, ticksPerUnit;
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

using fo4hdr::AgxLook;
using fo4hdr::AgxLookParameters;
using fo4hdr::OpenDrtLook;
using fo4hdr::OpenDrtLookParameters;

// The AgX and OpenDRT looks qualified here.
constexpr std::array kQualifiedAgxLooks{AgxLook::punchy};
constexpr std::array kQualifiedOpenDrtLooks{OpenDrtLook::arriba, OpenDrtLook::sylvan, OpenDrtLook::colorful,
                                            OpenDrtLook::aery, OpenDrtLook::dystopic, OpenDrtLook::umbra};

// A table's look: AgX's or OpenDRT's, the standard one for every other operator.
struct LookId
{
    AgxLook agx{AgxLook::standard};
    OpenDrtLook openDrt{OpenDrtLook::standard};

    [[nodiscard]] bool Standard() const { return agx == AgxLook::standard && openDrt == OpenDrtLook::standard; }
};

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

const char *LookName(LookId look)
{
    if (look.agx == AgxLook::punchy)
        return "Punchy";
    return look.openDrt != OpenDrtLook::standard ? fo4hdr::ToString(look.openDrt).data() : "Standard";
}

// The peaks every HDR sweep tick runs at.
constexpr std::array kRecommendationPeaks{500.0, 1000.0, 2000.0, 4000.0};

// Default size qualification: 300-4000 nits in 100-nit steps plus 430.
std::vector<double> QualificationPeaks()
{
    std::vector<double> peaks{430.0};
    for (int step = 0; step <= 37; ++step)
        peaks.push_back(300.0 + 100.0 * step);
    std::ranges::sort(peaks);
    return peaks;
}

Parameters Defaults(OperatorLutTarget target, LookId look = {})
{
    auto defaults = target == OperatorLutTarget::sdr ? fo4hdr::kDefaultSdrToneMapperParameters : Parameters{};
    defaults.agxLook = look.agx;
    defaults.openDrtLook = look.openDrt;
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

TickGrid Ticks(const SweepControl &control, const Parameters &defaults)
{
    auto base = defaults;
    const auto defaultValue = control.field(base);
    const TickGrid grid{std::lround(control.minimum * control.ticksPerUnit),
                        std::lround(control.maximum * control.ticksPerUnit),
                        std::lround(defaultValue * control.ticksPerUnit), defaultValue};
    CheckPolicy(static_cast<double>(grid.defaultTick) / control.ticksPerUnit == defaultValue,
                "Swept defaults must lie on the displayed tick grid");
    return grid;
}

Parameters AtTick(const SweepControl &control, const Parameters &defaults, long tick)
{
    auto parameters = defaults;
    control.field(parameters) = static_cast<double>(tick) / control.ticksPerUnit;
    return parameters;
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

// One control's sweep: its target, peak and the look whose settings it moves.
struct SweepCase
{
    OperatorLutTarget target;
    double peak;
    LookId look;
};

// Sweeps one control at one peak on CPU and GPU and prints its default-containing run.
int SweepControlAtPeak(ID3D11Device &device, ID3D11DeviceContext &context, const SweepControl &control,
                       const SweepCase &sweep)
{
    const auto [target, peak, look] = sweep;
    const auto defaults = Defaults(target, look);
    const auto grid = Ticks(control, defaults);
    std::vector<OperatorLutCaseRequest> requests;
    for (auto tick = grid.first; tick <= grid.last; ++tick)
        requests.push_back(
            {control.algorithm, CasePeak(control.algorithm, target, peak), AtTick(control, defaults, tick), target});
    std::vector<bool> passes;
    int failures{};
    for (const auto &outcome : MeasureOperatorLutCases(device, context, requests)) {
        failures += outcome.failures;
        passes.push_back(outcome.qualifies);
    }
    const auto run = DefaultPassingRun(passes, static_cast<std::size_t>(grid.defaultTick - grid.first));
    const auto value = [&](std::size_t index) {
        return static_cast<double>(grid.first + static_cast<long>(index)) / control.ticksPerUnit;
    };
    const auto sdr = target == OperatorLutTarget::sdr;
    std::cout << (sdr ? "sdr_recommendation" : "hdr_recommendation") << " operator="
              << OperatorLutName(control.algorithm);
    if (!look.Standard())
        std::cout << " look=" << LookName(look);
    if (!sdr)
        std::cout << " peak=" << peak;
    std::cout << " control=\"" << control.name << "\" default=" << grid.defaultValue
              << " passed_ticks=" << std::count(passes.begin(), passes.end(), true) << '/' << passes.size();
    if (run.found)
        std::cout << " minimum=" << value(run.first) << " maximum=" << value(run.last) << '\n';
    else
        std::cout << " recommendation=none\n";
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
// OpenDRT's looks.
std::vector<EdgeSubject> SelectedSubjects(OperatorLutTarget target, std::string_view only)
{
    std::vector<EdgeSubject> subjects;
    for (const auto algorithm : {Algorithm::aces2, Algorithm::agX, Algorithm::gt7,
             Algorithm::openDrt, Algorithm::spektrafilm})
        if (Selected(only, algorithm))
            subjects.push_back({algorithm, target, {}});
    if (Selected(only, Algorithm::agX))
        for (const auto look : kQualifiedAgxLooks)
            subjects.push_back({Algorithm::agX, target, {.agx = look}});
    if (Selected(only, Algorithm::openDrt))
        for (const auto look : kQualifiedOpenDrtLooks)
            subjects.push_back({Algorithm::openDrt, target, {.openDrt = look}});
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
    for (auto tick = grid.first; tick <= grid.last; ++tick)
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
    for (const auto &control : SweepControls(target, look))
        if (control.algorithm == algorithm)
            AppendControlSweep(ranked, control, defaults, peaks);
    std::ranges::stable_sort(ranked, std::ranges::greater{}, &RankedConfiguration::first);
    std::vector<EdgeConfiguration> configurations;
    for (const auto &entry : ranked)
        configurations.push_back(entry.second);
    return configurations;
}

// The gates a configuration meets: the defaults' limit, with an HDR table's
// neutral gates, or the ceiling every other tick is held to.
enum class SizeGates
{
    defaults,
    tick
};

// Whether an HDR table keeps gray inputs gray within the default suite's neutral
// bounds. SDR tables' neutral checks, in their 203-nit metric, stay with the SDR
// tests.
bool MeetsNeutralGates(const EdgeSubject &subject, const fo4hdr::OperatorLutData &lut)
{
    return subject.target != OperatorLutTarget::hdr10 || fo4hdr::test::EvaluateOperatorLutNeutrals(lut).Passes();
}

bool MeetsSizeGates(const EdgeSubject &subject, const fo4hdr::OperatorLutData &lut, std::uint32_t edge,
                    SizeGates gates)
{
    const bool tick = gates == SizeGates::tick;
    return lut.IsValid() && fo4hdr::test::EvaluateOperatorLutQuality(lut).MeetsPracticalLimit(edge, tick) &&
           (tick || MeetsNeutralGates(subject, lut));
}

// A configuration whose CPU approximation misses its size gates at this edge, or
// none. Work stops once one fails, so the index is any failing one.
std::size_t FailingConfiguration(const EdgeSubject &subject, std::span<const EdgeConfiguration> configurations,
                                 std::uint32_t edge, SizeGates gates)
{
    std::atomic<std::size_t> failing{configurations.size()};
    std::for_each(std::execution::par, configurations.begin(), configurations.end(),
                  [&](const EdgeConfiguration &configuration) {
                      if (failing.load(std::memory_order_relaxed) != configurations.size())
                          return;
                      const auto lut = fo4hdr::BuildOperatorLutAtEdge(
                          {subject.algorithm, subject.target, configuration.peak, configuration.parameters, edge});
                      if (!MeetsSizeGates(subject, lut, edge, gates))
                          failing.store(static_cast<std::size_t>(&configuration - configurations.data()),
                                        std::memory_order_relaxed);
                  });
    return failing.load();
}

// The size gates other than the maximum: a valid table and both p99 gates.
bool MeetsPercentileGates(const fo4hdr::OperatorLutData &lut, const fo4hdr::test::OperatorLutQuality &quality)
{
    constexpr auto percentile = fo4hdr::test::kOperatorLutPercentileDeltaEItp;
    return lut.IsValid() && quality.available && std::isfinite(quality.maximumDeltaEItp) &&
           quality.broadP99DeltaEItp <= percentile && quality.holdoutP99DeltaEItp <= percentile;
}

// The largest CPU approximation maximum of these defaults at this edge, or
// infinity when one is invalid or misses a p99 or neutral gate. Work stops once
// the running maximum passes the bound, so a result above it only bounds the
// true maximum.
double CeilingMaximum(const EdgeSubject &subject, std::span<const EdgeConfiguration> configurations,
                      std::uint32_t edge, double bound)
{
    std::atomic<double> maximum{0.0};
    std::for_each(std::execution::par, configurations.begin(), configurations.end(),
                  [&](const EdgeConfiguration &configuration) {
                      if (maximum.load(std::memory_order_relaxed) > bound)
                          return;
                      const auto lut = fo4hdr::BuildOperatorLutAtEdge(
                          {subject.algorithm, subject.target, configuration.peak, configuration.parameters, edge});
                      const auto quality = fo4hdr::test::EvaluateOperatorLutQuality(lut);
                      const double value = MeetsPercentileGates(lut, quality) && MeetsNeutralGates(subject, lut)
                                               ? quality.maximumDeltaEItp
                                               : std::numeric_limits<double>::infinity();
                      auto current = maximum.load(std::memory_order_relaxed);
                      while (value > current && !maximum.compare_exchange_weak(current, value)) {
                      }
                  });
    return maximum.load();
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
void PrintDefaultsFailure(const EdgeSubject &subject, std::uint32_t edge, const EdgeConfiguration &failing)
{
    const auto lut =
        fo4hdr::BuildOperatorLutAtEdge({subject.algorithm, subject.target, failing.peak, failing.parameters, edge});
    const auto quality = fo4hdr::test::EvaluateOperatorLutQuality(lut);
    std::cout << "lut_edge_defaults_failure look=" << LookName(subject.look) << " target="
              << TargetName(subject.target) << " edge=" << edge << " peak=" << failing.peak
              << " max_delta_e_itp=" << quality.maximumDeltaEItp << " broad_p99=" << quality.broadP99DeltaEItp
              << " holdout_p99=" << quality.holdoutP99DeltaEItp;
    if (subject.target == OperatorLutTarget::hdr10)
        std::cout << " neutral_tint_pq_codes=" << fo4hdr::test::EvaluateOperatorLutNeutrals(lut).maximumTintPqCodes;
    std::cout << '\n';
}

// Whether the defaults qualify at this edge; failing defaults are reported at
// the first and last edge searched.
bool DefaultsQualify(const EdgeSubject &subject, std::span<const EdgeConfiguration> defaults, std::uint32_t edge,
                     std::uint32_t start)
{
    const auto failing = FailingConfiguration(subject, defaults, edge, SizeGates::defaults);
    if (failing == defaults.size())
        return true;
    if (edge == start || edge == fo4hdr::test::kOperatorLutSizeCapEdge)
        PrintDefaultsFailure(subject, edge, defaults[failing]);
    return false;
}

// For defaults that meet the limit at no edge up to the size cap: the edge from
// the start up to the cap whose maximum comes closest to the limit, or zero when
// none passes the p99 and neutral gates. A maximum above the ceiling is printed
// as such; that table ships only with its maximum recorded. The search runs
// down from the cap, where errors are usually smallest, so the bound tightens
// early; a tie keeps the smaller edge.
std::uint32_t ClosestToLimitEdge(const EdgeSubject &subject, std::span<const EdgeConfiguration> defaults,
                                 std::uint32_t start)
{
    std::uint32_t closest{};
    double best = std::numeric_limits<double>::infinity();
    for (auto edge = fo4hdr::test::kOperatorLutSizeCapEdge; edge >= start; --edge) {
        const double maximum = CeilingMaximum(subject, defaults, edge, best);
        std::cout << "lut_edge_ceiling operator=" << OperatorLutName(subject.algorithm) << " look="
                  << LookName(subject.look) << " target=" << TargetName(subject.target) << " edge=" << edge
                  << (maximum > best ? " max_delta_e_itp_above=" : " max_delta_e_itp=") << maximum << '\n';
        if (std::isfinite(maximum) && maximum <= best) {
            best = maximum;
            closest = edge;
        }
    }
    std::cout << "lut_edge_closest operator=" << OperatorLutName(subject.algorithm) << " look="
              << LookName(subject.look) << " target=" << TargetName(subject.target) << " edge=" << closest
              << " max_delta_e_itp=" << best
              << " within_ceiling=" << (best <= fo4hdr::test::kOperatorLutSizeCapCeilingDeltaEItp) << '\n';
    return closest;
}

// Whether every sweep tick meets the ceiling at this edge; names one failing
// tick otherwise. Ticks other than the defaults are held to the ceiling.
bool SweepQualifies(const EdgeSubject &subject, std::span<const EdgeConfiguration> sweep, std::uint32_t edge)
{
    const auto failing = FailingConfiguration(subject, sweep, edge, SizeGates::tick);
    if (failing == sweep.size())
        return true;
    PrintSweepFailure(subject, edge, sweep[failing]);
    return false;
}

// The edge at which the defaults qualify, the one at which every control also
// keeps its full range, zero when none does, and whether the ceiling applies
// to the defaults.
struct EdgeResult
{
    std::uint32_t defaults{};
    std::uint32_t fullRange{};
    bool ceiling{};

    // A table whose sweep keeps its full range at no edge keeps the edge its
    // defaults qualify at; the failing ticks are recorded, not gated.
    [[nodiscard]] std::uint32_t SelectedEdge() const { return fullRange != 0U ? fullRange : defaults; }
};

// Under the limit: the smallest edges from the start up to the size cap. Each
// edge whose defaults pass but whose sweep fails names one failing tick.
EdgeResult SearchLimitEdges(const EdgeSubject &subject, std::span<const EdgeConfiguration> defaults,
                            std::span<const EdgeConfiguration> sweep, std::uint32_t start)
{
    EdgeResult result;
    for (auto edge = start; edge <= fo4hdr::test::kOperatorLutSizeCapEdge && result.fullRange == 0U; ++edge) {
        if (!DefaultsQualify(subject, defaults, edge, start))
            continue;
        if (result.defaults == 0U)
            result.defaults = edge;
        if (SweepQualifies(subject, sweep, edge))
            result.fullRange = edge;
    }
    return result;
}

// Defaults that qualify at no edge take the edge closest to the limit, where
// the sweep alone is checked.
EdgeResult SearchCeilingEdge(const EdgeSubject &subject, std::span<const EdgeConfiguration> defaults,
                             std::span<const EdgeConfiguration> sweep, std::uint32_t start)
{
    EdgeResult result{ClosestToLimitEdge(subject, defaults, start), 0U, true};
    if (result.defaults != 0U && SweepQualifies(subject, sweep, result.defaults))
        result.fullRange = result.defaults;
    return result;
}

void SearchEdges(const EdgeSubject &subject, std::uint32_t start)
{
    const auto [algorithm, target, look] = subject;
    const auto defaults = DefaultConfigurations(subject);
    const auto sweep = SweepConfigurations(subject);
    auto result = SearchLimitEdges(subject, defaults, sweep, start);
    if (result.defaults == 0U)
        result = SearchCeilingEdge(subject, defaults, sweep, start);
    std::cout << "lut_edge operator=" << OperatorLutName(algorithm) << " look=" << LookName(look)
              << " target=" << TargetName(target) << " start=" << start
              << " configurations=" << defaults.size() << '+' << sweep.size() << " ceiling=" << result.ceiling
              << " defaults_edge=" << result.defaults << " full_range_edge=" << result.fullRange
              << " selected_edge=" << result.SelectedEdge()
              << " qualified_edge=" << fo4hdr::QualifiedOperatorLutEdge(algorithm, target, look.agx, look.openDrt)
              << '\n';
}

// The defaults of one operator or look at the 39 size peaks.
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

int SearchOperatorLutEdges(std::string_view only)
{
    for (const auto target : {OperatorLutTarget::hdr10, OperatorLutTarget::sdr})
        for (const auto &subject : SelectedSubjects(target, only))
            SearchEdges(subject, target == OperatorLutTarget::sdr ? 32U : 64U);
    return 0;
}

int VerifyOperatorLutPeaks(ID3D11Device &device, ID3D11DeviceContext &context, std::string_view only)
{
    int failures{};
    for (const auto &subject : SelectedSubjects(OperatorLutTarget::hdr10, only))
        failures += VerifyPeaks(device, context, subject.algorithm, subject.look);
    return failures;
}

int SweepHdrOperatorRecommendations(ID3D11Device &device, ID3D11DeviceContext &context, std::string_view only)
{
    CheckPassingRunPolicy();
    int failures{};
    for (const auto &control : ControlsOf(kHdrSweepControls, only))
        for (const auto peak : kRecommendationPeaks)
            failures += SweepControlAtPeak(device, context, control, {OperatorLutTarget::hdr10, peak, {}});
    return failures;
}

int SweepSdrOperatorRecommendations(ID3D11Device &device, ID3D11DeviceContext &context, std::string_view only)
{
    CheckPassingRunPolicy();
    int failures{};
    for (const auto &control : ControlsOf(kSdrSweepControls, only))
        failures += SweepControlAtPeak(device, context, control, {OperatorLutTarget::sdr, 0.0, {}});
    return failures;
}

namespace {

// One look's controls at the sweep peaks and at its SDR white.
int SweepLook(ID3D11Device &device, ID3D11DeviceContext &context, LookId look)
{
    int failures{};
    for (const auto &control : SweepControls(OperatorLutTarget::hdr10, look))
        for (const auto peak : kRecommendationPeaks)
            failures += SweepControlAtPeak(device, context, control, {OperatorLutTarget::hdr10, peak, look});
    for (const auto &control : SweepControls(OperatorLutTarget::sdr, look))
        failures += SweepControlAtPeak(device, context, control, {OperatorLutTarget::sdr, 0.0, look});
    return failures;
}

} // namespace

int SweepAgxLookRecommendations(ID3D11Device &device, ID3D11DeviceContext &context, std::string_view only)
{
    CheckPassingRunPolicy();
    int failures{};
    if (!Selected(only, Algorithm::agX))
        return failures;
    for (const auto look : kQualifiedAgxLooks)
        failures += SweepLook(device, context, {.agx = look});
    return failures;
}

int SweepOpenDrtLookRecommendations(ID3D11Device &device, ID3D11DeviceContext &context, std::string_view only)
{
    CheckPassingRunPolicy();
    int failures{};
    if (!Selected(only, Algorithm::openDrt))
        return failures;
    for (const auto look : kQualifiedOpenDrtLooks)
        failures += SweepLook(device, context, {.openDrt = look});
    return failures;
}
