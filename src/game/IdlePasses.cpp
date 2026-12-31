// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "IdlePasses.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>
#include <Windows.h>

#include <atomic>
#include <cstddef>

namespace {

namespace vtable_slot = fo4hdr::game::vtable_slot;
using IsActive = bool (*)(RE::ImageSpaceEffect*);

// ImageSpaceEffect::IsActive.
constexpr std::size_t kIsActiveSlot{8};

struct EffectHook
{
    std::atomic<bool> attempted{}, installed{};
    std::atomic<IsActive> next{};
};
EffectHook g_depthOfField;
EffectHook g_motionBlur;

[[nodiscard]] bool BlursDistanceAlone(const RE::ImageSpaceEffect* effect) noexcept
{
    const auto* const manager = RE::ImageSpaceManager::GetSingleton();
    return manager && fo4hdr::game::detail::BlursDistanceAlone(manager->currentEOFData.modData.depthOfField.mode,
        static_cast<const RE::ImageSpaceEffectDepthOfField*>(effect)->useFog);
}

// The game's own answer.
[[nodiscard]] bool Active(const EffectHook& taken, IsActive hook, RE::ImageSpaceEffect* effect) noexcept
{
    const auto next = taken.next.load(std::memory_order_acquire);
    return next && next != hook && next(effect);
}

// The game counts its active effects first and then draws them one by one, and asks both times. What it is told here
// changes only at Present, so both answers are the same.
bool DepthOfFieldHook(RE::ImageSpaceEffect* effect) noexcept
{
    if (!Active(g_depthOfField, &DepthOfFieldHook, effect)) return false;
    return !fo4hdr::ReadIdleGamePasses().distanceBlur || !BlursDistanceAlone(effect);
}

// Community Shaders makes this blur work with its Shader Fixes. It draws with the game's own shader all the same while
// its own is not compiled yet or a player has its shaders off, so beside it that shader proves nothing. First asked in
// gameplay, when every plugin is loaded.
[[nodiscard]] bool MotionBlurRepaired() noexcept
{
    static const bool repaired = ::GetModuleHandleW(L"FO4CommunityShaders.dll") != nullptr;
    return repaired;
}

bool MotionBlurHook(RE::ImageSpaceEffect* effect) noexcept
{
    if (!Active(g_motionBlur, &MotionBlurHook, effect)) return false;
    return !fo4hdr::ReadIdleGamePasses().motionBlur || MotionBlurRepaired();
}

[[nodiscard]] bool TakeSlot(EffectHook& taken, std::uint64_t tableId, IsActive hook) noexcept
{
    if (taken.attempted.exchange(true)) return taken.installed;
    try
    {
        const auto found = vtable_slot::FindDeclared(REX::FModule::GetExecutingModule(), tableId, kIsActiveSlot);
        if (!found.slot) return false;
        taken.next.store(reinterpret_cast<IsActive>(found.function), std::memory_order_release);
        taken.installed = vtable_slot::Install(found, reinterpret_cast<void*>(hook));
    }
    catch (...) {}
    return taken.installed;
}

}  // namespace

namespace fo4hdr::game {

bool InitializeIdleDistanceBlur(bool requested) noexcept
{
    return requested &&
        TakeSlot(g_depthOfField, RE::VTABLE::ImageSpaceEffectDepthOfField[0].id(), &DepthOfFieldHook);
}

bool InitializeIdleMotionBlur(bool requested) noexcept
{
    return requested && TakeSlot(g_motionBlur, RE::VTABLE::ImageSpaceEffectMotionBlur[0].id(), &MotionBlurHook);
}

}  // namespace fo4hdr::game
