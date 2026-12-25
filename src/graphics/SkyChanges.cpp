// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SkyChanges.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "LiveSettings.hpp"
#include "resources/ReplacementShaders.hpp"

#include <atomic>

namespace fo4hdr {
namespace {

// As one piece: half of an old matrix with half of a new one would tint the sky.
std::atomic<SkyChanges> g_changes{};
std::atomic<bool> g_hooked{};

}  // namespace

SkyChanges ReadSkyChanges() noexcept { return g_changes.load(); }

void SetSkyHooked(bool hooked) noexcept { g_hooked.store(hooked, std::memory_order_release); }

void PublishSkyChanges(const HdrSettings& active) noexcept
{
    g_changes.store(DeriveSkyChanges(SettingsShapePicture() ? active.sky : SkySettings{}));
}

StatusMessage SkyStatus() noexcept
{
    const bool working = g_hooked.load(std::memory_order_acquire) || g_activeSettings.sky == SkySettings{};
    return working ? StatusMessage{} : kSkyMissingStatus;
}

}  // namespace fo4hdr
