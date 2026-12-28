// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "../resources/ComputeImage.hpp"

#include <d3d11.h>

namespace fo4hdr {

// The finished scene a tone map is about to read, and the part of it that the tone map draws.
struct NeonLightInput
{
    ID3D11ShaderResourceView* scene{};
    ImageExtent region{};
};

// Adds the light that this frame's neon tubes cast on the surfaces behind them to the scene itself, once a
// frame. False where it left the scene as it was, as without neon in the frame. The caller has checked that owned work
// is safe on this draw.
[[nodiscard]] bool AddNeonLight(ID3D11DeviceContext* context, const NeonLightInput& input) noexcept;

} // namespace fo4hdr
