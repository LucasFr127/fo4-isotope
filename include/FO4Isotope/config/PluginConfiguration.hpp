// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr {

struct PluginConfiguration : HdrSettings
{
    PluginConfiguration() noexcept
    {
        // Default construction must remain a neutral, non-production request.
        exposureEv = 0.0;
        weatherGradeResponse.enabled = false;
    }

    bool enabled{};
    // The parser requests SDR mode by default; default construction stays inert.
    bool sdrEnabled{};
    // Community Shaders creates the device and presents; no HDR chain is requested.
    bool hostedPresentation{};
    // HdrEnabled under hosted presentation: HDR through the host when it reports HDR.
    bool hostedHdrRequested{};
    // HostedPresentation=1 found no installed plugin that can host, so this session
    // runs as if it were 0; interfaceSettings keeps the saved 1.
    bool hostedPresentationIgnored{};
    HdrSettings sdrSettings{DefaultSdrSettings()};
    SceneSettings scenes{};
    bool productionRequested{};
    // Latched with scene promotion when a device generation is published.
    RenderPrecision renderPrecision{RenderPrecision::high};
    double sceneExposureMultiplier{1.0};
    HdrInterfaceSettings interfaceSettings{};
    bool developerMode{};
    bool traceRenderPipeline{};
    bool measurePerformance{};
    // Numerical/display reference validation is independent of production HDR.
    bool developerHdr10Reference{};
    bool forceHdrSwapChainFailure{};
    // Startup took FallbackPluginConfiguration because the INI was unreadable.
    bool configurationDefaults{};
    bool operator==(const PluginConfiguration&) const = default;
};

// Neutral SDR-only settings for an INI that exists but cannot be read, so the
// settings menu can still open and name the problem. HDR, diagnostics and
// saving stay off.
[[nodiscard]] PluginConfiguration FallbackPluginConfiguration() noexcept;

enum class PluginConfigurationError
{
    none,
    fileUnavailable
};

// How the load pass changed one INI entry. A defaulted key had text that does not
// parse; an updated one held a default an earlier release wrote and takes today's.
enum class ConfigurationRepairKind : std::uint8_t
{
    renamed,
    defaulted,
    clamped,
    dropped,
    updated
};

struct ConfigurationRepair
{
    ConfigurationRepairKind kind{};
    std::string section;
    std::string key;
    // The entry's text before the repair.
    std::string text;
};

inline constexpr std::size_t kMaximumListedConfigurationRepairs{32};

struct ConfigurationRepairs
{
    // Indexed by ConfigurationRepairKind; complete even when entries is full.
    std::array<std::uint32_t, 5> counts{};
    std::vector<ConfigurationRepair> entries;
};

struct PluginConfigurationResult
{
    // The configuration in effect: diagnostics without DeveloperMode are off.
    PluginConfiguration value{};
    // Every key as resolved from the file, which the render writes back.
    PluginConfiguration stored{};
    PluginConfigurationError error{
        PluginConfigurationError::fileUnavailable};
    bool valid{};
    // The canonical INI text of stored.
    std::string text;
    // The text that was read, when the load updated defaults an earlier release wrote;
    // otherwise empty.
    std::string previousText;
    ConfigurationRepairs repairs;
    bool fileMissing{};
    // The file is missing or its bytes differ from text.
    bool rewriteNeeded{};
};

// Resolves every key from INI text: unknown entries are dropped, former names
// renamed, invalid values defaulted and out-of-range numbers clamped. In a file an
// earlier release wrote in full, defaults it wrote that have changed since are updated.
[[nodiscard]] PluginConfigurationResult
ParsePluginConfiguration(std::string_view text) noexcept;
// A missing file reads as empty; an unreadable one returns an invalid result.
[[nodiscard]] PluginConfigurationResult
LoadPluginConfiguration(
    const std::filesystem::path& path) noexcept;
// Without a plugin that can host it, hosted presentation could only give SDR
// mode, so the session takes HostedPresentation=0's path. stored and text keep 1.
void IgnoreHostedPresentation(PluginConfigurationResult& configuration) noexcept;
// A file generated this launch starts with HdrEnabled=0 when Windows reported HDR
// off on every display; an existing file keeps its value. Returns whether HDR was
// turned off; a failed render keeps the default.
bool ApplyWindowsHdrToGeneratedFile(
    PluginConfigurationResult& configuration, bool windowsHdrOff) noexcept;
// The canonical INI text for stored values: the keys whose values differ from their
// defaults, or every key with everyKey; throws on allocation failure.
[[nodiscard]] std::string RenderPluginConfiguration(
    const PluginConfiguration& stored, bool everyKey = false);
// Whether this text of Upscaling Custom's own INI turns its frame generation on.
[[nodiscard]] bool UpscalingCustomGeneratesFrames(std::string_view text) noexcept;
[[nodiscard]] std::string_view ToString(
    ProductionToneMapperAlgorithm algorithm) noexcept;
[[nodiscard]] std::string_view ToString(
    ColorGradingMethod method) noexcept;
[[nodiscard]] std::string_view ToString(
    ColorGradingCurve curve) noexcept;
[[nodiscard]] std::string_view ToString(SaturationMethod method) noexcept;
[[nodiscard]] std::string_view ToString(AgxLook look) noexcept;
[[nodiscard]] std::string_view ToString(OpenDrtLook look) noexcept;
[[nodiscard]] std::string_view ToString(SigmoidLook look) noexcept;
[[nodiscard]] std::string_view ToString(FlimLook look) noexcept;
[[nodiscard]] std::string_view ToString(SigmoidChannelMode mode) noexcept;
[[nodiscard]] std::string_view ToString(
    RenderPrecision precision) noexcept;
[[nodiscard]] std::string_view ToString(
    PluginConfigurationError error) noexcept;
[[nodiscard]] std::string_view ToString(
    ConfigurationRepairKind kind) noexcept;

}  // namespace fo4hdr
