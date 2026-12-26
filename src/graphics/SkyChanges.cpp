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
std::atomic<bool> g_sunGlowFound{};

// The Fog page also has two settings that act elsewhere.
[[nodiscard]] bool SkyHasOwnFog(FogSettings fog) noexcept
{
    fog.mistPercent = FogSettings{}.mistPercent;
    fog.godRaysPercent = FogSettings{}.godRaysPercent;
    return fog == FogSettings{};
}

}  // namespace

SkyChanges ReadSkyChanges() noexcept { return g_changes.load(); }

void SetSkyHooked(bool hooked) noexcept { g_hooked.store(hooked, std::memory_order_release); }

void SetSunGlowFound(bool found) noexcept { g_sunGlowFound.store(found, std::memory_order_release); }

void PublishSkyChanges(const HdrSettings& active) noexcept
{
    const bool shape = SettingsShapePicture();
    g_changes.store(DeriveSkyChanges(shape ? active.sky : SkySettings{}, shape ? active.fog : FogSettings{}));
}

StatusMessage SkyStatus() noexcept
{
    const bool working = g_hooked.load(std::memory_order_acquire) || g_activeSettings.sky == SkySettings{};
    return working ? StatusMessage{} : kSkyMissingStatus;
}

StatusMessage FogStatus() noexcept
{
    const bool working = g_hooked.load(std::memory_order_acquire) || SkyHasOwnFog(g_activeSettings.fog);
    return working ? StatusMessage{} : kFogMissingStatus;
}

StatusMessage SunGlowStatus() noexcept
{
    // Without the hook the page already says that its fog settings do nothing.
    const bool missing = g_hooked.load(std::memory_order_acquire) && !g_sunGlowFound.load(std::memory_order_acquire);
    return missing && g_activeSettings.fog.sunGlowPercent != 100.0 ? kSunGlowMissingStatus : StatusMessage{};
}

}  // namespace fo4hdr
