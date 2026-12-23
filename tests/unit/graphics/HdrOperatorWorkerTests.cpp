// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "OperatorConstants.hpp"
#include "OperatorLutLattice.hpp"
#include "OperatorLutWorker.hpp"
#include "TestHarness.hpp"
#include <Windows.h>
#include <memory>

namespace fo4hdr::tests {

void TestOperatorParameterMatching(const OperatorLutBuildRequest& desired)
{
    for (const auto algorithm : {
             ProductionToneMapperAlgorithm::aces2,
             ProductionToneMapperAlgorithm::agX,
             ProductionToneMapperAlgorithm::openDrt})
    {
        auto parameterDesired = desired;
        parameterDesired.algorithm = algorithm;
        parameterDesired.toneMapperParameters = {};
        auto selectedMismatch = parameterDesired;
        auto inactiveMismatch = parameterDesired;
        switch (algorithm)
        {
        case ProductionToneMapperAlgorithm::aces2:
            selectedMismatch.toneMapperParameters.acesLookIntensity = 0.5;
            inactiveMismatch.toneMapperParameters.agxContrast = 3.0;
            break;
        case ProductionToneMapperAlgorithm::agX:
            selectedMismatch.toneMapperParameters.agxContrast = 3.0;
            inactiveMismatch.toneMapperParameters.acesLookIntensity = 0.5;
            break;
        case ProductionToneMapperAlgorithm::openDrt:
            selectedMismatch.toneMapperParameters.openDrtShadowToe = 0.05;
            inactiveMismatch.toneMapperParameters.agxContrast = 3.0;
            break;
        }
        FO4HDR_CHECK(ClassifyOperatorLutCompletion(
            selectedMismatch, parameterDesired, true) ==
            OperatorLutCompletionAction::retire);
        FO4HDR_CHECK(ClassifyOperatorLutCompletion(
            inactiveMismatch, parameterDesired, true) ==
            OperatorLutCompletionAction::publish);
        // ACES 2.0's Shadow Lift keys only ACES 2.0's table.
        auto liftMismatch = parameterDesired;
        liftMismatch.toneMapperParameters.acesShadowLift = kMaximumAcesShadowLift;
        FO4HDR_CHECK(ClassifyOperatorLutCompletion(
            liftMismatch, parameterDesired, true) ==
            (algorithm == ProductionToneMapperAlgorithm::aces2 ?
                OperatorLutCompletionAction::retire : OperatorLutCompletionAction::publish));
    }
    // An AgX table ignores every look but the selected one.
    auto agx = desired;
    agx.algorithm = ProductionToneMapperAlgorithm::agX;
    agx.toneMapperParameters = {};
    auto otherLook = agx;
    otherLook.toneMapperParameters.agxLooks[AgxLookSlot(AgxLook::punchy)].contrast = 2.3;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(otherLook, agx, true) ==
        OperatorLutCompletionAction::publish);
    auto selectedLook = agx;
    selectedLook.toneMapperParameters.agxLook = AgxLook::punchy;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(selectedLook, agx, true) ==
        OperatorLutCompletionAction::retire);
}

void TestOperatorLutDeviceReplacementTransitions()
{
    const OperatorLutBuildRequest desired{
        .algorithm = ProductionToneMapperAlgorithm::agX,
        .displayPeakNits = 430.0,
        .deviceGeneration = 12,
        .settingsGeneration = 8,
        .requestGeneration = 5
    };

    auto completed = desired;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, desired, true) ==
        OperatorLutCompletionAction::publish);

    TestOperatorParameterMatching(desired);

    // CPU coefficients survive device replacement; upload to the new device
    // without repeating the bake or changing the user's request generation.
    completed.deviceGeneration = 11;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, desired, true) ==
        OperatorLutCompletionAction::publish);

    // A newer content request still retires an earlier completion.
    auto requeued = desired;
    requeued.requestGeneration = 6;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, requeued, true) ==
        OperatorLutCompletionAction::retire);
    completed = requeued;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, requeued, true) ==
        OperatorLutCompletionAction::publish);

    // Cancellation/reversion owns retirement even if an exact completion was
    // already waiting in the worker slot.
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, requeued, false) ==
        OperatorLutCompletionAction::retire);

    // Constant-only settings revisions do not change LUT content or invalidate
    // an otherwise current completion.
    auto newerConstants = requeued;
    ++newerConstants.settingsGeneration;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, newerConstants, true) ==
        OperatorLutCompletionAction::publish);

    auto lmtDesired = requeued;
    lmtDesired.algorithm = ProductionToneMapperAlgorithm::aces2;
    ++lmtDesired.settingsGeneration;
    ++lmtDesired.requestGeneration;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, lmtDesired, true) ==
        OperatorLutCompletionAction::retire);
    completed = lmtDesired;
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(
        completed, lmtDesired, true) ==
        OperatorLutCompletionAction::publish);

    unsigned attempts{};
    for (unsigned retry = 0; retry < 3; ++retry)
        FO4HDR_CHECK(RetryOperatorLutSubmission(
            OperatorLutRequestStatus::busy, attempts));
    FO4HDR_CHECK(!RetryOperatorLutSubmission(
        OperatorLutRequestStatus::busy, attempts));
    attempts = 0;
    FO4HDR_CHECK(RetryOperatorLutSubmission(
        OperatorLutRequestStatus::busy, attempts));
    FO4HDR_CHECK(!RetryOperatorLutSubmission(
        OperatorLutRequestStatus::accepted, attempts));
    FO4HDR_CHECK(attempts == 1);
    FO4HDR_CHECK(!RetryOperatorLutSubmission(
        OperatorLutRequestStatus::failed, attempts));
}

std::unique_ptr<OperatorLutBuildResult> WaitForPreparedOperatorLut(
    std::uint64_t requestGeneration = 3)
{
    std::unique_ptr<OperatorLutBuildResult> prepared;
    for (unsigned wait = 0; wait < 6000 && !prepared; ++wait)
    {
        prepared = TakeCompletedOperatorLutBuild();
        if (prepared && prepared->request.requestGeneration != requestGeneration)
            prepared.reset();
        if (!prepared) Sleep(10);
    }
    return prepared;
}

void TestOperatorLutWorkerAndPreparedCache()
{
    FO4HDR_CHECK(InitializeOperatorLutWorker());
    OperatorLutBuildRequest request{
        .algorithm = ProductionToneMapperAlgorithm::agX,
        .displayPeakNits = 430.0,
        .deviceGeneration = 1,
        .settingsGeneration = 1,
        .requestGeneration = 1
    };
    auto invalid = request;
    invalid.requestGeneration = 0;
    FO4HDR_CHECK(RequestOperatorLutBuild(invalid) ==
        OperatorLutRequestStatus::failed);
    FO4HDR_CHECK(!PreparedOperatorLutMatches({}, request));
    FO4HDR_CHECK(RequestOperatorLutBuild(request) ==
        OperatorLutRequestStatus::accepted);
    CancelOperatorLutBuild(2);
    request.requestGeneration = 3;
    request.displayPeakNits = 440.0;
    auto status = RequestOperatorLutBuild(request);
    for (unsigned retry = 0;
         retry < 4 && status == OperatorLutRequestStatus::busy; ++retry)
    {
        Sleep(1);
        status = RequestOperatorLutBuild(request);
    }
    FO4HDR_CHECK(status == OperatorLutRequestStatus::accepted);
    auto prepared = WaitForPreparedOperatorLut();
    FO4HDR_CHECK(prepared != nullptr);
    if (!prepared) return;
    FO4HDR_CHECK(TakeFailedOperatorLutBuildGeneration() == 0);
    FO4HDR_CHECK(PreparedOperatorLutMatches(prepared->data, request));
    // A valid table at another lattice edge never publishes.
    const auto candidate = BuildOperatorLutAtEdge({.algorithm = request.algorithm,
        .displayPeakNits = request.displayPeakNits,
        .edge = QualifiedOperatorLutEdge(request.algorithm, request.target) + 1U});
    FO4HDR_CHECK(candidate.IsValid());
    FO4HDR_CHECK(!PreparedOperatorLutMatches(candidate, request));
    const auto* coefficients = prepared->data.rgba16.data();
    ++request.deviceGeneration;
    ++request.settingsGeneration;
    FO4HDR_CHECK(PreparedOperatorLutMatches(prepared->data, request));
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(prepared->request, request, true) ==
        OperatorLutCompletionAction::publish);
    FO4HDR_CHECK(prepared->data.rgba16.data() == coefficients);
    request.toneMapperParameters.acesLookIntensity = 0.5;
    FO4HDR_CHECK(PreparedOperatorLutMatches(prepared->data, request));
    request.toneMapperParameters.agxContrast = 3.0;
    FO4HDR_CHECK(!PreparedOperatorLutMatches(prepared->data, request));
    request.toneMapperParameters = {};
    request.displayPeakNits = 450.0;
    FO4HDR_CHECK(!PreparedOperatorLutMatches(prepared->data, request));
}

void TestSdrOperatorLutRequests()
{
    // A completion keeps its target: an SDR table never publishes as HDR.
    const OperatorLutBuildRequest hdr{
        .algorithm = ProductionToneMapperAlgorithm::agX,
        .displayPeakNits = 430.0,
        .requestGeneration = 20
    };
    auto sdr = hdr;
    sdr.target = OperatorLutTarget::sdr;
    sdr.displayPeakNits = SdrOperatorWhiteNits(sdr.algorithm);
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(sdr, hdr, true) ==
        OperatorLutCompletionAction::retire);
    FO4HDR_CHECK(ClassifyOperatorLutCompletion(sdr, sdr, true) ==
        OperatorLutCompletionAction::publish);

    // SDR requests bake each operator at its fixed white.
    FO4HDR_CHECK(InitializeOperatorLutWorker());
    auto wrongWhite = sdr;
    wrongWhite.displayPeakNits = 430.0;
    FO4HDR_CHECK(RequestOperatorLutBuild(wrongWhite) == OperatorLutRequestStatus::failed);
    auto native = sdr;
    native.algorithm = ProductionToneMapperAlgorithm::native;
    native.displayPeakNits = 0.0;
    FO4HDR_CHECK(RequestOperatorLutBuild(native) == OperatorLutRequestStatus::failed);
    auto status = RequestOperatorLutBuild(sdr);
    for (unsigned retry = 0; retry < 4 && status == OperatorLutRequestStatus::busy; ++retry)
    {
        Sleep(1);
        status = RequestOperatorLutBuild(sdr);
    }
    FO4HDR_CHECK(status == OperatorLutRequestStatus::accepted);
    const auto prepared = WaitForPreparedOperatorLut(sdr.requestGeneration);
    FO4HDR_CHECK(prepared != nullptr);
    if (!prepared) return;
    FO4HDR_CHECK(prepared->data.target == OperatorLutTarget::sdr);
    FO4HDR_CHECK(PreparedOperatorLutMatches(prepared->data, sdr));
    auto hdrAtWhite = sdr;
    hdrAtWhite.target = OperatorLutTarget::hdr10;
    FO4HDR_CHECK(!PreparedOperatorLutMatches(prepared->data, hdrAtWhite));
}

// The renderer holds the draft once its table publishes, though the table
// brings Auto Print resolved into its settings, and still after another
// operator replaces spektrafilm, whose resolved settings stay; a draft with
// another film, or Auto Print off on another paper, it does not hold.
void CheckAutoPrintDraftHeld(HdrSettings draft)
{
    auto active = draft;
    active.toneMapperParameters.spektrafilm =
        OperatorLutKeyFor(draft, OperatorLutTarget::hdr10).toneMapperParameters.spektrafilm;
    FO4HDR_CHECK(active != draft && SettingsHoldDraft(active, draft));
    auto otherActive = active;
    auto otherDraft = draft;
    otherActive.productionAlgorithm = otherDraft.productionAlgorithm = ProductionToneMapperAlgorithm::aces2;
    FO4HDR_CHECK(otherActive != otherDraft && SettingsHoldDraft(otherActive, otherDraft));
    auto& film = draft.toneMapperParameters.spektrafilm;
    film.film = SpektrafilmFilm::kodakGold200;
    FO4HDR_CHECK(!SettingsHoldDraft(active, draft));
    film = active.toneMapperParameters.spektrafilm;
    FO4HDR_CHECK(SettingsHoldDraft(active, draft));
    film.print = SpektrafilmPrint::kodakEktacolorEdge;
    FO4HDR_CHECK(!SettingsHoldDraft(active, draft));
}

// Auto Print resolves in a profile's request, in HDR and SDR: the film's
// recommended paper, and the same table as that paper chosen by hand. Off, the
// manual paper stays; another operator's request keeps spektrafilm's defaults.
void TestAutoPrintRequests()
{
    HdrSettings settings{};
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    auto& film = settings.toneMapperParameters.spektrafilm;
    film.film = SpektrafilmFilm::kodakVision3_500t;
    film.print = SpektrafilmPrint::kodakEktacolorEdge;
    for (const auto target : {OperatorLutTarget::hdr10, OperatorLutTarget::sdr})
    {
        film.printAuto = true;
        const auto automatic = OperatorLutKeyFor(settings, target);
        FO4HDR_CHECK(automatic.toneMapperParameters.spektrafilm.print == SpektrafilmPrint::kodak2383);
        FO4HDR_CHECK(!automatic.toneMapperParameters.spektrafilm.printAuto);
        film.printAuto = false;
        FO4HDR_CHECK(OperatorLutKeyFor(settings, target).toneMapperParameters.spektrafilm.print ==
            SpektrafilmPrint::kodakEktacolorEdge);
        film.print = SpektrafilmPrint::kodak2383;
        FO4HDR_CHECK(OperatorLutContentMatches(automatic, OperatorLutKeyFor(settings, target)));
        film.print = SpektrafilmPrint::kodakEktacolorEdge;
    }
    film.printAuto = true;
    CheckAutoPrintDraftHeld(settings);
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::aces2;
    FO4HDR_CHECK(OperatorLutParameters(settings).spektrafilm == SpektrafilmParameters{});
}

// Grade Share is no table setting: moving it keeps both targets' table key, so it
// applies without a rebuild.
void TestGradeShareKeepsTable()
{
    HdrSettings halved{};
    halved.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    auto full = halved;
    full.spektrafilmGradeSharePercent = 100.0;
    for (const auto target : {OperatorLutTarget::hdr10, OperatorLutTarget::sdr})
        FO4HDR_CHECK(OperatorLutContentMatches(OperatorLutKeyFor(halved, target), OperatorLutKeyFor(full, target)));
}

// The sigmoid lanes of b13, as the constants they carry.
[[nodiscard]] SigmoidShaderConstants SigmoidLanes(const OperatorConstants& lanes) noexcept
{
    return {lanes.sigmoidCurve0, lanes.sigmoidCurve1, lanes.sigmoidBaseToRendering, lanes.sigmoidRenderingToBase};
}

// One profile's lanes at one look: that look's constants, at a headroom of 1 in SDR.
void CheckSigmoidLanes(SigmoidLook look, bool sdr)
{
    auto values = sdr ? DefaultSdrSettings() : HdrSettings{};
    values.productionAlgorithm = ProductionToneMapperAlgorithm::sigmoid;
    values.toneMapperParameters.sigmoidLook = look;
    OperatorConstants lanes{};
    const auto expected = sdr ? ComputeSdrSigmoidShaderConstants(values.toneMapperParameters) :
        ComputeSigmoidShaderConstants(values.displayPeakNits, values.toneMapperParameters);
    FO4HDR_CHECK(ApplySigmoidLanes(values, sdr, lanes) && expected.has_value());
    FO4HDR_CHECK(expected && SigmoidLanes(lanes) == *expected);
}

// Sigmoid runs per pixel: the renderer's b13 lanes carry the selected look's
// constants, another operator leaves them at their defaults, and settings sigmoid
// rejects publish nothing.
void TestSigmoidOperatorLanes()
{
    for (const auto look : {SigmoidLook::standard, SigmoidLook::smooth})
        for (const bool sdr : {false, true}) CheckSigmoidLanes(look, sdr);
    const auto defaults = SigmoidLanes(OperatorConstants{});
    HdrSettings other{};
    other.productionAlgorithm = ProductionToneMapperAlgorithm::openDrt;
    OperatorConstants untouched{};
    FO4HDR_CHECK(ApplySigmoidLanes(other, false, untouched) && SigmoidLanes(untouched) == defaults);
    other.productionAlgorithm = ProductionToneMapperAlgorithm::sigmoid;
    other.toneMapperParameters.sigmoid.contrast = kMaximumSigmoidContrast + 1.0;
    FO4HDR_CHECK(!ApplySigmoidLanes(other, false, untouched) && SigmoidLanes(untouched) == defaults);
}

// A profile's flim lanes are its selected look's constants, without the gain in SDR.
[[nodiscard]] bool FlimLanesMatch(const HdrSettings& values, bool sdr)
{
    OperatorConstants lanes{};
    const auto& parameters = values.toneMapperParameters;
    const auto expected = sdr ? ComputeSdrFlimShaderConstants(parameters) :
        ComputeFlimShaderConstants(values.displayPeakNits, parameters);
    return ApplyFlimLanes(values, sdr, lanes) && expected == lanes.flim;
}

// flim runs per pixel, as sigmoid does: the selected look's constants, defaults for
// another operator, and nothing for settings flim rejects.
void TestFlimOperatorLanes()
{
    for (const bool sdr : {false, true})
    {
        auto values = sdr ? DefaultSdrSettings() : HdrSettings{};
        values.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
        FO4HDR_CHECK(FlimLanesMatch(values, sdr));
        values.toneMapperParameters.flimLook = FlimLook::silver;
        FO4HDR_CHECK(FlimLanesMatch(values, sdr));
    }
    HdrSettings other{};
    other.productionAlgorithm = ProductionToneMapperAlgorithm::sigmoid;
    OperatorConstants untouched{};
    FO4HDR_CHECK(ApplyFlimLanes(other, false, untouched) && untouched.flim == FlimShaderConstants{});
    other.productionAlgorithm = ProductionToneMapperAlgorithm::flim;
    other.toneMapperParameters.flim.toeX = kMaximumFlimToeX + 1.0;
    FO4HDR_CHECK(!ApplyFlimLanes(other, false, untouched) && untouched.flim == FlimShaderConstants{});
}

// A profile with a libre-dt-lab tone mapper selected, the base curve's look Soft.
[[nodiscard]] HdrSettings LibreDtLabProfile(ProductionToneMapperAlgorithm algorithm, bool sdr)
{
    auto values = sdr ? DefaultSdrSettings() : HdrSettings{};
    values.toneMapperParameters.baseCurve.look = BasecurveLook::soft;
    values.productionAlgorithm = algorithm;
    return values;
}

// A base curve workflow's lanes are its constants, 3DCF's stay at their defaults.
void CheckBasecurveLanes(ProductionToneMapperAlgorithm algorithm, bool sdr)
{
    const auto values = LibreDtLabProfile(algorithm, sdr);
    const auto& parameters = values.toneMapperParameters;
    const auto expected = sdr ? ComputeSdrBasecurveShaderConstants(algorithm, parameters) :
        ComputeBasecurveShaderConstants(algorithm, values.displayPeakNits, parameters);
    OperatorConstants lanes{};
    FO4HDR_CHECK(ApplyOperatorLanes(values, sdr, lanes));
    FO4HDR_CHECK(expected == lanes.basecurve);
    FO4HDR_CHECK(lanes.dcf == DcfShaderConstants{});
}

// 3DCF's lanes are its constants, the base curve workflows' stay at their defaults.
void CheckDcfLanes(bool sdr)
{
    const auto values = LibreDtLabProfile(ProductionToneMapperAlgorithm::dcf, sdr);
    const auto expected = sdr ? ComputeSdrDcfShaderConstants(values.toneMapperParameters) :
        ComputeDcfShaderConstants(values.displayPeakNits, values.toneMapperParameters);
    OperatorConstants lanes{};
    FO4HDR_CHECK(ApplyOperatorLanes(values, sdr, lanes));
    FO4HDR_CHECK(expected == lanes.dcf);
    FO4HDR_CHECK(lanes.basecurve == BasecurveShaderConstants{});
}

// Settings a libre-dt-lab tone mapper rejects publish nothing.
void CheckRejectedLibreDtLabLanes()
{
    HdrSettings other{};
    other.productionAlgorithm = ProductionToneMapperAlgorithm::kinematic;
    other.toneMapperParameters.baseCurve.shadowCorrectionPercent = kMaximumBasecurveShadowCorrectionPercent + 1.0;
    OperatorConstants untouched{};
    FO4HDR_CHECK(!ApplyBasecurveLanes(other, false, untouched));
    FO4HDR_CHECK(untouched.basecurve == BasecurveShaderConstants{});
    other.productionAlgorithm = ProductionToneMapperAlgorithm::dcf;
    other.toneMapperParameters.dcf.contrastPercent = kMaximumDcfContrastPercent + 1.0;
    FO4HDR_CHECK(!ApplyDcfLanes(other, false, untouched));
    FO4HDR_CHECK(untouched.dcf == DcfShaderConstants{});
}

// Kinematic, Dynamic, Cinematic DRT and 3DCF run per pixel from their lanes in both
// profiles.
void TestLibreDtLabOperatorLanes()
{
    using enum ProductionToneMapperAlgorithm;
    for (const bool sdr : {false, true})
    {
        for (const auto algorithm : {kinematic, dynamic, cinematicDrt}) CheckBasecurveLanes(algorithm, sdr);
        CheckDcfLanes(sdr);
    }
    CheckRejectedLibreDtLabLanes();
}

// GT7 runs per pixel: a profile's lanes carry its constants with the upstream values moved,
// SDR's at its paper white, another operator leaves them at zero, and settings GT7 rejects
// publish nothing.
void TestGt7OperatorLanes()
{
    for (const bool sdr : {false, true})
    {
        auto values = sdr ? DefaultSdrSettings() : HdrSettings{};
        values.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
        auto& parameters = values.toneMapperParameters;
        parameters.gt7ShoulderHardness = 0.5;
        parameters.gt7ToeEnd = 0.3;
        parameters.gt7FadeStart = 0.8;
        parameters.gt7FadeEnd = 1.5;
        OperatorConstants lanes{};
        const auto expected = sdr ? ComputeSdrGt7ShaderConstants(parameters) :
            ComputeGt7ShaderConstants(values.displayPeakNits, parameters);
        FO4HDR_CHECK(ApplyOperatorLanes(values, sdr, lanes) && expected == lanes.gt7);
    }
    HdrSettings other{};
    other.productionAlgorithm = ProductionToneMapperAlgorithm::openDrt;
    OperatorConstants untouched{};
    FO4HDR_CHECK(
        ApplyOperatorLanes(other, false, untouched) && untouched.gt7 == Gt7ShaderConstants{});
    other.productionAlgorithm = ProductionToneMapperAlgorithm::gt7;
    other.toneMapperParameters.gt7ShoulderHardness = kMaximumGt7ShoulderHardness + 0.1;
    FO4HDR_CHECK(
        !ApplyOperatorLanes(other, false, untouched) && untouched.gt7 == Gt7ShaderConstants{});
}

// Halation's lanes publish only while it is on, and a film that is not compiled in fails.
void TestHalationLanes()
{
    HdrSettings values;
    OperatorConstants lanes{};
    FO4HDR_CHECK(ApplyHalationLanes(values, lanes) && lanes.halation == HalationShaderConstants{});
    values.halation = true;
    values.halationAmountPercent = 0.0;
    FO4HDR_CHECK(ApplyHalationLanes(values, lanes) && lanes.halation == HalationShaderConstants{});
    values.halationAmountPercent = 100.0;
    FO4HDR_CHECK(ApplyHalationLanes(values, lanes) && ComputeHalationShaderConstants(values) == lanes.halation);
    values.productionAlgorithm = ProductionToneMapperAlgorithm::spektrafilm;
    values.toneMapperParameters.spektrafilm.film = static_cast<SpektrafilmFilm>(kSpektrafilmFilmCount);
    FO4HDR_CHECK(!ApplyHalationLanes(values, lanes));
}

// An AgX look's table publishes only at that look's own edge, not at Standard's.
void TestAgxLookTableEdges()
{
    OperatorLutBuildRequest punchy{.algorithm = ProductionToneMapperAlgorithm::agX, .displayPeakNits = 1000.0};
    punchy.toneMapperParameters.agxLook = AgxLook::punchy;
    const auto parameters = ActiveToneMapperParameters(punchy.algorithm, punchy.toneMapperParameters);
    const auto own = BuildOperatorLut(punchy.algorithm, punchy.displayPeakNits, parameters);
    const auto atDefaultEdge = BuildOperatorLutAtEdge({.algorithm = punchy.algorithm,
        .displayPeakNits = punchy.displayPeakNits, .parameters = parameters, .edge = kAgxOperatorLutEdge});
    FO4HDR_CHECK(PreparedOperatorLutMatches(own, punchy));
    FO4HDR_CHECK(atDefaultEdge.IsValid() && !PreparedOperatorLutMatches(atDefaultEdge, punchy));
}

}  // namespace fo4hdr::tests
