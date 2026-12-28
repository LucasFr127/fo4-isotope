// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../OperatorConstants.hpp"
#include "../OperatorLutWorker.hpp"
#include "../RenoDxShaderIdentity.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"
#include "AffineResources.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <array>

namespace fo4hdr {

struct DrawObservation;

struct ReplacementShaderSet
{
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapA;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapB;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapNewA;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapNewB;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lut;
    // HDR's LUT on the scene's own texture, with the size of the drawn region. Null without typed reads from FP16.
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> lutInPlace;
    Microsoft::WRL::ComPtr<ID3D11Buffer> lutInPlaceConstants;
    AffineResources affine;
    // HDR's or SDR's temporal AA. SDR's draws only to dither its store.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> temporalAa;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> temporalAa2;
    // The same with film grain, which draws only while g_filmGrain has a sheet.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> temporalAa2Grain;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> fxaa;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> video;
    // HDR and SDR alike, and only while Distance Blur Strength is not 100%.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> gameDepthOfField;
    // The sky's gradient without the game's dither: HDR, hosted and SDR alike.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> skyDome;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> skyDomeTextured;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> bloomBright;
    // HDR's and hosted HDR's averages of the picture before the LUT.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneDownsample;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur3;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur5;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur7;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur9;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur11;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur13;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sceneBlur15;
    // SDR-mode set; it holds no HDR programs, and only a selected operator
    // needs the table and sampler below.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapASdr;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapBSdr;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapNewASdr;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> toneMapNewBSdr;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lutSdr;
    // Hosted-HDR set: the HDR tone maps above and a LUT that writes the host's
    // scene format, plain or contained for a target without negative values.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lutHosted;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lutHostedContained;
    // SDR's or hosted HDR's LUT with film grain, and the contained one, for a pass after which
    // nothing averages frames.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lutGrain;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> lutContainedGrain;
    // Ends SDR-mode or hosted substitution for the device generation.
    bool sdrSubstitutionDisabled{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> bypassConstants;
    Microsoft::WRL::ComPtr<ID3D11Buffer> operatorConstants;
    // operatorConstants for each DitherTarget after none, in its order. Without one such
    // draws stay undithered, and temporal AA leaves the shared UI encoding and film grain to the
    // seed pass; SDR and hosted HDR, which have no seed pass, draw without grain.
    std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, 3> ditheredOperatorConstants;
    Microsoft::WRL::ComPtr<ID3D11Buffer> lutProfileConstants;
    OperatorConstants lutProfileKey{};
    bool lutProfileKeyReady{};
    Microsoft::WRL::ComPtr<ID3D11Texture3D> operatorLut;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> operatorLutSrv;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> operatorLutSampler;
    OperatorLutBuildRequest operatorLutKey{};
    OperatorConstants configurationKey{};
    std::uint64_t configurationGeneration{};
    bool configurationReady{};
    ID3D11Device* device{};
};

extern ReplacementShaderSet g_replacements;
inline constexpr StatusMessage kAffineWaitingStatus{"Waiting for a color grading draw."};
// The Grading Method row's note; its text is null while Affine grades the draw.
extern StatusMessage g_affineStatus;
bool ReplacementProgramsReady() noexcept;
bool ReplacementConstantBuffersReady() noexcept;
bool ReplacementSetMatchesConfiguration() noexcept;
ID3D11PixelShader* FindReplacement(RenoDxShaderPass) noexcept;
// Null for a neutral pass, so its original shader draws.
ID3D11PixelShader* FindSdrReplacement(RenoDxShaderPass) noexcept;
// Whether another mod's shader stays on this pass instead of giving way.
[[nodiscard]] bool KeepsForeignShader(RenoDxShaderPass) noexcept;
// The passes DecideHostedDraw replaces, in gameplay, while the host still reports HDR.
ID3D11PixelShader* FindHostedReplacement(RenoDxShaderPass) noexcept;
// Production HDR in gameplay, on a display that still shows it.
[[nodiscard]] bool HdrReplacementsReady() noexcept;
// Whether the active mode's replacements draw the picture, so that the settings apply.
[[nodiscard]] bool SettingsShapePicture() noexcept;
void DisableSdrSubstitution() noexcept;
void ResetReplacementShaders() noexcept;
bool BuildReplacementShaders(ID3D11Device*) noexcept;
// Requires the SDR latch, so the constants carry the SDR operator mode.
bool BuildSdrReplacementShaders(ID3D11Device*) noexcept;
// Requires the hosted-HDR latch, so the constants carry the HDR operator mode.
bool BuildHostedReplacementShaders(ID3D11Device*) noexcept;
bool PublishReplacementSettings(ID3D11DeviceContext*, const HdrSettings&, std::uint64_t generation) noexcept;
bool PublishReplacementLut(ID3D11Device*, ID3D11DeviceContext*,
    const OperatorLutBuildResult&, const HdrSettings&) noexcept;
// Drops the table once no mode reads it; the sampler stays for the next one.
void ReleaseReplacementLut() noexcept;
// Moves Film Grain to the current film frame and publishes it for the programs that add it. A
// changed source rebuilds its sheet here, about 10 ms on the CPU.
void CommitFilmGrainAtEndPresent(ID3D11Device*, ID3D11DeviceContext*) noexcept;
// The store a replacement's color target rounds to while Dithering is on; TAA writes its
// color to the second target.
[[nodiscard]] DitherTarget DrawDitherTarget(const DrawObservation&) noexcept;
// The operator constants for a production, SDR or hosted draw, with its dither target.
[[nodiscard]] ID3D11Buffer* OperatorConstantsFor(const DrawObservation&) noexcept;
// Their copy for temporal AA that stores the shared UI encoding; may be null.
[[nodiscard]] ID3D11Buffer* TemporalStoreConstants() noexcept;
// For SDR's temporal AA and a LUT pass with film grain: the copy for the store, or for one without
// a dither the copy above, which both store exactly and which, unlike operatorConstants, holds the
// grain's place.
[[nodiscard]] ID3D11Buffer* FilmGrainConstantsFor(const DrawObservation&) noexcept;
// Whether the picture takes grain now, wherever that is added.
[[nodiscard]] bool GrainReady() noexcept;
// Whether the draw binds a LUT pass with film grain.
[[nodiscard]] bool LutDrawsGrain(const DrawObservation&) noexcept;

} // namespace fo4hdr
