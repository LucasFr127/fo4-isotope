// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace fo4hdr {

enum class SettingsPersistenceState : std::uint8_t
{
    unavailable,
    idle,
    saving,
    saved,
    failed
};

struct SettingsPersistenceSnapshot
{
    SettingsPersistenceState state{SettingsPersistenceState::unavailable};
    std::uint64_t generation{};
};

struct SettingsAutosaveFrame
{
    std::uint64_t now{};
    bool rendererReady{}, windowOpen{};
};

class SettingsAutosave
{
public:
    void Initialize(const HdrSettingsProfiles& settings,
        const HdrInterfaceSettings& interfaceSettings) noexcept;
    void Update(const HdrSettingsProfiles& settings, const HdrInterfaceSettings& interfaceSettings,
        const SettingsAutosaveFrame& frame) noexcept;
    [[nodiscard]] bool Dirty(const HdrSettingsProfiles& settings,
        const HdrInterfaceSettings& interfaceSettings) const noexcept;
    [[nodiscard]] bool RequestFailed() const noexcept { return requestFailed_; }

private:
    void Acknowledge(const SettingsPersistenceSnapshot& persistence) noexcept;
    void ScheduleRetry(std::uint64_t now) noexcept;
    [[nodiscard]] bool Ready(const SettingsPersistenceSnapshot& persistence,
        const SettingsAutosaveFrame& frame) const noexcept;
    HdrSettingsProfiles persistedSettings_{}, observedSettings_{}, requestedSettings_{};
    HdrInterfaceSettings persistedInterface_{}, observedInterface_{}, requestedInterface_{};
    std::uint64_t changedAt_{}, retryAt_{}, retryDelay_{}, requestGeneration_{};
    bool requestFailed_{};
};

// Replaces the INI behind iniPath with text through a sibling temporary file.
[[nodiscard]] bool WriteSettingsFile(
    const std::filesystem::path& iniPath, std::string_view text) noexcept;
// Writes text beside the INI behind iniPath, under its name with .bak appended, unless
// that file exists.
[[nodiscard]] bool WriteSettingsBackup(
    const std::filesystem::path& iniPath, std::string_view text) noexcept;
[[nodiscard]] bool InitializeSettingsPersistence(
    const std::filesystem::path& iniPath) noexcept;
struct SettingsSaveRequest
{
    // Zero when the save was not queued.
    std::uint64_t generation{};
    // Only the worker's brief hold of the request was in the way; a later frame retries.
    bool busy{};
};

[[nodiscard]] SettingsSaveRequest RequestHdrSettingsSave(
    const HdrSettingsProfiles& settings,
    const HdrInterfaceSettings& interfaceSettings) noexcept;
[[nodiscard]] SettingsPersistenceSnapshot
ReadSettingsPersistenceSnapshot() noexcept;

}  // namespace fo4hdr
