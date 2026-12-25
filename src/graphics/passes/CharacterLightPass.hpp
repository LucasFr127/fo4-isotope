// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

namespace fo4hdr {

// While Fade in the Dark is on, or the settings make the game's character light stronger, its draw reads another
// light level than the game's (CharacterLightLevel.cs.hlsl). It is known by what it reads, so another mod's program
// for it does too.
class ScopedCharacterLightLevel
{
public:
    // The game draws this light as six indices; other draws are left alone at once.
    ScopedCharacterLightLevel(ID3D11DeviceContext* context, const DrawObservation& record, bool sixIndices) noexcept
    {
        if (sixIndices) Begin(context, record);
    }
    ~ScopedCharacterLightLevel() noexcept
    {
        if (level_) End();
    }
    ScopedCharacterLightLevel(const ScopedCharacterLightLevel&) = delete;
    ScopedCharacterLightLevel& operator=(const ScopedCharacterLightLevel&) = delete;

private:
    void Begin(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
    void End() noexcept;

    ID3D11DeviceContext* context_{};
    // The game's light level, set while the other one is bound.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> level_;
};

// At the end of Present: creates or releases what the draw needs as the settings do.
void CommitCharacterLightLevelAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetCharacterLightLevel() noexcept;
// Whether the light may have these strengths. One stronger than the game's needs the level above, or the game's light
// meter, which sees it, could raise it without end.
[[nodiscard]] bool CharacterLightSettles(const LightingSettings& lighting) noexcept;

} // namespace fo4hdr
