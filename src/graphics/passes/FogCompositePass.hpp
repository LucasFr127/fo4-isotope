// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fo4hdr {

// The game's deferred composites, and another mod's versions of them, let bright surfaces resist the fog by the square
// of their mean light, which brightens them without end past white. This is a copy of such a program that takes no mean
// for more than twice white, or empty where the program is not of that form.
[[nodiscard]] std::vector<std::uint32_t> LimitFogMean(std::span<const std::byte> composite);

// Ties such a copy to the shader it stands in for, which keeps it alive.
void KeepFogLimitedCopy(ID3D11PixelShader* composite, ID3D11PixelShader* limited) noexcept;

// Draws a composite's copy in its place while the active mode, HDR or SDR, draws the picture.
class ScopedFogLimit
{
public:
    // The game draws its composites as full-screen indexed triangles; other draws are left alone at once.
    ScopedFogLimit(ID3D11DeviceContext* context, bool indexedTriangle) noexcept;
    ~ScopedFogLimit() noexcept;
    ScopedFogLimit(const ScopedFogLimit&) = delete;
    ScopedFogLimit& operator=(const ScopedFogLimit&) = delete;

private:
    ID3D11DeviceContext* context_{};
    // Set while the copy is bound.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> composite_;
};

} // namespace fo4hdr
