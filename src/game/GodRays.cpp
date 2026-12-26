// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "GodRays.hpp"

#include "DirectCallPatch.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/hooks/PeIat.hpp"
#include "VtableSlot.hpp"

#include <REX/FModule.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace {

namespace vtable_slot = fo4hdr::game::vtable_slot;

// As their names in the game's import table spell the arguments out.
using DrawShafts = std::int32_t (*)(void* library, void* context, const void* shadowMap, void* shadows,
    const void* light, float, float, std::uint32_t, float);
using ApplyShafts = std::int32_t (*)(void* library, void* context, void* target, void* depth, const void* look,
    std::int32_t quality, float share, void* blending);
constexpr std::string_view kLibrary{"GFSDK_GodraysLib.x64.dll"};
constexpr std::string_view kDrawShafts{
    "?GFSDK_GodraysLib_RenderVolume@@YA?AW4GFSDK_GodraysLib_Status@@PEAUGFSDK_GodraysLib_Ctx@@"
    "PEAUID3D11DeviceContext@@PEBUGFSDK_GodraysLib_ShadowMapDesc@@PEAUID3D11ShaderResourceView@@"
    "PEBUGFSDK_GodraysLib_LightDesc@@MMIM@Z"};
constexpr std::string_view kApplyShafts{
    "?GFSDK_GodraysLib_ApplyLighting@@YA?AW4GFSDK_GodraysLib_Status@@PEAUGFSDK_GodraysLib_Ctx@@"
    "PEAUID3D11DeviceContext@@PEAUID3D11RenderTargetView@@PEAUID3D11ShaderResourceView@@"
    "PEBUGFSDK_GodraysLib_PostProcessDesc@@W4GFSDK_GodraysLib_UpsampleQuality@@MPEAUID3D11BlendState@@@Z"};
constexpr std::int32_t kSucceeded{0};

std::atomic<bool> g_attempted{}, g_installed{};
std::atomic<DrawShafts> g_nextDraw{};
std::atomic<ApplyShafts> g_nextApply{};

// Until both hooks are in place the first leaves the shafts alone.
[[nodiscard]] float Gain() noexcept
{
    return g_installed.load(std::memory_order_acquire) ? fo4hdr::ReadGameLightGains().godRays : 1.0F;
}

// The game makes neither call where its own strength is 0. This one can also be left out alone, since the library
// clears its shafts at the start of each picture.
std::int32_t DrawShaftsHook(void* library, void* context, const void* shadowMap, void* shadows, const void* light,
    float first, float second, std::uint32_t third, float fourth) noexcept
{
    const auto next = g_nextDraw.load(std::memory_order_acquire);
    if (!next || next == &DrawShaftsHook) return kSucceeded;
    if (Gain() == 0.0F) return kSucceeded;
    return next(library, context, shadowMap, shadows, light, first, second, third, fourth);
}

std::int32_t ApplyShaftsHook(void* library, void* context, void* target, void* depth, const void* look,
    std::int32_t quality, float share, void* blending) noexcept
{
    const auto next = g_nextApply.load(std::memory_order_acquire);
    if (!next || next == &ApplyShaftsHook) return kSucceeded;
    const float gain = Gain();
    if (fo4hdr::game::detail::CanSkipGodRays(gain, blending)) return kSucceeded;
    if (gain == 1.0F || !look) return next(library, context, target, depth, look, quality, share, blending);
    const auto changed = fo4hdr::game::detail::ChangeGodRays(look, gain);
    return next(library, context, target, depth, &changed, quality, share, blending);
}

// Puts a hook in front of one of the game's imports, whoever answers it now.
template <class Function>
[[nodiscard]] bool TakeImport(const REX::FModule& module, std::string_view symbol, std::atomic<Function>& next,
    std::type_identity_t<Function> hook)
{
    const auto image = fo4hdr::LoadedPe32PlusImage(reinterpret_cast<void*>(module.GetBaseAddress()));
    const auto import = fo4hdr::FindPe32PlusIatSlot(image, kLibrary, symbol);
    void* own{};
    if (import.status != fo4hdr::PeIatStatus::success || !vtable_slot::ReadSlot(import.slot, own))
    {
        fo4hdr::game::direct_call_patch::RecordSiteMismatch(reinterpret_cast<std::uintptr_t>(import.slot), {});
        return false;
    }
    next.store(reinterpret_cast<Function>(own), std::memory_order_release);
    return vtable_slot::Install({import.slot, own}, reinterpret_cast<void*>(hook));
}

}  // namespace

namespace fo4hdr::game {

bool InitializeGodRays(bool requested) noexcept
{
    if (!requested) return false;
    if (g_attempted.exchange(true)) return g_installed;
    try
    {
        const auto module = REX::FModule::GetExecutingModule();
        g_installed = TakeImport(module, kApplyShafts, g_nextApply, &ApplyShaftsHook) &&
            TakeImport(module, kDrawShafts, g_nextDraw, &DrawShaftsHook);
    }
    catch (...) {}
    SetGodRaysHooked(g_installed);
    return g_installed;
}

}  // namespace fo4hdr::game
