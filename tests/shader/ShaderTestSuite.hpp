// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderReference.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

int VerifyOperatorLutSampling(ID3D11Device& device, ID3D11DeviceContext& context, bool benchmark);

// One operator table measured on CPU and GPU against its analytical response,
// at an explicit lattice edge (0 is the measured edge). It prints its line like
// the operator-lut section and qualifies when it meets the size gates every
// table keeps, with all neutral bounds at the defaults and the tint bound
// elsewhere.
struct OperatorLutCaseRequest
{
    fo4hdr::ProductionToneMapperAlgorithm algorithm{};
    double peak{};
    fo4hdr::ToneMapperParameters parameters{};
    fo4hdr::OperatorLutTarget target{fo4hdr::OperatorLutTarget::hdr10};
    std::uint32_t edge{};
};

struct OperatorLutCaseOutcome
{
    int failures{};
    bool qualifies{};
    double cpuMaximumDeltaEItp{};
    double gpuMaximumDeltaEItp{};
};

// The requests' tables are baked and measured concurrently; their lines print in
// request order.
[[nodiscard]] std::vector<OperatorLutCaseOutcome> MeasureOperatorLutCases(
    ID3D11Device& device, ID3D11DeviceContext& context, std::span<const OperatorLutCaseRequest> requests);
[[nodiscard]] const char* OperatorLutName(fo4hdr::ProductionToneMapperAlgorithm algorithm);

// What an opt-in LUT-size qualification run covers. A nonempty operator name
// limits it to that operator's tables, looks included; a film or a print then
// limits spektrafilm's to the pairs with them.
struct QualificationScope
{
    std::string_view operatorName;
    std::string_view film;
    std::string_view print;
};
// Each run prints its measurements.
// CPU edge search: the smallest edges at which the defaults, then every control, qualify.
int SearchOperatorLutEdges(const QualificationScope& scope);
// The defaults at the size peaks.
int VerifyOperatorLutPeaks(ID3D11Device& device, ID3D11DeviceContext& context, const QualificationScope& scope);
// Each control's passing ticks at the sweep peaks, and at the SDR whites.
int SweepHdrOperatorRecommendations(ID3D11Device& device, ID3D11DeviceContext& context,
    const QualificationScope& scope);
int SweepSdrOperatorRecommendations(ID3D11Device& device, ID3D11DeviceContext& context,
    const QualificationScope& scope);
// Each built AgX or OpenDRT look's controls, at the sweep peaks and at its SDR white.
int SweepAgxLookRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, const QualificationScope& scope);
int SweepOpenDrtLookRecommendations(ID3D11Device& device, ID3D11DeviceContext& context,
    const QualificationScope& scope);
// Every control of every spektrafilm film and print pair.
int SweepSpektrafilmPairRecommendations(ID3D11Device& device, ID3D11DeviceContext& context,
    const QualificationScope& scope);

namespace fo4hdr::tests::gpu {

bool VerifyArmorEncodedComposition(Device& device, bool benchmark=false);

// GT7's per-pixel shader path against its CPU reference, HDR and SDR.
void VerifyGt7Operator(Device& device);
// sigmoid's per-pixel shader path against its CPU reference, HDR and SDR.
void VerifySigmoidOperator(Device& device);
// flim's per-pixel shader path against its CPU reference, HDR and SDR.
void VerifyFlimOperator(Device& device);
// Kinematic's, Dynamic's, Cinematic DRT's and 3DCF's per-pixel shader paths against their
// CPU references, HDR and SDR (LibreDtLabOperatorTests.cpp).
void VerifyLibreDtLabOperators(Device& device);
// Local Tone Mapping's compute passes against its model and the tone-map programs with and
// without the stage (LocalToneMappingTests.cpp); it runs the two cases below first and last.
void VerifyLocalToneMapping(Device& device);
// Local Tone Mapping's double-precision model (LocalToneMappingModelTests.cpp).
void VerifyLocalToneMappingModel();
// The stage around a hooked draw, and its resources when creation fails, through the
// production context hooks (LocalToneMappingContextTests.cpp).
void VerifyLocalToneMappingContext(Device& device);
// The game's composites and the tone map that reads their textures, through the same hooks.
void VerifySceneLightContext(Device& device);

void VerifyCalibrationPatterns(Device& device);

void VerifyContextQuerySafety();

void VerifyFrameTrace(Device& device);

void VerifyDirectPresentation(Device& device);
void VerifyPublicPresentationOutput(Device& device);

void VerifyPresentationResize(Device& device);
void VerifySdrPresentationResize(Device& device);
void VerifyLoadedModules(Device& device);
void VerifyContextStateSwap(Device& device);
void VerifyHdrCandidateRejection(Device& device);
void VerifyRendererReports(Device& device);

void VerifyPresentationSwapChain(Device& device);

void VerifySharedUiComposition(Device& device);

void BenchmarkDirectPresentation(Device& device, bool compareHiddenOverlay = false);

void BenchmarkCreativeGrade(Device& device);
// Tone map A at 2560x1440 without the stage, and with its six compute passes first.
void BenchmarkLocalToneMapping(Device& device);

void VerifyGt7OperatorAndUi(Device& device);

void VerifyGt7OfficialReference(Device& device);

void VerifyLayerTransferReference(Device& device);

void VerifyAffineState(Device& device);

void VerifyNativeVanillaGradeRemoval(Device& device);

void VerifyScopedPixelBindingRestoration(Device& device);

void VerifyPresentationProxy(Device& device);

void VerifyOutputDither(Device& device);
void VerifyStoreDither(Device& device);
void VerifyColorProcessingSites(Device& device);
void VerifyGameDepthOfField(Device& device);
// The averages of the game's blurs between the tone map and the LUT (SceneBlurTests.cpp).
void VerifySceneBlur(Device& device);
// The game's composites, whose fog brightens what is past white (FogCompositeTests.cpp).
void VerifyFogComposites(Device& device);
// The LUT pass on the scene's own texture, without the game's copy before it (InPlaceGradeTests.cpp).
void VerifyInPlaceGrade(Device& device);
// The levels of the picture before the Tone Curve, in every output (ToneCurveHistogramTests.cpp).
void VerifyToneCurveHistogram(Device& device);
void VerifySkyDome(Device& device);
// What the tone maps do to the scene's light itself (SceneLightTests.cpp).
void VerifySceneLight(Device& device);
// Bloom's bright pass and the levels Soft Glow spreads it over (SoftGlowTests.cpp).
void VerifySoftGlow(Device& device);
// Neon tubes shaded round in a hooked context (NeonTubeTests.cpp).
void VerifyNeonTubes(Device& device);
// The light those tubes cast on a wall, before a hooked tone map (NeonLightTests.cpp).
void VerifyNeonLight(Device& device);
// Neon signs as bright as Neon Brightness says (NeonBrightnessTests.cpp).
void VerifyNeonBrightness(Device& device);
// Auto Exposure's Dark Places and Bright Places in the tone maps, and its Speed and Steady Exposure around
// the game's eye adaptation draw (AutoExposureTests.cpp, EyeAdaptationTests.cpp, SteadyExposureTests.cpp).
void VerifyAutoExposure(Device& device);
void VerifyEyeAdaptation(Device& device);
void VerifySteadyExposure(Device& device);
// The game's character light, fading in the dark (CharacterLightTests.cpp).
void VerifyCharacterLight(Device& device);
// Halation's passes and the tone maps with its light (HalationTests.cpp).
void VerifyHalation(Device& device);
void VerifyFilmGrain(Device& device);
// Film grain behind an upscaler that follows SDR's LUT pass (UpscaledGrainTests.cpp).
void VerifyUpscaledGrain(Device& device);
// A film grain sheet that raises every display code by the grain's scale, and an offset at which no
// copies of it mix in a small picture, where it would raise them by more.
[[nodiscard]] ComPtr<ID3D11ShaderResourceView> LiftingSheet(ID3D11Device& gpu);
inline constexpr std::array<std::uint32_t, 2> kLiftingOffset{8U, 8U};
// Publishes that sheet as the film grain, with its place in the constants of the settings in force.
void LiftCodes(Device& device, float scale);

void VerifyPresentationState(Device& device);
void VerifyPresentationContext(Device& device);
void VerifyEnginePassScopes(Device& device);
void VerifyUnpairedSceneFallback(Device& device);
void VerifyNativeSceneInitialization(Device& device);
void VerifySharedUiContext(Device& device);
void VerifySdrOperatorPresentation(Device& device);
void VerifySharedUiFallback(Device& device);
void VerifyTemporalUiSeed(Device& device);
void VerifySharedSdrFrame(Device& device);
void VerifyUiBackdrop(Device& device);
void VerifySkyDomeContext(Device& device);
void VerifyAutoPeak(Device& device);
// The settings of night, interiors and places in the renderer (SceneCommitTests.cpp).
void VerifySceneCommits(Device& device);
void VerifyArmorWithoutTypedUav(Device& device);

void VerifyUiRelativeTemporalTransport(TestedToneMapper toneMapper);

void VerifyShippingPixelShaders(Device& device);

void VerifyLutGradeProfiles(Device& device);

}  // namespace fo4hdr::tests::gpu
