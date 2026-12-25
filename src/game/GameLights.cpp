// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GameLights.hpp"

#include "AddressLibrary.hpp"
#include "DirectCallPatch.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>

#include <atomic>
#include <cstddef>
#include <cstring>

namespace {

namespace patch = fo4hdr::game::direct_call_patch;
namespace vtable_slot = fo4hdr::game::vtable_slot;
using Material = RE::BSEffectShaderMaterial;
using ShaderState = RE::BSShaderManager::State;
using SetupMaterial = void (*)(RE::BSEffectShader*, const RE::BSShaderMaterial*);

// BSShader::SetupMaterial.
constexpr std::size_t kSetupMaterialSlot{4};
// CommonLib keeps these of State's members private: whether the game draws the character light, and that
// light's strengths, the rim's and then the fill's.
constexpr std::size_t kCharacterLightEnabled{0x60};
constexpr std::size_t kCharacterLightParams{0x3D0};
// What the game starts the rim's strength with. The fill starts at 0, so its setting counts in this.
constexpr float kOwnRimStrength{0.02F};
static_assert(sizeof(ShaderState) == 0x3F0);

std::atomic<bool> g_effectsAttempted{}, g_effectsInstalled{};
std::atomic<SetupMaterial> g_next{};
std::size_t g_techniqueOffset{};
const ShaderState* g_state{};

std::atomic<std::byte*> g_characterLightState{};
fo4hdr::game::detail::ChangedValue g_rim{}, g_fill{};

// Menus draw their items, and power armor its Pip-Boy, with the same shader over a finished picture.
[[nodiscard]] bool DrawsWorld() noexcept
{
    return g_state->GetSceneGraph() == RE::BSShaderManager::eSceneGraphEnum::kWorld;
}

[[nodiscard]] std::uint32_t Technique(const RE::BSEffectShader* shader) noexcept
{
    std::uint32_t technique{};
    std::memcpy(&technique, reinterpret_cast<const std::byte*>(shader) + g_techniqueOffset, sizeof(technique));
    return technique;
}

void SetupMaterialHook(RE::BSEffectShader* shader, const RE::BSShaderMaterial* material) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (!next || next == &SetupMaterialHook) return;
    const float gain = fo4hdr::ReadGameLightGains().effects;
    const auto technique = gain == 1.0F ? 0U : Technique(shader);
    if (!fo4hdr::game::detail::GivesLight(technique) || !DrawsWorld()) return next(shader, material);

    // Other threads may be reading the material, so the game gets a changed copy. It keeps no pointer to it.
    alignas(Material) std::array<std::byte, sizeof(Material)> bytes;
    std::memcpy(bytes.data(), material, bytes.size());
    auto& copy = *reinterpret_cast<Material*>(bytes.data());
    copy.baseColorScale = fo4hdr::game::detail::LightEffectScale(technique,
        {{copy.baseColor.r, copy.baseColor.g, copy.baseColor.b}, copy.baseColorScale}, gain);
    next(shader, &copy);
}

// The place in the game if it qualified, otherwise null, with its address in the startup log.
template <class Place>
[[nodiscard]] Place* Qualified(Place* place, bool qualifies) noexcept
{
    if (!qualifies) patch::RecordSiteMismatch(reinterpret_cast<std::uintptr_t>(place), {});
    return qualifies ? place : nullptr;
}

// The shader manager's state, or null when it lies outside the game's data.
[[nodiscard]] ShaderState* FindShaderState(const REX::FModule& module)
{
    auto* const state = ShaderState::GetSingleton();
    return Qualified(state,
        vtable_slot::InSection(module, ".data", reinterpret_cast<std::uintptr_t>(state), sizeof(*state)));
}

// The function SetupMaterial's slot must hold, or null. Its first instructions read the technique, so they
// prove the offset the hook takes it from.
[[nodiscard]] void* FindSetupMaterial(const REX::FModule& module, const fo4hdr::EffectMaterialProfile& profile)
{
    const auto base = module.GetBaseAddress();
    const auto rva = patch::ResolveMapping(fo4hdr::game::AddressLibrary::Entries(), base, profile.targetId);
    if (rva == 0) return nullptr;
    return Qualified(reinterpret_cast<void*>(base + rva), vtable_slot::IsGameCode(module, base + rva) &&
        patch::MatchesNativeCode(base + rva, profile.targetBytes, vtable_slot::Read));
}

[[nodiscard]] void** FindSetupMaterialSlot(const REX::FModule& module)
{
    const auto base = module.GetBaseAddress();
    const auto rva = patch::ResolveMapping(
        fo4hdr::game::AddressLibrary::Entries(), base, RE::VTABLE::BSEffectShader[0].id());
    if (rva == 0) return nullptr;
    const auto slot = base + rva + kSetupMaterialSlot * sizeof(void*);
    return Qualified(reinterpret_cast<void**>(slot), vtable_slot::InSection(module, ".rdata", slot, sizeof(void*)));
}

[[nodiscard]] bool SlotHolds(void** slot, void* expected)
{
    if (!slot || !expected) return false;
    void* found{};
    if (vtable_slot::ReadSlot(slot, found) && found == expected) return true;
    // The address found there tells whose hook it is.
    patch::RecordSiteMismatch(reinterpret_cast<std::uintptr_t>(slot),
        {reinterpret_cast<const std::uint8_t*>(&found), sizeof(found)});
    return false;
}

[[nodiscard]] bool InstallEffectHook(const fo4hdr::EffectMaterialProfile& profile)
{
    const auto module = REX::FModule::GetExecutingModule();
    auto* const target = FindSetupMaterial(module, profile);
    auto** const slot = FindSetupMaterialSlot(module);
    g_state = FindShaderState(module);
    if (!g_state || !SlotHolds(slot, target)) return false;
    g_techniqueOffset = profile.techniqueOffset;
    g_next.store(reinterpret_cast<SetupMaterial>(target), std::memory_order_release);
    const auto swap = vtable_slot::SwapSlot(slot, target, reinterpret_cast<void*>(&SetupMaterialHook));
    return Qualified(slot, swap == vtable_slot::Swap::installed) != nullptr;
}

}  // namespace

namespace fo4hdr::game {

bool InitializeLightEffects(bool requested) noexcept
{
    const auto* runtime = ActiveRuntimeProfile();
    const auto* profile = runtime ? runtime->effectMaterial : nullptr;
    if (!requested || !profile) return false;
    if (g_effectsAttempted.exchange(true)) return g_effectsInstalled;
    try { g_effectsInstalled = InstallEffectHook(*profile); }
    catch (...) {}
    SetLightEffectsHooked(g_effectsInstalled);
    return g_effectsInstalled;
}

bool InitializeCharacterLight(bool requested) noexcept
{
    if (!requested) return false;
    try
    {
        auto* const state = FindShaderState(REX::FModule::GetExecutingModule());
        if (!state) return false;
        g_characterLightState.store(reinterpret_cast<std::byte*>(state), std::memory_order_release);
        SetCharacterLightState(CharacterLightState::drawn);
        return true;
    }
    catch (...) { return false; }
}

void ApplyCharacterLight() noexcept
{
    auto* const state = g_characterLightState.load(std::memory_order_acquire);
    if (!state) return;
    const auto gains = ReadGameLightGains();
    const auto change = [](float& strength, detail::ChangedValue& value, float scale, float added) {
        std::atomic_ref stored{strength};
        const float current = stored.load(std::memory_order_relaxed);
        const float changed = value.Change(current, scale, added);
        if (changed != current) stored.store(changed, std::memory_order_relaxed);
    };
    auto* const strengths = reinterpret_cast<float*>(state + kCharacterLightParams);
    change(strengths[0], g_rim, gains.rim, 0.0F);
    change(strengths[1], g_fill, 1.0F, gains.fill * kOwnRimStrength);
    const std::atomic_ref enabled{*reinterpret_cast<bool*>(state + kCharacterLightEnabled)};
    SetCharacterLightState(enabled.load(std::memory_order_relaxed) ? CharacterLightState::drawn :
        CharacterLightState::switchedOff);
}

}  // namespace fo4hdr::game
