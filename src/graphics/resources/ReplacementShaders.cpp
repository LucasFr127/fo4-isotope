// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Copyright (c) 2025 Carlos Lopez Jr.
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/shaders/draw.hlsl
//
// Fallout 4 shader identities and tone/LUT seams use the pinned RenoDX facts.
// The exact-backbuffer FP16 proxy and UI-relative transport adapt
// clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/
// src/games/fallout4/addon.cpp and src/mods/swapchain_v2.hpp.
// RenoDX material retains its MIT permission in THIRD_PARTY_NOTICES.md.
// Native hooks, generation ownership, settings, grading integration and direct
// display output are project implementations of the Fallout 4 and DXGI contracts.

#include "ReplacementShaders.hpp"
#include "ComputeImage.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/output/NativeLutObservation.hpp"
#include "FilmGrainResources.hpp"
#include "PresentationResources.hpp"
#include "../DisplayDiscovery.hpp"
#include "../GraphicsDiagnostics.hpp"
#include "../RendererLifetime.hpp"
#include "../HostedPresentation.hpp"
#include "../LiveSettings.hpp"
#include "../DrawObservation.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>
#include <algorithm>
#include <span>
#include <cstddef>
#include <cstring>
#include <utility>

namespace fo4hdr {
using Microsoft::WRL::ComPtr;

ReplacementShaderSet g_replacements;
StatusMessage g_affineStatus = kAffineWaitingStatus;

// A pass's first row is its usual program; Find...Replacement or the draw picks any other.
struct ReplacementProgram
{
    RenoDxShaderPass pass;
    std::span<const std::byte> bytecode;
    ComPtr<ID3D11PixelShader> ReplacementShaderSet::*destination;
};

constexpr ReplacementProgram kReplacementPrograms[]{
    {RenoDxShaderPass::toneMapA, generated::kToneMapA, &ReplacementShaderSet::toneMapA},
    {RenoDxShaderPass::toneMapB, generated::kToneMapB, &ReplacementShaderSet::toneMapB},
    {RenoDxShaderPass::toneMapNewA, generated::kToneMapNewA, &ReplacementShaderSet::toneMapNewA},
    {RenoDxShaderPass::toneMapNewB, generated::kToneMapNewB, &ReplacementShaderSet::toneMapNewB},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLut, &ReplacementShaderSet::lut},
    {RenoDxShaderPass::taa, generated::kTemporalAa, &ReplacementShaderSet::temporalAa},
    {RenoDxShaderPass::taa2, generated::kTemporalAa2, &ReplacementShaderSet::temporalAa2},
    {RenoDxShaderPass::taa2, generated::kTemporalAa2Grain, &ReplacementShaderSet::temporalAa2Grain},
    {RenoDxShaderPass::fxaa, generated::kFxaa, &ReplacementShaderSet::fxaa},
    {RenoDxShaderPass::video, generated::kVideo, &ReplacementShaderSet::video},
    {RenoDxShaderPass::gameDof, generated::kGameDepthOfField, &ReplacementShaderSet::gameDepthOfField},
    {RenoDxShaderPass::skyDome, generated::kSkyDome, &ReplacementShaderSet::skyDome},
    {RenoDxShaderPass::skyDomeTextured, generated::kSkyDomeTextured, &ReplacementShaderSet::skyDomeTextured},
    {RenoDxShaderPass::bloomBright, generated::kBloomBrightPass, &ReplacementShaderSet::bloomBright},
    {RenoDxShaderPass::sceneDownsample, generated::kSceneDownsample, &ReplacementShaderSet::sceneDownsample},
    {RenoDxShaderPass::sceneBlur3, generated::kSceneBlur3, &ReplacementShaderSet::sceneBlur3},
    {RenoDxShaderPass::sceneBlur5, generated::kSceneBlur5, &ReplacementShaderSet::sceneBlur5},
    {RenoDxShaderPass::sceneBlur7, generated::kSceneBlur7, &ReplacementShaderSet::sceneBlur7},
    {RenoDxShaderPass::sceneBlur9, generated::kSceneBlur9, &ReplacementShaderSet::sceneBlur9},
    {RenoDxShaderPass::sceneBlur11, generated::kSceneBlur11, &ReplacementShaderSet::sceneBlur11},
    {RenoDxShaderPass::sceneBlur13, generated::kSceneBlur13, &ReplacementShaderSet::sceneBlur13},
    {RenoDxShaderPass::sceneBlur15, generated::kSceneBlur15, &ReplacementShaderSet::sceneBlur15}
};

constexpr ReplacementProgram kSdrReplacementPrograms[]{
    {RenoDxShaderPass::toneMapA, generated::kToneMapASdr, &ReplacementShaderSet::toneMapASdr},
    {RenoDxShaderPass::toneMapB, generated::kToneMapBSdr, &ReplacementShaderSet::toneMapBSdr},
    {RenoDxShaderPass::toneMapNewA, generated::kToneMapNewASdr, &ReplacementShaderSet::toneMapNewASdr},
    {RenoDxShaderPass::toneMapNewB, generated::kToneMapNewBSdr, &ReplacementShaderSet::toneMapNewBSdr},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutSdr, &ReplacementShaderSet::lutSdr},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutSdrGrain, &ReplacementShaderSet::lutGrain},
    {RenoDxShaderPass::taa, generated::kTemporalAaSdr, &ReplacementShaderSet::temporalAa},
    {RenoDxShaderPass::taa2, generated::kTemporalAa2Sdr, &ReplacementShaderSet::temporalAa2},
    {RenoDxShaderPass::taa2, generated::kTemporalAa2SdrGrain, &ReplacementShaderSet::temporalAa2Grain},
    {RenoDxShaderPass::gameDof, generated::kGameDepthOfField, &ReplacementShaderSet::gameDepthOfField},
    {RenoDxShaderPass::skyDome, generated::kSkyDome, &ReplacementShaderSet::skyDome},
    {RenoDxShaderPass::skyDomeTextured, generated::kSkyDomeTextured, &ReplacementShaderSet::skyDomeTextured},
    {RenoDxShaderPass::bloomBright, generated::kBloomBrightPass, &ReplacementShaderSet::bloomBright}
};

// A pass of one setting, whose game shader draws the same picture while that is at its default.
[[nodiscard]] bool OptionalPassNeutral(RenoDxShaderPass pass) noexcept
{
    switch (pass)
    {
    case RenoDxShaderPass::gameDof: return g_activeSettings.distanceBlurStrengthPercent == 100.0;
    case RenoDxShaderPass::bloomBright: return !SoftGlowActive(g_activeSettings);
    default: return false;
    }
}

constexpr ReplacementProgram kHostedReplacementPrograms[]{
    {RenoDxShaderPass::toneMapA, generated::kToneMapA, &ReplacementShaderSet::toneMapA},
    {RenoDxShaderPass::toneMapB, generated::kToneMapB, &ReplacementShaderSet::toneMapB},
    {RenoDxShaderPass::toneMapNewA, generated::kToneMapNewA, &ReplacementShaderSet::toneMapNewA},
    {RenoDxShaderPass::toneMapNewB, generated::kToneMapNewB, &ReplacementShaderSet::toneMapNewB},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutHosted, &ReplacementShaderSet::lutHosted},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutHostedContained,
        &ReplacementShaderSet::lutHostedContained},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutHostedGrain, &ReplacementShaderSet::lutGrain},
    {RenoDxShaderPass::lut, generated::kCreativeGradeLutHostedContainedGrain,
        &ReplacementShaderSet::lutContainedGrain},
    {RenoDxShaderPass::gameDof, generated::kGameDepthOfField, &ReplacementShaderSet::gameDepthOfField},
    {RenoDxShaderPass::skyDome, generated::kSkyDome, &ReplacementShaderSet::skyDome},
    {RenoDxShaderPass::skyDomeTextured, generated::kSkyDomeTextured, &ReplacementShaderSet::skyDomeTextured},
    {RenoDxShaderPass::bloomBright, generated::kBloomBrightPass, &ReplacementShaderSet::bloomBright},
    {RenoDxShaderPass::sceneDownsample, generated::kSceneDownsample, &ReplacementShaderSet::sceneDownsample},
    {RenoDxShaderPass::sceneBlur3, generated::kSceneBlur3, &ReplacementShaderSet::sceneBlur3},
    {RenoDxShaderPass::sceneBlur5, generated::kSceneBlur5, &ReplacementShaderSet::sceneBlur5},
    {RenoDxShaderPass::sceneBlur7, generated::kSceneBlur7, &ReplacementShaderSet::sceneBlur7},
    {RenoDxShaderPass::sceneBlur9, generated::kSceneBlur9, &ReplacementShaderSet::sceneBlur9},
    {RenoDxShaderPass::sceneBlur11, generated::kSceneBlur11, &ReplacementShaderSet::sceneBlur11},
    {RenoDxShaderPass::sceneBlur13, generated::kSceneBlur13, &ReplacementShaderSet::sceneBlur13},
    {RenoDxShaderPass::sceneBlur15, generated::kSceneBlur15, &ReplacementShaderSet::sceneBlur15}
};

[[nodiscard]] bool HdrResourcesReady() noexcept
{
    return IsWideGamutGenerationReady(
        CurrentWideGamutReadiness(), g_presentation.colorDomainGeneration,
        g_evidence.resourceGeneration.load(std::memory_order_acquire));
}

[[nodiscard]] ID3D11PixelShader* FindReplacement(RenoDxShaderPass pass) noexcept
{
    if (!HdrResourcesReady()) return nullptr;
    const auto program = std::ranges::find(kReplacementPrograms, pass, &ReplacementProgram::pass);
    if (program == std::end(kReplacementPrograms)) return nullptr;
    if (OptionalPassNeutral(pass)) return nullptr;
    if (pass == RenoDxShaderPass::taa2 && g_filmGrain.sheet) return g_replacements.temporalAa2Grain.Get();
    return (g_replacements.*program->destination).Get();
}

// ENB applies its effects only when it receives the game's own shaders, and a
// host that shows HDR would cap an SDR replacement's image at paper white.
[[nodiscard]] bool SdrSubstitutionBlocked() noexcept
{
    return g_evidence.enbDetected.load(std::memory_order_acquire) ||
        g_hostedState.output.load(std::memory_order_acquire) != HostOutput::sdr;
}

[[nodiscard]] bool SdrReplacementsReady() noexcept
{
    return g_sdrModeActive.load(std::memory_order_acquire) &&
        !g_replacements.sdrSubstitutionDisabled && !SdrSubstitutionBlocked() &&
        g_replacements.device == g_rendererDevice.activeDevice &&
        ReplacementConstantBuffersReady() && ReplacementSetMatchesConfiguration();
}

// Loading screens and the main menu have no grain, as in HDR, whose whole path waits for gameplay.
[[nodiscard]] bool GrainReady() noexcept
{
    return g_filmGrain.sheet && TemporalStoreConstants() != nullptr &&
        g_gameplayReadyApplied.load(std::memory_order_acquire);
}

// Behind an upscaler that ran before the tone map, and without anti-aliasing, the LUT pass is the last of
// ours. An upscaler that still has to run would average the grain away, and detail of the scene with it.
// A menu that holds temporal AA off settles the picture too. SDR's own added the grain until then, but
// hosted HDR had none, so none may appear there with the menu.
[[nodiscard]] bool LutAddsGrain(RenoDxShaderPass pass) noexcept
{
    const auto& native = CurrentNativeLutObservation();
    const bool inPlay = g_sdrModeActive.load(std::memory_order_acquire) || native.settledInPlay;
    return pass == RenoDxShaderPass::lut && GrainReady() && native.pictureSettled && inPlay && !g_filmGrain.upscaled;
}

// Temporal AA usually writes the back buffer, or the LUT pass where an upscaler or a setting leaves
// no anti-aliasing. The game's own round to its 8 bits without a dither, which bands again what the
// passes before them dithered.
[[nodiscard]] bool SdrPassDithers(RenoDxShaderPass pass) noexcept
{
    constexpr std::array lastPasses{
        RenoDxShaderPass::lut, RenoDxShaderPass::taa, RenoDxShaderPass::taa2};
    return g_activeDithering && std::ranges::contains(lastPasses, pass) &&
        !(SdrSceneControlsNeutral(g_activeSettings) && SdrGradeControlsNeutral(g_activeSettings));
}

// True when the game's own shader draws the same picture.
[[nodiscard]] bool SdrPassNeutral(RenoDxShaderPass pass) noexcept
{
    switch (pass)
    {
    case RenoDxShaderPass::lut: return SdrGradeControlsNeutral(g_activeSettings);
    case RenoDxShaderPass::gameDof:
    case RenoDxShaderPass::bloomBright: return OptionalPassNeutral(pass);
    case RenoDxShaderPass::taa: return true;
    case RenoDxShaderPass::taa2: return !GrainReady();
    default: return SdrSceneControlsNeutral(g_activeSettings);
    }
}

// A foreign distance blur blends with another mod's constants and textures. A dither alone is not worth
// another mod's temporal AA: Community Shaders' keeps plants under water from shimmering.
bool KeepsForeignShader(RenoDxShaderPass pass) noexcept
{
    if (pass == RenoDxShaderPass::gameDof) return true;
    const bool temporal = pass == RenoDxShaderPass::taa || pass == RenoDxShaderPass::taa2;
    return temporal && g_sdrModeActive.load(std::memory_order_acquire) && SdrPassNeutral(pass);
}

[[nodiscard]] ID3D11PixelShader* FindSdrReplacement(RenoDxShaderPass pass) noexcept
{
    if (!SdrReplacementsReady()) return nullptr;
    const auto program = std::ranges::find(kSdrReplacementPrograms, pass, &ReplacementProgram::pass);
    if (program == std::end(kSdrReplacementPrograms)) return nullptr;
    if (LutAddsGrain(pass)) return g_replacements.lutGrain.Get();
    if (SdrPassNeutral(pass) && !SdrPassDithers(pass)) return nullptr;
    if (pass == RenoDxShaderPass::taa2 && GrainReady())
        return g_replacements.temporalAa2Grain.Get();
    return (g_replacements.*program->destination).Get();
}

// Menus and loading screens keep the game's shaders; the host shows them as SDR.
[[nodiscard]] bool HostedReplacementsReady() noexcept
{
    if (!g_hostedHdrActive.load(std::memory_order_acquire)) return false;
    const bool live = g_hostedState.matches.load(std::memory_order_acquire) &&
        g_gameplayReadyApplied.load(std::memory_order_acquire);
    if (!live || g_replacements.sdrSubstitutionDisabled) return false;
    return g_replacements.device == g_rendererDevice.activeDevice &&
        ReplacementConstantBuffersReady() && ReplacementSetMatchesConfiguration();
}

[[nodiscard]] ID3D11PixelShader* FindHostedReplacement(RenoDxShaderPass pass) noexcept
{
    if (!HostedReplacementsReady() || OptionalPassNeutral(pass)) return nullptr;
    const auto program = std::ranges::find(kHostedReplacementPrograms, pass, &ReplacementProgram::pass);
    if (program == std::end(kHostedReplacementPrograms)) return nullptr;
    if (LutAddsGrain(pass)) return g_replacements.lutGrain.Get();
    return (g_replacements.*program->destination).Get();
}

bool HdrReplacementsReady() noexcept
{
    return HdrPathRequested() && g_referenceHealthy && g_productionHealthy &&
        g_gameplayReadyApplied.load(std::memory_order_acquire) && ReferenceDisplayStillEligible();
}

bool SettingsShapePicture() noexcept
{
    if (g_hostedHdrActive.load(std::memory_order_acquire)) return HostedReplacementsReady();
    if (g_sdrModeActive.load(std::memory_order_acquire)) return SdrReplacementsReady();
    // A failed HDR attempt leaves no resources, but the next loaded save sets the health flags again.
    return HdrReplacementsReady() && HdrResourcesReady();
}

void DisableSdrSubstitution() noexcept
{
    if (g_replacements.sdrSubstitutionDisabled) return;
    g_replacements.sdrSubstitutionDisabled = true;
    RecordFailure(GraphicsObservationFailure::sdrBindingFailed);
}

void ResetReplacementShaders() noexcept
{
    g_replacements.configurationReady = false;
    g_replacements.configurationGeneration = 0;
    g_affineStatus = kAffineWaitingStatus;
    for (const auto programs : {std::span<const ReplacementProgram>(kReplacementPrograms),
             std::span<const ReplacementProgram>(kSdrReplacementPrograms),
             std::span<const ReplacementProgram>(kHostedReplacementPrograms)})
        for (const auto& program : programs) (g_replacements.*program.destination).Reset();
    g_replacements.lutInPlace.Reset();
    g_replacements.lutInPlaceConstants.Reset();
    ResetAffineResources(g_replacements.affine);
    g_replacements.sdrSubstitutionDisabled = false;
    g_replacements.bypassConstants.Reset();
    g_replacements.operatorConstants.Reset();
    for (auto& buffer : g_replacements.ditheredOperatorConstants) buffer.Reset();
    g_replacements.lutProfileConstants.Reset();
    g_replacements.lutProfileKeyReady = false;
    g_replacements.operatorLutSampler.Reset();
    g_replacements.operatorLutSrv.Reset();
    g_replacements.operatorLut.Reset();
    g_replacements.operatorLutKey = {};
    g_replacements.configurationKey = {};
    g_replacements.device = nullptr;
}

[[nodiscard]] bool UploadOperatorLut(
    ID3D11Device* device,
    const OperatorLutData& lut,
    ComPtr<ID3D11Texture3D>& texture,
    ComPtr<ID3D11ShaderResourceView>& srv) noexcept
{
    if (device == nullptr || !lut.IsValid()) return false;
    D3D11_TEXTURE3D_DESC textureDescription{};
    textureDescription.Width = lut.textureEdge;
    textureDescription.Height = lut.textureEdge;
    textureDescription.Depth = lut.textureEdge;
    textureDescription.MipLevels = 1;
    textureDescription.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    textureDescription.Usage = D3D11_USAGE_IMMUTABLE;
    textureDescription.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA textureData{
        lut.rgba16.data(),
        static_cast<UINT>(lut.textureEdge * 4U * sizeof(std::uint16_t)),
        static_cast<UINT>(lut.textureEdge * lut.textureEdge * 4U *
            sizeof(std::uint16_t))
    };
    if (FAILED(device->CreateTexture3D(&textureDescription,
            &textureData, texture.GetAddressOf())))
        return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC viewDescription{};
    viewDescription.Format = textureDescription.Format;
    viewDescription.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
    viewDescription.Texture3D.MostDetailedMip = 0;
    viewDescription.Texture3D.MipLevels = 1;
    return SUCCEEDED(device->CreateShaderResourceView(texture.Get(),
        &viewDescription, srv.GetAddressOf()));
}

constexpr std::array kDitherTargets{
    DitherTarget::r11g11b10Float, DitherTarget::unorm8, DitherTarget::sharedUi};

[[nodiscard]] ComPtr<ID3D11Buffer>& DitheredCopy(ReplacementShaderSet& set, DitherTarget target) noexcept
{
    return set.ditheredOperatorConstants[static_cast<std::size_t>(target) - 1];
}

[[nodiscard]] OperatorConstants ConstantsForTarget(
    const OperatorConstants& published, DitherTarget target) noexcept
{
    auto constants = published;
    constants.ditherTarget = static_cast<std::uint32_t>(target);
    constants.filmGrainOffset = g_filmGrain.offset;
    constants.filmGrainScale = g_filmGrain.scale;
    return constants;
}

// A copy that cannot be refreshed is dropped, so no draw reads stale settings.
void PublishDitheredOperatorConstants(
    ID3D11DeviceContext* context, const OperatorConstants& published) noexcept
{
    for (const auto target : kDitherTargets)
    {
        auto& buffer = DitheredCopy(g_replacements, target);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (!buffer) continue;
        if (FAILED(context->Map(buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            buffer.Reset();
            continue;
        }
        const auto constants = ConstantsForTarget(published, target);
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context->Unmap(buffer.Get(), 0);
    }
}

[[nodiscard]] bool PublishOperatorConstants(
    ID3D11DeviceContext* context,
    const HdrSettings& values,
    OperatorConstants& published) noexcept
{
    if (context == nullptr || !g_replacements.operatorConstants)
        return false;
    if (!BuildOperatorSettings(values, published))
        return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(g_replacements.operatorConstants.Get(), 0,
            D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return false;
    g_replacements.configurationReady = false;
    g_replacements.configurationGeneration = 0;
    std::memcpy(mapped.pData, &published, sizeof(published));
    context->Unmap(g_replacements.operatorConstants.Get(), 0);
    PublishDitheredOperatorConstants(context, published);
    return true;
}

void PublishReplacementConfiguration(
    const OperatorConstants& constants, std::uint64_t generation) noexcept
{
    g_replacements.configurationKey = constants;
    g_replacements.configurationGeneration = generation;
    g_replacements.configurationReady = true;
}

[[nodiscard]] bool PublishReplacementSettings(ID3D11DeviceContext* context,
    const HdrSettings& settings, std::uint64_t generation) noexcept
{
    OperatorConstants constants{};
    if (!PublishOperatorConstants(context, settings, constants)) return false;
    PublishReplacementConfiguration(constants, generation);
    return true;
}

[[nodiscard]] bool PublishReplacementLut(ID3D11Device* device,
    ID3D11DeviceContext* context, const OperatorLutBuildResult& result,
    const HdrSettings& settings) noexcept
{
    ComPtr<ID3D11Texture3D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    OperatorConstants constants{};
    if (!UploadOperatorLut(device, result.data, texture, srv) ||
        !PublishOperatorConstants(context, settings, constants))
        return false;
    g_replacements.operatorLut = std::move(texture);
    g_replacements.operatorLutSrv = std::move(srv);
    g_replacements.operatorLutKey = result.request;
    g_replacements.operatorLutKey.deviceGeneration = g_deviceGeneration;
    // The LUT cannot recover constant-only edits whose earlier Map
    // failed; retain their unpublished generation and error status.
    PublishReplacementConfiguration(constants, g_settingsGeneration);
    return true;
}

[[nodiscard]] bool CreateReplacementPrograms(ID3D11Device* device,
    ReplacementShaderSet& candidate, std::span<const ReplacementProgram> programs) noexcept
{
    for (const auto& program : programs)
    {
        if (program.bytecode.empty()) return false;
        if (FAILED(device->CreatePixelShader(program.bytecode.data(),
                program.bytecode.size(), nullptr,
                (candidate.*program.destination).GetAddressOf())))
            return false;
    }
    return true;
}

// The Colors page's lanes at their neutral defaults.
void ResetColorLanes(OperatorConstants& constants) noexcept
{
    const OperatorConstants neutral{};
    constants.saturationMethod = neutral.saturationMethod;
    constants.colorBoost = neutral.colorBoost;
    constants.densityExponent = neutral.densityExponent;
    constants.densityRange = neutral.densityRange;
    constants.splitTonePivot = neutral.splitTonePivot;
    constants.splitToneShadowGain = neutral.splitToneShadowGain;
    constants.splitToneHighlightGain = neutral.splitToneHighlightGain;
    constants.splitToneMidtoneGain = neutral.splitToneMidtoneGain;
    constants.splitToneFades = neutral.splitToneFades;
    constants.colorBalanceSlope = neutral.colorBalanceSlope;
    constants.colorBalanceOffset = neutral.colorBalanceOffset;
    constants.colorBalancePower = neutral.colorBalancePower;
}

[[nodiscard]] bool CreateReplacementConstants(ID3D11Device* device,
    ReplacementShaderSet& candidate, const OperatorConstants& settings) noexcept
{
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = sizeof(settings);
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    OperatorConstants bypass = settings;
    bypass.mode = 0U;
    bypass.uiTransportWhiteNits =
        static_cast<float>(kSceneReferenceWhiteNits);
    bypass.sceneExposureMultiplier = 1.0F;
    bypass.bloomStrength = 1.0F;
    bypass.distanceBlurChange = 0.0F;
    bypass.vanillaColorGradingStrength = 1.0F;
    bypass.contrastSlope = 1.0F;
    bypass.highlightsEv = 0.0F;
    bypass.shadowsEv = 0.0F;
    bypass.saturationScale = 1.0F;
    bypass.highlightSaturationScale = 1.0F;
    bypass.liveSettingsReserved = 0U;
    bypass.blacksStrength = 0.0F;
    bypass.colorGradingCurve = 0U;
    bypass.colorAdaptationRow0 = {1.0F, 0.0F, 0.0F, 0.0F};
    bypass.colorAdaptationRow1 = {0.0F, 1.0F, 0.0F, 0.0F};
    bypass.colorAdaptationRow2 = {0.0F, 0.0F, 1.0F, 0.0F};
    bypass.perHueActive = 0U;
    bypass.perHuePlaneA[3] = 0.0F;
    bypass.perHuePlaneB[3] = 0.0F;
    bypass.gradeLuminanceRemoval = 0.0F;
    bypass.gradeColorRemoval = 0.0F;
    bypass.contrastPivot = 0.18F;
    bypass.shadowContrastSlope = 1.0F;
    bypass.highlightContrastSlope = 1.0F;
    bypass.neutralImageControls = kAllImageControls;
    ResetColorLanes(bypass);
    D3D11_SUBRESOURCE_DATA bypassData{&bypass, 0, 0};
    if (FAILED(device->CreateBuffer(&description, &bypassData,
            &candidate.bypassConstants)))
        return false;

    description.Usage = D3D11_USAGE_DYNAMIC;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SUBRESOURCE_DATA operatorData{&settings, 0, 0};
    if (FAILED(device->CreateBuffer(&description, &operatorData,
            &candidate.operatorConstants)))
        return false;

    // Profile failure leaves the existing Fallback Grade controls available.
    (void)device->CreateBuffer(&description, &operatorData,
        &candidate.lutProfileConstants);
    // Without a dithered copy, draws to that target stay undithered.
    for (const auto target : kDitherTargets)
    {
        const auto dithered = ConstantsForTarget(settings, target);
        D3D11_SUBRESOURCE_DATA ditheredData{&dithered, 0, 0};
        (void)device->CreateBuffer(&description, &ditheredData, &DitheredCopy(candidate, target));
    }

    return true;
}

[[nodiscard]] bool UploadRetainedLut(ID3D11Device* device,
    ReplacementShaderSet& candidate) noexcept
{
    // The CPU cache survives device loss; only GPU resources are recreated.
    const auto key = OperatorLutKeyFor(g_activeSettings, ActiveOperatorLutTarget());
    const auto& retained = RetainedCpuLut(key.target);
    if (!retained || !PreparedOperatorLutMatches(retained->data, key)) return false;
    if (!UploadOperatorLut(device, retained->data,
            candidate.operatorLut, candidate.operatorLutSrv))
        return false;
    candidate.operatorLutKey = key;
    return true;
}

[[nodiscard]] bool CreateOperatorLutSampler(ID3D11Device* device,
    ReplacementShaderSet& candidate) noexcept
{
    D3D11_SAMPLER_DESC samplerDescription{};
    samplerDescription.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDescription.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samplerDescription.MinLOD = 0.0F;
    samplerDescription.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&samplerDescription,
            &candidate.operatorLutSampler)))
        return false;
    return true;
}

// Publishes the programs with the active settings' constants and operator table.
[[nodiscard]] bool PublishReplacementSet(ID3D11Device* device,
    ReplacementShaderSet& candidate) noexcept
{
    OperatorConstants settings{};
    if (!BuildOperatorSettings(settings)) return false;
    if (!CreateReplacementConstants(device, candidate, settings)) return false;
    // The sampler precedes any table, which may publish later from the worker.
    if (!CreateOperatorLutSampler(device, candidate)) return false;
    if (RequiresOperatorLut(settings.mode) && !UploadRetainedLut(device, candidate)) return false;
    candidate.configurationKey = settings;
    candidate.configurationGeneration = g_settingsGeneration;
    candidate.configurationReady = true;
    candidate.device = device;
    g_replacements = std::move(candidate);
    return true;
}

[[nodiscard]] bool BuildReplacementShaders(ID3D11Device* device) noexcept
{
    if (device == nullptr) return false;
    ReplacementShaderSet candidate;
    if (!CreateReplacementPrograms(device, candidate, kReplacementPrograms)) return false;
    // A failed optional grading allocation keeps the RGB Ratio renderer available.
    (void)BuildAffineResources(device, candidate.affine);
    // Without this one the game's copy before the LUT pass stays.
    const auto& inPlace = generated::kCreativeGradeLutInPlace;
    if (SupportsFp16TypedUav(device) && CreateDynamicConstants(device, 16U, candidate.lutInPlaceConstants))
        (void)device->CreateComputeShader(inPlace.data(), inPlace.size(), nullptr, &candidate.lutInPlace);
    return PublishReplacementSet(device, candidate);
}

[[nodiscard]] bool BuildSdrReplacementShaders(ID3D11Device* device) noexcept
{
    if (device == nullptr || !g_sdrModeActive.load(std::memory_order_acquire)) return false;
    ReplacementShaderSet candidate;
    return CreateReplacementPrograms(device, candidate, kSdrReplacementPrograms) &&
        PublishReplacementSet(device, candidate);
}

[[nodiscard]] bool BuildHostedReplacementShaders(ID3D11Device* device) noexcept
{
    if (device == nullptr || !g_hostedHdrActive.load(std::memory_order_acquire)) return false;
    ReplacementShaderSet candidate;
    return CreateReplacementPrograms(device, candidate, kHostedReplacementPrograms) &&
        PublishReplacementSet(device, candidate);
}

[[nodiscard]] FilmGrainRequest DesiredFilmGrain() noexcept
{
    const auto& settings = g_activeSettings;
    const bool sdr = g_sdrModeActive.load(std::memory_order_acquire);
    const bool ours = sdr || HdrOperatorActive();
    if (!settings.filmGrain || !ours) return {};
    LARGE_INTEGER counter{}, frequency{};
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    const auto seconds = static_cast<double>(counter.QuadPart) / static_cast<double>(frequency.QuadPart);
    return {.source = FilmGrainSourceFor(settings, sdr), .amountPercent = settings.filmGrainAmountPercent,
        .longEdge = std::max(g_presentation.width, g_presentation.height),
        .filmFrame = static_cast<std::uint64_t>(seconds * kFilmGrainFramesPerSecond)};
}

void CommitFilmGrainAtEndPresent(ID3D11Device* device, ID3D11DeviceContext* context) noexcept
{
    if (context == nullptr || !g_liveSettingsThreadCompatible.load(std::memory_order_acquire)) return;
    if (UpdateFilmGrain(device, DesiredFilmGrain()))
        PublishDitheredOperatorConstants(context, g_replacements.configurationKey);
}

void ReleaseReplacementLut() noexcept
{
    g_replacements.operatorLut.Reset();
    g_replacements.operatorLutSrv.Reset();
    g_replacements.operatorLutKey = {};
}

[[nodiscard]] bool ReplacementLutMatchesConfiguration() noexcept
{
    return g_replacements.operatorLut && g_replacements.operatorLutSrv &&
        g_replacements.operatorLutSampler &&
        OperatorLutContentMatches(g_replacements.operatorLutKey,
            OperatorLutKeyFor(g_activeSettings, ActiveOperatorLutTarget()));
}

[[nodiscard]] bool ReplacementSetMatchesConfiguration() noexcept
{
    return g_replacements.configurationReady &&
        g_replacements.configurationGeneration == g_settingsGeneration &&
        (!RequiresOperatorLut(g_replacements.configurationKey.mode) ||
            ReplacementLutMatchesConfiguration());
}


[[nodiscard]] bool ToneMapProgramsReady() noexcept
{
    const std::array programs{g_replacements.toneMapA.Get(), g_replacements.toneMapB.Get(),
        g_replacements.toneMapNewA.Get(), g_replacements.toneMapNewB.Get()};
    return std::ranges::find(programs, nullptr) == programs.end();
}

[[nodiscard]] bool PostProcessProgramsReady() noexcept
{
    const std::array programs{g_replacements.lut.Get(), g_replacements.temporalAa.Get(),
        g_replacements.temporalAa2.Get(), g_replacements.fxaa.Get(), g_replacements.video.Get()};
    return std::ranges::find(programs, nullptr) == programs.end();
}

[[nodiscard]] bool ReplacementConstantBuffersReady() noexcept
{
    return g_replacements.bypassConstants && g_replacements.operatorConstants;
}

[[nodiscard]] bool ReplacementConstantsReady() noexcept
{
    return ReplacementConstantBuffersReady() &&
        g_replacements.device && ReplacementSetMatchesConfiguration();
}

[[nodiscard]] bool ReplacementProgramsReady() noexcept
{
    return ToneMapProgramsReady() && PostProcessProgramsReady() && ReplacementConstantsReady();
}


// An sRGB view encodes on store, where one code is no fixed step of the shader's value.
[[nodiscard]] constexpr DitherTarget DitherTargetOf(DXGI_FORMAT format) noexcept
{
    if (format == DXGI_FORMAT_R11G11B10_FLOAT) return DitherTarget::r11g11b10Float;
    const bool unorm8 = format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM;
    return unorm8 ? DitherTarget::unorm8 : DitherTarget::none;
}

DitherTarget DrawDitherTarget(const DrawObservation& record) noexcept
{
    const bool temporal = record.currentPass == RenoDxShaderPass::taa ||
        record.currentPass == RenoDxShaderPass::taa2;
    auto* target = temporal ? record.currentSecondaryRtv : record.currentPrimaryRtv;
    if (!g_activeDithering || target == nullptr) return DitherTarget::none;
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    target->GetDesc(&description);
    return DitherTargetOf(description.Format);
}

ID3D11Buffer* OperatorConstantsFor(const DrawObservation& record) noexcept
{
    const auto target = static_cast<std::size_t>(DrawDitherTarget(record));
    auto* plain = g_replacements.operatorConstants.Get();
    if (target == 0) return plain;
    auto* dithered = g_replacements.ditheredOperatorConstants[target - 1].Get();
    return dithered != nullptr ? dithered : plain;
}

ID3D11Buffer* TemporalStoreConstants() noexcept
{
    return DitheredCopy(g_replacements, DitherTarget::sharedUi).Get();
}

ID3D11Buffer* FilmGrainConstantsFor(const DrawObservation& record) noexcept
{
    auto* constants = OperatorConstantsFor(record);
    auto* exact = TemporalStoreConstants();
    const bool undithered = constants == g_replacements.operatorConstants.Get();
    return undithered && exact != nullptr ? exact : constants;
}

bool LutDrawsGrain(const DrawObservation& record) noexcept
{
    const auto* program = record.expectedBoundShader;
    return program != nullptr &&
        (program == g_replacements.lutGrain.Get() || program == g_replacements.lutContainedGrain.Get());
}

} // namespace fo4hdr
