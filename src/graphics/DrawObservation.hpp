// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "d3d11/ContextQuerySafety.hpp"
#include "RenoDxShaderIdentity.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace fo4hdr {

struct DrawObservation
{
    bool immediate{};
    std::uint64_t generation{};
    ContextQuerySafety computeQueries{};
    ID3D11RenderTargetView* currentPrimaryRtv{};
    ID3D11RenderTargetView* currentSecondaryRtv{};
    bool currentSinglePresentationTarget{};
    RenoDxShaderPass currentPass{};
    bool currentPassKnown{};
    // Known through an engine pass scope, not stock bytecode; never original SDR evidence.
    bool currentPassForeign{};
    // The game's quarter-size average outside the interval in which it is a known pass, as before the tone map.
    bool averagesScene{};
    bool currentReplacementActive{};
    ID3D11PixelShader* expectedBoundShader{};
    // Which neon tube shader this one is, asked at most once for each bind.
    ID3D11PixelShader* neonShader{};
    std::optional<std::size_t> neonTube{};
    // Retain the native binding only while substituted so production can disable between draws.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> nativePixelShader;
    PipelinePassRequirement currentRequirement{PipelinePassRequirement::untracked};
};
using RenderTargetSetter = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
DrawObservation* FindDrawObservation(ID3D11DeviceContext*) noexcept;
// Lets go of the shaders held for a context whose device goes.
void ReleaseObservedShaders(ID3D11DeviceContext*) noexcept;
RenderTargetSetter OriginalRenderTargetSetter(ID3D11DeviceContext*) noexcept;
bool HasOriginalPixelShaderSetter(ID3D11DeviceContext*) noexcept;
void BindOriginalPixelShader(ID3D11DeviceContext*, ID3D11PixelShader*) noexcept;

} // namespace fo4hdr
