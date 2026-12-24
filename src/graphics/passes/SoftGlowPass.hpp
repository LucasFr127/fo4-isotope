// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "../resources/SoftGlowResources.hpp"

#include <d3d11.h>
#include <wrl/client.h>

namespace fo4hdr {

// The game's bloom as a tone map reads it.
struct SoftGlowInput
{
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bloom;
    SoftGlowSize size{};
    // The range of the tone map's ImageSpace constants, whose fifth register holds the bloom's scale.
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    UINT first{};
    UINT count{};
    bool scaleFirst{};
};

// Spreads part of the frame's bloom over wider levels and returns the texture that the tone map reads in
// its place: null when the frame already did, or when Present has not made images of this size yet, which
// the call asks for. The caller has checked that owned work is safe on this draw.
[[nodiscard]] ID3D11ShaderResourceView* RunSoftGlow(
    ID3D11DeviceContext* context, const SoftGlowInput& input) noexcept;

} // namespace fo4hdr
