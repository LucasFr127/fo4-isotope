// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "../DrawObservation.hpp"
#include "../resources/LocalToneMappingResources.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <array>

namespace fo4hdr {

// Local Tone Mapping and Halation around a draw of one of this renderer's
// tone-map programs, in HDR, hosted and SDR presentation. Before the frame's first full-screen
// tone map they run on that draw's own scene, exposure fusion first, and bind the coefficients
// at t10 and the light the film sends back at t11, with one sampler at s4. While a setting reads the
// game's surfaces, their light is measured there too and bound at t8, with the surfaces at
// t9 and from t12, and while Soft Glow is on, its bloom takes the game's slot. Every other
// draw of those programs, bypass settings included, binds none, so the program leaves the scene exactly
// as it was. After the draw the slots are restored. Production health and hosted or SDR
// substitution are never touched.
class ScopedLocalToneMappingDraw
{
public:
    // replacementDraws: the draw runs with production, hosted or SDR settings, so the
    // stage may run for it.
    ScopedLocalToneMappingDraw(
        ID3D11DeviceContext* context, const DrawObservation& record, bool replacementDraws) noexcept;
    ~ScopedLocalToneMappingDraw() noexcept;
    ScopedLocalToneMappingDraw(const ScopedLocalToneMappingDraw&) = delete;
    ScopedLocalToneMappingDraw& operator=(const ScopedLocalToneMappingDraw&) = delete;

private:
    ID3D11DeviceContext* context_{};
    std::array<ID3D11ShaderResourceView*, kToneMapStageSlots + kTiledLightSlots> previousViews_{};
    // The game's bloom and its slot, while another is bound there.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> previousBloom_;
    UINT bloomSlot_{};
    ID3D11SamplerState* previousSampler_{};
};

// Another mod can draw a picture of its own with a tone map's shader, without the game's mask of materials. What runs
// once a frame is not for that one.
[[nodiscard]] bool DrawsGamePicture(ID3D11DeviceContext* context) noexcept;

// Follows the average that the game makes of its scene for the bloom, from the draw that makes it to the one that
// reads it, both before the tone map. The guide pass takes it where it fits.
void ObserveSceneAverage(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;

} // namespace fo4hdr
