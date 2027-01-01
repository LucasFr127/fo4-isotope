// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GameLights.hpp"

#include "BallInView.hpp"
#include "DirectCallPatch.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/runtime/RuntimeProfile.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace {

namespace patch = fo4hdr::game::direct_call_patch;
namespace vtable_slot = fo4hdr::game::vtable_slot;
using Material = RE::BSEffectShaderMaterial;
using ShaderState = RE::BSShaderManager::State;
using Strengths = fo4hdr::game::detail::CharacterLightStrengths;
using SetupMaterial = void (*)(RE::BSEffectShader*, const RE::BSShaderMaterial*);
using SetupGeometry = void (*)(RE::BSDFLightShader*, RE::BSRenderPass*);
using SetupEffectGeometry = void (*)(RE::BSEffectShader*, RE::BSRenderPass*);

// BSShader::SetupMaterial and SetupGeometry.
constexpr std::size_t kSetupMaterialSlot{4};
constexpr std::size_t kSetupGeometrySlot{7};
// Where State keeps whether the game draws the character light, and that light's strengths, the rim's and then the
// fill's.
constexpr std::size_t kCharacterLightEnabled{0x60};
constexpr std::size_t kCharacterLightParams{0x3D0};
static_assert(sizeof(ShaderState) == 0x3F0);

// A hook is tried once, and the answer stays.
struct HookState
{
    std::atomic<bool> attempted{}, installed{};
};

HookState g_effects;
std::atomic<SetupMaterial> g_next{};
std::size_t g_techniqueOffset{};
const ShaderState* g_state{};

HookState g_light;
std::atomic<SetupGeometry> g_nextGeometry{};
std::byte* g_characterLight{};
fo4hdr::game::detail::SceneFreeze g_sceneFreeze;

HookState g_distance;
std::atomic<SetupEffectGeometry> g_nextEffectGeometry{};

// The game's anti-aliasing runs only while this is 0. The pause menu raises it, too. CommonLibF4 can only read it, at
// these offsets.
[[nodiscard]] std::uint32_t& UnsmoothedCount() noexcept
{
    return RE::BSGraphics::detail::RuntimeField<std::uint32_t>(
        RE::BSGraphics::State::GetSingleton(), REX::FModule::IsRuntimeOG() ? 0xAC : 0xB0);
}

// Menus draw their items, and power armor its Pip-Boy, with the same shader over a finished picture.
[[nodiscard]] bool DrawsWorld() noexcept
{
    return g_state->GetSceneGraph() == RE::BSShaderManager::eSceneGraphEnum::kWorld;
}

// 0, which is no effect, until the material's hook has proven where the game keeps it.
[[nodiscard]] std::uint32_t Technique(const RE::BSEffectShader* shader) noexcept
{
    std::uint32_t technique{};
    if (g_techniqueOffset != 0)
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
    const auto technique = Technique(shader);
    if ((technique & fo4hdr::game::detail::kOverlayEffect) != 0) return next(shader, material);
    const auto& effect = static_cast<const Material&>(*material);
    const EffectLook own{effect.baseColorScale, effect.baseColor.a};
    const auto look = ChangeEffect(own, technique, effect);
    if (look == own || !DrawsWorld()) return next(shader, material);

    // Other threads may be reading the material, so the game gets a changed copy. It keeps no pointer to it.
    alignas(Material) std::array<std::byte, sizeof(Material)> bytes;
    std::memcpy(bytes.data(), material, bytes.size());
    auto& copy = *reinterpret_cast<Material*>(bytes.data());
    copy.baseColorScale = look.colorScale;
    copy.baseColor.a = look.opacity;
    next(shader, &copy);
}

// The light shader takes the strengths over for each light that has a use for them.
void SetupGeometryHook(RE::BSDFLightShader* shader, RE::BSRenderPass* pass) noexcept
{
    const auto next = g_nextGeometry.load(std::memory_order_acquire);
    if (!next || next == &SetupGeometryHook) return;
    auto& stored = *reinterpret_cast<Strengths*>(g_characterLight + kCharacterLightParams);
    const auto gains = fo4hdr::ReadGameLightGains();
    const auto changed = fo4hdr::game::detail::ChangeStrengths(stored, gains.rim, gains.fill);
    constexpr auto kOwn = fo4hdr::game::detail::kOwnRimStrength;
    fo4hdr::SetCharacterLightStrengths({changed[0] / kOwn, changed[1] / kOwn});
    fo4hdr::game::detail::LendStrengths(stored, changed, [&] { next(shader, pass); });
}

// One draw shows several meshes in either kind of group.
[[nodiscard]] bool DrawsOneMesh(const RE::BSRenderPass& pass) noexcept
{
    const bool grouped = pass.instanceGroupPass || pass.debrisInstanceGroupPass;
    return pass.geometry && !grouped;
}

// How far the mesh is and, if asked, where in the picture, by the camera and position the game's shader takes for it.
[[nodiscard]] fo4hdr::EffectDraw PlaceInView(const RE::BSRenderPass& pass, bool inPicture) noexcept
{
    const auto* const context = RE::BSGraphics::GetGlobalContext();
    if (!context || !DrawsOneMesh(pass)) return {};
    const auto& view = context->shadowState;
    fo4hdr::game::detail::ViewProjection matrix;
    static_assert(sizeof(matrix) == sizeof(view.cameraData.viewProjMat));
    std::memcpy(&matrix, view.cameraData.viewProjMat, sizeof(matrix));
    const auto& bound = pass.geometry->worldBound;
    const auto& eye = view.posAdjust;
    const fo4hdr::game::detail::Ball ball{
        {bound.center.x - eye.x, bound.center.y - eye.y, bound.center.z - eye.z}, bound.fRadius};
    fo4hdr::EffectDraw effect{.viewWidth = fo4hdr::game::detail::NearestViewWidth(matrix, ball)};
    if (inPicture) effect.area = fo4hdr::game::detail::CoveredPicture(matrix, ball);
    return effect;
}

// The path of the effect's texture or of its material, the name of its mesh, or nothing where none can tell it as neon.
[[nodiscard]] std::string_view EffectName(const RE::BSRenderPass& pass, std::uint32_t technique) noexcept
{
    using fo4hdr::game::detail::NeonName;
    const auto place = fo4hdr::game::detail::NeonNameOf(technique);
    const auto* const property = pass.shaderProperty;
    if (place == NeonName::none || !property) return {};
    if (place == NeonName::texture)
    {
        const auto* const material = static_cast<const Material*>(property->material);
        return material ? std::string_view{material->sourceTexturePath} : std::string_view{};
    }
    // The game merges most signs into the meshes of their cells, which have no names. It keeps the material's path as
    // the property's.
    if (!property->name.empty()) return property->name;
    return DrawsOneMesh(pass) ? std::string_view{pass.geometry->name} : std::string_view{};
}

// The game calls this right before it draws the geometry.
void SetupEffectGeometryHook(RE::BSEffectShader* shader, RE::BSRenderPass* pass) noexcept
{
    const auto next = g_nextEffectGeometry.load(std::memory_order_acquire);
    if (!next || next == &SetupEffectGeometryHook) return;
    const auto gains = fo4hdr::ReadGameLightGains();
    if (gains.neonTubes)
    {
        auto effect = PlaceInView(*pass, gains.neonPlaces);
        const auto technique = Technique(shader);
        effect.widestTube = fo4hdr::game::detail::NamedTubeWidth(EffectName(*pass, technique));
        effect.neonShader = fo4hdr::game::detail::NeonShaderOf(technique);
        fo4hdr::SetEffectDraw(effect);
    }
    next(shader, pass);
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

template <class Profile>
[[nodiscard]] bool InstallOnce(HookState& hook, const Profile* profile, bool (*install)(const Profile&)) noexcept
{
    if (!profile) return false;
    if (hook.attempted.exchange(true)) return hook.installed;
    try { hook.installed = install(*profile); }
    catch (...) {}
    return hook.installed;
}

[[nodiscard]] bool InstallLightHook(const fo4hdr::CharacterLightProfile& profile)
{
    const auto module = REX::FModule::GetExecutingModule();
    const auto setup = vtable_slot::Find(module,
        {RE::VTABLE::BSDFLightShader[0].id(), kSetupGeometrySlot, profile.targetId, profile.targetBytes});
    g_characterLight = reinterpret_cast<std::byte*>(FindShaderState(module));
    if (!g_characterLight || !setup.slot) return false;
    g_nextGeometry.store(reinterpret_cast<SetupGeometry>(setup.function), std::memory_order_release);
    return vtable_slot::Install(setup, reinterpret_cast<void*>(&SetupGeometryHook));
}

// Community Shaders loads before this mod and always has a function of its own in the slot.
[[nodiscard]] bool InstallDistanceHook()
{
    const auto setup = vtable_slot::FindShared(
        REX::FModule::GetExecutingModule(), RE::VTABLE::BSEffectShader[0].id(), kSetupGeometrySlot);
    if (!setup.slot) return false;
    g_nextEffectGeometry.store(reinterpret_cast<SetupEffectGeometry>(setup.function), std::memory_order_release);
    return vtable_slot::Install(setup, reinterpret_cast<void*>(&SetupEffectGeometryHook));
}

}  // namespace

namespace fo4hdr::game {

bool InitializeLightEffects(bool requested) noexcept
{
    const auto* runtime = ActiveRuntimeProfile();
    if (!requested || !runtime) return false;
    const bool installed = InstallOnce(g_effects, runtime->effectMaterial, &InstallEffectHook);
    SetLightEffectsHooked(installed);
    return installed;
}

bool InitializeCharacterLight(bool requested) noexcept
{
    const auto* runtime = ActiveRuntimeProfile();
    if (!requested || !runtime) return false;
    const bool installed = InstallOnce(g_light, runtime->characterLight, &InstallLightHook);
    if (installed) SetCharacterLightState(CharacterLightState::drawn);
    return installed;
}

bool InitializeEffectDistance(bool requested) noexcept
{
    if (!requested) return false;
    if (g_distance.attempted.exchange(true)) return g_distance.installed;
    try { g_distance.installed = InstallDistanceHook(); }
    catch (...) {}
    return g_distance.installed;
}

void ObserveCharacterLight() noexcept
{
    if (!g_light.installed) return;
    const std::atomic_ref enabled{*reinterpret_cast<bool*>(g_characterLight + kCharacterLightEnabled)};
    SetCharacterLightState(enabled.load(std::memory_order_relaxed) ? CharacterLightState::drawn :
        CharacterLightState::switchedOff);
}

void DrawSceneBehindMenus() noexcept
{
    // On unless the player's INI file says otherwise. The game asks it anew in every frame behind such a menu.
    static auto* const setting = RE::GetINISetting("bPauseMenuDrawOptimization:Display");
    const auto* const ui = RE::UI::GetSingleton();
    if (!setting || !ui) return;
    const bool current = setting->GetBinary();
    const auto step = g_sceneFreeze.Change(current, ReadGameLightGains().behindMenus && ui->freezeFrameMenuBG != 0U);
    if (step.allowed != current) setting->SetBinary(step.allowed);
    if (step.unsmoothed != 0) UnsmoothedCount() += static_cast<std::uint32_t>(step.unsmoothed);
}

}  // namespace fo4hdr::game
