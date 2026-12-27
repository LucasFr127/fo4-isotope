// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The LUT pass on the scene's own texture. When an odd number of the game's effects ran, the game copies the finished
// scene into a second texture, from which the LUT pass writes it right back. FO4Isotope holds that copy back and grades
// the scene where it lies.

#pragma once

#include "../DrawObservation.hpp"

#include <d3d11.h>
#include <atomic>

namespace fo4hdr {

extern std::atomic<bool> g_sceneCopyHeld;

// Whether the draw is that copy and now waits, so that it must not run.
[[nodiscard]] bool HoldSceneCopy(
    ID3D11DeviceContext* context, const DrawObservation& record, bool indexedTriangle) noexcept;
// Whether the LUT's draw, which runs with production settings, is done in place. If not, the draw itself makes the
// copy first, as any other work does.
[[nodiscard]] bool GradeSceneInPlace(
    ID3D11DeviceContext* context, const DrawObservation& record, bool production) noexcept;
void MakeHeldSceneCopy(ID3D11DeviceContext* context) noexcept;
void ForgetHeldSceneCopy() noexcept;

// For every call that the context hooks forward and that could read the copy or change what it takes.
inline void SettleSceneCopy(ID3D11DeviceContext* context) noexcept
{
    if (g_sceneCopyHeld.load(std::memory_order_relaxed)) MakeHeldSceneCopy(context);
}

} // namespace fo4hdr
