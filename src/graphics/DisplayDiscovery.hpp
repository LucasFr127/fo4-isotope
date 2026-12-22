// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <dxgi1_6.h>
#include <array>
#include <optional>

namespace fo4hdr {

struct DisplayCapabilities
{
    bool known{};
    DXGI_OUTPUT_DESC1 description{};
    std::array<wchar_t, 128> monitorDevicePath{};
    std::array<wchar_t, 64> friendlyName{};
    float sdrWhiteNits{};
};

[[nodiscard]] bool RefreshDisplayCapabilities(HWND window) noexcept;
[[nodiscard]] bool ReferenceDisplayStillEligible() noexcept;
[[nodiscard]] const DisplayCapabilities& CurrentDisplayCapabilities() noexcept;
// The peak Auto Peak Brightness uses on the window's HDR10 display, none without a usable
// report. A minimized window or a failed read names no display and keeps the last one's.
[[nodiscard]] std::optional<double> UsableReportedPeakNits() noexcept;
void InvalidateDisplayCapabilities() noexcept;
void ResetDisplayDiscovery() noexcept;
[[nodiscard]] HMONITOR ActiveDisplayMonitor() noexcept;
[[nodiscard]] int ActiveDisplayHdrState() noexcept;
void PublishActiveDisplay(HMONITOR monitor, int hdrState) noexcept;
// Test seam: a non-null profile replaces monitor discovery until cleared with nullptr.
// The caller owns the profile; production never installs one.
void OverrideDisplayCapabilities(const DisplayCapabilities* capabilities) noexcept;

}  // namespace fo4hdr