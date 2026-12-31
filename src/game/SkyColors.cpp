// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SkyColors.hpp"

#include "AddressLibrary.hpp"
#include "DirectCallPatch.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>
#include <REX/W32/KERNEL32.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>

namespace {

namespace patch = fo4hdr::game::direct_call_patch;
namespace vtable_slot = fo4hdr::game::vtable_slot;
using fo4hdr::game::detail::Color;
using fo4hdr::game::detail::FogShape;
// Of everything in the sky alike. CommonLib has no layout for Atmosphere, so all are taken by address.
using UpdateSkyObject = void (*)(void* object, RE::Sky* sky, float seconds);

constexpr std::size_t kUpdateSlot{2};
static_assert(sizeof(RE::NiColor) == sizeof(Color));
// CommonLib keeps a setting's value private.
constexpr std::size_t kSettingValue{0x8};
static_assert(sizeof(RE::Setting) == 0x18);
// The clouds keep a color for each possible layer and then the opacities.
constexpr std::size_t kCloudColorBytes{fo4hdr::game::detail::kMaximumCloudLayers * sizeof(Color)};

std::atomic<bool> g_attempted{}, g_installed{};
std::atomic<UpdateSkyObject> g_next{};
const fo4hdr::SkyUpdateProfile* g_profile{};
// The game hands it to the shaders for every frame.
float* g_sunGlowPower{};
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

// One value for each layer of clouds, from the table at an offset of theirs.
template <class Value>
[[nodiscard]] std::span<Value> CloudTable(const RE::Sky& sky, std::size_t offset) noexcept
{
    auto* const clouds = reinterpret_cast<std::byte*>(sky.clouds);
    if (!clouds) return {};
    std::uint16_t layers{};
    std::memcpy(&layers, clouds + g_profile->cloudCountOffset, sizeof(layers));
    return {reinterpret_cast<Value*>(clouds + offset), layers};
}

// Where the game keeps its fog.
[[nodiscard]] auto FogPlaces(RE::Sky& sky) noexcept
{
    using enum RE::Sky::FogDistance;
    using Place = fo4hdr::game::detail::FogPlace;
    const auto distance = [&sky](RE::Sky::FogDistance which) {
        return &sky.fogDistances[static_cast<std::size_t>(which)];
    };
    return std::array{Place{&FogShape::start, distance(kNear)}, Place{&FogShape::end, distance(kFar)},
        Place{&FogShape::middle, distance(kHeightMid)}, Place{&FogShape::halfRange, distance(kHeightRange)},
        Place{&FogShape::farMiddle, distance(kFarHeightMid)}, Place{&FogShape::farHalfRange, distance(kFarHeightRange)},
        Place{&FogShape::power, &sky.fogPower}, Place{&FogShape::limit, &sky.fogClamp},
        Place{&FogShape::density, &sky.fogHighDensityScale}};
}

// The level that ground fog counts from. The game finds a world's sea by the same rule.
[[nodiscard]] std::optional<float> Ground() noexcept
{
    const auto* game = RE::TES::GetSingleton();
    const auto* world = game && !game->interiorCell ? game->worldSpace : nullptr;
    if (!world) return std::nullopt;
    while (const auto* parent = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kLand)) world = parent;
    return fo4hdr::game::detail::GroundLevel(world->defaultLandHeight, world->defaultWaterHeight);
}

[[nodiscard]] float EyeHeight() noexcept
{
    const auto* player = RE::PlayerCharacter::GetSingleton();
    return player ? player->GetPositionZ() : 0.0F;
}

[[nodiscard]] float SkyScale() noexcept
{
    const auto* imageSpaces = RE::ImageSpaceManager::GetSingleton();
    return imageSpaces ? imageSpaces->currentEOFData.baseData.hdrData.skyScale : 1.0F;
}

// Has the game hand its sky to the renderer with the changes.
void HandOver(void* atmosphere, RE::Sky& sky, float seconds, const fo4hdr::SkyChanges& changes) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (g_colors.Idle(changes)) return next(atmosphere, &sky, seconds);
    auto* const colors = reinterpret_cast<Color*>(sky.skyColor);
    const bool lightsScene = LightsScene(sky);
    const auto fog = FogPlaces(sky);
    g_applied = changes;
    g_colors.Change(
        {.colors = std::span<Color, fo4hdr::game::detail::kSkyColorCount>(colors, std::size(sky.skyColor)),
            .clouds = CloudTable<Color>(sky, g_profile->cloudColorsOffset),
            .cloudOpacities = CloudTable<float>(sky, g_profile->cloudColorsOffset + kCloudColorBytes), .fog = fog,
            .sunGlowPower = g_sunGlowPower, .scale = SkyScale(), .ground = lightsScene ? Ground() : std::nullopt,
            .eyeHeight = EyeHeight(), .visible = Visible(sky), .lightsScene = lightsScene}, changes,
        [&] { next(atmosphere, &sky, seconds); });
}

// The game has just worked out the sky's colors and fog, and nothing has read them yet.
void UpdateAtmosphereHook(void* atmosphere, RE::Sky* sky, float seconds) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (!next || next == &UpdateAtmosphereHook) return;
    g_updated.store(true, std::memory_order_relaxed);
    if (!sky) return next(atmosphere, sky, seconds);
    HandOver(atmosphere, *sky, seconds, fo4hdr::ReadSkyChanges());
}

// The number of one of the game's settings, or null where another lies, with its address in the startup log.
[[nodiscard]] float* FindGameSetting(std::uint64_t id, std::string_view name)
{
    const auto module = REX::FModule::GetExecutingModule();
    const auto base = module.GetBaseAddress();
    const auto rva = patch::ResolveMapping(fo4hdr::game::AddressLibrary::Entries(), base, id);
    if (rva == 0) return nullptr;
    const auto* const setting = reinterpret_cast<const RE::Setting*>(base + rva);
    if (vtable_slot::InSection(module, ".data", base + rva, sizeof(*setting)) && setting->GetKey() == name)
        return reinterpret_cast<float*>(base + rva + kSettingValue);
    patch::RecordSiteMismatch(base + rva, {});
    return nullptr;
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

// Has what stands in the sky take over its colors, with no time passed.
void UpdateSkyObjects(RE::Sky& sky, std::initializer_list<void*> objects) noexcept
{
    for (void* const object : objects)
        if (object) (*static_cast<UpdateSkyObject**>(object))[kUpdateSlot](object, &sky, 0.0F);
}

// Has a part of the sun take over its color alone. The sun's own update would also put it back in the game's place and
// show its glare again, both of which another mod may have changed.
void TakeColor(const RE::BSGeometry* part, const RE::NiColor& color) noexcept
{
    static const REL::Relocation<const RE::NiRTTI*> skyProperty{RE::Ni_RTTI::BSSkyShaderProperty};
    auto* const property = part ? part->properties[1].get() : nullptr;
    if (property && property->GetRTTI() == skyProperty.get())
        std::memcpy(reinterpret_cast<std::byte*>(property) + g_profile->propertyColorOffset, &color, sizeof(color));
}

void ColorSun(const RE::Sky& sky) noexcept
{
    if (!sky.sun) return;
    TakeColor(sky.sun->sunBase.get(), sky.skyColor[fo4hdr::game::detail::kSun]);
    TakeColor(sky.sun->sunGlare.get(), sky.skyColor[fo4hdr::game::detail::kSunGlare]);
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

bool InitializeSunGlow(bool requested) noexcept
{
    const auto* runtime = ActiveRuntimeProfile();
    const auto* profile = runtime ? runtime->skyUpdate : nullptr;
    if (!requested || !profile) return false;
    try { g_sunGlowPower = FindGameSetting(profile->sunGlowSettingId, "fDirectionalFogPower"); }
    catch (...) {}
    SetSunGlowFound(g_sunGlowPower != nullptr);
    return g_sunGlowPower != nullptr;
}

void RefreshPausedSky() noexcept
{
    if (!g_installed || !SkyPaused()) return;
    const auto changes = ReadSkyChanges();
    auto* const sky = changes == g_applied ? nullptr : CurrentSky();
    if (!sky) return;
    const bool foggedSky = changes.fog.onSky > 0.0F || g_applied.fog.onSky > 0.0F;
    HandOver(sky->atmosphere, *sky, 0.0F, changes);
    if (!Visible(*sky)) return;
    UpdateSkyObjects(*sky, {sky->clouds});
    // Without fog over them only the moon's dark side has changed, which follows when the game goes on, as does the
    // color behind the world's edge.
    if (!foggedSky) return;
    UpdateSkyObjects(*sky, {sky->stars, sky->masser, sky->secunda});
    ColorSun(*sky);
}

}  // namespace fo4hdr::game
