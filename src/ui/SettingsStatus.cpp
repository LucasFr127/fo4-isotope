// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsStatus.hpp"

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace fo4hdr {
namespace {

// Indexed by SdrModeReason; HDR simply off needs no note.
constexpr std::array<const char*, 14> kSdrModeReasonTexts{
    nullptr,
    nullptr,
    "FO4Isotope.ini could not be read, so defaults are active and changes are not saved. "
        "FO4Isotope.log names the error. Check the file's permissions, or delete it so "
        "Isotope creates a new one, then restart the game.",
    "SDR is shown because ENB is installed. Remove ENB to use HDR.",
    "SDR is shown because Windows HDR was off or no HDR display was found when the game "
        "started. On an SDR display, turn off Enable HDR. On an HDR display, turn on Use HDR "
        "in Windows display settings, then restart the game.",
    "SDR is shown because Upscaling Custom is installed. Remove it to use HDR.",
    "SDR is shown because another mod set up a swap chain that cannot carry HDR. If that mod is "
        "High FPS Physics Fix, set SwapEffect=0 in its INI, then restart the game. Otherwise, see "
        "FO4Isotope.log.",
    "SDR is shown because the graphics driver or another graphics mod refused the HDR "
        "swap chain. FO4Isotope.log names the failed check.",
    "SDR is shown because HDR resources could not be created on this swap chain, for "
        "example under another graphics mod. FO4Isotope.log names the failure.",
    "SDR is shown because Community Shaders presents the game and Enable HDR is off.",
    "SDR is shown because Community Shaders reports SDR output. On an SDR display, turn off "
        "Enable HDR here. On an HDR display, turn on HDR in Windows and load HDR Display on "
        "Community Shaders' Advanced page, then restart the game in borderless or windowed mode. If "
        "it stays off, Community Shaders' Home page says which mod blocks it.",
    "SDR is shown because Community Shaders did not start. Update or reinstall it, or turn off "
        "Hosted Presentation, then restart the game.",
    "Community Shaders reports an HDR format this version of Isotope does not support, so "
        "its own tone mapping is shown. Update Isotope, or turn off Hosted Presentation, then "
        "restart the game.",
    "Community Shaders' HDR is on, but Isotope started in SDR, so Community Shaders' own tone "
        "mapping is shown. To use Isotope's, turn on Enable HDR here if it is off and restart the "
        "game, or turn off HDR in Community Shaders' HDR Display settings."};
static_assert(kSdrModeReasonTexts.size() ==
    static_cast<std::size_t>(SdrModeReason::hostPresentsHdr) + 1U);

// The host status for each SdrModeReason. HDR off and hosted presentation are normal
// setups. Windows HDR off warns, since a new INI turns Enable HDR off on SDR displays,
// yet carries no diagnostic: on an SDR display turning Enable HDR off settles it without
// a restart, and the host keeps diagnostics after the cause is gone. It is read when the
// swap chain is created, so its status says "at start". Every page shows the status at
// the bottom, so it stays short; the Output page's rows carry the full reason.
constexpr std::array<SettingsMenuHealth, 14> kSdrModeHealth{{
    {HealthSeverity::info, "SDR shown."},
    {HealthSeverity::info, "HDR is off, SDR shown."},
    {HealthSeverity::warning, "FO4Isotope.ini could not be read, SDR shown.", "HDR unavailable"},
    {HealthSeverity::warning, "ENB is installed, SDR shown.", "HDR unavailable"},
    {HealthSeverity::warning, "Windows HDR was off at start, SDR shown."},
    {HealthSeverity::warning, "Upscaling Custom is installed, SDR shown.", "HDR unavailable"},
    {HealthSeverity::warning, "The swap chain cannot carry HDR, SDR shown.", "HDR unavailable"},
    {HealthSeverity::warning, "The HDR swap chain was refused, SDR shown.", "HDR unavailable"},
    {HealthSeverity::warning, "HDR resources could not be created, SDR shown.",
        "HDR unavailable"},
    {HealthSeverity::info, "Community Shaders presents, SDR shown."},
    {HealthSeverity::info, "Community Shaders reports SDR."},
    {HealthSeverity::warning, "Community Shaders did not start, SDR shown.",
        "HDR unavailable"},
    {HealthSeverity::warning,
        "Community Shaders' HDR format is unsupported, its tone mapping is shown.",
        "Unsupported HDR format"},
    {HealthSeverity::info, "Isotope started in SDR, Community Shaders' tone mapping is shown."}}};
static_assert(kSdrModeHealth.size() == kSdrModeReasonTexts.size());

// Community Shaders keeps its Paper White at 80 to 500 nits, which Isotope always
// accepts, so in practice only HDR turned off, there or in Windows, on a session that
// cannot switch to SDR leaves the latch unmatched.
constexpr auto kHostStateMismatchText = "HDR was turned off in Windows or in Community Shaders, "
    "but Isotope cannot switch to SDR during this session, so Community Shaders' own tone "
    "mapping is shown. Turn HDR back on, or restart the game.";
constexpr auto kHostedShadersFailedText = "The color settings are unavailable this session "
    "because their shaders could not be built. Restart the game to retry.";
constexpr auto kSdrShadersFailedText = "The SDR color settings are unavailable this session "
    "because their shaders could not be built. Restart the game to retry.";
constexpr auto kEnbText = "ENB is installed, so the color settings have no effect and ENB's own "
    "effects stay intact.";

// A failed build, publish or draw ends hosted substitution, so the host's own shaders draw.
[[nodiscard]] bool HostedShadersFailed(const SettingsMenuView& view) noexcept
{
    return view.hostedHdr && view.sdrControlsUnavailable;
}

[[nodiscard]] SettingsMenuHealth DescribeSdrHealth(const SettingsMenuView& view) noexcept
{
    if (view.sdrControlsUnavailable)
        return {HealthSeverity::error, "SDR color settings unavailable.",
            "SDR color settings unavailable", "Their shaders could not be built. Restart the game "
            "to retry."};
    const auto index = static_cast<std::size_t>(view.sdrModeReason);
    const auto* detail = SdrModeReasonText(view);
    if (index >= kSdrModeHealth.size() || detail == nullptr) return kSdrModeHealth[1];
    auto health = kSdrModeHealth[index];
    health.detail = detail;
    // The host's SDR is the user's setup only while the session can follow it into HDR;
    // otherwise it warns like Windows HDR off, also without a diagnostic, since on an SDR
    // display turning Enable HDR off settles it at once.
    if (view.sdrModeReason == SdrModeReason::hostPresentsSdr && !FollowsHostSdr(view))
        health.severity = HealthSeverity::warning;
    return health;
}

[[nodiscard]] SettingsMenuHealth DescribeHdrHealth(const SettingsMenuView& view) noexcept
{
    if (HostedShadersFailed(view))
        return {HealthSeverity::error,
            "Isotope's shaders failed, Community Shaders' tone mapping is shown.",
            "Color settings unavailable", kHostedShadersFailedText};
    // Like Windows HDR off, no diagnostic: turning the host's HDR back on settles it at
    // once, and the host keeps diagnostics after the cause is gone.
    if (view.hostStateMismatch)
        return {HealthSeverity::warning,
            "HDR was turned off, Community Shaders' tone mapping is shown."};
    if (view.hostedHdr)
        return {HealthSeverity::success, "Community Shaders presents, HDR shown."};
    if (view.hdrActive) return {HealthSeverity::success, "HDR shown."};
    return {HealthSeverity::info, "Isotope leaves the image unchanged."};
}

}  // namespace

const char* LiveSettingsErrorText(const SettingsMenuView& view) noexcept
{
    return view.liveSettingsError ? "The last change could not be applied, so the previous "
        "settings stay active. Change a setting to retry." : nullptr;
}

const char* EnbRendererOffText(const SettingsMenuView& view) noexcept
{
    return view.enbDetected && !view.presenting ?
        "Isotope is off because ENB is installed. Remove ENB to use Isotope." : nullptr;
}

const char* MenuFrameworkRendererOffText(const SettingsMenuView& view) noexcept
{
    return view.skippedByMenuFramework && !view.presenting ?
        "Isotope is off because F4SE Menu Framework blocks it on this version of Fallout 4. "
        "Update or remove that mod to use Isotope." : nullptr;
}

SettingsMenuHealth DescribeSettingsMenuHealth(
    const SettingsMenuView& view, const char* saveProblem) noexcept
{
    if (const auto* enb = EnbRendererOffText(view))
        return {HealthSeverity::warning, "ENB is installed, Isotope is off.", "Isotope unavailable",
            enb};
    if (const auto* framework = MenuFrameworkRendererOffText(view))
        return {HealthSeverity::error, "F4SE Menu Framework blocks Isotope.", "Isotope unavailable",
            framework};
    if (!view.presenting)
        return {HealthSeverity::error, "Renderer not running, see FO4Isotope.log.",
            "Renderer not running", "Isotope is not presenting this session, so its settings "
            "cannot apply."};
    if (saveProblem != nullptr)
        return {HealthSeverity::error, "Settings are not being saved.", "Settings not saved",
            saveProblem};
    if (const auto* rejected = LiveSettingsErrorText(view))
        return {HealthSeverity::warning, "The last change was not applied.", "Change not applied",
            rejected};
    return view.sdrMode ? DescribeSdrHealth(view) : DescribeHdrHealth(view);
}

const char* SettingsOperatorDisplayName(ProductionToneMapperAlgorithm algorithm) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    // Basecurve names its workflow as other tone mappers name their look.
    constexpr std::array<const char*, kBasecurveWorkflowCount> baseCurveNames{"Basecurve (Cinematic DRT)",
        "Basecurve (Dynamic)", "Basecurve (Kinematic)"};
    if (algorithm == aces2) return "ACES 2.0";
    if (IsBasecurveWorkflow(algorithm)) return baseCurveNames[static_cast<std::size_t>(BasecurveWorkflowOf(algorithm))];
    return ToString(algorithm).data();
}

const char* SettingsOperatorDisplayName(ProductionToneMapperAlgorithm algorithm,
    AgxLook look, OpenDrtLook openDrtLook, SigmoidLook sigmoidLook) noexcept
{
    constexpr std::array<const char*, kAgxLookCount> agxNames{"AgX", "AgX (Punchy)"};
    constexpr std::array<const char*, kOpenDrtLookCount> openDrtNames{"OpenDRT",
        "OpenDRT (Arriba)", "OpenDRT (Sylvan)", "OpenDRT (Colorful)", "OpenDRT (Aery)",
        "OpenDRT (Dystopic)", "OpenDRT (Umbra)"};
    constexpr std::array<const char*, kSigmoidLookCount> sigmoidNames{"Sigmoid",
        "Sigmoid (ACES 100-nit Like)", "Sigmoid (Neutral Gray)", "Sigmoid (Reinhard)", "Sigmoid (Smooth)"};
    // A look outside the enumeration keeps the plain name.
    const auto named = [](std::span<const char* const> names, auto selected) noexcept {
        const auto index = static_cast<std::size_t>(selected);
        return index < names.size() ? names[index] : names[0];
    };
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::agX: return named(agxNames, look);
    case ProductionToneMapperAlgorithm::openDrt: return named(openDrtNames, openDrtLook);
    case ProductionToneMapperAlgorithm::sigmoid: return named(sigmoidNames, sigmoidLook);
    default: return SettingsOperatorDisplayName(algorithm);
    }
}

const char* SettingsOperatorDisplayName(
    ProductionToneMapperAlgorithm algorithm, const ToneMapperParameters& parameters) noexcept
{
    constexpr std::array<const char*, kFlimLookCount> flimNames{"flim", "flim (Nostalgia)", "flim (Silver)"};
    const auto flimIndex = static_cast<std::size_t>(parameters.flimLook);
    if (algorithm == ProductionToneMapperAlgorithm::flim && flimIndex < flimNames.size()) return flimNames[flimIndex];
    return SettingsOperatorDisplayName(algorithm, parameters.agxLook, parameters.openDrtLook, parameters.sigmoidLook);
}

const char* HdrRequestStatus(bool hdrEnabled, const SettingsMenuView& view) noexcept
{
    // Defaults from an unreadable INI cannot save the request; the reason names the fix.
    if (view.sdrModeReason == SdrModeReason::configurationDefaults) return nullptr;
    if (hdrEnabled && !view.hdrEnabledAtStart) return "Restart the game to turn HDR on.";
    // A session already in SDR mode starts the same way with HDR off, so it needs no
    // restart, unless it still follows the host into HDR.
    const bool sdrForSession = view.sdrMode && !view.hostedHdrAvailable;
    if (!hdrEnabled && !sdrForSession) return "Restart the game to turn HDR off.";
    return nullptr;
}

StatusMessage HighPrecisionStatus(
    const HdrInterfaceSettings& saved, const SettingsMenuView& view) noexcept
{
    // Defaults from an unreadable INI cannot save the choice; the SDR reason names the fix.
    if (view.sdrModeReason == SdrModeReason::configurationDefaults) return {};
    // A hosted start never promotes the game's render targets, in HDR or SDR: given an FP16 scene,
    // Community Shaders turns off its upscaling and frame generation.
    if (HostedAtNextStart(saved, view))
        return {"Community Shaders keeps the game's own precision."};
    if (view.sdrMode) return {"Applies only to HDR output."};
    if (saved.highPrecision != view.highPrecisionAtStart)
        return {"Restart the game to apply.", StatusSeverity::warning};
    return {};
}

const char* HostedPresentationStatus(bool hosted, const SettingsMenuView& view) noexcept
{
    // Defaults from an unreadable INI cannot save the request; the reason names the fix.
    if (view.sdrModeReason == SdrModeReason::configurationDefaults) return nullptr;
    // Without a host the next start runs without it too, so neither choice needs a restart.
    if (view.hostedPresentationIgnored)
        return hosted ? "Community Shaders 0.6.0 or newer is not installed, so Hosted Presentation "
                        "is off this session." : nullptr;
    return hosted != view.hostedPresentationAtStart ? "Restart the game to apply." : nullptr;
}

bool HostedAtNextStart(const HdrInterfaceSettings& saved, const SettingsMenuView& view) noexcept
{
    return saved.hostedPresentation && !view.hostedPresentationIgnored;
}

// An unreadable INI still needs a fix, and hosted presentation keeps its own note.
// While the host shows HDR, SDR mode yields whatever Enable HDR says.
[[nodiscard]] constexpr bool KeepsReasonWithHdrOff(SdrModeReason reason) noexcept
{
    constexpr std::array kKept{SdrModeReason::configurationDefaults,
        SdrModeReason::hostedPresentation, SdrModeReason::hostFormatUnknown,
        SdrModeReason::hostPresentsHdr};
    return std::ranges::find(kKept, reason) != kKept.end();
}

// Community Shaders' own shaders draw until its state matches the session again.
StatusMessage HostedHdrStatus(const SettingsMenuView& view) noexcept
{
    if (!view.hostedHdr) return {};
    if (HostedShadersFailed(view)) return {kHostedShadersFailedText, StatusSeverity::error};
    if (view.hostStateMismatch) return {kHostStateMismatchText, StatusSeverity::warning};
    return {"Community Shaders presents in HDR with Isotope's tone mapping and color settings. "
        "Its HDR Display settings set menu and HUD brightness."};
}

namespace {

// Causes that Hosted Presentation explains; the HDR switch explains the rest.
[[nodiscard]] constexpr bool HostedSdrReason(SdrModeReason reason) noexcept
{
    constexpr std::array kHosted{SdrModeReason::hostedPresentation,
        SdrModeReason::hostPresentsSdr, SdrModeReason::hostNotFound,
        SdrModeReason::hostFormatUnknown};
    return std::ranges::find(kHosted, reason) != kHosted.end();
}

// Hosted presentation, the host's own HDR and the host's SDR in a session that
// follows it are normal setups; their notes only point at a switch.
[[nodiscard]] StatusMessage SdrReasonStatus(const SettingsMenuView& view) noexcept
{
    const auto chosen = view.sdrModeReason == SdrModeReason::hostedPresentation ||
        view.sdrModeReason == SdrModeReason::hostPresentsHdr || FollowsHostSdr(view);
    return {SdrModeReasonText(view), chosen ? StatusSeverity::info : StatusSeverity::warning};
}

}  // namespace

bool HostSetsOutput(const SettingsMenuView& view) noexcept
{
    return view.sdrMode && HostedSdrReason(view.sdrModeReason);
}

StatusMessage HdrSwitchStatus(bool hdrEnabled, const SettingsMenuView& view) noexcept
{
    if (const auto* restart = HdrRequestStatus(hdrEnabled, view))
        return {restart, StatusSeverity::warning};
    if (!view.sdrMode) return {};
    // Hosted Presentation explains these causes on the Compatibility page.
    if (HostSetsOutput(view))
        return {"Hosted Presentation sets the output this session. See Compatibility."};
    return SdrReasonStatus(view);
}

StatusMessage HostedSwitchStatus(bool hosted, const SettingsMenuView& view) noexcept
{
    if (const auto* note = HostedPresentationStatus(hosted, view))
        return {note, StatusSeverity::warning};
    if (HostSetsOutput(view)) return SdrReasonStatus(view);
    return HostedHdrStatus(view);
}

namespace {

// With every SDR control at vanilla and no film grain, the game's own tone map, LUT and temporal AA
// draw, so Isotope has nothing to dither.
[[nodiscard]] bool SdrDrawsVanilla(const SettingsMenuView& view) noexcept
{
    const auto& settings = view.activeSettings;
    return view.sdrMode && !settings.filmGrain && SdrSceneControlsNeutral(settings) &&
        SdrGradeControlsNeutral(settings);
}

}  // namespace

StatusMessage DitheringStatus(bool dithering, const SettingsMenuView& view) noexcept
{
    if (!dithering) return {};
    if (view.hostedHdr)
        return {"Community Shaders writes the HDR output; Isotope dithers only its own 11-bit "
            "buffers."};
    if (SdrDrawsVanilla(view)) return {"Acts only while Isotope changes the image."};
    return {};
}

StatusMessage HostToneMappingStatus(const SettingsMenuView& view) noexcept
{
    if (HostedShadersFailed(view)) return {kHostedShadersFailedText, StatusSeverity::error};
    const bool hostShown = view.sdrModeReason == SdrModeReason::hostFormatUnknown ||
        view.sdrModeReason == SdrModeReason::hostPresentsHdr ||
        (view.hostedHdr && view.hostStateMismatch);
    if (!hostShown) return {};
    return {"The color settings have no effect while Community Shaders' tone mapping is shown.",
        StatusSeverity::warning};
}

StatusMessage SdrShadersStatus(const SettingsMenuView& view) noexcept
{
    if (!view.sdrMode || !view.sdrControlsUnavailable) return {};
    return {kSdrShadersFailedText, StatusSeverity::error};
}

// ENB first: nothing substitutes under it, so a failed shader build changes nothing.
StatusMessage ColorSettingsStatus(const SettingsMenuView& view) noexcept
{
    if (view.enbDetected) return {kEnbText, StatusSeverity::warning};
    const auto host = HostToneMappingStatus(view);
    return host.text != nullptr ? host : SdrShadersStatus(view);
}

// Once HDR is turned off, SDR is the user's choice. A hosted chain that asked for HDR
// would start with the hosted-presentation note instead.
[[nodiscard]] constexpr SdrModeReason ReasonWithHdrOff(SdrModeReason reason) noexcept
{
    if (reason == SdrModeReason::hostPresentsSdr || reason == SdrModeReason::hostNotFound)
        return SdrModeReason::hostedPresentation;
    return KeepsReasonWithHdrOff(reason) ? reason : SdrModeReason::hdrOff;
}

void ApplyHdrRequest(SettingsMenuView& view, bool hdrEnabled) noexcept
{
    if (!hdrEnabled) view.sdrModeReason = ReasonWithHdrOff(view.sdrModeReason);
}

bool FollowsHostSdr(const SettingsMenuView& view) noexcept
{
    return view.sdrModeReason == SdrModeReason::hostPresentsSdr && view.hostedHdrAvailable;
}

const char* SdrModeReasonText(const SettingsMenuView& view) noexcept
{
    // A session that follows the host switches to HDR without a restart.
    if (FollowsHostSdr(view))
        return "SDR is shown because Community Shaders reports SDR output. Turn on HDR in Windows "
               "and in its HDR Display settings to switch to HDR.";
    const auto index = static_cast<std::size_t>(view.sdrModeReason);
    return index < kSdrModeReasonTexts.size() ? kSdrModeReasonTexts[index] : nullptr;
}

namespace {

// The observers warn only about failures that last the session, never about scenes.
[[nodiscard]] const StatusMessage* ObserverFailure(const WeatherLutResponseView& view) noexcept
{
    for (const auto* message : {&view.status, &view.imageSpaceStatus})
        if (message->text != nullptr && message->severity == StatusSeverity::warning)
            return message;
    return nullptr;
}

}  // namespace

WeatherResponseState WeatherResponseStatus(const WeatherLutResponseView& view) noexcept
{
    if (view.gradingBypassed)
        return {"Bypassed", {"The grading replacement is bypassed, so the response is not applied.",
            StatusSeverity::error}};
    if (const auto* failure = ObserverFailure(view)) return {"Unavailable", *failure};
    if (view.held)
        return {"Held", {"The game is changing its LUTs, so the last verified response is held."}};
    if (view.validatedSlots == 0)
        return {"Waiting",
            {"Waiting for a recognized vanilla LUT draw. The Fallback Grade settings apply."}};
    if (view.automaticSlots == 0)
        return {"Not recognized",
            {"No weather response is recognized for this scene. The Fallback Grade settings apply."}};
    if ((view.automaticSlots & view.validatedSlots) != view.validatedSlots)
        return {"Partly active", {"Some contributors use the Fallback Grade settings."}};
    return {"Active", {}};
}

const char* MissingMenuText(SettingsMenuRegistration result, bool hostUnavailable, bool firstStart) noexcept
{
    using enum SettingsMenuRegistration;
    if (result == hostRejected) return "Isotope: Update DearModdingUI to 0.3.0 or newer to open the settings.";
    if (result == hostAbsent)
        return firstStart ? "Isotope: Install DearModdingUI to change settings in the game." : nullptr;
    if (result == registered && !hostUnavailable) return nullptr;
    return "Isotope: The settings menu could not start. See FO4Isotope.log.";
}

}  // namespace fo4hdr
