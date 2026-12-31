// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "PluginPch.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/hooks/PeIat.hpp"
#include "FO4Isotope/output/HdrActivationPolicy.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include "FO4Isotope/config/SettingsPersistence.hpp"
#include "../game/GameStateObserver.hpp"
#include "../game/ArmorUiObserver.hpp"
#include "../game/GameLights.hpp"
#include "../game/GodRays.hpp"
#include "../game/IdlePasses.hpp"
#include "../game/NativeLutObserver.hpp"
#include "../game/NativeUiResources.hpp"
#include "../game/SceneObserver.hpp"
#include "../game/SkyColors.hpp"
#include "../game/ImageSpaceObserver.hpp"
#include "../game/DirectCallPatch.hpp"

#include <F4SE/F4SE.h>
#include <REX/FModule.h>
#include <REX/W32/OLE32.h>
#include <REX/W32/SHELL32.h>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/spdlog.h>

#include "FO4Isotope/runtime/RuntimeProfile.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// Keep equal to runtime/PluginVersion.cpp, xmake.lua and the DMUI client version.
constexpr REL::Version kPluginVersion{1, 5, 1};

enum class PluginLoadState : std::uint8_t
{
    notStarted,
    initializing,
    active,
    failed
};

std::atomic<PluginLoadState> g_pluginLoadState{PluginLoadState::notStarted};

struct F4seInterfacePrefix
{
    std::uint32_t f4seVersion;
    std::uint32_t runtimeVersion;
    std::uint32_t editorVersion;
    std::uint32_t isEditor;
    void*(F4SEAPI* queryInterface)(std::uint32_t);
    std::uint32_t(F4SEAPI* getPluginHandle)();
    std::uint32_t(F4SEAPI* getReleaseIndex)();
    const void*(F4SEAPI* getPluginInfo)(const char*);
};

static_assert(sizeof(F4seInterfacePrefix) == 0x30);
static_assert(std::is_standard_layout_v<F4seInterfacePrefix>);
static_assert(offsetof(F4seInterfacePrefix, queryInterface) == 0x10);
static_assert(offsetof(F4seInterfacePrefix, getPluginHandle) == 0x18);
static_assert(offsetof(F4seInterfacePrefix, getReleaseIndex) == 0x20);
static_assert(offsetof(F4seInterfacePrefix, getPluginInfo) == 0x28);

struct F4seServices
{
    const void* messaging{};
    const void* task{};
    const void* trampoline{};
    std::uint32_t pluginHandle{UINT32_MAX};
};

// The pinned spdlog opens narrow filenames through the ANSI code page, which
// cannot name every Documents path. MSVC streams open filesystem paths wide.
class WideFileSink final : public spdlog::sinks::base_sink<std::mutex>
{
public:
    explicit WideFileSink(const std::filesystem::path& path) :
        file_(path, std::ios::binary | std::ios::trunc)
    {
        if (!file_) throw std::runtime_error("log file could not be opened");
    }

protected:
    void sink_it_(const spdlog::details::log_msg& message) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format(message, formatted);
        file_.write(formatted.data(), static_cast<std::streamsize>(formatted.size()));
    }
    void flush_() override { file_.flush(); }

private:
    std::ofstream file_;
};

[[nodiscard]] std::filesystem::path ProjectLogPath()
{
    wchar_t* knownBuffer{};
    const auto knownResult = REX::W32::SHGetKnownFolderPath(
        REX::W32::FOLDERID_Documents,
        REX::W32::KF_FLAG_DEFAULT,
        nullptr,
        &knownBuffer);
    std::unique_ptr<wchar_t[], decltype(&REX::W32::CoTaskMemFree)> knownPath(
        knownBuffer, REX::W32::CoTaskMemFree);
    if (!knownPath || knownResult != 0)
    {
        throw std::runtime_error("Documents folder is unavailable");
    }

    auto directory = std::filesystem::path(knownPath.get()) /
        L"My Games" / L"Fallout4" / L"F4SE";
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    return directory / L"FO4Isotope.log";
}

// Logging precedes every load decision and never fails Load; without a file
// the debugger sink still receives each rejection reason.
void InitializeProjectLogging() noexcept
{
    try
    {
        std::vector<spdlog::sink_ptr> sinks{
            std::make_shared<spdlog::sinks::msvc_sink_mt>()};
        std::string fileError;
        try
        {
            sinks.push_back(std::make_shared<WideFileSink>(ProjectLogPath()));
        }
        catch (const std::exception& error)
        {
            fileError = error.what();
        }
        auto logger = std::make_shared<spdlog::logger>(
            "global", sinks.begin(), sinks.end());
#ifndef NDEBUG
        constexpr auto level = spdlog::level::debug;
#else
        constexpr auto level = spdlog::level::info;
#endif
        logger->set_level(level);
        logger->flush_on(level);
        spdlog::set_default_logger(std::move(logger));
        spdlog::set_pattern("[%T.%e] [%=5t] [%L] %v");
        SYSTEMTIME now{};
        ::GetLocalTime(&now);
        REX::INFO("FO4Isotope v{}.{}.{} {:04}-{:02}-{:02}", kPluginVersion.major(), kPluginVersion.minor(),
            kPluginVersion.patch(), now.wYear, now.wMonth, now.wDay);
        if (!fileError.empty())
        {
            REX::WARN("log file unavailable detail={}", fileError);
        }
    }
    catch (...)
    {
        ::OutputDebugStringA("FO4Isotope: logging unavailable.\n");
    }
}

[[nodiscard]] F4seServices QueryF4seServices(
    const F4SE::LoadInterface* f4se)
{
    F4seInterfacePrefix legacy{};
    std::memcpy(&legacy, f4se, sizeof(legacy));
    if (legacy.queryInterface == nullptr)
    {
        return {};
    }
    return {
        .messaging = legacy.queryInterface(F4SE::LoadInterface::kMessaging),
        .task = legacy.queryInterface(F4SE::LoadInterface::kTask),
        .trampoline = legacy.queryInterface(F4SE::LoadInterface::kTrampoline),
        .pluginHandle = legacy.getPluginHandle != nullptr ?
            legacy.getPluginHandle() : UINT32_MAX
    };
}

[[nodiscard]] std::optional<std::filesystem::path> ExecutablePath()
{
    std::array<wchar_t, 32768> buffer{};
    const auto size = REX::W32::GetModuleFileNameW(
        nullptr,
        buffer.data(),
        static_cast<std::uint32_t>(buffer.size()));
    if (size == 0 || size >= buffer.size())
    {
        return std::nullopt;
    }
    return std::filesystem::path(buffer.data(), buffer.data() + size);
}

[[nodiscard]] std::string Version3(const REL::Version& version)
{
    return std::to_string(version.major()) + "." +
           std::to_string(version.minor()) + "." +
           std::to_string(version.patch());
}

[[nodiscard]] fo4hdr::RuntimeFamily ActiveRuntimeFamily() noexcept
{
    switch (REX::FModule::GetRuntimeIndex())
    {
    case REX::FModule::Runtime::kOG:
        return fo4hdr::RuntimeFamily::og;
    case REX::FModule::Runtime::kNG:
        return fo4hdr::RuntimeFamily::ng;
    default:
        return fo4hdr::RuntimeFamily::ae;
    }
}

// After admission the plugin stays loaded, so its state is reported as resident.
void ReportStartupException(const std::exception* error, bool resident) noexcept
{
    try
    {
        const auto state = resident ? "resident=true" : "active=false";
        if (error != nullptr)
        {
            REX::CRITICAL(
                "plugin {} reason=startup-exception detail={}",
                state, error->what());
        }
        else
        {
            REX::CRITICAL("plugin {} reason=startup-exception", state);
        }
    }
    catch (...)
    {
        ::OutputDebugStringA(
            "FO4Isotope: startup exception; CommonLib logging unavailable.\n");
    }
}

void WriteGraphicsDiagnostic(std::string_view message)
{
    REX::INFO("{}", message);
}

void WriteGraphicsWarning(std::string_view message)
{
    REX::WARN("{}", message);
}

// Logs one renderer warning per process; logging failures are contained.
void WarnOnce(std::atomic<bool>& reported, const char* message) noexcept
{
    if (reported.exchange(true, std::memory_order_acq_rel)) return;
    try
    {
        REX::WARN("{}", message);
    }
    catch (...)
    {
        ::OutputDebugStringA("FO4Isotope: renderer warning logging failed.\n");
    }
}

// Formats one renderer warning per process; logging failures are contained.
template <class... Arguments>
void WarnOnceFormatted(std::atomic<bool>& reported,
    std::format_string<Arguments...> message, Arguments&&... arguments) noexcept
{
    if (reported.exchange(true, std::memory_order_acq_rel)) return;
    try
    {
        REX::WARN(message, std::forward<Arguments>(arguments)...);
    }
    catch (...)
    {
        ::OutputDebugStringA("FO4Isotope: renderer warning logging failed.\n");
    }
}

// Creation skips an HDR candidate it already knows would be rejected; name why.
// Descriptor fields name the requesting mod's setting, such as High FPS Physics
// Fix sequential SwapEffect values or flip in exclusive fullscreen.
void ReportSkippedHdrCandidate(const fo4hdr::GraphicsObservationSnapshot& graphics) noexcept
{
    static std::atomic<bool> enbReported{};
    static std::atomic<bool> displayReported{};
    static std::atomic<bool> descriptorReported{};
    switch (graphics.hdrCandidateDecision)
    {
    case fo4hdr::HdrCandidateDecision::enbDetected:
        WarnOnce(enbReported, "renderer hdr_active=false reason=enb-detected "
                              "hint=remove-enb-to-enable-hdr");
        break;
    case fo4hdr::HdrCandidateDecision::displayNotHdr10:
        WarnOnce(displayReported, "renderer hdr_active=false reason=display-not-hdr10 "
                                  "hint=enable-windows-hdr-before-starting-the-game");
        break;
    case fo4hdr::HdrCandidateDecision::descriptorUnsupported:
        WarnOnceFormatted(descriptorReported,
            "renderer hdr_active=false reason=swapchain-descriptor-unsupported "
            "swap_effect={} windowed={} flags={:#x} "
            "hint=use-windowed-flip-discard-or-discard-swap-effect",
            graphics.candidateSwapEffect, graphics.candidateWindowed,
            graphics.candidateSwapChainFlags);
        break;
    case fo4hdr::HdrCandidateDecision::attempt:
        break;
    }
}

// HDR off, hosted presentation and the host's own HDR are the user's choice and
// need no warning, and startup has warned of an unreadable INI; every other SDR
// cause redirected from HDR.
[[nodiscard]] bool SdrModeRedirected(fo4hdr::SdrModeReason reason) noexcept
{
    switch (reason)
    {
    case fo4hdr::SdrModeReason::none:
    case fo4hdr::SdrModeReason::configurationDefaults:
    case fo4hdr::SdrModeReason::hdrOff:
    case fo4hdr::SdrModeReason::hostedPresentation:
    case fo4hdr::SdrModeReason::hostPresentsHdr:
        return false;
    default:
        return true;
    }
}

// The host's SDR is the user's choice in a session that follows it into HDR, and a skipped or
// rejected HDR candidate has a warning with the same reason.
[[nodiscard]] bool SdrModeWarned(const fo4hdr::GraphicsObservationSnapshot& graphics) noexcept
{
    const bool followsHost = graphics.sdrModeReason == fo4hdr::SdrModeReason::hostPresentsSdr &&
        graphics.hostedHdrAvailable;
    const bool candidateWarned = graphics.hdrCandidateDecision != fo4hdr::HdrCandidateDecision::attempt ||
        graphics.hdrCandidateRejection != fo4hdr::HdrCandidateRejection::none;
    return SdrModeRedirected(graphics.sdrModeReason) && !followsHost && !candidateWarned;
}

// F4SE Menu Framework is known before the game creates its device. Any other cause,
// such as Community Shaders upscaling or frame generation creating the device itself,
// shows only once the engine has one that never reached the import hook.
void ReportBypassedCreation(const fo4hdr::GameHdrSnapshot& snapshot,
    const fo4hdr::GraphicsObservationSnapshot& graphics) noexcept
{
    static std::atomic<bool> reported{};
    if (fo4hdr::SkippedByMenuFramework())
    {
        WarnOnce(reported, "renderer active=false reason=device-creation-bypassed "
                           "by=F4SEMenuFramework.dll hint=update-or-remove-that-mod");
        return;
    }
    const bool engineDeviceReady =
        snapshot.rendererInitialized && snapshot.rendererDeviceIdentity != 0;
    if (fo4hdr::DeviceCreationBypassed(
            graphics.initialized, graphics.deviceCreateCount, engineDeviceReady))
    {
        WarnOnce(reported, "renderer active=false reason=device-creation-bypassed "
                           "hint=turn-off-upscaling-and-frame-generation-of-other-mods");
    }
}

// Names the otherwise silent cases that keep HDR off or hide another mod's UI:
// device creation passed the import hook by; creation skipped or released the HDR
// candidate; or a foreign Present hook draws before final composition.
void ReportRendererCompatibility(const fo4hdr::GameHdrSnapshot& snapshot) noexcept
{
    static std::atomic<bool> rejectionReported{};
    static std::atomic<bool> hookConflictReported{};
    static std::atomic<bool> sdrModeReported{};
    const auto graphics = fo4hdr::ReadGraphicsObservation();
    ReportBypassedCreation(snapshot, graphics);
    ReportSkippedHdrCandidate(graphics);
    if (SdrModeWarned(graphics))
    {
        WarnOnceFormatted(sdrModeReported, "renderer sdr_mode=true reason={} hint=see-output-page",
            fo4hdr::SdrModeReasonName(graphics.sdrModeReason));
    }
    // A created format other than R10 names a lower layer that replaced the chain.
    if (graphics.hdrCandidateRejection != fo4hdr::HdrCandidateRejection::none)
    {
        WarnOnceFormatted(rejectionReported,
            "renderer hdr_active=false reason=hdr-candidate-rejected stage={} "
            "result={:#x} created_format={} hint=turn-off-other-hdr-mods-or-update-the-graphics-driver",
            fo4hdr::HdrCandidateRejectionName(graphics.hdrCandidateRejection),
            static_cast<std::uint32_t>(graphics.candidateCreateResult),
            graphics.candidateCreatedFormat);
    }
    if (graphics.presentHookConflict)
    {
        WarnOnce(hookConflictReported, "renderer present_hook_conflict=true "
                                       "reason=foreign-hook-before-hdr-composition "
                                       "hint=update-community-shaders-and-dearmoddingui");
    }
}

// The settings menu says so while it is open, but a report comes with the log.
void ReportFailedSave() noexcept
{
    static std::atomic<bool> reported{};
    if (fo4hdr::ReadSettingsPersistenceSnapshot().state == fo4hdr::SettingsPersistenceState::failed)
        WarnOnce(reported, "configuration saved=false hint=check-FO4Isotope.ini-permissions");
}

void ReportLifecycleGraphics(const fo4hdr::GameHdrSnapshot& snapshot, bool checkpoint) noexcept
{
    fo4hdr::ReportGraphicsLifecycle(checkpoint);
    ReportRendererCompatibility(snapshot);
    ReportFailedSave();
}

}  // namespace

F4SE_EXPORT bool F4SEPlugin_Query(
    const F4SE::QueryInterface* a_f4se,
    F4SE::PluginInfo* a_info) noexcept
{
    try
    {
        if (a_info == nullptr)
        {
            return false;
        }

        a_info->infoVersion = F4SE::PluginInfo::kVersion;
        a_info->name = "FO4Isotope";
        a_info->version = kPluginVersion.pack();
        // Load owns the runtime decision so that every rejection is logged.
        return a_f4se != nullptr && !a_f4se->IsEditor();
    }
    catch (...)
    {
        return false;
    }
}

namespace
{

[[nodiscard]] bool SelectRuntime(const F4SE::QueryInterface* a_f4se)
{
    if (a_f4se->IsEditor())
    {
        REX::CRITICAL("plugin active=false reason=editor-runtime");
        return false;
    }

    // CommonLib reports and terminates on an unsupported executable, and later
    // on a missing or invalid Address Library, before any relocation resolves.
    // NG and AE F4SE skip the plugin before Preload when the database is absent.
    if (!fo4hdr::InitializeRuntimeProfile(ActiveRuntimeFamily()))
    {
        REX::CRITICAL("plugin active=false reason=runtime-profile-conflict");
        return false;
    }
    const auto& profile = *fo4hdr::ActiveRuntimeProfile();
    // Enough digits to compare with the manifest and the pin.
    constexpr std::size_t kDigits = 12;
    REX::INFO("runtime profile={} manifest_sha256={} commonlibf4_commit={}", profile.key,
        profile.manifestSha256.substr(0, kDigits), profile.commonLibCommit.substr(0, kDigits));
    return true;
}

void WriteNormalizedSettings(const std::filesystem::path& settingsPath,
    const fo4hdr::PluginConfigurationResult& configuration)
{
    const auto file = configuration.fileMissing ? "generated" :
        configuration.rewriteNeeded ? "normalized" : "unchanged";
    // The backup keeps the values that this launch's updated defaults replace.
    if (!configuration.previousText.empty())
        REX::INFO("configuration backup_written={}",
            fo4hdr::WriteSettingsBackup(settingsPath, configuration.previousText));
    if (configuration.rewriteNeeded &&
        !fo4hdr::WriteSettingsFile(settingsPath, configuration.text))
        REX::WARN("configuration file={} written=false", file);
    const auto& counts = configuration.repairs.counts;
    if (std::ranges::any_of(counts, [](std::uint32_t count) { return count != 0; }))
        REX::INFO("configuration file={} renamed={} defaulted={} clamped={} dropped={} updated={}",
            file, counts[0], counts[1], counts[2], counts[3], counts[4]);
    for (const auto& repair : configuration.repairs.entries)
        REX::INFO("configuration repair={} key=[{}]{} text={}",
            fo4hdr::ToString(repair.kind), repair.section, repair.key, repair.text);
}

// A generated INI turns HDR off only when Windows reports it off on every display:
// the game window, and so its monitor, does not exist yet. OG's F4SE calls Load from
// its own DllMain, where DXGI must not be called, so only Preload asks.
void ApplyWindowsHdr(fo4hdr::PluginConfigurationResult& configuration, bool dxgiAllowed)
{
    if (!configuration.fileMissing) return;
    const auto hdr = dxgiAllowed ? fo4hdr::AnyDisplayReportsHdr10() : std::nullopt;
    (void)fo4hdr::ApplyWindowsHdrToGeneratedFile(configuration, hdr.has_value() && !*hdr);
    REX::INFO("configuration windows_hdr={} hdr_enabled={}",
        hdr.has_value() ? (*hdr ? "on" : "off") : "unknown", configuration.stored.enabled);
}

[[nodiscard]] fo4hdr::PluginConfigurationResult LoadDiagnosticsConfiguration(
    const std::optional<std::filesystem::path>& executable, bool dxgiAllowed)
{
    std::optional<std::filesystem::path> settingsPath;
    auto diagnosticsConfiguration =
        fo4hdr::PluginConfigurationResult{};
    if (executable.has_value())
    {
        settingsPath = executable->parent_path() / L"Data" / L"F4SE" /
            L"Plugins" / L"FO4Isotope.ini";
        diagnosticsConfiguration =
            fo4hdr::LoadPluginConfiguration(
                *settingsPath);
        if (diagnosticsConfiguration.valid)
        {
            ApplyWindowsHdr(diagnosticsConfiguration, dxgiAllowed);
            WriteNormalizedSettings(*settingsPath, diagnosticsConfiguration);
            (void)fo4hdr::InitializeSettingsPersistence(*settingsPath);
        }
    }
    return diagnosticsConfiguration;
}

// An INI that exists but cannot be read still starts SDR mode, so the settings
// menu can open and name the problem; the INI is left untouched because
// saving stays off.
void UseFallbackConfiguration(fo4hdr::PluginConfigurationResult& configuration)
{
    if (configuration.valid) return;
    configuration.value = fo4hdr::FallbackPluginConfiguration();
    REX::WARN("configuration valid=false error={} fallback=sdr-defaults "
              "hint=check-FO4Isotope.ini-permissions-or-delete-it",
        fo4hdr::ToString(configuration.error));
}

[[nodiscard]] std::string OnOneLine(std::string_view text)
{
    std::string line;
    for (const char character : text)
    {
        const bool breaks = character == '\r' || character == '\n';
        if (!breaks) line += character;
        else if (!line.empty() && line.back() != ' ') line += ' ';
    }
    return line;
}

// What decides the path of this session, then every setting that is off its default, which
// the INI's canonical text lists: a picture that looks wrong mostly comes from one of these.
void ReportConfiguration(const fo4hdr::PluginConfigurationResult& configuration)
{
    const auto& value = configuration.value;
    REX::INFO("configuration hdr_enabled={} sdr_enabled={} hosted_presentation={} high_precision={} "
              "algorithm={} sdr_algorithm={} display_peak={}",
        value.enabled, value.sdrEnabled, value.hostedPresentation, value.highPrecision,
        fo4hdr::ToString(value.productionAlgorithm), fo4hdr::ToString(value.sdrSettings.productionAlgorithm),
        value.displayPeakAuto ? "auto" : std::format("{}", value.displayPeakNits));
    const auto changed = OnOneLine(configuration.text);
    if (!changed.empty()) REX::INFO("configuration changed_settings={}", changed);
}

[[nodiscard]] constexpr std::string_view ToString(fo4hdr::PluginExportScan scan) noexcept
{
    switch (scan)
    {
    case fo4hdr::PluginExportScan::found: return "found";
    case fo4hdr::PluginExportScan::absent: return "absent";
    case fo4hdr::PluginExportScan::unknown: return "unknown";
    }
    return "unknown";
}

// The hook stage and the facade's boundaries are decided here, before any plugin
// presents, so the host is found among the plugin files. Community Shaders lifts its
// own restrictions from the saved key alone, so a scan that cannot read every file
// keeps hosted presentation.
void ApplyHostAvailability(fo4hdr::PluginConfigurationResult& configuration,
    const std::optional<std::filesystem::path>& executable)
{
    const bool requested = configuration.valid && configuration.value.hostedPresentation;
    if (!requested || !executable) return;
    const auto scan = fo4hdr::ScanPluginExports(
        executable->parent_path() / L"Data" / L"F4SE" / L"Plugins", fo4hdr::kHostStateQueryExport);
    if (scan == fo4hdr::PluginExportScan::absent) fo4hdr::IgnoreHostedPresentation(configuration);
    if (configuration.value.hostedPresentationIgnored)
        REX::WARN("hosted_presentation requested=true host_plugin={} active=false "
                  "hint=install-community-shaders-or-turn-off-hosted-presentation", ToString(scan));
    else
        REX::INFO("hosted_presentation requested=true host_plugin={} active=true", ToString(scan));
}

[[nodiscard]] bool ProductionRequested(const fo4hdr::PluginConfigurationResult& configuration) noexcept
{
    return configuration.valid && configuration.value.enabled && configuration.value.productionRequested;
}

// The SDR weather response reads the same native LUT provenance as HDR production.
[[nodiscard]] bool LutObservationRequested(const fo4hdr::PluginConfigurationResult& configuration) noexcept
{
    return ProductionRequested(configuration) || configuration.value.sdrEnabled ||
        configuration.value.hostedHdrRequested;
}

// Matches the renderer's HDR path request, which hosted HDR does not make.
[[nodiscard]] bool HdrPathRequested(const fo4hdr::PluginConfigurationResult& configuration) noexcept
{
    return ProductionRequested(configuration) || (configuration.valid &&
        configuration.value.enabled && configuration.value.developerHdr10Reference);
}

// Only HDR, hosted or not, leaves light past white in the scene's texture.
[[nodiscard]] bool SceneClearRequested(const fo4hdr::PluginConfigurationResult& configuration) noexcept
{
    return HdrPathRequested(configuration) || configuration.value.hostedHdrRequested;
}

[[nodiscard]] std::string FormatBytes(const fo4hdr::game::direct_call_patch::SiteMismatch& mismatch)
{
    std::string text;
    for (std::size_t index = 0; index < mismatch.observedSize; ++index)
        text += std::format("{}{:02X}", index ? " " : "", mismatch.observed[index]);
    return text;
}

// Names the first rejected native site, where one was recorded, and whose code is there instead.
void WarnMissingBoundary(
    std::string_view boundary, const fo4hdr::game::direct_call_patch::SiteMismatch& mismatch)
{
    std::string cause;
    if (mismatch.id != 0) cause = std::format(" address_library_id={}", mismatch.id);
    else if (mismatch.recorded)
        cause = std::format(" site_rva=0x{:X}",
            mismatch.address - reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr)));
    if (mismatch.function != 0)
        cause += " held_by=" + fo4hdr::ModuleOffsetName(reinterpret_cast<const void*>(mismatch.function));
    else if (mismatch.observedSize != 0) cause += std::format(" observed_bytes=\"{}\"", FormatBytes(mismatch));
    REX::WARN("{} boundary installed=false{}", boundary, cause);
}

// Lists the installed boundaries on one line. One that the session needs and did not get has a
// warning of its own; one that it does not need is left out.
class BoundaryReport
{
public:
    bool Add(std::string_view boundary, bool requested, bool installed) noexcept
    {
        const auto mismatch = fo4hdr::game::direct_call_patch::TakeSiteMismatch();
        try
        {
            if (installed) installed_.append(installed_.empty() ? "" : ", ").append(boundary);
            else if (requested) WarnMissingBoundary(boundary, mismatch);
        }
        catch (...)
        {
            ::OutputDebugStringA("FO4Isotope: boundary status logging failed.\n");
        }
        return installed;
    }

    void Write() const { REX::INFO("native boundaries installed: {}", installed_); }

private:
    std::string installed_;
};

// Only the motion blur of 1.10.163 changes nothing in the picture, so the newer versions log no boundary for theirs.
void InitializeIdlePasses(BoundaryReport& report, bool requested) noexcept
{
    (void)report.Add("idle distance blur", requested, fo4hdr::game::InitializeIdleDistanceBlur(requested));
    if (fo4hdr::IsOriginalRuntime())
        (void)report.Add("idle motion blur", requested, fo4hdr::game::InitializeIdleMotionBlur(requested));
}

void InitializeObserverBoundaries(bool observerActive,
    bool graphicsActive, const fo4hdr::PluginConfigurationResult& diagnosticsConfiguration,
    const F4seServices& services)
{
    // Each of these has said why it is not.
    if (!observerActive || !graphicsActive) return;

    (void)fo4hdr::game::direct_call_patch::TakeSiteMismatch();
    BoundaryReport report;
    const bool lutRequested = LutObservationRequested(diagnosticsConfiguration);
    const bool sharedUiRequested = ProductionRequested(diagnosticsConfiguration);
    const bool nativeLut = report.Add("native LUT observation", lutRequested,
        fo4hdr::game::InitializeNativeLutObserver(lutRequested));
    using fo4hdr::NativeImageSpacePass;
    using fo4hdr::game::NativeImageSpacePassInstalled;
    (void)report.Add("native image-space pass", nativeLut, NativeImageSpacePassInstalled(NativeImageSpacePass::lut));
    (void)report.Add("native temporal pass", nativeLut,
        NativeImageSpacePassInstalled(NativeImageSpacePass::temporalAa));
    (void)report.Add("native depth-of-field pass", nativeLut,
        NativeImageSpacePassInstalled(NativeImageSpacePass::distantBlur));
    (void)report.Add("native FXAA pass", nativeLut, NativeImageSpacePassInstalled(NativeImageSpacePass::fxaa));
    (void)report.Add("light effects", lutRequested, fo4hdr::game::InitializeLightEffects(lutRequested));
    (void)report.Add("effect distance", lutRequested, fo4hdr::game::InitializeEffectDistance(lutRequested));
    const bool skyColors = report.Add("sky colors", lutRequested, fo4hdr::game::InitializeSkyColors(lutRequested));
    // The sky's update scales it.
    (void)report.Add("sun glow", skyColors, fo4hdr::game::InitializeSunGlow(skyColors));
    (void)report.Add("god rays", lutRequested, fo4hdr::game::InitializeGodRays(lutRequested));
    (void)report.Add("character light", lutRequested, fo4hdr::game::InitializeCharacterLight(lutRequested));
    InitializeIdlePasses(report, lutRequested);
    // The LUT pass reads it, once a frame.
    (void)report.Add("scene observation", nativeLut, fo4hdr::game::InitializeSceneObserver(nativeLut));
    fo4hdr::EnableImageSpaceCopyCounts(
        diagnosticsConfiguration.valid && diagnosticsConfiguration.value.developerMode);
    (void)report.Add("ImageSpace provenance", nativeLut,
        fo4hdr::game::InitializeImageSpaceObserver(
            nativeLut, services.trampoline, services.pluginHandle));
    const bool armorRequested = sharedUiRequested ||
        (diagnosticsConfiguration.valid && diagnosticsConfiguration.value.developerMode &&
            diagnosticsConfiguration.value.traceRenderPipeline);
    (void)report.Add("armor UI composition", armorRequested,
        fo4hdr::game::InitializeArmorUiObserver(armorRequested, services.trampoline, services.pluginHandle));
    (void)report.Add("native pause resource allocation", sharedUiRequested,
        fo4hdr::game::InitializeNativeUiResources(
            sharedUiRequested, services.trampoline, services.pluginHandle));
    (void)report.Add("native screen-space UI", sharedUiRequested,
        fo4hdr::game::InitializeScreenUiObserver(
            sharedUiRequested, services.trampoline, services.pluginHandle));
    const bool clearRequested = SceneClearRequested(diagnosticsConfiguration);
    (void)report.Add("deferred scene composite", clearRequested,
        fo4hdr::game::InitializeSceneCompositeObserver(
            clearRequested, services.trampoline, services.pluginHandle));
    report.Write();
}

enum class StartupStage : std::uint8_t
{
    preload,
    load
};

[[nodiscard]] constexpr std::string_view ToString(StartupStage stage) noexcept
{
    return stage == StartupStage::preload ? "preload" : "load";
}

enum class StartupState : std::uint8_t
{
    notStarted,
    preparing,
    rejected,
    prepared
};

struct PreparedStartup
{
    std::optional<std::filesystem::path> executable;
    fo4hdr::PluginConfigurationResult configuration;
    bool graphicsActive{};
};

std::atomic<StartupState> g_startupState{StartupState::notStarted};
PreparedStartup g_startup;

[[nodiscard]] bool StartupPrepared() noexcept
{
    return g_startupState.load(std::memory_order_acquire) == StartupState::prepared;
}

void ReportInactiveRenderer()
{
    const auto graphics = fo4hdr::ReadGraphicsObservation();
    if (graphics.enbDetected)
        REX::WARN("renderer active=false reason=enb-detected hint=remove-enb-to-use-isotope");
    else if (graphics.requested)
        REX::WARN("renderer active=false reason={}", fo4hdr::GraphicsObservationFailureName(graphics.failure));
    else REX::INFO("renderer active=false reason=hdr-and-sdr-off");
}

// Worker threads and the IAT hook outlive every later failure, so each step
// after admission contains its own errors and the plugin stays loaded.
void PrepareAdmittedStartup(StartupStage stage) noexcept
{
    try
    {
        // OG's F4SE calls Load from its own DllMain, under the loader lock.
        const bool outsideDllMain = stage == StartupStage::preload;
        g_startup.executable = ExecutablePath();
        g_startup.configuration = LoadDiagnosticsConfiguration(
            g_startup.executable, outsideDllMain);
        UseFallbackConfiguration(g_startup.configuration);
        ApplyHostAvailability(g_startup.configuration, g_startup.executable);
        // Non-Debug builds log per-item lifecycle detail only in developer mode.
        if (g_startup.configuration.valid && g_startup.configuration.value.developerMode)
        {
            spdlog::set_level(spdlog::level::debug);
            spdlog::flush_on(spdlog::level::debug);
        }
        ReportConfiguration(g_startup.configuration);
        g_startup.graphicsActive = fo4hdr::InitializeGraphicsObservation(g_startup.configuration.value,
            outsideDllMain, {.info = &WriteGraphicsDiagnostic, .warning = &WriteGraphicsWarning});
        if (!g_startup.graphicsActive) ReportInactiveRenderer();
    }
    catch (const std::exception& error)
    {
        ReportStartupException(&error, true);
    }
    catch (...)
    {
        ReportStartupException(nullptr, true);
    }
}

// The first F4SE entry point admits the runtime and installs the D3D11 import:
// Preload on NG/AE, so later Load-stage interposers chain above it; Load on OG.
// Hosted presentation prepares here and installs the import at post-load.
// Rejection precedes every side effect, so that caller may still fail and unload.
[[nodiscard]] const PreparedStartup* PrepareStartup(
    const F4SE::QueryInterface* a_f4se, StartupStage stage)
{
    auto expected = StartupState::notStarted;
    if (!g_startupState.compare_exchange_strong(expected, StartupState::preparing,
            std::memory_order_acq_rel))
    {
        return expected == StartupState::prepared ? &g_startup : nullptr;
    }
    InitializeProjectLogging();
    // CommonLib ends the game on an executable it does not support, so its version comes first.
    REX::INFO("startup stage={} executable={} f4se={}", ToString(stage), a_f4se->RuntimeVersion().string(),
        Version3(a_f4se->F4SEVersion()));
    if (!SelectRuntime(a_f4se))
    {
        g_startupState.store(StartupState::rejected, std::memory_order_release);
        return nullptr;
    }
    PrepareAdmittedStartup(stage);
    g_startupState.store(StartupState::prepared, std::memory_order_release);
    return &g_startup;
}

// Hosted presentation installs the D3D11 import once, above every Load-stage
// interposer, so Community Shaders' device reaches it.
void InstallHostedGraphicsImport(std::string_view stage) noexcept
{
    static std::atomic<bool> attempted{};
    const auto deferred =
        g_startup.graphicsActive && g_startup.configuration.value.hostedPresentation;
    if (!deferred || attempted.exchange(true, std::memory_order_acq_rel)) return;
    const auto installed = fo4hdr::InstallDeferredGraphicsImport();
    try
    {
        if (installed) REX::INFO("graphics import hosted=true stage={} installed=true", stage);
        else REX::WARN("graphics import hosted=true stage={} installed=false reason={}", stage,
            fo4hdr::GraphicsObservationFailureName(fo4hdr::ReadGraphicsObservation().failure));
    }
    catch (...)
    {
        ::OutputDebugStringA("FO4Isotope: hosted import status logging failed.\n");
    }
}

// F4SE's first message is post-load, sent after every plugin's Load.
void ObserveLifecycleGraphics(const fo4hdr::GameHdrSnapshot& snapshot, bool checkpoint) noexcept
{
    InstallHostedGraphicsImport("post-load");
    ReportLifecycleGraphics(snapshot, checkpoint);
}

[[nodiscard]] bool LoadPluginImpl(const F4SE::LoadInterface* a_f4se)
{
    if (a_f4se == nullptr) return false;
    const auto* startup = PrepareStartup(a_f4se, StartupStage::load);
    if (startup == nullptr) return false;
    const auto services = QueryF4seServices(a_f4se);
    if (startup->configuration.fileMissing) fo4hdr::game::ReportFirstStart();
    const auto observerActive =
        startup->executable.has_value() &&
        fo4hdr::game::InitializeGameStateObserver(
            services.messaging,
            services.task,
            services.pluginHandle,
            &ObserveLifecycleGraphics);
    // Without the listener no post-load message arrives, so install now.
    if (!observerActive) InstallHostedGraphicsImport("load");
    InitializeObserverBoundaries(
        observerActive, startup->graphicsActive, startup->configuration, services);
    // Listener registration and IAT installation publish process-lifetime
    // callbacks into F4SE/the executable. From admission onward, every
    // operation contains its own failures and load must succeed so F4SE
    // cannot unload code still referenced by those callbacks.
    return true;
}

}  // namespace

F4SE_PLUGIN_PRELOAD(const F4SE::PreLoadInterface* a_f4se) noexcept
{
    // F4SE unloads the plugin on false, which is safe only before admission.
    try
    {
        return a_f4se != nullptr && PrepareStartup(a_f4se, StartupStage::preload) != nullptr;
    }
    catch (const std::exception& error)
    {
        ReportStartupException(&error, StartupPrepared());
        return StartupPrepared();
    }
    catch (...)
    {
        ReportStartupException(nullptr, StartupPrepared());
        return StartupPrepared();
    }
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se) noexcept
{
    auto expectedState = PluginLoadState::notStarted;
    if (!g_pluginLoadState.compare_exchange_strong(expectedState,
            PluginLoadState::initializing,
            std::memory_order_acq_rel))
    {
        return expectedState == PluginLoadState::active;
    }

    try
    {
        const auto loaded = LoadPluginImpl(a_f4se);
        g_pluginLoadState.store(
            loaded ? PluginLoadState::active : PluginLoadState::failed,
            std::memory_order_release);
        return loaded;
    }
    catch (const std::exception& error)
    {
        ReportStartupException(&error, StartupPrepared());
    }
    catch (...)
    {
        ReportStartupException(nullptr, StartupPrepared());
    }
    // An admitted startup has published callbacks, so F4SE must not unload it.
    const auto resident = StartupPrepared();
    g_pluginLoadState.store(
        resident ? PluginLoadState::active : PluginLoadState::failed,
        std::memory_order_release);
    return resident;
}
