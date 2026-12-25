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

#include "ShaderRegistry.hpp"
#include "DxbcChecksum.hpp"
#include "GraphicsDiagnostics.hpp"
#include "RenoDxShaderIdentity.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/hooks/HookOwnership.hpp"

#include "FO4Isotope/runtime/RuntimeProfile.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <span>
#include <tuple>
#include <utility>

namespace fo4hdr {
namespace {
constexpr std::size_t kMaximumShaders = 64;
constexpr std::size_t kMaximumObjects = 4;
constexpr std::size_t kRegistryAttempts = 64;
struct ShaderRecord
{
    std::atomic<ID3D11PixelShader*> shader{};
    // Reset rewrites it while readers may still hold the old shader.
    std::atomic<RenoDxShaderPass> pass{};
};
std::array<ShaderRecord, kMaximumShaders> g_shaders{};
// Slots fill in order and clear only together, so lookups scan just the used ones.
std::atomic<std::size_t> g_shaderCount{};
std::array<std::atomic<ID3D11PixelShader*>, kMaximumObjects> g_lateGameUiShaders{};
std::array<std::atomic<ID3D11PixelShader*>, kMaximumObjects> g_lateGameUiBackdropShaders{};
std::array<std::array<std::atomic<ID3D11PixelShader*>, kMaximumObjects>,
    std::tuple_size_v<decltype(RuntimeProfile::neonTubeShaderHashes)>> g_neonTubeShaders{};
std::atomic_flag g_shaderLock = ATOMIC_FLAG_INIT;
thread_local NativeImageSpacePass g_imageSpacePass{};

std::span<const ShaderRecord> RegisteredShaders() noexcept
{
    return std::span{g_shaders}.first(g_shaderCount.load(std::memory_order_acquire));
}

std::uint32_t RegisteredShaderPassMask() noexcept
{
    std::uint32_t mask{};
    // A cleared slot keeps a stale pass, so only a live shader counts.
    for (const auto& entry : RegisteredShaders())
        if (entry.shader.load(std::memory_order_acquire) != nullptr)
            mask |= RenoDxShaderBit(entry.pass.load(std::memory_order_relaxed));
    return mask;
}
}  // namespace

NativeImageSpacePass EnterNativeImageSpacePass(NativeImageSpacePass pass) noexcept
{
    return std::exchange(g_imageSpacePass, pass);
}

void ExitNativeImageSpacePass(NativeImageSpacePass previous) noexcept { g_imageSpacePass = previous; }

[[nodiscard]] const RenoDxShaderDescriptor* FindShaderDescriptor(
    RenoDxShaderPass pass) noexcept
{
    const auto find = [pass](const auto& descriptors) -> const RenoDxShaderDescriptor* {
        const auto found = std::ranges::find(descriptors, pass, &RenoDxShaderDescriptor::pass);
        return found == descriptors.end() ? nullptr : &*found;
    };
    const auto* known = find(kRenoDxFallout4Shaders);
    return known != nullptr ? known : find(kManifestShaders);
}

[[nodiscard]] const RenoDxShaderDescriptor* FindShader(
    ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return nullptr;
    for (const auto& entry : RegisteredShaders())
    {
        if (entry.shader.load(std::memory_order_acquire) == shader)
        {
            if (const auto* descriptor = FindShaderDescriptor(entry.pass.load(std::memory_order_relaxed)))
                return descriptor;
        }
    }
    return nullptr;
}

BoundShaderIdentity IdentifyBoundShader(ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return {};
    // The engine binds a pass's shader once inside its Render; later binds stay stock-only.
    const auto scope = std::exchange(g_imageSpacePass, NativeImageSpacePass::none);
    if (const auto* descriptor = FindShader(shader))
    {
        RecordScopeStockPass(scope, descriptor->pass);
        return {descriptor};
    }
    if (scope == NativeImageSpacePass::none) return {};
    const auto registered = RegisteredShaderPassMask();
    const auto pass = ResolveNativeImageSpacePass(scope, registered);
    if (!pass) RecordForeignScopeRejection(scope, registered);
    return {pass ? FindShaderDescriptor(*pass) : nullptr, pass.has_value()};
}

[[nodiscard]] bool MatchesDxbcHash(const void* bytecode,
    std::size_t bytecodeLength,
    const std::array<std::uint32_t, 4>& expectedHash) noexcept
{
    constexpr std::array<std::byte, 4> magic{
        std::byte{0x44}, std::byte{0x58},
        std::byte{0x42}, std::byte{0x43}};
    if (bytecode == nullptr || bytecodeLength < 20) return false;
    const auto bytes = std::span{
        static_cast<const std::byte*>(bytecode), bytecodeLength};
    return std::equal(magic.begin(), magic.end(), bytes.begin()) &&
        std::memcmp(bytes.data() + magic.size(),
            expectedHash.data(), sizeof(expectedHash)) == 0;
}

[[nodiscard]] const RenoDxShaderDescriptor* FindManifestShader(
    const void* bytecode, std::size_t bytecodeLength) noexcept
{
    const auto* profile = ActiveRuntimeProfile();
    if (!profile) return nullptr;
    static_assert(std::tuple_size_v<decltype(profile->manifestShaderHashes)> == kManifestShaders.size());
    for (std::size_t index = 0; index < kManifestShaders.size(); ++index)
        if (MatchesDxbcHash(bytecode, bytecodeLength, profile->manifestShaderHashes[index]))
            return &kManifestShaders[index];
    return nullptr;
}

enum class LateGameUiShaderKind { composite, backdrop };

// A recompile that keeps reflection, such as Community Shaders' copy of the
// backdrop, wraps the same program in a container with a different checksum.
[[nodiscard]] bool MatchesLateGameUiBytecode(const void* bytecode, std::size_t bytecodeLength,
    const std::optional<DxbcChecksum>& program, LateGameUiShaderKind kind) noexcept
{
    const auto* profile = ActiveRuntimeProfile();
    if (!profile) return false;
    const auto& hash = kind == LateGameUiShaderKind::composite ?
        profile->lateGameUiCompositeHash : profile->lateGameUiBackdropHash;
    return MatchesDxbcHash(bytecode, bytecodeLength, hash) || program == hash;
}

template <std::size_t Count>
[[nodiscard]] bool ContainsShader(
    const std::array<std::atomic<ID3D11PixelShader*>, Count>& registry,
    ID3D11PixelShader* shader) noexcept
{
    for (const auto& registered : registry)
        if (registered.load(std::memory_order_acquire) == shader) return true;
    return false;
}
[[nodiscard]] bool IsLateGameUiShader(
    ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return false;
    return ContainsShader(g_lateGameUiShaders, shader);
}

[[nodiscard]] bool IsLateGameUiBackdropShader(
    ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return false;
    return ContainsShader(g_lateGameUiBackdropShaders, shader);
}

std::optional<std::size_t> FindNeonTubeShader(ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return std::nullopt;
    for (std::size_t index = 0; index < g_neonTubeShaders.size(); ++index)
        if (ContainsShader(g_neonTubeShaders[index], shader)) return index;
    return std::nullopt;
}

// Which neon tube shader the running game's manifest calls this bytecode.
[[nodiscard]] std::optional<std::size_t> MatchNeonTubeBytecode(
    const void* bytecode, std::size_t bytecodeLength) noexcept
{
    const auto* profile = ActiveRuntimeProfile();
    if (!profile) return std::nullopt;
    for (std::size_t index = 0; index < profile->neonTubeShaderHashes.size(); ++index)
        if (MatchesDxbcHash(bytecode, bytecodeLength, profile->neonTubeShaderHashes[index])) return index;
    return std::nullopt;
}

// Whether the running game's manifest calls this bytecode a composite with fog.
[[nodiscard]] bool MatchesFogComposite(const void* bytecode, std::size_t bytecodeLength) noexcept
{
    const auto* profile = ActiveRuntimeProfile();
    return profile != nullptr && std::ranges::any_of(profile->fogCompositeHashes,
        [=](const auto& hash) { return MatchesDxbcHash(bytecode, bytecodeLength, hash); });
}

[[nodiscard]] bool IsNativeSceneCompositeShader(ID3D11PixelShader* shader) noexcept
{
    BOOL role{};
    UINT size = sizeof(role);
    return shader != nullptr &&
        SUCCEEDED(shader->GetPrivateData(kNativeSceneCompositeShaderRole, &size, &role)) &&
        size == sizeof(role) && role == TRUE;
}

bool ContainsRegisteredShader(ID3D11PixelShader* shader) noexcept
{
    for (const auto& entry : RegisteredShaders())
    {
        if (entry.shader.load(std::memory_order_acquire) == shader) return true;
    }
    return false;
}

void StoreRegisteredShader(ID3D11PixelShader* shader, RenoDxShaderPass pass) noexcept
{
    const auto used = g_shaderCount.load(std::memory_order_relaxed);
    if (used == g_shaders.size())
    {
        RecordFailure(GraphicsObservationFailure::registryExhausted);
        return;
    }
    auto& entry = g_shaders[used];
    entry.pass.store(pass, std::memory_order_relaxed);
    // Count the slot before its shader appears, so no lookup skips a published shader.
    g_shaderCount.store(used + 1, std::memory_order_release);
    entry.shader.store(shader, std::memory_order_release);
}

void RegisterShader(
    ID3D11PixelShader* shader, RenoDxShaderPass pass) noexcept
{
    if (shader == nullptr) return;
    BoundedAtomicFlagGuard guard(g_shaderLock, kRegistryAttempts);
    if (!guard.OwnsLock())
    {
        RecordFailure(GraphicsObservationFailure::registryBusy);
        return;
    }
    if (ContainsRegisteredShader(shader)) return;
    StoreRegisteredShader(shader, pass);
}

template <std::size_t Count>
void RegisterRoleShader(
    std::array<std::atomic<ID3D11PixelShader*>, Count>& registry,
    ID3D11PixelShader* shader) noexcept
{
    if (shader == nullptr) return;
    BoundedAtomicFlagGuard guard(g_shaderLock, kRegistryAttempts);
    if (!guard.OwnsLock())
    {
        RecordFailure(GraphicsObservationFailure::registryBusy);
        return;
    }
    if (ContainsShader(registry, shader)) return;
    for (auto& entry : registry)
    {
        auto* expected = static_cast<ID3D11PixelShader*>(nullptr);
        if (entry.compare_exchange_strong(expected, shader,
                std::memory_order_acq_rel))
            return;
    }
    RecordFailure(GraphicsObservationFailure::registryExhausted);
}

void ResetShaderRegistry() noexcept
{
    // Only device creation and retirement reset, so this waits out a registration in
    // progress: kept pointers would match new shaders created at reused addresses.
    BoundedAtomicFlagGuard guard(g_shaderLock, std::numeric_limits<std::size_t>::max());
    if (!guard.OwnsLock()) return;
    for (auto& entry : g_shaders)
    {
        entry.shader.store(nullptr, std::memory_order_release);
        entry.pass.store(RenoDxShaderPass::toneMapA, std::memory_order_relaxed);
    }
    g_shaderCount.store(0, std::memory_order_release);
    for (auto& entry : g_lateGameUiShaders)
        entry.store(nullptr, std::memory_order_release);
    for (auto& entry : g_lateGameUiBackdropShaders)
        entry.store(nullptr, std::memory_order_release);
    for (auto& objects : g_neonTubeShaders)
        for (auto& entry : objects) entry.store(nullptr, std::memory_order_release);
}

bool CreatedShaderIdentity::PipboyHashMismatch(PipboyScreenShader role,
    const void* bytecode, std::size_t length)
{
    switch (role)
    {
    case PipboyScreenShader::producer:
        return !MatchesDxbcHash(bytecode, length,
            {0x28465710, 0x966a0df5, 0xd2c8c2d7, 0x56e8e66d});
    case PipboyScreenShader::consumer:
        return !MatchesDxbcHash(bytecode, length,
            {0x2ff863b6, 0xf45e6855, 0x9304fad4, 0xeb237c12});
    default: return false;
    }
}

void CreatedShaderIdentity::RecordKnownShader(std::uint32_t crc32) const
{
    if (descriptor == nullptr)
    {
        g_evidence.unknownPixelShaderCreateCount.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_evidence.knownPixelShaderCreateCount.fetch_add(1, std::memory_order_relaxed);
    g_evidence.knownShaderMask.fetch_or(RenoDxShaderBit(descriptor->pass), std::memory_order_relaxed);
    g_evidence.lastKnownShaderCrc32.store(crc32, std::memory_order_release);
}

void CreatedShaderIdentity::Observe(const void* bytecode, std::size_t length, bool developerMode)
{
    if (bytecode == nullptr || length == 0) return;
    const auto program = ComputeDxbcProgramChecksum(
        std::span<const std::byte>(static_cast<const std::byte*>(bytecode), length));
    lateGameUiComposite =
        MatchesLateGameUiBytecode(bytecode, length, program, LateGameUiShaderKind::composite);
    lateGameUiBackdrop =
        MatchesLateGameUiBytecode(bytecode, length, program, LateGameUiShaderKind::backdrop);
    const auto* profile = ActiveRuntimeProfile();
    nativeSceneComposite = profile && profile->hasNativeSceneComposite && MatchesDxbcHash(
        bytecode, length, profile->nativeSceneCompositeHash);
    neonTube = MatchNeonTubeBytecode(bytecode, length);
    fogComposite = MatchesFogComposite(bytecode, length);
    const auto crc32 = ComputeRenoDxShaderCrc32(
        std::span<const std::byte>(static_cast<const std::byte*>(bytecode), length));
    descriptor = FindRenoDxFallout4Shader(crc32);
    if (descriptor == nullptr) descriptor = FindManifestShader(bytecode, length);
    if (developerMode)
    {
        diagnosticCrc = crc32;
        pipboyRole = IdentifyPipboyScreenShader(crc32, length);
        if (PipboyHashMismatch(pipboyRole, bytecode, length))
            pipboyRole = PipboyScreenShader::unknown;
    }
    RecordKnownShader(crc32);
}

bool CreatedShaderIdentity::CreatedSuccessfully(HRESULT result, ID3D11PixelShader** shader)
{
    return SUCCEEDED(result) && shader != nullptr && *shader != nullptr;
}

ID3D11PixelShader* CreatedShaderIdentity::CreatedFogComposite(HRESULT result, ID3D11PixelShader** shader) const
{
    return fogComposite && CreatedSuccessfully(result, shader) ? *shader : nullptr;
}

void CreatedShaderIdentity::AttachPipboyRole(HRESULT result, ID3D11PixelShader** shader) const
{
    if (CreatedSuccessfully(result, shader) && pipboyRole != PipboyScreenShader::unknown)
        (void)(*shader)->SetPrivateData(kPipboyScreenShaderRole, sizeof(pipboyRole), &pipboyRole);
}

void CreatedShaderIdentity::AttachNativeSceneRole(ID3D11PixelShader* shader) const
{
    if (!nativeSceneComposite) return;
    constexpr BOOL role = TRUE;
    (void)shader->SetPrivateData(kNativeSceneCompositeShaderRole, sizeof(role), &role);
}

void CreatedShaderIdentity::Register(HRESULT result, ID3D11PixelShader** shader) const
{
    if (!CreatedSuccessfully(result, shader)) return;
    if (diagnosticCrc != 0)
        (void)(*shader)->SetPrivateData(kFrameTraceShaderCrc, sizeof(diagnosticCrc), &diagnosticCrc);
    AttachPipboyRole(result, shader);
    AttachNativeSceneRole(*shader);
    if (descriptor != nullptr)
        RegisterShader(*shader, descriptor->pass);
    if (lateGameUiComposite)
        RegisterRoleShader(g_lateGameUiShaders, *shader);
    if (lateGameUiBackdrop)
        RegisterRoleShader(g_lateGameUiBackdropShaders, *shader);
    if (neonTube) RegisterRoleShader(g_neonTubeShaders[*neonTube], *shader);
}

}  // namespace fo4hdr
