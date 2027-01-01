// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestOptions.hpp"
#include "d3d11/GpuHarness.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "ShaderTestSuite.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace fo4hdr::tests::gpu {

// scripts/test.ps1 runs every section --list prints without "(opt-in)", each in its own process.
constexpr auto kSectionNames = std::to_array<std::string_view>({
    "operator-lut",
    "sdr-operator-recommendations",
    "operator-lut-edges",
    "operator-lut-peaks",
    "hdr-operator-recommendations",
    "agx-look-recommendations",
    "opendrt-look-recommendations",
    "spektrafilm-pair-recommendations",
    "gt7-operator",
    "sigmoid-operator",
    "flim-operator",
    "libre-dt-lab-operators",
    "local-tone-mapping",
    "context-query-safety",
    "context-state-swap",
    "loaded-modules",
    "renderer-reports",
    "frame-trace",
    "presentation-proxy",
    "shared-ui-composition",
    "presentation-state",
    "direct-presentation",
    "output-dither",
    "store-dither",
    "color-processing",
    "game-depth-of-field",
    "scene-blur",
    "in-place-grade",
    "tone-curve-histogram",
    "fog-composites",
    "sky-dome",
    "scene-light",
    "halation",
    "soft-glow",
    "neon-tubes",
    "neon-light",
    "neon-brightness",
    "character-light",
    "auto-exposure",
    "film-grain",
    "upscaled-grain",
    "scoped-pixel-binding-restoration",
    "shipping-pixel-shaders",
    "lut-grade-profiles",
    "armor-encoded-composition",
    "layer-transfer-reference",
    "calibration-patterns",
    "ui-relative-temporal-aces2",
    "ui-relative-temporal-agx",
    "gt7-operator-ui",
    "ui-relative-temporal-gt7",
    "gt7-official-reference",
});

int g_sectionsRun = 0;

// LUT-size qualification runs; --operator limits them to one operator's tables, and
// --film and --print spektrafilm's to one film's or print's pairs.
using QualificationRun = int (*)(ID3D11Device&, ID3D11DeviceContext&, const QualificationScope&);
constexpr std::array<std::pair<std::string_view, QualificationRun>, 7> kQualificationRuns{{
    {"sdr-operator-recommendations", SweepSdrOperatorRecommendations},
    {"operator-lut-edges", [](ID3D11Device&, ID3D11DeviceContext&, const QualificationScope& scope) {
        return SearchOperatorLutEdges(scope);
    }},
    {"operator-lut-peaks", VerifyOperatorLutPeaks},
    {"hdr-operator-recommendations", SweepHdrOperatorRecommendations},
    {"agx-look-recommendations", SweepAgxLookRecommendations},
    {"opendrt-look-recommendations", SweepOpenDrtLookRecommendations},
    {"spektrafilm-pair-recommendations", SweepSpektrafilmPairRecommendations}}};

// Each look sweep and the operator whose tables it holds.
struct LookSweep
{
    std::string_view filter;
    std::string_view operatorName;
};
constexpr std::array kLookSweeps{LookSweep{"agx-look-recommendations", "AgX"},
    LookSweep{"opendrt-look-recommendations", "OpenDRT"},
    LookSweep{"spektrafilm-pair-recommendations", "spektrafilm"}};

bool IsQualificationRun(std::string_view name)
{
    return std::ranges::contains(kQualificationRuns, name, &std::pair<std::string_view, QualificationRun>::first);
}

// Sections a plain run leaves out.
bool IsOptIn(std::string_view name)
{
    return name == "lut-grade-profiles" || IsQualificationRun(name);
}

int ListSections()
{
    for (const auto name : kSectionNames) std::cout << name << (IsOptIn(name) ? " (opt-in)\n" : "\n");
    return 0;
}

const char* SectionOutcome(int failuresBefore, int skipsBefore)
{
    if (g_failures != failuresBefore) return "failed";
    if (g_skips != skipsBefore) return "skipped";
    return "passed";
}

template <class Function>
bool RunSection(
    std::string_view filter,
    std::string_view name,
    Function&& function)
{
    if (!filter.empty() && !std::ranges::contains(kSectionNames, name))
        throw std::logic_error(std::format("Section {} is missing from kSectionNames", name));
    if (!filter.empty() && filter != name) return false;
    const auto failuresBefore = g_failures;
    const auto skipsBefore = g_skips;
    ++g_sectionsRun;
    std::cout << "[ RUN ] " << name << std::endl;
    const auto start = std::chrono::steady_clock::now();
    try {
        function();
    } catch (...) {
        std::cerr << "[ END ] " << name << " failed" << std::endl;
        throw;
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    std::cout << "[ END ] " << name << ' ' << SectionOutcome(failuresBefore, skipsBefore)
              << std::format(" in {:.1f} s\n", elapsed.count());
    return true;
}

struct ShippingShaderRun
{
    ShaderTestOptions options;
    bool armorEncodedRan{};
    bool InitializeRuntime() const
    {
        if (options.ngRuntime)
            return fo4hdr::InitializeRuntimeProfile(fo4hdr::RuntimeFamily::ng);
        return fo4hdr::InitializeRuntimeProfile(
            options.aeRuntime ? fo4hdr::RuntimeFamily::ae : fo4hdr::RuntimeFamily::og);
    }
    bool KnownFilter() const
    {
        return !options.filtering || std::find(kSectionNames.begin(), kSectionNames.end(), options.filter) != kSectionNames.end();
    }
    // An operator selects tables only in a qualification run, and each look sweep
    // has only its own operator's.
    bool OperatorSelectionApplies() const
    {
        if (options.operatorName.empty()) return true;
        const auto sweep = std::ranges::find(kLookSweeps, options.filter, &LookSweep::filter);
        return IsQualificationRun(options.filter) &&
            (sweep == kLookSweeps.end() || sweep->operatorName == options.operatorName);
    }
    // LUT-size qualification runs only when named.
    void RunQualification(Device& device)
    {
        for (const auto& run : kQualificationRuns)
            if (options.filter == run.first)
                RunSection(options.filter, run.first, [&] {
                    g_failures += run.second(*device.device.Get(), *device.context.Get(),
                        {options.operatorName, options.film, options.print});
                });
    }
    // What changes the scene's light around the tone maps.
    void RunSceneLight(Device& device)
    {
        RunSection(options.filter, "fog-composites", [&] { VerifyFogComposites(device); });
        RunSection(options.filter, "sky-dome", [&] { VerifySkyDome(device); });
        RunSection(options.filter, "scene-light", [&] { VerifySceneLight(device); });
        RunSection(options.filter, "halation", [&] { VerifyHalation(device); });
        RunSection(options.filter, "soft-glow", [&] { VerifySoftGlow(device); });
        RunSection(options.filter, "neon-tubes", [&] { VerifyNeonTubes(device); });
        RunSection(options.filter, "neon-light", [&] { VerifyNeonLight(device); });
        RunSection(options.filter, "neon-brightness", [&] { VerifyNeonBrightness(device); });
        RunSection(options.filter, "character-light", [&] { VerifyCharacterLight(device); });
        RunSection(options.filter, "auto-exposure", [&] {
            VerifyAutoExposure(device);
            VerifyEyeAdaptation(device);
            VerifySteadyExposure(device);
        });
        RunSection(options.filter, "film-grain", [&] { VerifyFilmGrain(device); });
        RunSection(options.filter, "upscaled-grain", [&] { VerifyUpscaledGrain(device); });
    }
    // What draws no picture.
    void RunHookSupport(Device& device)
    {
        RunSection(options.filter, "context-query-safety", VerifyContextQuerySafety);
        RunSection(options.filter, "context-state-swap", [&] { VerifyContextStateSwap(device); });
        RunSection(options.filter, "loaded-modules", [&] { VerifyLoadedModules(device); });
        RunSection(options.filter, "renderer-reports", [&] { VerifyRendererReports(device); });
    }
    void RunDefault(Device& device)
    {
        RunSection(options.filter, "operator-lut", [&] {
            g_failures += VerifyOperatorLutSampling(
                *device.device.Get(), *device.context.Get(), false);
        });
        RunSection(options.filter, "gt7-operator", [&] { VerifyGt7Operator(device); });
        RunSection(options.filter, "sigmoid-operator", [&] { VerifySigmoidOperator(device); });
        RunSection(options.filter, "flim-operator", [&] { VerifyFlimOperator(device); });
        RunSection(options.filter, "libre-dt-lab-operators", [&] { VerifyLibreDtLabOperators(device); });
        RunSection(options.filter, "local-tone-mapping", [&] { VerifyLocalToneMapping(device); });
        RunQualification(device);
        RunHookSupport(device);
        RunSection(options.filter, "frame-trace", [&] { VerifyFrameTrace(device); });
        RunSection(options.filter, "presentation-proxy", [&] {
            VerifyPresentationProxy(device);
            VerifyPresentationSwapChain(device);
            VerifyHdrCandidateRejection(device);
        });
        RunSection(options.filter, "direct-presentation", [&] { VerifyDirectPresentation(device); });
        RunSection(options.filter, "shared-ui-composition", [&] { VerifySharedUiComposition(device); });
        RunSection(options.filter, "output-dither", [&] { VerifyOutputDither(device); });
        RunSection(options.filter, "store-dither", [&] { VerifyStoreDither(device); });
        RunSection(options.filter, "color-processing", [&] { VerifyColorProcessingSites(device); });
        RunSection(options.filter, "game-depth-of-field", [&] { VerifyGameDepthOfField(device); });
        RunSection(options.filter, "scene-blur", [&] { VerifySceneBlur(device); });
        RunSection(options.filter, "in-place-grade", [&] { VerifyInPlaceGrade(device); });
        RunSection(options.filter, "tone-curve-histogram", [&] { VerifyToneCurveHistogram(device); });
        RunSceneLight(device);
        RunSection(options.filter, "presentation-state", [&] {
            VerifyPresentationState(device);
            VerifyAffineState(device);
            ForEachSceneFormat([&] {
                VerifySharedUiFallback(device);
                VerifyTemporalUiSeed(device);
                VerifyUnpairedSceneFallback(device);
            });
            VerifyEnginePassScopes(device);
            VerifyUiBackdrop(device);
        });
        RunSection(options.filter, "scoped-pixel-binding-restoration", [&] { VerifyScopedPixelBindingRestoration(device); });
        RunSection(options.filter, "shipping-pixel-shaders", [&] {
            VerifyShippingPixelShaders(device);
            VerifyNativeVanillaGradeRemoval(device);
        });
        if (options.filter == "lut-grade-profiles")
            RunSection(options.filter, "lut-grade-profiles", [&] { VerifyLutGradeProfiles(device); });
        RunSection(options.filter, "armor-encoded-composition", [&] {
            armorEncodedRan = VerifyArmorEncodedComposition(device);
            if (!armorEncodedRan) ++g_skips;
        });
        RunSection(options.filter, "layer-transfer-reference", [&] {
            VerifyLayerTransferReference(device);
        });
        RunSection(options.filter, "calibration-patterns", [&] { VerifyCalibrationPatterns(device); });
        RunSection(options.filter, "ui-relative-temporal-aces2", [&] {
            VerifyUiRelativeTemporalTransport(TestedToneMapper::aces2);
        });
        RunSection(options.filter, "ui-relative-temporal-agx", [&] {
            VerifyUiRelativeTemporalTransport(TestedToneMapper::agX);
        });
        RunSection(options.filter, "gt7-operator-ui", [&] { VerifyGt7OperatorAndUi(device); });
        RunSection(options.filter, "ui-relative-temporal-gt7", [&] {
            VerifyUiRelativeTemporalTransport(TestedToneMapper::gt7);
        });
        RunSection(options.filter, "gt7-official-reference", [&] {
            VerifyGt7OfficialReference(device);
        });
    }
    void Execute()
    {
        std::cout << "[ SUITE START ] shipping-shaders" << std::endl;
        try {
            auto device = CreateDevice(options.hardware, options.debugLayer, options.AdapterIndex());
            RunSelected(device);
            if (options.filtering && g_sectionsRun == 0)
                throw std::logic_error(std::format("Section {} is listed but has no tests", options.filter));
            if (options.debugLayer) CheckDebugMessages(device);
        } catch (const std::exception& error) {
            ++g_failures;
            std::cerr << "shader execution failed: "
                      << error.what() << '\n';
        }
    }
    void RunSelected(Device& device)
    {
        if (options.presentationBenchmark || options.overlayBenchmark)
        {
            RunSection({}, "direct-presentation", [&] { BenchmarkDirectPresentation(device, options.overlayBenchmark); });
        }
        else if (options.armorEncodedMode)
        {
            RunSection({}, "armor-encoded-composition", [&] {
                armorEncodedRan = VerifyArmorEncodedComposition(
                    device, options.armorEncodedBenchmark);
                if (!armorEncodedRan) ++g_skips;
            });
        }
        else if (options.operatorLutBenchmark)
        {
            RunSection({}, "operator-lut", [&] {
                g_failures += VerifyOperatorLutSampling(
                    *device.device.Get(), *device.context.Get(), true);
            });
        }
        else if (options.gradeBenchmark)
        {
            RunSection({}, "creative-grade", [&] { BenchmarkCreativeGrade(device); });
            RunSection({}, "local-tone-mapping", [&] { BenchmarkLocalToneMapping(device); });
        }
        else
        {
            RunDefault(device);
        }
    }
    int Report()
    {
        if (g_failures != 0) {
            std::cout << "[ SUITE END ] shipping-shaders failed\n";
            std::cerr << g_failures << " shipping shader test(s) failed.\n";
            return 1;
        }
        return ReportCompletedExecution();
    }
    int ReportCompletedExecution()
    {
        if (options.presentationBenchmark)
        {
            return ReportBenchmark("Presentation mechanism");
        }
        if (options.armorEncodedMode)
        {
            return ReportArmor();
        }
        if (options.filtering && g_skips != 0)
        {
            std::cout << "[ SUITE END ] shipping-shaders skipped\n";
            return 77;
        }
        if (options.operatorLutBenchmark)
        {
            return ReportBenchmark("Operator LUT");
        }
        if (options.gradeBenchmark)
        {
            return ReportBenchmark("Creative grade");
        }
        return ReportSuccess();
    }
    int ReportBenchmark(std::string_view name) const
    {
        std::cout << name << " benchmark completed on D3D11 hardware.\n";
        std::cout << "[ SUITE END ] shipping-shaders passed\n";
        return 0;
    }
    const char* AdapterName() const
    {
        return options.hardware ? "D3D11 hardware." : "D3D11 WARP.";
    }
    int ReportArmor()
    {
        const auto [description, outcome, status] = armorEncodedRan
            ? std::tuple{"passed on ", "passed", 0}
            : std::tuple{"unavailable on ", "skipped", 77};
        std::cout << "Armor encoded composition " << description << AdapterName() << '\n';
        std::cout << "[ SUITE END ] shipping-shaders " << outcome << '\n';
        return status;  // Conventional test-harness skip status.
    }
    int ReportSuccess()
    {
        std::cout << "[ SUITE END ] shipping-shaders passed";
        if (g_skips != 0) std::cout << " (" << g_skips << " skipped)";
        std::cout << '\n';
        if (options.filtering) {
            std::cout << "Selected shipping shader test section passed on "
                      << AdapterName() << '\n';
            return 0;
        }
        std::cout << "shipping HDR10, ACES 2.0, "
                     "AgX, GT7, OpenDRT, spektrafilm, Sigmoid, flim, Basecurve, 3DCF, "
                     "CreativeGradeLut, UI, Video, FXAA, "
                     "and both temporal variants passed on "
                  << AdapterName() << '\n';
        return 0;
    }
};

}  // namespace fo4hdr::tests::gpu

int main(int argumentCount, char** arguments)
{
    using namespace fo4hdr::tests::gpu;
    ShippingShaderRun run;
    if (!run.options.Parse(argumentCount, arguments) || !run.options.ValidateModes()) return 2;
    if (!run.InitializeRuntime()) return 2;
    if (run.options.list) return ListSections();
    if (!run.KnownFilter()) {
        std::cerr << "Unknown test section: " << run.options.filter << '\n';
        return 2;
    }
    if (!run.OperatorSelectionApplies()) {
        std::cerr << "--operator " << run.options.operatorName << " selects no tables in section "
                  << run.options.filter << ".\n";
        return 2;
    }
    run.Execute();
    return run.Report();
}
