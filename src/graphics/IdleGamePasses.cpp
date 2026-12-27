// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "IdleGamePasses.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "RendererLifetime.hpp"
#include "resources/ReplacementShaders.hpp"

#include <atomic>

namespace fo4hdr {
namespace {

// The effects seen with the game's own shader, on the thread that draws.
IdleGamePasses g_seen;
std::atomic<IdleGamePasses> g_idle{};

}  // namespace

IdleGamePasses ReadIdleGamePasses() noexcept { return g_idle.load(std::memory_order_relaxed); }

void ObserveGamePass(RenoDxShaderPass pass, bool foreign) noexcept
{
    if (pass == RenoDxShaderPass::gameDof) g_seen.distanceBlur = !foreign;
    // The pinned RenoDX name for what 1.10.163 draws its motion blur with.
    if (pass == RenoDxShaderPass::vignette) g_seen.motionBlur = !foreign;
}

void PublishIdleGamePasses(const HdrSettings& active) noexcept
{
    if (!SettingsShapePicture() || !g_gameplayReadyApplied.load(std::memory_order_acquire)) g_seen = {};
    g_idle.store({g_seen.distanceBlur && active.distanceBlurStrengthPercent == 0.0, g_seen.motionBlur},
        std::memory_order_relaxed);
}

}  // namespace fo4hdr
