// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

namespace fo4hdr {

// While Fade in the Dark is on, the draw of the game's character light reads a lower light level in dark places
// (CharacterLightFade.cs.hlsl). It is known by what it reads, so another mod's program for it fades too.
class ScopedCharacterLightFade
{
public:
    // The game draws this light as six indices; other draws are left alone at once.
    ScopedCharacterLightFade(ID3D11DeviceContext* context, const DrawObservation& record, bool sixIndices) noexcept
    {
        if (sixIndices) Begin(context, record);
    }
    ~ScopedCharacterLightFade() noexcept
    {
        if (level_) End();
    }
    ScopedCharacterLightFade(const ScopedCharacterLightFade&) = delete;
    ScopedCharacterLightFade& operator=(const ScopedCharacterLightFade&) = delete;

private:
    void Begin(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
    void End() noexcept;

    ID3D11DeviceContext* context_{};
    // The game's light level, set while the lower one is bound.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> level_;
};

// At the end of Present: creates or releases what the fade needs as the setting does.
void CommitCharacterLightFadeAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetCharacterLightFade() noexcept;

} // namespace fo4hdr
