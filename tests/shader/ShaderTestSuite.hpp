// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "d3d11/GpuHarness.hpp"
#include "reference/ShaderReference.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"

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

// Opt-in LUT-size qualification runs; each prints its measurements. A nonempty
// operator name (ACES2, AgX or GT7) limits a run to that operator's tables,
// AgX's looks included.
// CPU edge search: the smallest edges at which the defaults, then every control, qualify.
int SearchOperatorLutEdges(std::string_view only);
// The defaults at the 39 size peaks.
int VerifyOperatorLutPeaks(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);
// Each control's passing ticks at the sweep peaks, and at the SDR whites.
int SweepHdrOperatorRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);
int SweepSdrOperatorRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);
// Each built AgX or OpenDRT look's controls, at the sweep peaks and at its SDR white.
int SweepAgxLookRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);
int SweepOpenDrtLookRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);
// Every control of spektrafilm's representative pairs, every film on the default
// paper and every paper under the default film.
int SweepSpektrafilmPairRecommendations(ID3D11Device& device, ID3D11DeviceContext& context, std::string_view only);

namespace fo4hdr::tests::gpu {

bool VerifyArmorEncodedComposition(Device& device, bool benchmark=false);

void VerifyCalibrationPatterns(Device& device);

void VerifyContextQuerySafety();

void VerifyFrameTrace(Device& device);

void VerifyDirectPresentation(Device& device);
void VerifyPublicPresentationOutput(Device& device);

void VerifyPresentationResize(Device& device);
void VerifyLoadedModuleExports();
void VerifyHdrCandidateRejection(Device& device);

void VerifyPresentationSwapChain(Device& device);

void VerifySharedUiComposition(Device& device);

void BenchmarkDirectPresentation(Device& device, bool compareHiddenOverlay = false);

void BenchmarkCreativeGrade(Device& device);

void VerifyGt7OperatorAndUi(Device& device);

void VerifyGt7OfficialReference(Device& device);

void VerifyLayerTransferReference(Device& device);

void VerifyAffineState(Device& device);

void VerifyNativeVanillaGradeRemoval(Device& device);

void VerifyScopedPixelBindingRestoration(Device& device);

void VerifyPresentationProxy(Device& device);

void VerifyOutputDitherExperiment(Device& device);

void VerifyPresentationState(Device& device);
void VerifyPresentationContext(Device& device);
void VerifyEnginePassScopes(Device& device);
void VerifyUnpairedSceneFallback(Device& device);
void VerifyNativeSceneInitialization(Device& device);
void VerifySharedUiContext(Device& device);
void VerifySdrOperatorPresentation(Device& device);
void VerifySharedUiFallback(Device& device);
void VerifySharedSdrFrame(Device& device);
void VerifyUiBackdrop(Device& device);

void VerifyUiRelativeTemporalTransport(TestedToneMapper toneMapper);

void VerifyShippingPixelShaders(Device& device);

void VerifyLutGradeProfiles(Device& device);

}  // namespace fo4hdr::tests::gpu
