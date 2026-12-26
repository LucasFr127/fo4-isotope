// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GameLights.hpp"

#include "DirectCallPatch.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>

#include <array>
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
static_assert(sizeof(ShaderState) == 0x3F0);

std::atomic<bool> g_effectsAttempted{}, g_effectsInstalled{};
std::atomic<SetupMaterial> g_next{};
std::size_t g_techniqueOffset{};
const ShaderState* g_state{};

std::atomic<std::byte*> g_characterLightState{};
fo4hdr::game::detail::CharacterLightStrengths g_strengths;
fo4hdr::game::detail::SceneFreeze g_sceneFreeze;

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

[[nodiscard]] bool IsMist(std::uint32_t technique, const Material& material) noexcept
{
    if (!fo4hdr::game::detail::MayBeMist(technique)) return false;
    const auto* texture = material.sourceTexturePath.c_str();
    return texture && fo4hdr::game::detail::NamesMist(texture);
}

// The two numbers of an effect that the settings change.
struct EffectLook
{
    float colorScale;
    float opacity;
    bool operator==(const EffectLook&) const = default;
};

[[nodiscard]] EffectLook ChangeEffect(const EffectLook& own, std::uint32_t technique, const Material& material) noexcept
{
    const auto gains = fo4hdr::ReadGameLightGains();
    const auto& color = material.baseColor;
    auto look = own;
    if (gains.effects != 1.0F && fo4hdr::game::detail::GivesLight(technique))
        look.colorScale = fo4hdr::game::detail::LightEffectScale(
            technique, {{color.r, color.g, color.b}, own.colorScale}, gains.effects);
    if (gains.mist != 1.0F && IsMist(technique, material))
        look.opacity = fo4hdr::game::detail::MistOpacity(own.opacity, gains.mist);
    return look;
}

void SetupMaterialHook(RE::BSEffectShader* shader, const RE::BSShaderMaterial* material) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (!next || next == &SetupMaterialHook) return;
    const auto& effect = static_cast<const Material&>(*material);
    const EffectLook own{effect.baseColorScale, effect.baseColor.a};
    const auto look = ChangeEffect(own, Technique(shader), effect);
    if (look == own || !DrawsWorld()) return next(shader, material);

    // Other threads may be reading the material, so the game gets a changed copy. It keeps no pointer to it.
    alignas(Material) std::array<std::byte, sizeof(Material)> bytes;
    std::memcpy(bytes.data(), material, bytes.size());
    auto& copy = *reinterpret_cast<Material*>(bytes.data());
    copy.baseColorScale = look.colorScale;
    copy.baseColor.a = look.opacity;
    next(shader, &copy);
}

// The shader manager's state, or null when it lies outside the game's data, with its address in the startup log.
[[nodiscard]] ShaderState* FindShaderState(const REX::FModule& module)
{
    auto* const state = ShaderState::GetSingleton();
    const auto address = reinterpret_cast<std::uintptr_t>(state);
    if (vtable_slot::InSection(module, ".data", address, sizeof(*state))) return state;
    patch::RecordSiteMismatch(address, {});
    return nullptr;
}

[[nodiscard]] bool InstallEffectHook(const fo4hdr::EffectMaterialProfile& profile)
{
    const auto module = REX::FModule::GetExecutingModule();
    // The function's first instructions read the technique, so they prove the offset the hook takes it from.
    const auto setup = vtable_slot::Find(module,
        {RE::VTABLE::BSEffectShader[0].id(), kSetupMaterialSlot, profile.targetId, profile.targetBytes});
    g_state = FindShaderState(module);
    if (!g_state || !setup.slot) return false;
    g_techniqueOffset = profile.techniqueOffset;
    g_next.store(reinterpret_cast<SetupMaterial>(setup.function), std::memory_order_release);
    return vtable_slot::Install(setup, reinterpret_cast<void*>(&SetupMaterialHook));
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
    auto* const stored = reinterpret_cast<float*>(state + kCharacterLightParams);
    const std::array current{std::atomic_ref{stored[0]}.load(std::memory_order_relaxed),
        std::atomic_ref{stored[1]}.load(std::memory_order_relaxed)};
    const auto gains = ReadGameLightGains();
    const auto changed = g_strengths.Change(current, gains.rim, gains.fill);
    for (std::size_t index = 0; index < changed.size(); ++index)
        if (changed[index] != current[index])
            std::atomic_ref{stored[index]}.store(changed[index], std::memory_order_relaxed);
    const std::atomic_ref enabled{*reinterpret_cast<bool*>(state + kCharacterLightEnabled)};
    SetCharacterLightState(enabled.load(std::memory_order_relaxed) ? CharacterLightState::drawn :
        CharacterLightState::switchedOff);
}

void DrawSceneBehindMenus() noexcept
{
    // On unless the player's INI file says otherwise. The game asks it anew in every frame behind such a menu.
    static auto* const setting = RE::GetINISetting("bPauseMenuDrawOptimization:Display");
    if (!setting) return;
    const bool current = setting->GetBinary();
    const bool allowed = g_sceneFreeze.Change(current, ReadGameLightGains().behindMenus);
    if (allowed != current) setting->SetBinary(allowed);
}

}  // namespace fo4hdr::game
