// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "OperatorLutWorker.hpp"
#include "OperatorConstants.hpp"
#include <Windows.h>
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>

namespace fo4hdr {

extern PluginConfiguration g_configuration;
extern HdrSettings g_activeSettings;
// The everyday settings and those of Night in full, as last committed.
extern std::array<HdrSettings, 2> g_outdoorSettings;

// Whether an effect is on now, by day or at night. What it needs stays as long, because making programs at dusk
// or dawn would hold up the frame. Going indoors, a loading screen hides that.
template <class IsOn>
[[nodiscard]] bool OnByDayOrNight(const HdrSettings& active, const IsOn& isOn) noexcept
{
    return isOn(active) || std::ranges::any_of(g_outdoorSettings, isOn);
}

// [Precision] Dithering as last committed; the menu changes it live in every mode.
extern bool g_activeDithering;
extern std::uint64_t g_settingsGeneration;
extern std::uint64_t g_desiredSettingsGeneration;
extern std::uint64_t g_lutRequestGeneration;
extern std::uint64_t g_deviceGeneration;
extern bool g_lutPending;
extern OperatorLutBuildRequest g_pendingLutRequest;
extern bool g_liveSettingsError;
extern std::atomic<DWORD> g_currentFrameQualifiedDrawThread;
extern std::atomic<bool> g_currentFrameQualifiedDrawThreadConflict;
extern std::atomic<DWORD> g_observedQualifiedDrawThread;
extern std::atomic<DWORD> g_observedPresentThread;
extern std::atomic<bool> g_liveSettingsThreadCompatible;

bool BuildOperatorSettings(const HdrSettings& values, OperatorConstants& settings) noexcept;
bool BuildOperatorSettings(OperatorConstants& settings) noexcept;
bool RequiresOperatorLut(std::uint32_t mode) noexcept;
// Each target's retained CPU table survives device loss for re-upload.
[[nodiscard]] std::unique_ptr<OperatorLutBuildResult>& RetainedCpuLut(OperatorLutTarget target) noexcept;
// The table target of the selected settings profile.
[[nodiscard]] OperatorLutTarget ActiveOperatorLutTarget() noexcept;

void ObserveQualifiedSettingsDrawThread() noexcept;
bool HdrPathRequested() noexcept;
void InitializeLiveSettings(const PluginConfiguration&) noexcept;
// Everyday settings with those of the scene the active settings hold.
[[nodiscard]] HdrSettings SettingsInActiveScene(const HdrSettings& everyday) noexcept;
// A draft as the window's display shows it: in the active scene, on Auto at the peak that display
// reports, and with both white levels at or under the peak.
[[nodiscard]] HdrSettings RenderedSettings(HdrSettings draft) noexcept;
// Latches SDR mode and selects the live profile it renders.
void SetSdrModeActive(bool active) noexcept;
// The HDR operators have no native curve, so an operator without its retained
// table draws the retained one's until its own table is built, or sigmoid, which
// needs none, while no table is retained.
void DeferUnpreparedHdrOperator() noexcept;
OperatorLutBuildRequest DesiredOperatorLutBuild() noexcept;
// Applies the settings draft; end Present calls it when a commit is requested.
void CommitUiDraft(ID3D11Device*, ID3D11DeviceContext*) noexcept;
void CommitLiveSettingsAtEndPresent(ID3D11Device*, ID3D11DeviceContext*) noexcept;

} // namespace fo4hdr
