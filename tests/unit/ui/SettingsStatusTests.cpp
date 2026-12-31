// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include "SettingsStatus.hpp"
#include "TestHarness.hpp"
#include "VanillaSettings.hpp"
#include <string_view>

namespace fo4hdr::tests {

namespace {

// A restart is requested only when it would change the HDR outcome.
void TestHdrRequestStatus()
{
    const auto status = [](bool enabled, bool atStart, bool sdrMode) {
        SettingsMenuView view{};
        view.hdrEnabledAtStart = atStart;
        view.sdrMode = sdrMode;
        const auto* text = HdrRequestStatus(enabled, view);
        return std::string_view{text != nullptr ? text : ""};
    };
    // HDR session: turning HDR off needs a restart.
    FO4HDR_CHECK(status(true, true, false).empty());
    FO4HDR_CHECK(status(false, true, false).starts_with("Restart the game to turn HDR off"));
    // HDR requested, but the session entered SDR mode: the SDR reason explains it.
    FO4HDR_CHECK(status(true, true, true).empty());
    FO4HDR_CHECK(status(false, true, true).empty());
    // HDR off at start: turning it on needs a restart.
    FO4HDR_CHECK(status(false, false, true).empty());
    FO4HDR_CHECK(status(true, false, true).starts_with("Restart the game to turn HDR on"));
    // A hosted SDR session that follows the host still turns HDR on this session.
    SettingsMenuView following{};
    following.hdrEnabledAtStart = true;
    following.sdrMode = true;
    following.hostedHdrAvailable = true;
    const auto* note = HdrRequestStatus(false, following);
    FO4HDR_CHECK(note != nullptr &&
        std::string_view{note}.starts_with("Restart the game to turn HDR off"));
    FO4HDR_CHECK(HdrRequestStatus(true, following) == nullptr);
    // Defaults from an unreadable INI cannot save the request, so no restart is offered.
    SettingsMenuView fallback{};
    fallback.sdrMode = true;
    fallback.sdrModeReason = SdrModeReason::configurationDefaults;
    FO4HDR_CHECK(HdrRequestStatus(true, fallback) == nullptr);
}

[[nodiscard]] SettingsMenuView HdrSession(bool highPrecisionAtStart = false)
{
    SettingsMenuView view{};
    view.hdrActive = true;
    view.highPrecisionAtStart = highPrecisionAtStart;
    return view;
}

[[nodiscard]] HdrInterfaceSettings SavedPrecision(bool high, bool hosted = false)
{
    return HdrInterfaceSettings{.hostedPresentation = hosted, .highPrecision = high};
}

[[nodiscard]] bool Says(const StatusMessage& status, StatusSeverity severity, std::string_view text)
{
    return status.text != nullptr && status.severity == severity &&
        std::string_view{status.text}.contains(text);
}

void TestHighPrecisionStatus()
{
    for (const bool high : {false, true})
    {
        // The session's own choice applied: nothing to say. A change waits for the next game start.
        FO4HDR_CHECK(HighPrecisionStatus(SavedPrecision(high), HdrSession(high)).text == nullptr);
        FO4HDR_CHECK(Says(HighPrecisionStatus(SavedPrecision(high), HdrSession(!high)),
            StatusSeverity::warning, "Restart the game"));
    }
    // SDR mode has no promotion, so the choice does nothing there.
    auto sdr = HdrSession();
    sdr.sdrMode = true;
    FO4HDR_CHECK(Says(HighPrecisionStatus(SavedPrecision(true), sdr), StatusSeverity::info,
        "Applies only to HDR"));
    // Defaults from an unreadable INI cannot save it.
    sdr.sdrModeReason = SdrModeReason::configurationDefaults;
    FO4HDR_CHECK(HighPrecisionStatus(SavedPrecision(true, true), sdr).text == nullptr);
}

// A saved Hosted Presentation promotes nothing at the next start, in HDR or SDR, so a
// changed choice asks for no restart; turning that switch off lets the choice apply again.
void TestHostedHighPrecisionStatus()
{
    auto sdr = HdrSession();
    sdr.sdrMode = true;
    for (const auto& view : {HdrSession(), sdr})
        FO4HDR_CHECK(Says(HighPrecisionStatus(SavedPrecision(true, true), view),
            StatusSeverity::info, "Community Shaders keeps"));
    auto hostedSession = HdrSession();
    hostedSession.hostedHdr = true;
    FO4HDR_CHECK(Says(HighPrecisionStatus(SavedPrecision(true), hostedSession),
        StatusSeverity::warning, "Restart the game"));
    // Without a host this start ran unhosted, and so will the next one.
    auto noHost = HdrSession();
    noHost.hostedPresentationIgnored = true;
    FO4HDR_CHECK(!HostedAtNextStart(SavedPrecision(true, true), noHost));
    FO4HDR_CHECK(HostedAtNextStart(SavedPrecision(true, true), HdrSession()));
    FO4HDR_CHECK(Says(HighPrecisionStatus(SavedPrecision(true, true), noHost),
        StatusSeverity::warning, "Restart the game"));
}

// The color pages warn only while Community Shaders' own tone mapping is shown.
void TestHostToneMappingReasons()
{
    SettingsMenuView view{};
    for (const auto reason : {SdrModeReason::none, SdrModeReason::enbDetected,
             SdrModeReason::hostedPresentation, SdrModeReason::hostPresentsSdr})
    {
        view.sdrModeReason = reason;
        FO4HDR_CHECK(HostToneMappingStatus(view).text == nullptr);
    }
    for (const auto reason : {SdrModeReason::hostPresentsHdr, SdrModeReason::hostFormatUnknown})
    {
        view.sdrModeReason = reason;
        FO4HDR_CHECK(Says(HostToneMappingStatus(view), StatusSeverity::warning, "no effect"));
    }
}

// A hosted HDR latch whose host setting changed draws the host's shaders too, and failed
// hosted shaders are an error whatever the host shows.
void TestHostedToneMappingStatus()
{
    SettingsMenuView hosted{};
    hosted.hostedHdr = true;
    FO4HDR_CHECK(HostToneMappingStatus(hosted).text == nullptr);
    hosted.hostStateMismatch = true;
    FO4HDR_CHECK(Says(HostToneMappingStatus(hosted), StatusSeverity::warning, "no effect"));
    hosted.sdrControlsUnavailable = true;
    FO4HDR_CHECK(Says(HostToneMappingStatus(hosted), StatusSeverity::error, "could not be built"));
}

// The color pages report the ENB note, then the host's note, then SDR mode's failed
// shader build.
void TestColorSettingsStatus()
{
    SettingsMenuView view{};
    view.sdrControlsUnavailable = true;
    FO4HDR_CHECK(ColorSettingsStatus(view).text == nullptr);
    view.sdrMode = true;
    FO4HDR_CHECK(Says(ColorSettingsStatus(view), StatusSeverity::error, "The SDR color settings"));
    FO4HDR_CHECK(Says(SdrShadersStatus(view), StatusSeverity::error, "could not be built"));
    view.sdrModeReason = SdrModeReason::hostPresentsHdr;
    FO4HDR_CHECK(Says(ColorSettingsStatus(view), StatusSeverity::warning, "no effect"));
    // Nothing substitutes under ENB, so its note outranks the host's and the build's.
    view.enbDetected = true;
    FO4HDR_CHECK(Says(ColorSettingsStatus(view), StatusSeverity::warning, "ENB is installed"));
    view = SettingsMenuView{};
    view.sdrMode = true;
    FO4HDR_CHECK(ColorSettingsStatus(view).text == nullptr);
    FO4HDR_CHECK(SdrShadersStatus(view).text == nullptr);
}

// Every handled cause of SDR mode names itself; HDR off, at start or since, needs no note
// unless the INI cannot save the request.
void TestSdrModeReasonText()
{
    const auto text = [](SdrModeReason reason, bool hdrEnabled = true) {
        SettingsMenuView view{};
        view.sdrMode = true;
        view.sdrModeReason = reason;
        ApplyHdrRequest(view, hdrEnabled);
        const auto* message = SdrModeReasonText(view);
        return std::string_view{message != nullptr ? message : ""};
    };
    FO4HDR_CHECK(text(SdrModeReason::none).empty() && text(SdrModeReason::hdrOff).empty());
    FO4HDR_CHECK(text(SdrModeReason::enbDetected).contains("ENB"));
    FO4HDR_CHECK(text(SdrModeReason::configurationDefaults).contains("FO4Isotope.ini"));
    FO4HDR_CHECK(text(SdrModeReason::displayNotHdr10).contains("turn off Enable HDR"));
    FO4HDR_CHECK(text(SdrModeReason::upscalingCustomDetected).contains("Upscaling Custom"));
    FO4HDR_CHECK(text(SdrModeReason::descriptorUnsupported).contains("SwapEffect=0"));
    for (const auto reason : {SdrModeReason::displayNotHdr10, SdrModeReason::upscalingCustomDetected,
             SdrModeReason::descriptorUnsupported, SdrModeReason::hdrCandidateRejected,
             SdrModeReason::hdrInstallFailed})
    {
        FO4HDR_CHECK(text(reason).starts_with("SDR is shown because"));
        FO4HDR_CHECK(text(reason, false).empty());
    }
    FO4HDR_CHECK(text(SdrModeReason::configurationDefaults, false).contains("FO4Isotope.ini"));
    // Hosted presentation keeps its note with HDR on or off.
    FO4HDR_CHECK(text(SdrModeReason::hostedPresentation).contains("Community Shaders"));
    FO4HDR_CHECK(text(SdrModeReason::hostedPresentation, false).contains("Community Shaders"));
    FO4HDR_CHECK(text(SdrModeReason::hostPresentsSdr).contains("restart the game"));
    FO4HDR_CHECK(text(SdrModeReason::hostPresentsSdr).contains("load HDR Display"));
    FO4HDR_CHECK(text(SdrModeReason::hostNotFound).contains("did not start"));
    // A session that follows the host needs no restart to switch to HDR.
    SettingsMenuView following{};
    following.sdrMode = true;
    following.sdrModeReason = SdrModeReason::hostPresentsSdr;
    following.hostedHdrAvailable = true;
    const std::string_view switching{SdrModeReasonText(following)};
    FO4HDR_CHECK(switching.contains("reports SDR") && switching.contains("to switch to HDR") &&
        !switching.contains("restart"));
    // With HDR turned off, those hosted chains would start with the hosted note.
    for (const auto reason : {SdrModeReason::hostPresentsSdr, SdrModeReason::hostNotFound})
        FO4HDR_CHECK(text(reason, false).contains("Enable HDR is off"));
    // While the host shows HDR, SDR mode yields whatever Enable HDR says, so these notes stay.
    for (const auto hdrEnabled : {true, false})
    {
        FO4HDR_CHECK(text(SdrModeReason::hostFormatUnknown, hdrEnabled).contains("Update Isotope"));
        FO4HDR_CHECK(text(SdrModeReason::hostPresentsHdr, hdrEnabled).contains("Enable HDR"));
    }
}

// A hosted-HDR session reports HDR through the host; the host's HDR turned off on a session
// that cannot switch names turning it back on.
void TestHostedHdrStatus()
{
    SettingsMenuView view{};
    view.presenting = true;
    FO4HDR_CHECK(HostedHdrStatus(view).text == nullptr);
    view.hostedHdr = true;
    FO4HDR_CHECK(Says(HostedHdrStatus(view), StatusSeverity::info, "presents in HDR"));
    auto health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::success);
    FO4HDR_CHECK(std::string_view{health.status} == "Community Shaders presents, HDR shown.");
    view.hostStateMismatch = true;
    FO4HDR_CHECK(Says(HostedHdrStatus(view), StatusSeverity::warning, "Turn HDR back on"));
    health = DescribeSettingsMenuHealth(view, nullptr);
    // Turning the host's HDR back on settles it at once, so it carries no diagnostic.
    FO4HDR_CHECK(health.severity == HealthSeverity::warning && health.summary == nullptr);
    FO4HDR_CHECK(std::string_view{health.status} ==
        "HDR was turned off, Community Shaders' tone mapping is shown.");
}

// Failed hosted shaders are an error on the Output page and in the host status.
void TestHostedHdrFailure()
{
    SettingsMenuView view{};
    view.presenting = true;
    view.hostedHdr = true;
    view.sdrControlsUnavailable = true;
    FO4HDR_CHECK(Says(HostedHdrStatus(view), StatusSeverity::error, "could not be built"));
    const auto health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::error && std::string_view{health.status} ==
        "Isotope's shaders failed, Community Shaders' tone mapping is shown.");
}

// The hosted-presentation switch asks for a restart only when it differs from this session.
void TestHostedPresentationStatus()
{
    const auto status = [](bool hosted, bool atStart) {
        SettingsMenuView view{};
        view.hostedPresentationAtStart = atStart;
        const auto* text = HostedPresentationStatus(hosted, view);
        return std::string_view{text != nullptr ? text : ""};
    };
    FO4HDR_CHECK(status(false, false).empty() && status(true, true).empty());
    FO4HDR_CHECK(status(true, false).starts_with("Restart the game"));
    FO4HDR_CHECK(status(false, true).starts_with("Restart the game"));
    SettingsMenuView fallback{};
    fallback.sdrModeReason = SdrModeReason::configurationDefaults;
    FO4HDR_CHECK(HostedPresentationStatus(true, fallback) == nullptr);
    // Without a host the saved switch is named, and turning it off needs no restart.
    SettingsMenuView noHost{};
    noHost.hostedPresentationIgnored = true;
    const auto* note = HostedPresentationStatus(true, noHost);
    FO4HDR_CHECK(note != nullptr &&
        std::string_view{note}.starts_with("Community Shaders 0.6.0 or newer is not"));
    FO4HDR_CHECK(HostedPresentationStatus(false, noHost) == nullptr);
}

// Enable HDR's row names a needed restart first, then why the requested HDR shows as
// SDR; Windows HDR off warns, and the hosted causes point to Hosted Presentation's page.
void TestHdrSwitchStatus()
{
    SettingsMenuView view{};
    view.hdrEnabledAtStart = true;
    view.sdrMode = true;
    view.sdrModeReason = SdrModeReason::displayNotHdr10;
    FO4HDR_CHECK(Says(HdrSwitchStatus(true, view), StatusSeverity::warning, "turn off Enable HDR"));
    auto settled = view;
    ApplyHdrRequest(settled, false);
    FO4HDR_CHECK(HdrSwitchStatus(false, settled).text == nullptr);
    view.sdrModeReason = SdrModeReason::enbDetected;
    FO4HDR_CHECK(Says(HdrSwitchStatus(true, view), StatusSeverity::warning, "ENB"));
    view.sdrModeReason = SdrModeReason::hostPresentsHdr;
    FO4HDR_CHECK(Says(HdrSwitchStatus(true, view), StatusSeverity::info, "Enable HDR"));
    for (const auto reason : {SdrModeReason::hostedPresentation, SdrModeReason::hostPresentsSdr,
             SdrModeReason::hostNotFound, SdrModeReason::hostFormatUnknown})
    {
        view.sdrModeReason = reason;
        FO4HDR_CHECK(Says(HdrSwitchStatus(true, view), StatusSeverity::info, "See Compatibility"));
    }
    SettingsMenuView off{};
    off.sdrMode = true;
    off.sdrModeReason = SdrModeReason::hdrOff;
    FO4HDR_CHECK(Says(HdrSwitchStatus(true, off), StatusSeverity::warning, "Restart the game"));
    FO4HDR_CHECK(HdrSwitchStatus(false, off).text == nullptr);
    SettingsMenuView hdr{};
    hdr.hdrEnabledAtStart = true;
    hdr.hdrActive = true;
    FO4HDR_CHECK(HdrSwitchStatus(true, hdr).text == nullptr);
}

// Hosted Presentation's row names its restart first, then the hosted causes of SDR,
// then the hosted-HDR note.
void TestHostedSwitchStatus()
{
    SettingsMenuView view{};
    view.hostedPresentationAtStart = true;
    view.sdrMode = true;
    view.sdrModeReason = SdrModeReason::hostNotFound;
    FO4HDR_CHECK(Says(HostedSwitchStatus(true, view), StatusSeverity::warning, "did not start"));
    FO4HDR_CHECK(Says(HostedSwitchStatus(false, view), StatusSeverity::warning,
        "Restart the game"));
    view.sdrModeReason = SdrModeReason::hostedPresentation;
    FO4HDR_CHECK(Says(HostedSwitchStatus(true, view), StatusSeverity::info, "Enable HDR is off"));
    view.sdrModeReason = SdrModeReason::hostPresentsSdr;
    view.hostedHdrAvailable = true;
    FO4HDR_CHECK(Says(HostedSwitchStatus(true, view), StatusSeverity::info, "to switch to HDR"));
    view.sdrModeReason = SdrModeReason::enbDetected;
    FO4HDR_CHECK(HostedSwitchStatus(true, view).text == nullptr);
    SettingsMenuView hosted{};
    hosted.hostedPresentationAtStart = true;
    hosted.hostedHdr = true;
    FO4HDR_CHECK(Says(HostedSwitchStatus(true, hosted), StatusSeverity::info, "presents in HDR"));
}

// Dithering notes what it cannot reach: the host's HDR output, and SDR mode while every
// SDR control is at vanilla without film grain, when Isotope draws nothing. Off, it needs no note.
void TestDitheringStatus()
{
    SettingsMenuView hdr{};
    hdr.hdrActive = true;
    FO4HDR_CHECK(DitheringStatus(true, hdr).text == nullptr);
    auto hosted = hdr;
    hosted.hostedHdr = true;
    FO4HDR_CHECK(Says(DitheringStatus(true, hosted), StatusSeverity::info, "11-bit"));
    FO4HDR_CHECK(DitheringStatus(false, hosted).text == nullptr);
    SettingsMenuView sdr{};
    sdr.sdrMode = true;
    sdr.activeSettings = VanillaSdrSettings();
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr.activeSettings) && SdrGradeControlsNeutral(sdr.activeSettings));
    FO4HDR_CHECK(Says(DitheringStatus(true, sdr), StatusSeverity::info, "changes the image"));
    sdr.activeSettings.filmGrain = true;
    FO4HDR_CHECK(DitheringStatus(true, sdr).text == nullptr);
    sdr.activeSettings.filmGrain = false;
    sdr.activeSettings.saturationPercent = 110.0;
    FO4HDR_CHECK(DitheringStatus(true, sdr).text == nullptr);
}


// The status names the first reason the response cannot reach the current draw: a
// bypass is an error, an observer failure that lasts the session a warning, every scene
// state info, and an active response needs no feedback.
void TestWeatherResponseStatus()
{
    const auto value = [](const WeatherLutResponseView& view) {
        return std::string_view{WeatherResponseStatus(view).value};
    };
    const auto info = [](const WeatherLutResponseView& view) {
        const auto detail = WeatherResponseStatus(view).detail;
        return detail.text != nullptr && detail.severity == StatusSeverity::info;
    };
    WeatherLutResponseView view{};
    FO4HDR_CHECK(value(view) == "Waiting" && info(view));
    // A held draw used the response even when it verified no LUT itself.
    view.held = true;
    FO4HDR_CHECK(value(view) == "Held" && info(view));
    view.held = false;
    view.validatedSlots = 0b11U;
    FO4HDR_CHECK(value(view) == "Not recognized" && info(view));
    view.automaticSlots = 0b01U;
    FO4HDR_CHECK(value(view) == "Partly active" && info(view));
    view.automaticSlots = 0b11U;
    FO4HDR_CHECK(value(view) == "Active");
    FO4HDR_CHECK(WeatherResponseStatus(view).detail.text == nullptr);
    // A bypass outranks a held response.
    view.held = true;
    view.gradingBypassed = true;
    const auto state = WeatherResponseStatus(view);
    FO4HDR_CHECK(std::string_view{state.value} == "Bypassed");
    FO4HDR_CHECK(Says(state.detail, StatusSeverity::error, "is bypassed, so the response"));
}

// The scene takes an observer's warning, which is never a scene state; info stays a scene.
void TestWeatherResponseFailures()
{
    const auto value = [](const WeatherLutResponseView& view) {
        return std::string_view{WeatherResponseStatus(view).value};
    };
    WeatherLutResponseView failed{};
    failed.validatedSlots = 0b11U;
    failed.status = {"LUT boundary failed.", StatusSeverity::warning};
    FO4HDR_CHECK(value(failed) == "Unavailable");
    FO4HDR_CHECK(
        Says(WeatherResponseStatus(failed).detail, StatusSeverity::warning, "LUT boundary"));
    failed.status = {"LUT identities do not match this draw."};
    failed.imageSpaceStatus = {"Catalog failed.", StatusSeverity::warning};
    FO4HDR_CHECK(value(failed) == "Unavailable");
    failed.imageSpaceStatus = {"Room blend."};
    const auto scene = WeatherResponseStatus(failed);
    FO4HDR_CHECK(std::string_view{scene.value} == "Not recognized");
    FO4HDR_CHECK(scene.detail.severity == StatusSeverity::info);
}


// The host's SDR warns, as its row does, unless the session can follow it into HDR. Like
// Windows HDR off it carries no diagnostic: on an SDR display turning Enable HDR off
// settles it at once, which its text names.
void TestHostSdrHealth()
{
    SettingsMenuView view{};
    view.presenting = true;
    view.sdrMode = true;
    view.sdrModeReason = SdrModeReason::hostPresentsSdr;
    auto health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::warning && health.summary == nullptr);
    FO4HDR_CHECK(std::string_view{health.detail}.contains("turn off Enable HDR here"));
    auto settled = view;
    ApplyHdrRequest(settled, false);
    health = DescribeSettingsMenuHealth(settled, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::info && health.summary == nullptr);
    view.hostedHdrAvailable = true;
    health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::info && health.summary == nullptr);
}

// ENB found at startup keeps the renderer out, so the menu names ENB, not the log.
// A chain that presents under ENB came from device creation and keeps SDR mode's note.
void TestEnbRendererOffHealth()
{
    SettingsMenuView view{};
    view.enbDetected = true;
    const auto health = DescribeSettingsMenuHealth(view, "Saving failed.");
    FO4HDR_CHECK(health.severity == HealthSeverity::warning);
    FO4HDR_CHECK(std::string_view{health.status} == "ENB is installed, Isotope is off.");
    FO4HDR_CHECK(health.detail == EnbRendererOffText(view));
    FO4HDR_CHECK(std::string_view{health.detail}.contains("Remove ENB"));
    view.presenting = true;
    FO4HDR_CHECK(EnbRendererOffText(view) == nullptr);
    view.enbDetected = false;
    view.presenting = false;
    FO4HDR_CHECK(EnbRendererOffText(view) == nullptr);
}

// F4SE Menu Framework keeps the device from the renderer, so the menu names it, not the log.
void TestMenuFrameworkRendererOffHealth()
{
    SettingsMenuView view{};
    FO4HDR_CHECK(MenuFrameworkRendererOffText(view) == nullptr);
    view.skippedByMenuFramework = true;
    const auto health = DescribeSettingsMenuHealth(view, "Saving failed.");
    FO4HDR_CHECK(health.severity == HealthSeverity::error);
    FO4HDR_CHECK(std::string_view{health.status} == "F4SE Menu Framework blocks Isotope.");
    FO4HDR_CHECK(health.detail == MenuFrameworkRendererOffText(view));
    FO4HDR_CHECK(std::string_view{health.detail}.contains("F4SE Menu Framework blocks it"));
    FO4HDR_CHECK(std::string_view{health.detail}.contains("Update or remove that mod"));
    view.presenting = true;
    FO4HDR_CHECK(MenuFrameworkRendererOffText(view) == nullptr);
    FO4HDR_CHECK(std::string_view{DescribeSettingsMenuHealth(view, nullptr).status} ==
        "Isotope leaves the image unchanged.");
}

// The most severe condition names the host status; only problems carry a diagnostic.
void TestSettingsMenuHealth()
{
    SettingsMenuView view{};
    view.presenting = true;
    view.hdrActive = true;
    auto health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::success && health.summary == nullptr);
    FO4HDR_CHECK(std::string_view{health.status} == "HDR shown.");
    view.hdrActive = false;
    // Neither HDR nor SDR mode leaves the image untouched.
    FO4HDR_CHECK(std::string_view{DescribeSettingsMenuHealth(view, nullptr).status} ==
        "Isotope leaves the image unchanged.");
    view.sdrMode = true;
    view.sdrModeReason = SdrModeReason::hdrOff;
    const auto hdrOff = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(hdrOff.severity == HealthSeverity::info && hdrOff.summary == nullptr);
    // Windows HDR off with HDR on warns without a diagnostic: turning HDR off settles it.
    view.sdrModeReason = SdrModeReason::displayNotHdr10;
    health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::warning && health.summary == nullptr);
    // The cause is read when the swap chain is created, so the status says so.
    FO4HDR_CHECK(std::string_view{health.status} == "Windows HDR was off at start, SDR shown.");
    auto settled = view;
    ApplyHdrRequest(settled, false);
    FO4HDR_CHECK(DescribeSettingsMenuHealth(settled, nullptr) == hdrOff);
    // Every page shows the status line, so each SDR status stays short, with no colon.
    constexpr auto kLastReason = static_cast<unsigned>(SdrModeReason::hostPresentsHdr);
    for (auto reason = 0U; reason <= kLastReason; ++reason)
    {
        auto each = view;
        each.sdrModeReason = static_cast<SdrModeReason>(reason);
        const std::string_view status{DescribeSettingsMenuHealth(each, nullptr).status};
        FO4HDR_CHECK(!status.contains(':'));
    }
    // Community Shaders' own tone mapping names why it is shown.
    view.sdrModeReason = SdrModeReason::hostFormatUnknown;
    FO4HDR_CHECK(std::string_view{DescribeSettingsMenuHealth(view, nullptr).status}.contains(
        "format is unsupported"));
    view.sdrModeReason = SdrModeReason::hostPresentsHdr;
    FO4HDR_CHECK(std::string_view{DescribeSettingsMenuHealth(view, nullptr).status}.starts_with(
        "Isotope started in SDR"));
    view.sdrModeReason = SdrModeReason::upscalingCustomDetected;
    health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::warning && health.summary != nullptr);
    FO4HDR_CHECK(std::string_view{health.status} == "Upscaling Custom is installed, SDR shown.");
    view.sdrModeReason = SdrModeReason::hdrCandidateRejected;
    health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(health.severity == HealthSeverity::warning);
    FO4HDR_CHECK(health.detail == SdrModeReasonText(view));
    view.sdrControlsUnavailable = true;
    FO4HDR_CHECK(DescribeSettingsMenuHealth(view, nullptr).severity == HealthSeverity::error);
    view.liveSettingsError = true;
    health = DescribeSettingsMenuHealth(view, nullptr);
    FO4HDR_CHECK(std::string_view{health.summary} == "Change not applied");
    constexpr auto saveProblem = "Saving failed.";
    health = DescribeSettingsMenuHealth(view, saveProblem);
    FO4HDR_CHECK(std::string_view{health.summary} == "Settings not saved" && health.detail == saveProblem);
    view.presenting = false;
    health = DescribeSettingsMenuHealth(view, saveProblem);
    FO4HDR_CHECK(health.severity == HealthSeverity::error);
    FO4HDR_CHECK(std::string_view{health.status} == "Renderer not running, see FO4Isotope.log.");
    FO4HDR_CHECK(std::string_view{health.summary} == "Renderer not running");
}

// Pending and diagnostic names carry AgX's, OpenDRT's, Sigmoid's or flim's look;
// each standard look keeps the plain name, as do libre-dt-lab's tone mappers, whose
// looks are settings.
void TestOperatorDisplayNames()
{
    using enum ProductionToneMapperAlgorithm;
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(agX, AgxLook::standard)} == "AgX");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(agX, AgxLook::punchy)} ==
        "AgX (Punchy)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(aces2, AgxLook::punchy)} ==
        "ACES 2.0");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(spektrafilm, AgxLook::standard)} ==
        "spektrafilm");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        agX, static_cast<AgxLook>(kAgxLookCount))} == "AgX");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        openDrt, AgxLook::punchy, OpenDrtLook::standard)} == "OpenDRT");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        openDrt, AgxLook::standard, OpenDrtLook::dystopic)} == "OpenDRT (Dystopic)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        agX, AgxLook::standard, OpenDrtLook::umbra)} == "AgX");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        openDrt, AgxLook::standard, static_cast<OpenDrtLook>(kOpenDrtLookCount))} == "OpenDRT");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(sigmoid, AgxLook::standard)} == "Sigmoid");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        sigmoid, AgxLook::punchy, OpenDrtLook::umbra, SigmoidLook::aces100NitLike)} == "Sigmoid (ACES 100-nit Like)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        openDrt, AgxLook::standard, OpenDrtLook::standard, SigmoidLook::smooth)} == "OpenDRT");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(
        sigmoid, AgxLook::standard, OpenDrtLook::standard, static_cast<SigmoidLook>(kSigmoidLookCount))} == "Sigmoid");
    // The parameters' selected looks name any tone mapper.
    auto parameters = ToneMapperParameters{};
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(flim, parameters)} == "flim");
    parameters.flimLook = FlimLook::silver;
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(flim, parameters)} == "flim (Silver)");
    parameters.openDrtLook = OpenDrtLook::umbra;
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(sigmoid, parameters)} == "Sigmoid");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(openDrt, parameters)} == "OpenDRT (Umbra)");
    parameters.flimLook = static_cast<FlimLook>(kFlimLookCount);
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(flim, parameters)} == "flim");
    parameters.baseCurve.look = BasecurveLook::soft;
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(kinematic, parameters)} == "Basecurve (Kinematic)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(dynamic, parameters)} == "Basecurve (Dynamic)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(cinematicDrt, parameters)} ==
        "Basecurve (Cinematic DRT)");
    FO4HDR_CHECK(std::string_view{SettingsOperatorDisplayName(dcf, parameters)} == "3DCF");
}

// Without a menu the player reads why, but not at every start where DearModdingUI was left out.
void TestMissingMenuText()
{
    using enum SettingsMenuRegistration;
    const auto says = [](SettingsMenuRegistration result, bool hostUnavailable, bool firstStart, std::string_view part) {
        const auto* const text = MissingMenuText(result, hostUnavailable, firstStart);
        return text != nullptr && std::string_view{text}.starts_with("Isotope: ") &&
            std::string_view{text}.contains(part);
    };
    for (const bool firstStart : {false, true})
    {
        FO4HDR_CHECK(MissingMenuText(registered, false, firstStart) == nullptr);
        FO4HDR_CHECK(says(registered, true, firstStart, "could not start"));
        FO4HDR_CHECK(says(registrationFailed, false, firstStart, "could not start"));
        FO4HDR_CHECK(says(hostRejected, false, firstStart, "Update DearModdingUI to 0.3.0"));
    }
    FO4HDR_CHECK(says(hostAbsent, false, true, "Install DearModdingUI"));
    FO4HDR_CHECK(MissingMenuText(hostAbsent, false, false) == nullptr);
}

}  // namespace

void TestSettingsStatus()
{
    TestMissingMenuText();
    TestOperatorDisplayNames();
    TestHdrRequestStatus();
    TestHighPrecisionStatus();
    TestHostedHighPrecisionStatus();
    TestSdrModeReasonText();
    TestHostedPresentationStatus();
    TestHdrSwitchStatus();
    TestHostedSwitchStatus();
    TestDitheringStatus();
    TestHostedHdrStatus();
    TestHostedHdrFailure();
    TestHostToneMappingReasons();
    TestHostedToneMappingStatus();
    TestColorSettingsStatus();
    TestWeatherResponseStatus();
    TestWeatherResponseFailures();
    TestSettingsMenuHealth();
    TestHostSdrHealth();
    TestEnbRendererOffHealth();
    TestMenuFrameworkRendererOffHealth();
}

}  // namespace fo4hdr::tests
