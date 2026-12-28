// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace fo4hdr {

enum class RenoDxShaderPass : std::uint8_t
{
    toneMapA,
    toneMapB,
    toneMapNewA,
    toneMapNewB,
    lut,
    taa,
    taa2,
    fxaa,
    video,
    dofAuxiliary1,
    dofAuxiliary2,
    dofAuxiliary3,
    dofBlender,
    gameDof,
    vignette,
    // The runtime manifest identifies these rather than RenoDX: the sky's gradient, and the pass that
    // takes the light over bloom's threshold.
    skyDome,
    skyDomeTextured,
    bloomBright,
    // The averaging steps of the game's blurs: the quarter-size one, then one direction of 3 to 15 samples.
    // They draw for bloom, the light meter and menus as well, so they count only where SceneAwaitsLut.
    sceneDownsample,
    sceneBlur3,
    sceneBlur5,
    sceneBlur7,
    sceneBlur9,
    sceneBlur11,
    sceneBlur13,
    sceneBlur15,
    // The light meter's second step, which only it draws: the quarter-size average's luminance, averaged again.
    sceneLuminance,
    // Moves the light level that the tone map's exposure follows toward the reading of the game's light meter.
    eyeAdaptation
};

enum class PipelinePassGroup : std::uint8_t
{
    scene,
    toneMapFamily,
    creativeGrade,
    temporalAa,
    postEffect
};

enum class PipelinePassRequirement : std::uint8_t
{
    untracked,
    optional,
    required
};

enum class UnknownShaderOutcome : std::uint8_t
{
    passThrough,
    disableOptionalFeature,
    disableHdrGeneration
};

// Plain-data domain tag tied to the existing renderer resource generation.
// It prevents raw SDR codes, developer BT.709, and production BT.2020 proxy
// values from being interpreted through the wrong output branch.
enum class LinearColorDomain : std::uint8_t
{
    unknown,
    vanillaSdrCodes,
    linearBt709Relative,
    linearBt2020UiRelative,
    // Signed gamma 2.2 codes: the shared UI image, then the same codes inside a native
    // power-armor interval, whose peak limit is still to come.
    encodedGamma22Bt709UiRelative,
    armorGamma22Bt709UiRelative
};

struct WideGamutResourceReadiness
{
    bool replacementShaderSet{};
    bool presentationProxySet{};
    bool compositionSet{};
    bool outputSet{};

    [[nodiscard]] constexpr bool Complete() const noexcept
    {
        return replacementShaderSet && presentationProxySet &&
            compositionSet && outputSet;
    }
};

[[nodiscard]] constexpr bool IsWideGamutGenerationReady(
    const WideGamutResourceReadiness& readiness,
    std::uint64_t colorDomainGeneration,
    std::uint64_t resourceGeneration) noexcept
{
    return readiness.Complete() && colorDomainGeneration != 0 &&
        colorDomainGeneration == resourceGeneration;
}

enum class SdrHandoffAction : std::uint8_t
{
    none,
    copyVanillaSdr,
    clearBlack,
    clearBlackAndDisable,
    convertPublicImage
};

[[nodiscard]] constexpr SdrHandoffAction DecideSdrHandoff(
    bool hdrRendered,
    bool frameWasRedirected,
    LinearColorDomain frameDomain,
    bool proxyStillAvailable) noexcept
{
    if (hdrRendered || !frameWasRedirected) return SdrHandoffAction::none;
    if (frameDomain == LinearColorDomain::unknown)
        return SdrHandoffAction::clearBlackAndDisable;
    if (frameDomain == LinearColorDomain::vanillaSdrCodes &&
        proxyStillAvailable)
        return SdrHandoffAction::copyVanillaSdr;
    return SdrHandoffAction::clearBlack;
}

struct RenoDxShaderDescriptor
{
    RenoDxShaderPass pass{};
    std::uint32_t crc32{};
    std::string_view name;
    PipelinePassGroup group{};
    PipelinePassRequirement requirement{};
    std::uint8_t sceneInputSlot{};
    std::uint8_t texture2dInputMask{};
};

inline constexpr std::array<RenoDxShaderDescriptor, 15>
    kRenoDxFallout4Shaders{{
        {RenoDxShaderPass::toneMapA, 0x8024E8B5u, "tonemap-a",
         PipelinePassGroup::toneMapFamily,
         PipelinePassRequirement::required, 1, 0x0F},
        {RenoDxShaderPass::toneMapB, 0x676B8B5Du, "tonemap-b",
         PipelinePassGroup::toneMapFamily,
         PipelinePassRequirement::required, 1, 0x0F},
        {RenoDxShaderPass::toneMapNewA, 0x67685D89u, "tonemap-new-a",
         PipelinePassGroup::toneMapFamily,
         PipelinePassRequirement::required, 0, 0x0F},
        {RenoDxShaderPass::toneMapNewB, 0xFEBC673Cu, "tonemap-new-b",
         PipelinePassGroup::toneMapFamily,
         PipelinePassRequirement::required, 0, 0x0F},
        {RenoDxShaderPass::lut, 0x80802E60u, "lut",
         PipelinePassGroup::creativeGrade,
         PipelinePassRequirement::required, 0, 0x01},
        {RenoDxShaderPass::taa, 0x8CAC3BD9u, "taa",
         PipelinePassGroup::temporalAa,
         PipelinePassRequirement::optional, 0, 0x0F},
        {RenoDxShaderPass::taa2, 0x61CC29E6u, "taa-2",
         PipelinePassGroup::temporalAa,
         PipelinePassRequirement::optional, 0, 0x1F},
        {RenoDxShaderPass::fxaa, 0x4FB4DA20u, "fxaa",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x01},
        {RenoDxShaderPass::video, 0x0F2CC0D1u, "video",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x01},
        {RenoDxShaderPass::dofAuxiliary1, 0x7543CFBCu, "dof-auxiliary-1",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x01},
        {RenoDxShaderPass::dofAuxiliary2, 0x5E75012Au, "dof-auxiliary-2",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x01},
        {RenoDxShaderPass::dofAuxiliary3, 0xC7AD6297u, "dof-auxiliary-3",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x05},
        {RenoDxShaderPass::dofBlender, 0x8F009507u, "dof-blender",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x07},
        {RenoDxShaderPass::gameDof, 0x83660755u, "game-dof",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x07},
        {RenoDxShaderPass::vignette, 0xB74B05F4u, "vignette",
         PipelinePassGroup::postEffect,
         PipelinePassRequirement::optional, 0, 0x03}
    }};

// In the order of RuntimeProfile::manifestShaderHashes, which identify them in place of a CRC-32.
inline constexpr std::array<RenoDxShaderDescriptor, 13> kManifestShaders{{
    {RenoDxShaderPass::skyDome, 0, "sky-dome",
     PipelinePassGroup::scene, PipelinePassRequirement::optional, 0, 0x04},
    {RenoDxShaderPass::skyDomeTextured, 0, "sky-dome-textured",
     PipelinePassGroup::scene, PipelinePassRequirement::optional, 0, 0x05},
    {RenoDxShaderPass::bloomBright, 0, "bloom-bright-pass",
     PipelinePassGroup::scene, PipelinePassRequirement::optional, 0, 0x04},
    {RenoDxShaderPass::sceneDownsample, 0, "scene-downsample",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur3, 0, "scene-blur-3",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur5, 0, "scene-blur-5",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur7, 0, "scene-blur-7",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur9, 0, "scene-blur-9",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur11, 0, "scene-blur-11",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur13, 0, "scene-blur-13",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneBlur15, 0, "scene-blur-15",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::sceneLuminance, 0, "scene-luminance",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x01},
    {RenoDxShaderPass::eyeAdaptation, 0, "eye-adaptation",
     PipelinePassGroup::postEffect, PipelinePassRequirement::optional, 0, 0x03}
}};

[[nodiscard]] constexpr bool IsToneMap(RenoDxShaderPass pass) noexcept
{
    return pass <= RenoDxShaderPass::toneMapNewB;
}

[[nodiscard]] constexpr bool IsSceneAverage(RenoDxShaderPass pass) noexcept
{
    return pass >= RenoDxShaderPass::sceneDownsample && pass <= RenoDxShaderPass::sceneBlur15;
}

[[nodiscard]] constexpr const RenoDxShaderDescriptor*
FindRenoDxFallout4Shader(std::uint32_t crc32) noexcept
{
    for (const auto& descriptor : kRenoDxFallout4Shaders)
    {
        if (descriptor.crc32 == crc32) return &descriptor;
    }
    return nullptr;
}

[[nodiscard]] constexpr UnknownShaderOutcome DecideUnknownShaderOutcome(
    PipelinePassRequirement requirement) noexcept
{
    switch (requirement)
    {
    case PipelinePassRequirement::untracked:
        return UnknownShaderOutcome::passThrough;
    case PipelinePassRequirement::optional:
        return UnknownShaderOutcome::disableOptionalFeature;
    case PipelinePassRequirement::required:
        return UnknownShaderOutcome::disableHdrGeneration;
    }
    return UnknownShaderOutcome::disableHdrGeneration;
}

// Fallout 4's temporal body runs in RenoDX's peak-relative gamma code, bounded
// at the display peak; its R8 history luma is stored with a 203-nit knee
// bounded at the same peak. The shipping HLSL uses the same equations.
[[nodiscard]] double EncodeTemporalIntermediate(
    double sceneRelative, double displayPeakNits) noexcept;
[[nodiscard]] double DecodeTemporalIntermediate(
    double temporalCode, double displayPeakNits) noexcept;
[[nodiscard]] double EncodeTemporalHistory(
    double temporalCode, double displayPeakNits) noexcept;
[[nodiscard]] double DecodeTemporalHistory(
    double history, double displayPeakNits) noexcept;
// The original TAA2 holds a line more than 0.2 from its neighbors in display codes, whose 1 is
// scene white. That white sits lower in the code above, which shrinks every difference as much.
[[nodiscard]] inline double TemporalThinLineThreshold(double displayPeakNits) noexcept
{
    return 0.2 * EncodeTemporalIntermediate(1.0, displayPeakNits);
}

struct PipelineHeartbeatEvaluation
{
    bool currentGeneration{};
    bool currentFrame{};
    bool toneMapFamilyObserved{};
    bool lutObserved{};
    // The latest tone map's LUT is still to come. A frame can hold more than one such pair.
    bool lutPending{};
    bool ordered{};
    enum class Outcome : std::uint8_t
    {
        ready,
        incomplete,
        staleGeneration,
        staleFrame
    } outcome{Outcome::incomplete};
    bool ready{};
};

enum class PipelineHeartbeatAction : std::uint8_t
{
    renderHdr,
    waitInSdr,
    disableGeneration
};

enum class TemporalSceneAction : std::uint8_t
{
    ignoreUnqualifiedBranch,
    acceptProxy,
    rejectMissingProxy,
    acceptInternalScene
};

[[nodiscard]] constexpr PipelineHeartbeatAction DecidePipelineHeartbeatAction(
    const PipelineHeartbeatEvaluation& evaluation) noexcept
{
    switch (evaluation.outcome)
    {
    case PipelineHeartbeatEvaluation::Outcome::ready:
        return PipelineHeartbeatAction::renderHdr;
    case PipelineHeartbeatEvaluation::Outcome::incomplete:
        return PipelineHeartbeatAction::waitInSdr;
    case PipelineHeartbeatEvaluation::Outcome::staleGeneration:
    case PipelineHeartbeatEvaluation::Outcome::staleFrame:
        return PipelineHeartbeatAction::disableGeneration;
    }
    return PipelineHeartbeatAction::disableGeneration;
}

struct TemporalSceneEvidence
{
    bool qualifiedSceneSelected{};
    bool consumesSelectedScene{};
    bool presentationTarget{};
    bool exactProxyReady{};
    bool internalSceneReady{};

    [[nodiscard]] constexpr bool InputQualified() const noexcept
    {
        return qualifiedSceneSelected && consumesSelectedScene;
    }
};

[[nodiscard]] constexpr TemporalSceneAction DecideTemporalSceneAction(
    const PipelineHeartbeatEvaluation& evaluation,
    const TemporalSceneEvidence& evidence) noexcept
{
    if (DecidePipelineHeartbeatAction(evaluation) != PipelineHeartbeatAction::renderHdr)
    {
        return TemporalSceneAction::ignoreUnqualifiedBranch;
    }
    if (!evidence.InputQualified()) return TemporalSceneAction::ignoreUnqualifiedBranch;
    if (evidence.presentationTarget)
        return evidence.exactProxyReady ? TemporalSceneAction::acceptProxy
                                       : TemporalSceneAction::rejectMissingProxy;
    return evidence.internalSceneReady ? TemporalSceneAction::acceptInternalScene
                                       : TemporalSceneAction::ignoreUnqualifiedBranch;
}

class PipelineHeartbeat
{
public:
    void Reset(std::uint64_t generation) noexcept;
    void BeginFrame(std::uint64_t generation, std::uint64_t frame) noexcept;
    void Observe(RenoDxShaderPass pass) noexcept;
    [[nodiscard]] PipelineHeartbeatEvaluation Evaluate(
        std::uint64_t generation,
        std::uint64_t frame) const noexcept;

private:
    std::uint64_t generation_{};
    std::uint64_t frame_{};
    bool toneMapFamilyObserved_{};
    bool lutObserved_{};
    bool lutPending_{};
    bool orderedPairObserved_{};
};

[[nodiscard]] constexpr std::uint32_t RenoDxShaderBit(
    RenoDxShaderPass pass) noexcept
{
    return std::uint32_t{1} << static_cast<std::uint8_t>(pass);
}

// LUT, TAA, distance blur and FXAA replacements wait for the frame's identified tone
// map, so a missed tone map leaves the game's own SDR chain intact. Once a tone-map
// replacement has fed the frame, that chain does not hold the game's codes and the
// replacements stay.
[[nodiscard]] constexpr bool SceneReplacementAllowed(
    RenoDxShaderPass pass, const PipelineHeartbeatEvaluation& heartbeat) noexcept
{
    constexpr auto chain = RenoDxShaderBit(RenoDxShaderPass::lut) | RenoDxShaderBit(RenoDxShaderPass::taa) |
        RenoDxShaderBit(RenoDxShaderPass::taa2) | RenoDxShaderBit(RenoDxShaderPass::gameDof) |
        RenoDxShaderBit(RenoDxShaderPass::fxaa);
    if ((RenoDxShaderBit(pass) & chain) == 0) return true;
    const bool current = heartbeat.currentGeneration && heartbeat.currentFrame;
    return current && heartbeat.toneMapFamilyObserved;
}

// Between a tone map and its LUT the picture is as bright as the scene, which the game's own tone map never
// leaves it.
[[nodiscard]] constexpr bool SceneAwaitsLut(const PipelineHeartbeatEvaluation& heartbeat) noexcept
{
    const bool current = heartbeat.currentGeneration && heartbeat.currentFrame;
    return current && heartbeat.lutPending;
}

// What a hosted-HDR draw writes: the game's unpromoted working format, the
// host's FP16 scene texture, or a target the hosted scene cannot use.
enum class HostedTarget : std::uint8_t
{
    other,
    workingR11g11b10,
    rgba16Float
};

enum class HostedDrawAction : std::uint8_t
{
    native,
    replace,
    // The target stores no negative values, so the encode contains the color in BT.709.
    replaceContained
};

// Hosted HDR replaces only passes before the tone map, that family, the LUT that follows it in the same
// frame, the averages between the two, and the distance blur, which only weighs two pictures against each
// other; every other later pass belongs to the host.
[[nodiscard]] constexpr HostedDrawAction DecideHostedDraw(RenoDxShaderPass pass,
    HostedTarget target, const PipelineHeartbeatEvaluation& heartbeat) noexcept
{
    constexpr auto scene = RenoDxShaderBit(RenoDxShaderPass::skyDome) |
        RenoDxShaderBit(RenoDxShaderPass::skyDomeTextured) | RenoDxShaderBit(RenoDxShaderPass::bloomBright) |
        RenoDxShaderBit(RenoDxShaderPass::gameDof);
    constexpr auto toneMaps = RenoDxShaderBit(RenoDxShaderPass::toneMapA) |
        RenoDxShaderBit(RenoDxShaderPass::toneMapB) | RenoDxShaderBit(RenoDxShaderPass::toneMapNewA) |
        RenoDxShaderBit(RenoDxShaderPass::toneMapNewB);
    // These keep their source's format and range, so any target holds them.
    if (IsSceneAverage(pass) || (RenoDxShaderBit(pass) & scene) != 0) return HostedDrawAction::replace;
    if ((RenoDxShaderBit(pass) & toneMaps) != 0)
        return target == HostedTarget::other ? HostedDrawAction::native : HostedDrawAction::replace;
    if (pass != RenoDxShaderPass::lut || !SceneReplacementAllowed(pass, heartbeat))
        return HostedDrawAction::native;
    return target == HostedTarget::rgba16Float ? HostedDrawAction::replace :
        HostedDrawAction::replaceContained;
}

// Engine image-space effect whose Render call scopes a pixel-shader bind,
// identifying a recompiled shader that matches no RenoDX identity.
enum class NativeImageSpacePass : std::uint8_t
{
    none,
    toneMapCinematic,
    toneMapCinematicFade,
    lut,
    temporalAa,
    temporalAaPipboy,
    temporalAaPowerArmorPipboy,
    bokehDofBlend,
    distantBlur,
    fxaa
};

// A scoped foreign shader joins only a whole stock set registered by the
// device: the LUT and exactly one tone-map family, with no member of the other.
// Returns that family's offset in the pass table below.
[[nodiscard]] constexpr std::optional<std::size_t> RegisteredStockFamily(std::uint32_t registeredPasses) noexcept
{
    using enum RenoDxShaderPass;
    constexpr auto original = RenoDxShaderBit(toneMapA) | RenoDxShaderBit(toneMapB) | RenoDxShaderBit(lut);
    constexpr auto updated = RenoDxShaderBit(toneMapNewA) | RenoDxShaderBit(toneMapNewB) | RenoDxShaderBit(lut);
    const auto stock = registeredPasses & (original | updated);
    if (stock == original) return 0;
    if (stock == updated) return 3;
    return std::nullopt;
}

// A temporal, depth-of-field or FXAA scope takes its effect's one pass, but only while the
// device registered that pass's stock shader, which fixes the replacement's register layout.
[[nodiscard]] constexpr std::optional<RenoDxShaderPass> ResolveEffectStockPass(
    NativeImageSpacePass pass, std::uint32_t registeredPasses) noexcept
{
    using enum RenoDxShaderPass;
    constexpr std::array<RenoDxShaderPass, 6> passes{taa2, taa2, taa, dofBlender, gameDof, fxaa};
    const auto index = static_cast<std::size_t>(pass) - static_cast<std::size_t>(NativeImageSpacePass::temporalAa);
    if (index >= passes.size() || (registeredPasses & RenoDxShaderBit(passes[index])) == 0) return std::nullopt;
    return passes[index];
}

[[nodiscard]] constexpr std::optional<RenoDxShaderPass> ResolveNativeImageSpacePass(
    NativeImageSpacePass pass, std::uint32_t registeredPasses) noexcept
{
    using enum RenoDxShaderPass;
    if (pass > NativeImageSpacePass::lut) return ResolveEffectStockPass(pass, registeredPasses);
    if (pass == NativeImageSpacePass::none) return std::nullopt;
    const auto family = RegisteredStockFamily(registeredPasses);
    if (!family) return std::nullopt;
    constexpr std::array<RenoDxShaderPass, 6> passes{toneMapA, toneMapB, lut, toneMapNewA, toneMapNewB, lut};
    return passes[*family + static_cast<std::size_t>(pass) - 1U];
}

}  // namespace fo4hdr
