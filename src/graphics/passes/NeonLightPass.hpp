// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <d3d11.h>

#include <array>

namespace fo4hdr {

// Any view of the finished scene, and how large the picture in its corner is, in pixels. Under dynamic resolution the
// game's viewport can end within a pixel.
struct NeonLightInput
{
    ID3D11View* scene{};
    std::array<float, 2> region{};
};

// Adds the light that this frame's neon tubes cast on the surfaces behind them to the scene itself, once a
// frame. False where it left the scene as it was, as without neon in the frame. The caller has checked that owned work
// is safe.
[[nodiscard]] bool AddNeonLight(ID3D11DeviceContext* context, const NeonLightInput& input) noexcept;

} // namespace fo4hdr
