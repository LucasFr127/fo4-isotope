// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "TestHarness.hpp"
#include "UnitTestSuite.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <format>
#include <iostream>
#include <iterator>
#include <string_view>

namespace fo4hdr::tests {

void RunHdrSettingsTests()
{
    TestPipboyScreenObservation();
    TestDeveloperExposureLockFramePolicy();
    TestWeatherResponseDrops();
    TestSettingsDefaultsAndMath();
    TestSettingsValidation();
    TestColorControls();
    TestWeatherGradeConfiguration();
    TestWeatherGradeResponse();
    TestSettingsStatus();
    TestSettingsPages();
    TestColorsPage();
    TestColorWheel();
    TestToneCurvePage();
    TestOutputPage();
    TestLibreDtLabSettingsPages();
    TestLocalToneMappingPage();
    TestLightingPage();
    TestFogPage();
    TestSkyPage();
    TestColorProcessingPage();
    TestSceneSwitch();
    TestSettingsList();
    TestChoiceOrder();
    TestConfigurationValues();
    TestConfigurationRepairs();
    TestReleasedConfigurations();
    TestSettingsPersistenceRewrite();
    TestSettingsPersistenceSave();
    TestOperatorLutDeviceReplacementTransitions();
    TestOperatorLutWorkerAndPreparedCache();
    TestSdrOperatorLutRequests();
    TestAgxLookTableEdges();
    TestAutoPrintRequests();
    TestGradeShareKeepsTable();
    TestSigmoidOperatorLanes();
    TestFlimOperatorLanes();
    TestLibreDtLabOperatorLanes();
    TestGt7OperatorLanes();
    TestHalationLanes();
    TestPerHueMathAndPersistence();
    TestSpektrafilmConfiguration();
    TestSpektrafilmGradeShare();
    TestSigmoidConfiguration();
    TestSigmoidPrimariesConfiguration();
    TestSigmoidLookConfiguration();
    TestSigmoidLookSettings();
    TestFlimConfiguration();
    TestFlimLookConfiguration();
    TestFlimLookSettings();
    TestLocalToneMappingConfiguration();
    TestAutoExposureConfiguration();
    TestLightingConfiguration();
    TestSkyConfiguration();
    TestScenes();
    TestDisplayPeakAuto();
    TestWhiteBalanceLight();
    TestColorProcessingConfiguration();
    TestSettingKeysOwnTheirValues();
    TestUpscalingCustomFrameGeneration();
    TestRenamedSectionsLoad();
}

}  // namespace fo4hdr::tests

namespace {

struct Section
{
    std::string_view name;
    void (*run)();
};

constexpr Section kSections[]{
    {"approximate-comparison", fo4hdr::tests::RunApproximateComparisonTests},
    {"bounded-wait-release", fo4hdr::tests::RunBoundedWaitReleaseTests},
    {"armor-ui-composition", fo4hdr::tests::RunArmorUiCompositionTests},
    {"armor-ui-observer-hook", fo4hdr::tests::RunDirectCallPatchTests},
    {"game-lights", fo4hdr::tests::RunGameLightsTests},
    {"sky-colors", fo4hdr::tests::RunSkyColorsTests},
    {"native-ui-resources", fo4hdr::tests::RunNativeUiResourcesTests},
    {"hooks", fo4hdr::tests::RunHookTests},
    {"frame-trace-buffer", fo4hdr::tests::RunFrameTraceBufferTests},
    {"shared-ui-content", fo4hdr::tests::RunSharedUiContentTests},
    {"pipeline-contract", fo4hdr::tests::RunPipelineContractTests},
    {"hdr-core", fo4hdr::tests::RunHdrCoreTests},
    {"tone-mapping", fo4hdr::tests::RunToneMappingTests},
    {"agx", fo4hdr::tests::RunAgxTests},
    {"agx-looks", fo4hdr::tests::RunAgxLooksTests},
    {"spektrafilm", fo4hdr::tests::RunSpektrafilmTests},
    {"film-grain", fo4hdr::tests::RunFilmGrainTests},
    {"halation", fo4hdr::tests::RunHalationTests},
    {"gt7", fo4hdr::tests::RunGt7Tests},
    {"opendrt", fo4hdr::tests::RunOpenDrtTests},
    {"sigmoid", fo4hdr::tests::RunSigmoidTests},
    {"flim", fo4hdr::tests::RunFlimTests},
    {"basecurve", fo4hdr::tests::RunBasecurveTests},
    {"basecurve-curve", fo4hdr::tests::RunBasecurveCurveTests},
    {"tone-curve", fo4hdr::tests::RunToneCurveTests},
    {"3dcf", fo4hdr::tests::RunDcfTests},
    {"oklab-gamut-clip", fo4hdr::tests::RunOklabGamutClipTests},
    {"performance", fo4hdr::tests::RunPerformanceTests},
    {"hdr-settings", fo4hdr::tests::RunHdrSettingsTests},
    {"native-lut-observation", fo4hdr::tests::RunNativeLutObservationTests},
    {"native-menu-state", fo4hdr::tests::RunNativeMenuStateTests},
    {"image-space-provenance", fo4hdr::tests::RunImageSpaceProvenanceTests},
    {"scoped-d3d11-compute-constant-buffer",
        fo4hdr::tests::RunScopedD3D11ComputeConstantBufferTests},
    {"snapshot", fo4hdr::tests::RunSnapshotTests},
    {"snapshot-lifecycle-invalidation",
        fo4hdr::tests::RunSnapshotLifecycleInvalidationTests},
    {"image-space-semantic-data", fo4hdr::tests::RunImageSpaceSemanticDataTests},
    {"snapshot-publication-race",
        fo4hdr::tests::RunSnapshotPublicationRaceTests},
    {"snapshot-concurrent-writers",
        fo4hdr::tests::RunSnapshotConcurrentWritersTests},
    {"menu-event-queue", fo4hdr::tests::RunMenuEventQueueTests},
    {"menu-context-overflow-evidence",
        fo4hdr::tests::RunMenuContextAndOverflowEvidenceTests},
    {"menu-event-queue-overwrite-race",
        fo4hdr::tests::RunMenuEventQueueOverwriteRaceTests},
    {"game-observation-policy", fo4hdr::tests::RunGameObservationPolicyTests},
    {"menu-drain-evidence", fo4hdr::tests::RunMenuDrainEvidenceTests},
    {"owned-task-transfer", fo4hdr::tests::RunOwnedTaskTransferTests},
    {"runtime-validation", fo4hdr::tests::RunRuntimeValidationTests},
    {"shader-runner-options", fo4hdr::tests::RunShaderTestOptionsTests},
};

void RunSection(const Section& section)
{
    const auto failuresBefore = fo4hdr::test::failures;
    std::cout << "[ RUN ] " << section.name << std::endl;
    const auto start = std::chrono::steady_clock::now();
    try
    {
        section.run();
    }
    catch (const std::exception& error)
    {
        ++fo4hdr::test::failures;
        std::cerr << "[ ERROR ] " << section.name << ": "
                  << error.what() << '\n';
    }
    catch (...)
    {
        ++fo4hdr::test::failures;
        std::cerr << "[ ERROR ] " << section.name
                  << ": unknown exception\n";
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    std::cout << "[ END ] " << section.name << ' '
              << (fo4hdr::test::failures == failuresBefore ? "passed" : "failed")
              << std::format(" in {:.1f} s\n", elapsed.count());
}

struct CommandOptions
{
    bool list{};
    bool filtering{};
    std::string_view filter;
};

bool ParseCommandOptions(int argumentCount, char** arguments, CommandOptions& options)
{
    for (int index = 1; index < argumentCount; ++index)
    {
        const std::string_view argument{arguments[index]};
        if (argument == "--list")
        {
            options.list = true;
        }
        else if (argument == "--filter" && index + 1 < argumentCount)
        {
            options.filtering = true;
            options.filter = arguments[++index];
        }
        else
        {
            std::cerr << "Usage: fo4hdr-tests [--list|--filter <section>]\n";
            return false;
        }
    }
    if (options.list && options.filtering)
    {
        std::cerr << "--list and --filter are mutually exclusive.\n";
        return false;
    }
    return true;
}

int ListSections()
{
    for (const auto& section : kSections) std::cout << section.name << '\n';
    return EXIT_SUCCESS;
}

}  // namespace

int main(int argumentCount, char** arguments)
{
    CommandOptions options;
    if (!ParseCommandOptions(argumentCount, arguments, options)) return 2;
    const auto [list, filtering, filter] = options;
    if (list) return ListSections();

    const auto selected = std::find_if(
        std::begin(kSections), std::end(kSections),
        [filter](const Section& section) { return section.name == filter; });
    if (filtering && selected == std::end(kSections))
    {
        std::cerr << "Unknown test section: " << filter << '\n';
        return 2;
    }

    std::cout << "[ SUITE START ] native-cpu" << std::endl;
    if (!filtering)
    {
        std::for_each(std::begin(kSections), std::end(kSections), RunSection);
    }
    else
    {
        RunSection(*selected);
    }

    if (fo4hdr::test::failures != 0)
    {
        std::cout << "[ SUITE END ] native-cpu failed\n";
        std::cerr << fo4hdr::test::failures
                  << " test failure(s)\n";
        return EXIT_FAILURE;
    }

    std::cout << "[ SUITE END ] native-cpu passed\n";
    if (filtering)
        std::cout << "Selected FO4Isotope test section passed.\n";
    else
        std::cout << "All FO4Isotope tests passed.\n";
    return EXIT_SUCCESS;
}
