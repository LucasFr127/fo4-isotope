// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include "passes/PresentationPass.hpp"

#include <memory>
#include <optional>

namespace fo4hdr::tests::gpu {
namespace {

// A production HDR session whose settings start as the INI's, before any display was read.
struct AutoPeakFixture : SharedPresentationContextFixture
{
    std::unique_ptr<OperatorLutBuildResult> savedTable{std::move(RetainedCpuLut(OperatorLutTarget::hdr10))};

    AutoPeakFixture(Device& source, const PluginConfiguration& configuration) : SharedPresentationContextFixture(source)
    {
        InitializeLiveSettings(configuration);
        if (configuration.productionAlgorithm != ProductionToneMapperAlgorithm::gt7) RetainStartupTable();
        FO4HDR_WARP_CHECK(BuildReplacementShaders(device.device.Get()));
    }
    ~AutoPeakFixture()
    {
        ResetDisplayDiscovery();
        InitializeLiveSettings(PluginConfiguration{});
        RetainedCpuLut(OperatorLutTarget::hdr10) = std::move(savedTable);
    }

    // The table startup bakes, at the stored peak.
    static void RetainStartupTable()
    {
        auto& retained = RetainedCpuLut(OperatorLutTarget::hdr10);
        retained = std::make_unique<OperatorLutBuildResult>();
        retained->request = OperatorLutKeyFor(g_activeSettings, OperatorLutTarget::hdr10);
        retained->data = BuildOperatorLut(g_activeSettings.productionAlgorithm, g_activeSettings.displayPeakNits,
            OperatorLutParameters(g_activeSettings));
    }

    void Report(float peakNits, float fullFrameNits = 400.0F)
    {
        display.capabilities.description.MaxLuminance = peakNits;
        display.capabilities.description.MaxFullFrameLuminance = fullFrameNits;
    }

    void EndPresent() { CommitLiveSettingsAtEndPresent(device.device.Get(), device.context.Get()); }

    // The settings, the published constants, those of draws that may not use the settings and what the menu shows all
    // hold this peak.
    void CheckPeak(double peakNits)
    {
        const auto bypass = ReadBuffer<OperatorConstants>(device, g_replacements.bypassConstants.Get());
        const auto& published = g_replacements.configurationKey;
        FO4HDR_WARP_CHECK(bypass.displayPeakNits == static_cast<float>(peakNits));
        FO4HDR_WARP_CHECK(bypass.videoWhiteNits == published.videoWhiteNits);
        FO4HDR_WARP_CHECK(bypass.thinLineThreshold == published.thinLineThreshold);
        FO4HDR_WARP_CHECK(g_activeSettings.displayPeakNits == peakNits && !g_liveSettingsError);
        FO4HDR_WARP_CHECK(g_replacements.configurationKey.displayPeakNits == static_cast<float>(peakNits));
        FO4HDR_WARP_CHECK(ReplacementSetMatchesConfiguration());
    }
};

// Each end of Present takes the peak the display reports then, with white levels at or under it,
// and a read that names no display keeps the last one.
void CheckAutoFollowsDisplay(Device& device)
{
    PluginConfiguration configuration{};
    configuration.uiPaperWhiteNits = 500.0;
    AutoPeakFixture fixture(device, configuration);
    fixture.CheckPeak(1000.0);
    fixture.Report(430.2F);
    fixture.EndPresent();
    fixture.CheckPeak(430.0);
    FO4HDR_WARP_CHECK(g_activeSettings.uiPaperWhiteNits == 430.0 && g_activeSettings.videoWhiteNits == 203.0);
    // The menu's draft keeps its own values, and the renderer holds it, which autosave waits for.
    const auto& draft = ReadSettingsDraft();
    FO4HDR_WARP_CHECK(draft.displayPeakNits == 1000.0 && draft.uiPaperWhiteNits == 500.0);
    const auto menu = PresentationSettingsMenuRenderer();
    FO4HDR_WARP_CHECK(menu.draftApplied(draft));
    SettingsMenuView view;
    menu.refreshView(view);
    FO4HDR_WARP_CHECK(view.display.usablePeakNits == 430.0);

    // The same display after a calibration, then no display at all, as behind a minimized window.
    // No INI stores the report, so saving does not wait for the renderer to follow it.
    const auto generation = g_settingsGeneration;
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(g_settingsGeneration == generation);
    fixture.Report(1200.0F);
    FO4HDR_WARP_CHECK(menu.draftApplied(draft));
    fixture.EndPresent();
    fixture.CheckPeak(1200.0);
    FO4HDR_WARP_CHECK(g_activeSettings.uiPaperWhiteNits == 500.0);
    fixture.display.capabilities.known = false;
    fixture.EndPresent();
    fixture.CheckPeak(1200.0);
    // A display that reports no usable peak takes Peak Brightness.
    fixture.display.capabilities.known = true;
    fixture.Report(1499.0F, 799.0F);
    fixture.EndPresent();
    fixture.CheckPeak(1000.0);
}

// A session that never gets a usable report draws at Peak Brightness, white levels included,
// though the INI holds a higher one from a brighter display.
void CheckNoReportFromStart(Device& device)
{
    PluginConfiguration configuration{};
    configuration.displayPeakNits = 400.0;
    configuration.uiPaperWhiteNits = 500.0;
    configuration.videoWhiteNits = 300.0;
    AutoPeakFixture fixture(device, configuration);
    fixture.Report(1499.0F, 799.0F);
    fixture.EndPresent();
    fixture.CheckPeak(400.0);
    const auto& draft = ReadSettingsDraft();
    FO4HDR_WARP_CHECK(g_activeSettings.uiPaperWhiteNits == 400.0 && draft.uiPaperWhiteNits == 500.0);
    FO4HDR_WARP_CHECK(PresentationSettingsMenuRenderer().draftApplied(draft));
}

// Off, a display change commits nothing.
void CheckManualPeakStays(Device& device)
{
    PluginConfiguration configuration{};
    configuration.displayPeakAuto = false;
    configuration.displayPeakNits = 600.0;
    AutoPeakFixture fixture(device, configuration);
    fixture.Report(1200.0F);
    const auto generation = g_settingsGeneration;
    fixture.EndPresent();
    fixture.CheckPeak(600.0);
    FO4HDR_WARP_CHECK(g_settingsGeneration == generation);
}

// An operator that needs a table keeps drawing from the startup one until the worker has built
// the display's, and a chain created meanwhile still finds a table to draw from.
void CheckTableFollowsDisplay(Device& device)
{
    PluginConfiguration configuration{};
    configuration.productionAlgorithm = ProductionToneMapperAlgorithm::agX;
    AutoPeakFixture fixture(device, configuration);
    FO4HDR_WARP_CHECK(InitializeOperatorLutWorker());
    fixture.Report(600.0F);
    fixture.EndPresent();
    FO4HDR_WARP_CHECK(g_lutPending && g_pendingLutRequest.displayPeakNits == 600.0);
    fixture.CheckPeak(1000.0);
    // The peak a new chain's settings take has no table yet.
    g_activeSettings = RenderedSettings(ReadSettingsDraft());
    FO4HDR_WARP_CHECK(g_activeSettings.displayPeakNits == 600.0 && !BuildReplacementShaders(device.device.Get()));
    DeferUnpreparedHdrOperator();
    FO4HDR_WARP_CHECK(BuildReplacementShaders(device.device.Get()));
    fixture.CheckPeak(1000.0);
    for (unsigned attempt = 0; attempt < 6000 && g_lutPending; ++attempt)
    {
        fixture.EndPresent();
        if (g_lutPending) Sleep(10);
    }
    FO4HDR_WARP_CHECK(!g_lutPending);
    fixture.CheckPeak(600.0);
}

}  // namespace

void VerifyAutoPeak(Device& device)
{
    CheckAutoFollowsDisplay(device);
    CheckNoReportFromStart(device);
    CheckManualPeakStays(device);
    CheckTableFollowsDisplay(device);
}

}  // namespace fo4hdr::tests::gpu
