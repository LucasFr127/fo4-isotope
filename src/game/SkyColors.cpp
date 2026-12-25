// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SkyColors.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>
#include <REX/W32/KERNEL32.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace {

namespace vtable_slot = fo4hdr::game::vtable_slot;
using fo4hdr::game::detail::Color;
// Of the atmosphere and the clouds alike, which CommonLib only names.
using UpdateSkyObject = void (*)(void* object, RE::Sky* sky, float seconds);

constexpr std::size_t kUpdateSlot{2};
// Among the sky's flags while the game fades from the sky it saved before a door moved the player. The time of the
// fade cannot tell, since every change of rooms runs it too.
constexpr std::uint32_t kFadesFromSavedSky{1U << 23U};
static_assert(sizeof(RE::NiColor) == sizeof(Color));

std::atomic<bool> g_attempted{}, g_installed{};
std::atomic<UpdateSkyObject> g_next{};
const fo4hdr::SkyUpdateProfile* g_profile{};
// Whether the game has updated its sky since the last picture.
std::atomic<bool> g_updated{};
// Only the game's update of the sky and, while there is none, the thread that draws touch these.
fo4hdr::game::detail::SkyColors g_colors;
fo4hdr::SkyChanges g_applied;

[[nodiscard]] bool LightsScene(const RE::Sky& sky) noexcept { return sky.mode == RE::Sky::Mode::kFull; }

[[nodiscard]] bool Visible(const RE::Sky& sky) noexcept
{
    return LightsScene(sky) || sky.mode == RE::Sky::Mode::kSkyDomeOnly;
}

[[nodiscard]] std::span<Color> CloudColors(const RE::Sky& sky) noexcept
{
    auto* const clouds = reinterpret_cast<std::byte*>(sky.clouds);
    if (!clouds) return {};
    std::uint16_t layers{};
    std::memcpy(&layers, clouds + g_profile->cloudCountOffset, sizeof(layers));
    return {reinterpret_cast<Color*>(clouds + g_profile->cloudColorsOffset), layers};
}

void ChangeSky(RE::Sky& sky, const fo4hdr::SkyChanges& changes) noexcept
{
    auto* const colors = reinterpret_cast<Color*>(sky.skyColor);
    const auto distance = [&sky](RE::Sky::FogDistance which) -> float& {
        return sky.fogDistances[static_cast<std::size_t>(which)];
    };
    g_colors.Change({.colors = std::span<Color, fo4hdr::game::detail::kSkyColorCount>(colors, std::size(sky.skyColor)),
        .clouds = CloudColors(sky), .fogNear = distance(RE::Sky::FogDistance::kNear),
        .fogFar = &distance(RE::Sky::FogDistance::kFar), .fogPower = &sky.fogPower, .visible = Visible(sky),
        .lightsScene = LightsScene(sky),
        .fogFades = LightsScene(sky) && (sky.flags.underlying() & kFadesFromSavedSky) != 0}, changes);
    g_applied = changes;
}

// The game has just worked out the sky's colors and fog, and nothing has read them yet. The clouds, the moon and
// the water read theirs later.
void UpdateAtmosphereHook(void* atmosphere, RE::Sky* sky, float seconds) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (!next || next == &UpdateAtmosphereHook) return;
    if (sky) ChangeSky(*sky, fo4hdr::ReadSkyChanges());
    g_updated.store(true, std::memory_order_relaxed);
    next(atmosphere, sky, seconds);
}

// Whether the game has left its sky alone since the last frame, and does so now. A loading screen is drawn on another
// thread than the main one, which may be updating the sky meanwhile.
[[nodiscard]] bool SkyPaused() noexcept
{
    const auto* game = RE::Main::GetSingleton();
    const bool mainThread = game && game->threadID == REX::W32::GetCurrentThreadId();
    return mainThread && !g_updated.exchange(false, std::memory_order_relaxed);
}

[[nodiscard]] RE::Sky* CurrentSky() noexcept
{
    const auto* world = RE::TES::GetSingleton();
    auto* const sky = world ? world->sky : nullptr;
    return sky && sky->atmosphere ? sky : nullptr;
}

[[nodiscard]] bool Install(const fo4hdr::SkyUpdateProfile& profile)
{
    const auto update = vtable_slot::Find(REX::FModule::GetExecutingModule(),
        {RE::VTABLE::Atmosphere[0].id(), kUpdateSlot, profile.targetId, profile.targetBytes});
    if (!update.slot) return false;
    g_profile = &profile;
    g_next.store(reinterpret_cast<UpdateSkyObject>(update.function), std::memory_order_release);
    return vtable_slot::Install(update, reinterpret_cast<void*>(&UpdateAtmosphereHook));
}

}  // namespace

namespace fo4hdr::game {

bool InitializeSkyColors(bool requested) noexcept
{
    const auto* runtime = ActiveRuntimeProfile();
    const auto* profile = runtime ? runtime->skyUpdate : nullptr;
    if (!requested || !profile) return false;
    if (g_attempted.exchange(true)) return g_installed;
    try { g_installed = Install(*profile); }
    catch (...) {}
    SetSkyHooked(g_installed);
    return g_installed;
}

void RefreshPausedSky() noexcept
{
    if (!g_installed || !SkyPaused()) return;
    const auto changes = ReadSkyChanges();
    auto* const sky = changes == g_applied ? nullptr : CurrentSky();
    if (!sky) return;
    ChangeSky(*sky, changes);
    // The moon's dark side and the color behind the world's edge follow when the game goes on.
    g_next.load(std::memory_order_acquire)(sky->atmosphere, sky, 0.0F);
    if (Visible(*sky) && sky->clouds)
        (*reinterpret_cast<UpdateSkyObject**>(sky->clouds))[kUpdateSlot](sky->clouds, sky, 0.0F);
}

}  // namespace fo4hdr::game
