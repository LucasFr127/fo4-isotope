// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GameLightGains.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "LiveSettings.hpp"
#include "OperatorConstants.hpp"
#include "passes/CharacterLightPass.hpp"
#include "resources/NeonLightResources.hpp"
#include "resources/NeonTubeResources.hpp"
#include "resources/ReplacementShaders.hpp"

#include <array>
#include <atomic>

namespace fo4hdr {
namespace {

std::atomic<float> g_effectGain{1.0F};
std::atomic<float> g_rimGain{1.0F};
std::atomic<float> g_fillGain{};
std::atomic<float> g_mistGain{1.0F};
std::atomic<float> g_godRaysGain{1.0F};
std::atomic<bool> g_behindMenus{};
std::atomic<bool> g_neonPlaces{};
std::atomic<bool> g_effectsHooked{};
std::atomic<bool> g_godRaysHooked{};
std::atomic<CharacterLightState> g_characterLight{};
std::atomic<std::array<float, 2>> g_characterLightStrengths{};

[[nodiscard]] StatusMessage CharacterLightNote(CharacterLightState state, const LightingSettings& lighting) noexcept
{
    const bool strengths = lighting.rimLightPercent != 100.0 || lighting.fillLightPercent != 0.0;
    // The fade works on what the light's draw reads, without the game layer.
    if (state == CharacterLightState::missing) return strengths ? kCharacterLightMissingStatus : StatusMessage{};
    const bool unlit = state == CharacterLightState::switchedOff && (strengths || lighting.characterLightFades);
    return unlit ? kCharacterLightOffStatus : StatusMessage{};
}

// The picture that the game keeps for a menu may have the light of neon in it already.
[[nodiscard]] bool NeedsSceneBehindMenus(const HdrSettings& active) noexcept
{
    const bool kept = g_neonLight.keptPercent == active.lighting.neonSurfaceLightPercent;
    return (SurfaceControls(active) & ~(kept ? kSurfaceNeonLight : 0U)) != 0U;
}

}  // namespace

GameLightGains ReadGameLightGains() noexcept
{
    return {g_effectGain.load(std::memory_order_relaxed), g_rimGain.load(std::memory_order_relaxed),
        g_fillGain.load(std::memory_order_relaxed), g_mistGain.load(std::memory_order_relaxed),
        g_godRaysGain.load(std::memory_order_relaxed), g_behindMenus.load(std::memory_order_relaxed),
        g_neonTubesActive.load(std::memory_order_relaxed), g_neonPlaces.load(std::memory_order_relaxed)};
}

void SetLightEffectsHooked(bool hooked) noexcept
{
    g_effectsHooked.store(hooked, std::memory_order_release);
}

void SetGodRaysHooked(bool hooked) noexcept
{
    g_godRaysHooked.store(hooked, std::memory_order_release);
}

void SetCharacterLightState(CharacterLightState state) noexcept
{
    g_characterLight.store(state, std::memory_order_release);
}

void SetCharacterLightStrengths(const std::array<float, 2>& strengths) noexcept
{
    g_characterLightStrengths.store(strengths, std::memory_order_relaxed);
}

std::array<float, 2> ReadCharacterLightStrengths() noexcept
{
    return g_characterLightStrengths.load(std::memory_order_relaxed);
}

void PublishGameLightGains(const HdrSettings& active) noexcept
{
    const auto lighting = SettingsShapePicture() ? active.lighting : LightingSettings{};
    const auto character = CharacterLightSettles(lighting) ? lighting : LightingSettings{};
    const auto fog = SettingsShapePicture() ? active.fog : FogSettings{};
    g_effectGain.store(static_cast<float>(lighting.lightEffectsPercent / 100.0), std::memory_order_relaxed);
    g_rimGain.store(static_cast<float>(character.rimLightPercent / 100.0), std::memory_order_relaxed);
    g_fillGain.store(static_cast<float>(character.fillLightPercent / 100.0), std::memory_order_relaxed);
    g_mistGain.store(static_cast<float>(fog.mistPercent / 100.0), std::memory_order_relaxed);
    g_godRaysGain.store(static_cast<float>(fog.godRaysPercent / 100.0), std::memory_order_relaxed);
    g_behindMenus.store(SettingsShapePicture() && NeedsSceneBehindMenus(active), std::memory_order_relaxed);
    g_neonPlaces.store(lighting.neonSurfaceLightPercent > 0.0, std::memory_order_relaxed);
}

StatusMessage LightEffectsStatus() noexcept
{
    const auto& lighting = g_activeSettings.lighting;
    // Without this hook nothing tells neon from other effects.
    const bool working = g_effectsHooked.load(std::memory_order_acquire) ||
        (lighting.lightEffectsPercent == 100.0 && lighting.neonBrightnessPercent == 100.0);
    return working ? StatusMessage{} : kLightEffectsMissingStatus;
}

StatusMessage CharacterLightStatus() noexcept
{
    return CharacterLightNote(g_characterLight.load(std::memory_order_acquire), g_activeSettings.lighting);
}

StatusMessage MistStatus() noexcept
{
    const bool working = g_effectsHooked.load(std::memory_order_acquire) || g_activeSettings.fog.mistPercent == 100.0;
    return working ? StatusMessage{} : kMistMissingStatus;
}

StatusMessage GodRaysStatus() noexcept
{
    const bool working =
        g_godRaysHooked.load(std::memory_order_acquire) || g_activeSettings.fog.godRaysPercent == 100.0;
    return working ? StatusMessage{} : kGodRaysMissingStatus;
}

}  // namespace fo4hdr
