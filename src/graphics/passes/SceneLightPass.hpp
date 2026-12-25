// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <d3d11.h>

#include <array>
#include <cstdint>

namespace fo4hdr {

// Remembers the textures the game's deferred composites read, from any full-screen indexed triangle
// that binds them as a composite does: by slot, format and size, which holds on every runtime, for
// another mod's composite shaders and under dynamic resolution. Returns at once for any other draw
// and while no setting needs them.
void ObserveSceneSurfaces(ID3D11DeviceContext* context, bool indexedTriangle) noexcept;

// Remembers that this frame's fog draws with a limit on what bright surfaces resist it by, which
// the tone map reckons with. Returns at once while no setting needs it.
void ObserveLimitedFog() noexcept;

// Remembers the two light textures a compute pass of the game is about to write, for the composites to
// be told from ones that still have an earlier frame's bound. Returns at once while no setting needs them.
void ObserveTiledLight(ID3D11DeviceContext* context) noexcept;

// Measures the light on this frame's surfaces for a tone map that draws `region` pixels; false when
// the frame's surfaces are not all known or the pass could not run. The caller has checked that
// owned work is safe on this draw.
[[nodiscard]] bool MeasureSceneLight(
    ID3D11DeviceContext* context, const std::array<std::uint32_t, 2>& region) noexcept;

} // namespace fo4hdr
