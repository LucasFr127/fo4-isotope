// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "DrawObservation.hpp"
#include <FO4Isotope/graphics/HdrRenderer.hpp>
#include <FO4Isotope/output/NativeLutObservation.hpp>
#include <FO4Isotope/output/WeatherGradeResponse.hpp>
#include <FO4Isotope/ui/SettingsMenu.hpp>
#include <array>
#include <cstdint>

namespace fo4hdr {

extern std::array<LutSnapshot, 4> g_lutInspectorLuts;
extern std::array<ImageSpaceIdentity, 4> g_lutInspectorImageSpaces;
extern std::uint32_t g_lutInspectorImageSpaceSlots;
extern StatusMessage g_lutInspectorImageSpaceStatus;
extern std::uint64_t g_lutInspectorFrame;
extern std::uint32_t g_lutInspectorValidatedSlots;
// A warning about the last LUT draw, which the menu shows as Unavailable; empty otherwise.
extern StatusMessage g_lutInspectorStatus;
extern std::array<std::uint32_t, 4> g_lutInspectorReferencingContexts;
extern std::array<ResolvedLutGrade, 4> g_lutInspectorResolved;
extern std::uint32_t g_lutInspectorAutomaticSlots;
extern std::array<const char*, 4> g_lutInspectorFallbackReasons;
extern bool g_lutInspectorGradingBypassed;
// The draw used a response held from the last verified draw.
extern bool g_lutInspectorHeld;

ID3D11Buffer* PrepareLutProfileDraw(ID3D11DeviceContext*, const DrawObservation&, ID3D11Buffer*) noexcept;
void MarkWeatherResponseBypassed() noexcept;
void RefreshWeatherGradeResponses() noexcept;
// DeveloperMode only: why and how often the automatic response stopped applying.
void ReportWeatherResponseDrops(GraphicsDiagnosticSink sink);
StatusMessage NativeLutObserverMessage() noexcept;
// The status before any ImageSpace blend is recognized.
inline constexpr StatusMessage kImageSpaceWaitingStatus{"Waiting for a recognized ImageSpace blend."};

} // namespace fo4hdr
