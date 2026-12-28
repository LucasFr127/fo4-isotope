// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "RuntimeValidation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace fo4hdr {
// Two ordered calls from the render-target initializer to its registrar.
struct RenderTargetRegistrationProfile
{
    std::uintptr_t targetRva{};
    std::uint64_t targetId{};
    std::array<std::uint8_t, 16> targetBytes{};
    std::array<std::uintptr_t, 2> callerRvas{};
    std::array<std::uint64_t, 2> callerIds{};
    std::array<std::uintptr_t, 2> callRvas{};
    std::array<std::array<std::uint8_t, 5>, 2> callBytes{};
};

struct ImageSpaceRuntimeProfile
{
    std::array<std::uintptr_t, 4> targetRvas{};
    std::array<std::uint64_t, 4> targetIds{};
    std::array<std::span<const std::uint8_t>, 4> targetBytes{};
    std::uintptr_t globalLutRva{}, globalBaseRva{};
    std::uint64_t globalLutId{}, globalBaseId{};
    std::array<std::uintptr_t, 11> callRvas{}, callerRvas{};
    std::array<std::uint64_t, 11> callerIds{};
    std::array<std::uint32_t, 11> callTargetIndices{};
    std::array<std::array<std::uint8_t, 5>, 11> callBytes{};
    std::size_t sunlightColorIndex{}, glareColorIndex{};
    std::array<std::uint8_t, 3> colorShifts{};
};

// The effect shader's SetupMaterial, whose first bytes also read the shader's technique.
struct EffectMaterialProfile
{
    std::uint64_t targetId{};
    std::array<std::uint8_t, 20> targetBytes{};
    std::size_t techniqueOffset{};
};

// The light shader's SetupGeometry, which hands the character light's strengths to the graphics card.
struct CharacterLightProfile
{
    std::uint64_t targetId{};
    std::array<std::uint8_t, 24> targetBytes{};
};

// The atmosphere's Update, with which the game hands its sky's colors to the renderer, where its clouds keep theirs,
// 32 at most, and how many of them count, and where the shader property of the sun and its glare keeps its color.
struct SkyUpdateProfile
{
    std::uint64_t targetId{};
    std::array<std::uint8_t, 24> targetBytes{};
    std::size_t cloudColorsOffset{};
    std::size_t cloudCountOffset{};
    std::size_t propertyColorOffset{};
    std::uint64_t sunGlowSettingId{};
};

struct RuntimeProfile
{
    std::string_view key;
    RuntimeIdentity identity;
    std::string_view manifestSha256;
    std::string_view f4seRuntimeFile;
    std::string_view commonLibCommit;
    // Pinned build whose evidence produced the profile's facts.
    std::uint32_t runtimeVersion{};
    // Pinned F4SE release; audit evidence, not a load requirement.
    std::uint32_t f4seVersion{};
    bool hasNativeSceneComposite{};
    std::array<std::uint32_t, 4> nativeSceneCompositeHash{};
    std::array<std::uint32_t, 4> lateGameUiCompositeHash{};
    std::array<std::uint32_t, 4> lateGameUiBackdropHash{};
    // The replaced shaders the manifest identifies, in the order of kManifestShaders.
    std::array<std::array<std::uint32_t, 4>, 13> manifestShaderHashes{};
    // The shaders that draw neon tubes: in one flat color, with the mesh's vertex colors, and both with a texture.
    std::array<std::array<std::uint32_t, 4>, 4> neonTubeShaderHashes{};
    // The distance blur and both temporal AAs, which RenoDX knows by the CRC-32 of the game's own files.
    std::array<std::array<std::uint32_t, 4>, 3> renoDxShaderHashes{};
    // The game's plain copy of a texture, the scene's among many others.
    std::array<std::uint32_t, 4> sceneCopyHash{};
    const RenderTargetRegistrationProfile* nativeUi{};
    // The slot-33/34 lighting-accumulation registrations.
    const RenderTargetRegistrationProfile* lightingTargets{};
    const EffectMaterialProfile* effectMaterial{};
    const CharacterLightProfile* characterLight{};
    const SkyUpdateProfile* skyUpdate{};
    const ImageSpaceRuntimeProfile* imageSpace{};
};

// CommonLibF4's runtime families; every build it supports shares one profile.
enum class RuntimeFamily : std::uint8_t
{
    og,
    ng,
    ae
};

[[nodiscard]] const RuntimeProfile* FindRuntimeProfile(RuntimeFamily family) noexcept;
// Startup selects one immutable profile before publishing any callbacks.
[[nodiscard]] bool InitializeRuntimeProfile(RuntimeFamily family) noexcept;
[[nodiscard]] const RuntimeProfile* ActiveRuntimeProfile() noexcept;
[[nodiscard]] bool IsOriginalRuntime() noexcept;
}  // namespace fo4hdr
