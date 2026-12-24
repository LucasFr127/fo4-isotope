// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GameLightGains.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "LiveSettings.hpp"
#include "resources/ReplacementShaders.hpp"

#include <atomic>

namespace fo4hdr {
namespace {

std::atomic<float> g_effectGain{1.0F};
std::atomic<float> g_characterGain{1.0F};
std::atomic<bool> g_effectsHooked{};
std::atomic<bool> g_characterLightFound{};

}  // namespace

GameLightGains ReadGameLightGains() noexcept
{
    return {g_effectGain.load(std::memory_order_relaxed), g_characterGain.load(std::memory_order_relaxed)};
}

void SetLightEffectsHooked(bool hooked) noexcept
{
    g_effectsHooked.store(hooked, std::memory_order_release);
}

void SetCharacterLightFound() noexcept { g_characterLightFound.store(true, std::memory_order_release); }

void PublishGameLightGains(const HdrSettings& active) noexcept
{
    const auto lighting = SettingsShapePicture() ? active.lighting : LightingSettings{};
    g_effectGain.store(static_cast<float>(lighting.lightEffectsPercent / 100.0), std::memory_order_relaxed);
    g_characterGain.store(static_cast<float>(lighting.characterLightPercent / 100.0), std::memory_order_relaxed);
}

StatusMessage LightEffectsStatus() noexcept
{
    const bool working = g_effectsHooked.load(std::memory_order_acquire) ||
        g_activeSettings.lighting.lightEffectsPercent == 100.0;
    return working ? StatusMessage{} : kLightEffectsMissingStatus;
}

StatusMessage CharacterLightStatus() noexcept
{
    const bool working = g_characterLightFound.load(std::memory_order_acquire) ||
        g_activeSettings.lighting.characterLightPercent == 100.0;
    return working ? StatusMessage{} : kCharacterLightMissingStatus;
}

}  // namespace fo4hdr
