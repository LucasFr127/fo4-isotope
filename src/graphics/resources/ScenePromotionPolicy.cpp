// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ScenePromotionPolicy.hpp"

#include <atomic>

namespace fo4hdr {
namespace {

std::atomic<DXGI_FORMAT> g_sceneTargetFormat{DXGI_FORMAT_R16G16B16A16_FLOAT};

}  // namespace

void LatchSceneTargetFormat(DXGI_FORMAT format) noexcept
{
    g_sceneTargetFormat.store(format, std::memory_order_release);
}

DXGI_FORMAT LatchedSceneTargetFormat() noexcept
{
    return g_sceneTargetFormat.load(std::memory_order_acquire);
}

bool LatchScenePromotion(bool hdrGeneration, bool highPrecision) noexcept
{
    LatchSceneTargetFormat(SceneTargetFormat(hdrGeneration, highPrecision));
    return hdrGeneration && highPrecision;
}

}  // namespace fo4hdr
