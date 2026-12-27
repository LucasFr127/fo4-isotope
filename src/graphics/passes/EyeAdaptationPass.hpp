// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>

namespace fo4hdr {

// While Auto Exposure's Speed is not 100% or Full Adaptation is on, the game's eye adaptation draw stores the light
// level that EyeAdaptation.cs.hlsl works out. Everything that reads the game's level then follows.
class ScopedEyeAdaptation
{
public:
    ScopedEyeAdaptation(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
    ~ScopedEyeAdaptation() noexcept;
    ScopedEyeAdaptation(const ScopedEyeAdaptation&) = delete;
    ScopedEyeAdaptation& operator=(const ScopedEyeAdaptation&) = delete;

private:
    // Set while the draw reads our level.
    ID3D11DeviceContext* context_{};
    std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 2> gameInputs_;
};

// At the end of Present: creates or releases what the draw needs as the settings do.
void CommitEyeAdaptationAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetEyeAdaptation() noexcept;

} // namespace fo4hdr
