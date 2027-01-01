// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "NativeLutObserver.hpp"
#include "AddressLibrary.hpp"
#include "DirectCallPatch.hpp"
#include "GameLights.hpp"
#include "ImageSpaceObserver.hpp"
#include "SceneObserver.hpp"
#include "SkyColors.hpp"
#include "VtableSlot.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/output/NativeLutObservation.hpp"
#include <RE/Fallout.h>
#include <REX/FModule.h>
#include <Windows.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <span>
#include "../../runtime/1.10.163/RuntimeIdentity.generated.hpp"
#include "../../runtime/1.10.984/RuntimeIdentity.generated.hpp"
#include "../../runtime/1.11.240/RuntimeIdentity.generated.hpp"

namespace {
using Render = void (*)(RE::ImageSpaceEffect*, RE::BSTriShape*, RE::ImageSpaceEffectParam*);
using fo4hdr::NativeImageSpacePass;
namespace vtable_slot = fo4hdr::game::vtable_slot;
std::atomic<bool> g_attempted{};
std::atomic<Render> g_next{};
// FXAA overrides the shared image-space Render with its own.
std::atomic<Render> g_nextFxaa{};
// One bit per NativeImageSpacePass whose scope may open.
std::atomic<std::uint32_t> g_readyScopes{};
RE::ImageSpaceManager** g_manager{};
std::uintptr_t g_vtable{};

constexpr std::uint32_t ScopeBit(NativeImageSpacePass pass) noexcept
{
    return std::uint32_t{1} << static_cast<std::uint8_t>(pass);
}
// A group's scopes open together: a lone tone map would feed a foreign LUT.
constexpr auto kToneScopes = ScopeBit(NativeImageSpacePass::lut) |
    ScopeBit(NativeImageSpacePass::toneMapCinematic) | ScopeBit(NativeImageSpacePass::toneMapCinematicFade);
constexpr auto kTemporalScopes = ScopeBit(NativeImageSpacePass::temporalAa) |
    ScopeBit(NativeImageSpacePass::temporalAaPipboy) | ScopeBit(NativeImageSpacePass::temporalAaPowerArmorPipboy);
constexpr auto kDepthOfFieldScopes =
    ScopeBit(NativeImageSpacePass::bokehDofBlend) | ScopeBit(NativeImageSpacePass::distantBlur);
constexpr auto kFxaaScopes = ScopeBit(NativeImageSpacePass::fxaa);
constexpr std::array kScopeGroups{kToneScopes, kTemporalScopes, kDepthOfFieldScopes, kFxaaScopes};
// What refused each group. They install together, before the startup log asks for one after another.
std::array<fo4hdr::game::direct_call_patch::SiteMismatch, kScopeGroups.size()> g_refusals{};

constexpr std::uint32_t ScopeGroup(NativeImageSpacePass pass) noexcept
{
    for (const auto group : kScopeGroups)
        if ((group & ScopeBit(pass)) != 0) return group;
    return 0;
}

// Opens the D3D-side pass scope only while its group's slots are installed.
class PassScope
{
public:
    explicit PassScope(NativeImageSpacePass pass) noexcept :
        active_((g_readyScopes.load(std::memory_order_acquire) & ScopeBit(pass)) != 0),
        previous_(active_ ? fo4hdr::EnterNativeImageSpacePass(pass) : NativeImageSpacePass::none) {}
    ~PassScope() { if (active_) fo4hdr::ExitNativeImageSpacePass(previous_); }
    PassScope(const PassScope&) = delete;
    PassScope& operator=(const PassScope&) = delete;

private:
    bool active_;
    NativeImageSpacePass previous_;
};
static_assert(offsetof(RE::ImageSpaceManager, lutData) == 0x130);
static_assert(offsetof(RE::ImageSpaceManager, overrideLUTData) == 0x1A0);
static_assert(offsetof(RE::ImageSpaceLUTData, texture) == 0x50);
static_assert(offsetof(RE::NiTexture, name) == 0x10);
static_assert(offsetof(RE::NiTexture, rendererTexture) == 0x38);

// The draw owns the texture lifetime. Copy strings immediately and require both
// native representations to agree; a pending asset replacement uses the Fallback Grade.
bool CopyPath(const char* source, std::array<char, 260>& result,
    std::uint16_t& length) noexcept
{
    std::array<char, 260> raw{};
    if (!source) return false;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        raw[i] = source[i];
        if (raw[i] == '\0') {
            length = static_cast<std::uint16_t>(i);
            return fo4hdr::NormalizeLutGradePath({raw.data(), i}, result);
        }
    }
    return false;
}

bool ValidTexture(RE::BSGraphics::Texture* texture, RE::NiTexture* native, float weight) noexcept
{
    return texture && native && native->rendererTexture == texture &&
        std::isfinite(weight) && weight >= 0;
}
struct SlotIdentity
{
    RE::BSGraphics::Texture* texture;
    RE::NiTexture* native;
    const char* name;
    float weight;

    // A new weight leaves the slot's LUT in place, so only the texture and name are rechecked.
    bool Unchanged(const RE::ImageSpaceLUTData& data, std::size_t i) const noexcept
    {
        return data.texture[i] == texture && data.niTexture[i].get() == native &&
            data.filename[i].c_str() == name && native->rendererTexture == texture;
    }
};
bool LoadedPathMatches(const RE::NiTexture& native, const fo4hdr::LutSnapshot& lut) noexcept
{
    std::array<char, 260> loadedName{};
    std::uint16_t loadedLength{};
    return CopyPath(native.name.c_str(), loadedName, loadedLength) && lut.utf8Path == loadedName;
}
std::uintptr_t TextureView(const RE::BSGraphics::Texture* texture) noexcept
{
    return reinterpret_cast<std::uintptr_t>(texture->srView);
}

bool CopyObservedPath(const char* name, fo4hdr::LutSnapshot& lut) noexcept
{
    const auto copied = CopyPath(name, lut.utf8Path, lut.pathLength);
    if (!copied) { lut.utf8Path = {}; lut.pathLength = 0; }
    return copied;
}

void PublishSlot(const SlotIdentity& identity, std::uintptr_t view,
    std::size_t index, fo4hdr::NativeLutObservation& result) noexcept
{
    result.luts[index].weight = identity.weight;
    result.luts[index].engineTextureId = reinterpret_cast<std::uintptr_t>(identity.texture);
    result.expectedShaderViews[index] = view;
    result.validSlots |= 1U << index;
}
void ObserveSlot(const RE::ImageSpaceLUTData* data, std::size_t i,
    fo4hdr::NativeLutObservation& result) noexcept
{
    auto* texture = data->texture[i];
    auto* native = data->niTexture[i].get();
    const auto* name = data->filename[i].c_str();
    const auto weight = data->weight[i];
    auto& lut = result.luts[i];
    const auto hasPath = CopyObservedPath(name, lut);
    lut.weight = weight;
    if (!ValidTexture(texture, native, weight))
        return;
    if (!hasPath || !LoadedPathMatches(*native, lut)) return;
    const auto view = TextureView(texture);
    if (!view) return;
    const SlotIdentity identity{texture, native, name, weight};
    if (!identity.Unchanged(*data, i)) return;
    PublishSlot(identity, view, i, result);
}

const RE::ImageSpaceLUTData* ActiveLut(const RE::ImageSpaceManager& manager) noexcept
{
    return manager.overrideLUTData ? manager.overrideLUTData : &manager.lutData;
}
bool Observe(RE::ImageSpaceEffect* effect, fo4hdr::NativeLutObservation& result) noexcept
{
    result.generation = fo4hdr::NativeLutObservationGeneration();
    __try {
        if (!effect || *reinterpret_cast<std::uintptr_t*>(effect) != g_vtable) return false;
        auto* manager = *g_manager;
        if (!manager) return false;
        const auto* data = ActiveLut(*manager);
        for (std::size_t i = 0; i < result.luts.size(); ++i) {
            ObserveSlot(data, i, result);
        }
        if ((ActiveLut(*manager)) != data)
            return false;
        fo4hdr::game::AttachImageSpaceObservation(manager, data, result);
        result.threadId = ::GetCurrentThreadId();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// shortcut: F4SR clears the camera's offsets in its default mode too, although that upscales after this
// pass, so no picture counts as settled beside it. Lift this once it tells which mode it runs.
bool F4srLoaded() noexcept
{
    static const bool loaded = ::GetModuleHandleW(L"f4sr.dll") != nullptr;
    return loaded;
}

// The engine moves the camera by part of a pixel each frame for its temporal AA and not at all without
// it. An upscaler moves it too, reports that effect as inactive and clears the offsets once it has
// resolved the scene.
void ObserveSettledPicture(fo4hdr::NativeLutObservation& observation) noexcept
{
    constexpr auto kTemporalAa =
        static_cast<std::uint32_t>(RE::ImageSpaceManager::ImageSpaceEffectEnum::EFFECT_TEMPORAL_AA);
    static fo4hdr::SettledInPlay inPlay;
    if (F4srLoaded()) return;
    __try {
        auto* manager = *g_manager;
        if (!manager || manager->effectList.size() <= kTemporalAa) return;
        auto* temporal = manager->effectList[kTemporalAa];
        const auto* state = RE::BSGraphics::State::GetSingleton();
        observation.pictureSettled =
            temporal && !temporal->IsActive() && state->offsetX == 0.0F && state->offsetY == 0.0F;
        observation.settledInPlay =
            inPlay.Observe(observation.pictureSettled, state->GetTAADisableCounter() != 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { observation.pictureSettled = false; }
}

// The tone map before this pass has mixed in this frame's fade.
void ObserveFade(fo4hdr::NativeLutObservation& observation) noexcept
{
    __try {
        const auto* manager = *g_manager;
        if (!manager) return;
        const auto& fade = manager->currentEOFData.modData;
        observation.fadeToBlack = fo4hdr::FadeToBlack(fade.fadeAmount, {fade.fadeR, fade.fadeG, fade.fadeB});
    } __except (EXCEPTION_EXECUTE_HANDLER) { observation.fadeToBlack = 0.0F; }
}

void RenderHook(RE::ImageSpaceEffect* effect, RE::BSTriShape* geometry,
    RE::ImageSpaceEffectParam* parameters) noexcept
{
    const auto next = g_next.load(std::memory_order_acquire);
    if (!next || next == &RenderHook) return;
    try {
        fo4hdr::NativeLutObservation observation{};
        if (fo4hdr::GetNativeLutObserverStatus() == fo4hdr::NativeLutObserverStatus::ready &&
            !Observe(effect, observation)) observation = {};
        ObserveSettledPicture(observation);
        ObserveFade(observation);
        fo4hdr::game::ObserveCharacterLight();
        fo4hdr::game::RefreshPausedSky();
        fo4hdr::game::ObserveScene();
        fo4hdr::NativeLutScope scope(observation);
        const PassScope pass(NativeImageSpacePass::lut);
        next(effect, geometry, parameters);
    } catch (...) {
        fo4hdr::SetNativeLutObserverStatus(fo4hdr::NativeLutObserverStatus::unavailable);
    }
}
using Mappings = std::span<const fo4hdr::game::AddressLibrary::Entry>;

std::uintptr_t Resolve(Mappings mappings, std::uintptr_t base, std::uint64_t id)
{
    const auto rva = fo4hdr::game::direct_call_patch::FindMapping(mappings, id);
    return rva ? base + rva : 0;
}
struct LutIdentity
{
    std::uint64_t renderId{};
    std::size_t subobjectOffset{};
    std::uint64_t fxaaRenderId{};
};
constexpr LutIdentity kOgLut{fo4hdr::generated::og::kNativeLutRenderId,
    fo4hdr::generated::og::kNativeLutEffectSubobjectOffset, fo4hdr::generated::og::kNativeFxaaRenderId};
constexpr LutIdentity kAeLut{fo4hdr::generated::ae::kNativeLutRenderId,
    fo4hdr::generated::ae::kNativeLutEffectSubobjectOffset, fo4hdr::generated::ae::kNativeFxaaRenderId};
constexpr LutIdentity kNgLut{fo4hdr::generated::ng::kNativeLutRenderId,
    fo4hdr::generated::ng::kNativeLutEffectSubobjectOffset, fo4hdr::generated::ng::kNativeFxaaRenderId};

const LutIdentity& RuntimeLutIdentity(const fo4hdr::RuntimeProfile& profile) noexcept
{
    if (profile.key == "1.10.163") return kOgLut;
    if (profile.key == "1.10.984") return kNgLut;
    return kAeLut;
}

bool ValidLocator(const REX::FModule& module, std::uintptr_t table, const LutIdentity& identity)
{
    std::uintptr_t locator{};
    std::uint32_t subobjectOffset{};
    if (!vtable_slot::Read(reinterpret_cast<void*>(table - sizeof(void*)), &locator, sizeof(locator))) return false;
    if (!vtable_slot::InSection(module, ".rdata", locator, 12)) return false;
    return vtable_slot::Read(reinterpret_cast<void*>(locator + 4), &subobjectOffset, sizeof(subobjectOffset)) &&
        subobjectOffset == identity.subobjectOffset;
}

bool InstallRenderSlot(void** slot, void* original)
{
    using fo4hdr::SetNativeLutObserverStatus;
    using Status = fo4hdr::NativeLutObserverStatus;
    const auto swapped = vtable_slot::SwapSlot(slot, original, reinterpret_cast<void*>(&RenderHook));
    if (swapped == vtable_slot::Swap::installed) return true;
    SetNativeLutObserverStatus(
        swapped == vtable_slot::Swap::conflicting ? Status::conflictingHook : Status::invalidTarget);
    return false;
}

template <NativeImageSpacePass Pass>
std::atomic<Render>& PassTarget() noexcept
{
    if constexpr (Pass == NativeImageSpacePass::fxaa) return g_nextFxaa;
    else return g_next;
}

template <NativeImageSpacePass Pass>
void PassRenderHook(RE::ImageSpaceEffect* effect, RE::BSTriShape* geometry,
    RE::ImageSpaceEffectParam* parameters) noexcept
{
    const auto next = PassTarget<Pass>().load(std::memory_order_acquire);
    if (!next || next == &PassRenderHook<Pass>) return;
    try {
        if constexpr ((ScopeBit(Pass) & kToneScopes) != 0U) fo4hdr::game::DrawSceneBehindMenus();
        const PassScope scope(Pass);
        next(effect, geometry, parameters);
    } catch (...) {
        g_readyScopes.fetch_and(~ScopeGroup(Pass), std::memory_order_acq_rel);
    }
}

struct PassSlot
{
    std::uint64_t vtableId;
    void* hook;
    void** slot{};
};

template <NativeImageSpacePass Pass>
PassSlot ScopeSlot(std::uint64_t vtableId) noexcept
{
    return {vtableId, reinterpret_cast<void*>(&PassRenderHook<Pass>)};
}

// The executable, its Address Library mappings and the runtime facts that qualify a slot.
struct SlotContext
{
    const REX::FModule& module;
    Mappings mappings;
    const LutIdentity& identity;
};

bool QualifyPassSlot(const SlotContext& context, PassSlot& entry, void* expected)
{
    const auto table = Resolve(context.mappings, context.module.GetBaseAddress(), entry.vtableId);
    if (!vtable_slot::InSection(context.module, ".rdata", table - sizeof(void*), 3 * sizeof(void*))) return false;
    if (!ValidLocator(context.module, table, context.identity)) return false;
    entry.slot = reinterpret_cast<void**>(table + sizeof(void*));
    void* original{};
    if (vtable_slot::ReadSlot(entry.slot, original) && original == expected) return true;
    vtable_slot::RecordHeld(entry.slot, original);
    return false;
}

void RestorePassSlots(std::span<PassSlot> slots, void* expected)
{
    for (const auto& entry : slots) vtable_slot::RestoreSlot(entry.slot, expected, entry.hook);
}

bool SwapPassSlots(std::span<PassSlot> slots, void* expected)
{
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (vtable_slot::SwapSlot(slots[index].slot, expected, slots[index].hook) == vtable_slot::Swap::installed)
            continue;
        RestorePassSlots(slots.first(index), expected);
        return false;
    }
    return true;
}

// Every slot of a group must hold the same target under the effect's sub-object
// offset; the group swaps together or rolls back.
bool InstallPassGroup(const SlotContext& context, std::span<PassSlot> slots, std::uintptr_t target)
{
    auto* const expected = reinterpret_cast<void*>(target);
    for (auto& entry : slots)
        if (!QualifyPassSlot(context, entry, expected)) return false;
    return SwapPassSlots(slots, expected);
}

// FXAA's slot holds its own manifest-qualified Render instead of the shared one.
bool InstallFxaaScope(const SlotContext& context, std::uintptr_t sharedTarget)
{
    const auto base = context.module.GetBaseAddress();
    const auto rva = fo4hdr::game::direct_call_patch::ResolveMapping(
        context.mappings, base, context.identity.fxaaRenderId);
    const auto target = rva ? base + rva : 0;
    if (target == sharedTarget || !vtable_slot::IsGameCode(context.module, target)) return false;
    g_nextFxaa.store(reinterpret_cast<Render>(target), std::memory_order_release);
    std::array slots{ScopeSlot<NativeImageSpacePass::fxaa>(RE::VTABLE::BSImagespaceShaderFXAA[2].id())};
    return InstallPassGroup(context, slots, target);
}

// The tone-map, temporal and depth-of-field classes inherit the LUT's image-space
// Render, so the same target and sub-object offset qualify their slots.
std::uint32_t InstallPassScopes(const SlotContext& context, std::uintptr_t target)
{
    using enum NativeImageSpacePass;
    std::array tone{ScopeSlot<toneMapCinematic>(RE::VTABLE::BSImagespaceShaderHDRTonemapBlendCinematic[2].id()),
        ScopeSlot<toneMapCinematicFade>(RE::VTABLE::BSImagespaceShaderHDRTonemapBlendCinematicFade[2].id())};
    std::array temporal{ScopeSlot<temporalAa>(RE::VTABLE::BSImagespaceShaderTemporalAA[2].id()),
        ScopeSlot<temporalAaPipboy>(RE::VTABLE::BSImagespaceShaderTemporalAAPipboy[2].id()),
        ScopeSlot<temporalAaPowerArmorPipboy>(RE::VTABLE::BSImagespaceShaderTemporalAAPowerArmorPipboy[2].id())};
    std::array depthOfField{
        ScopeSlot<bokehDofBlend>(RE::VTABLE::BSImagespaceShaderBokehDepthOfFieldPass4[2].id()),
        ScopeSlot<distantBlur>(RE::VTABLE::BSImagespaceShaderDistantBlur[2].id())};
    std::uint32_t ready{};
    std::size_t group{};
    const auto note = [&](bool installed) {
        if (installed) ready |= kScopeGroups[group];
        g_refusals[group++] = fo4hdr::game::direct_call_patch::TakeSiteMismatch();
    };
    // In the order of kScopeGroups.
    note(InstallPassGroup(context, tone, target));
    note(InstallPassGroup(context, temporal, target));
    note(InstallPassGroup(context, depthOfField, target));
    note(InstallFxaaScope(context, target));
    return ready;
}
bool InstallQualifiedTarget(std::uintptr_t table, std::uintptr_t manager, std::uintptr_t target)
{
    using fo4hdr::SetNativeLutObserverStatus;
    using Status = fo4hdr::NativeLutObserverStatus;
    auto* slot = reinterpret_cast<void**>(table + sizeof(void*));
    void* original{};
    if (!vtable_slot::ReadSlot(slot, original)) return false;
    if (original != reinterpret_cast<void*>(target) || original == reinterpret_cast<void*>(&RenderHook)) {
        SetNativeLutObserverStatus(Status::conflictingHook);
        vtable_slot::RecordHeld(slot, original);
        return false;
    }
    g_manager = reinterpret_cast<RE::ImageSpaceManager**>(manager);
    g_vtable = table;
    g_next.store(reinterpret_cast<Render>(target), std::memory_order_release);
    if (!InstallRenderSlot(slot, original)) return false;
    SetNativeLutObserverStatus(Status::ready);
    return true;
}
bool ResolveAndInstall(const REX::FModule& module, const LutIdentity& identity)
{
    const auto base = module.GetBaseAddress();
    const auto mappings = fo4hdr::game::AddressLibrary::Entries();
    const auto table = Resolve(mappings, base, RE::VTABLE::BSImagespaceShaderGammaCorrectLUT[2].id());
    const auto manager = RE::ID::ImageSpaceManager::Singleton.address();
    const auto targetRva = fo4hdr::game::direct_call_patch::ResolveMapping(
        mappings, base, identity.renderId);
    const auto target = targetRva ? base + targetRva : 0;
    if (!vtable_slot::InSection(module, ".rdata", table - sizeof(void*), 3 * sizeof(void*))) return false;
    if (!vtable_slot::InSection(module, ".data", manager, sizeof(void*))) return false;
    if (!vtable_slot::IsGameCode(module, target)) return false;
    if (!ValidLocator(module, table, identity)) return false;
    if (!InstallQualifiedTarget(table, manager, target)) return false;
    g_readyScopes.store(InstallPassScopes({module, mappings, identity}, target), std::memory_order_release);
    return true;
}
}

namespace fo4hdr::game {
bool NativeImageSpacePassInstalled(NativeImageSpacePass pass) noexcept
{
    if ((g_readyScopes.load(std::memory_order_acquire) & ScopeBit(pass)) != 0) return true;
    for (std::size_t group = 0; group < kScopeGroups.size(); ++group)
        if ((kScopeGroups[group] & ScopeBit(pass)) != 0)
            direct_call_patch::CurrentSiteMismatch() = g_refusals[group];
    return false;
}

bool InitializeNativeLutObserver(bool requested) noexcept
{
    using Status = NativeLutObserverStatus;
    if (g_attempted.exchange(true)) return GetNativeLutObserverStatus() == Status::ready;
    if (!requested) return false;
    SetNativeLutObserverStatus(Status::unsupportedRuntime);
    try {
        const auto* profile = ActiveRuntimeProfile();
        if (!profile) return false;
        const auto module = REX::FModule::GetExecutingModule();
        if (!module.GetBaseAddress()) return false;
        SetNativeLutObserverStatus(Status::invalidTarget);
        return ResolveAndInstall(module, RuntimeLutIdentity(*profile));
    } catch (...) { return false; }
}
}
