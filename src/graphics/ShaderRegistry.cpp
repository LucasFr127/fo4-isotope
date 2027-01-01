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
#include "resources/NeonTubeResources.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "FO4Isotope/hooks/HookOwnership.hpp"

#include "FO4Isotope/runtime/RuntimeProfile.hpp"

#include <wrl/client.h>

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
using Microsoft::WRL::ComPtr;

// Room for the game's shaders and for every rebuild of another mod's copies, whose earlier ones may never be freed.
constexpr std::size_t kMaximumShaders = 256;
constexpr std::size_t kRegistryAttempts = 64;
struct ShaderRecord
{
    std::atomic<ID3D11PixelShader*> shader{};
    // Rewritten while readers may still hold the old shader.
    std::atomic<RenoDxShaderPass> pass{};
};

// Created shaders of one kind. Records fill from the front, so a look goes only through those used so far.
struct ShaderList
{
    std::array<ShaderRecord, kMaximumShaders> records{};
    std::atomic<std::size_t> used{};

    [[nodiscard]] ShaderRecord* Find(ID3D11PixelShader* shader) noexcept
    {
        if (shader == nullptr) return nullptr;
        for (auto& record : std::span{records}.first(used.load(std::memory_order_acquire)))
            if (record.shader.load(std::memory_order_acquire) == shader) return &record;
        return nullptr;
    }
};
// The replaced shaders with their passes; the other lists hold no pass.
ShaderList g_shaders, g_lateGameUiShaders, g_lateGameUiBackdropShaders, g_copyShaders;
std::array<ShaderList, std::tuple_size_v<decltype(RuntimeProfile::neonTubeShaderHashes)>> g_neonTubeShaders;
// Every pass of which the device has had a shader, whether it still lives or not.
std::atomic<std::uint32_t> g_registeredPasses{};
std::atomic_flag g_shaderLock = ATOMIC_FLAG_INIT;
thread_local NativeImageSpacePass g_imageSpacePass{};

template <class Action>
void ForEachList(Action action) noexcept
{
    for (auto* list : {&g_shaders, &g_lateGameUiShaders, &g_lateGameUiBackdropShaders, &g_copyShaders}) action(*list);
    for (auto& list : g_neonTubeShaders) action(list);
}

// Another mod may free its copy of a shader, and the address can come back for a shader of another kind.
void __stdcall ForgetShader(void* shader) noexcept
{
    ForEachList([gone = static_cast<ID3D11PixelShader*>(shader)](ShaderList& list) {
        auto* expected = gone;
        // A reset on another thread may have given the record to a new shader meanwhile.
        if (auto* record = list.Find(gone))
            (void)record->shader.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
    });
}

void ForgetWhenDestroyed(ID3D11PixelShader* shader) noexcept
{
    ComPtr<ID3DDestructionNotifier> notifier;
    UINT callback{};
    if (SUCCEEDED(shader->QueryInterface(IID_PPV_ARGS(&notifier))))
        (void)notifier->RegisterDestructionCallback(&ForgetShader, shader, &callback);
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
    const auto* record = g_shaders.Find(shader);
    return record ? FindShaderDescriptor(record->pass.load(std::memory_order_relaxed)) : nullptr;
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
    const auto registered = g_registeredPasses.load(std::memory_order_acquire);
    const auto pass = ResolveNativeImageSpacePass(scope, registered);
    if (!pass) RecordForeignScopeRejection(scope, registered);
    return {pass ? FindShaderDescriptor(*pass) : nullptr, pass.has_value()};
}

// Which of a manifest's hashes names this program.
template <std::size_t Count>
[[nodiscard]] std::optional<std::size_t> FindProgram(
    const std::array<DxbcChecksum, Count>& hashes, const DxbcIdentity& program) noexcept
{
    const auto found = std::ranges::find_if(hashes, [&](const auto& hash) { return program.Is(hash); });
    if (found == hashes.end()) return std::nullopt;
    return static_cast<std::size_t>(found - hashes.begin());
}

// The replaced shader that the running game's manifest names by this program, or null.
[[nodiscard]] const RenoDxShaderDescriptor* FindManifestShader(
    const RuntimeProfile& profile, const DxbcIdentity& program) noexcept
{
    static_assert(std::tuple_size_v<decltype(profile.manifestShaderHashes)> == kManifestShaders.size());
    if (const auto index = FindProgram(profile.manifestShaderHashes, program)) return &kManifestShaders[*index];
    constexpr std::array renoDx{RenoDxShaderPass::gameDof, RenoDxShaderPass::taa, RenoDxShaderPass::taa2};
    static_assert(std::tuple_size_v<decltype(profile.renoDxShaderHashes)> == renoDx.size());
    const auto index = FindProgram(profile.renoDxShaderHashes, program);
    return index ? FindShaderDescriptor(renoDx[*index]) : nullptr;
}

[[nodiscard]] bool IsLateGameUiShader(
    ID3D11PixelShader* shader) noexcept
{
    return g_lateGameUiShaders.Find(shader) != nullptr;
}

[[nodiscard]] bool IsLateGameUiBackdropShader(
    ID3D11PixelShader* shader) noexcept
{
    return g_lateGameUiBackdropShaders.Find(shader) != nullptr;
}

bool IsCopyShader(ID3D11PixelShader* shader) noexcept { return g_copyShaders.Find(shader) != nullptr; }

std::optional<std::size_t> FindNeonTubeShader(ID3D11PixelShader* shader) noexcept
{
    for (std::size_t index = 0; index < g_neonTubeShaders.size(); ++index)
        if (g_neonTubeShaders[index].Find(shader)) return index;
    return std::nullopt;
}

bool FitsNeonProgram(ID3D11PixelShader* shader, std::size_t program) noexcept
{
    std::uint32_t programs{};
    UINT size = sizeof(programs);
    return SUCCEEDED(shader->GetPrivateData(kNeonProgramsRole, &size, &programs)) && size == sizeof(programs) &&
        (programs >> program & 1U) != 0U;
}

[[nodiscard]] bool IsNativeSceneCompositeShader(ID3D11PixelShader* shader) noexcept
{
    BOOL role{};
    UINT size = sizeof(role);
    return shader != nullptr &&
        SUCCEEDED(shader->GetPrivateData(kNativeSceneCompositeShaderRole, &size, &role)) &&
        size == sizeof(role) && role == TRUE;
}

void StoreShader(ShaderList& list, ID3D11PixelShader* shader, RenoDxShaderPass pass) noexcept
{
    // A record is free before its first shader and once that is gone.
    const auto free = std::ranges::find_if(
        list.records, [](const auto& record) { return record.shader.load(std::memory_order_relaxed) == nullptr; });
    if (free == list.records.end())
    {
        RecordFailure(GraphicsObservationFailure::registryExhausted);
        return;
    }
    free->pass.store(pass, std::memory_order_relaxed);
    // Count the record before its shader appears, so no lookup skips a published shader.
    const auto used = static_cast<std::size_t>(free - list.records.begin()) + 1;
    if (used > list.used.load(std::memory_order_relaxed)) list.used.store(used, std::memory_order_release);
    free->shader.store(shader, std::memory_order_release);
}

void RegisterShader(ShaderList& list, ID3D11PixelShader* shader, RenoDxShaderPass pass = {}) noexcept
{
    BoundedAtomicFlagGuard guard(g_shaderLock, kRegistryAttempts);
    if (!guard.OwnsLock())
    {
        RecordFailure(GraphicsObservationFailure::registryBusy);
        return;
    }
    if (!list.Find(shader)) StoreShader(list, shader, pass);
}

void ResetShaderRegistry() noexcept
{
    // Only device creation and retirement reset, so this waits out a registration in
    // progress: kept pointers would match new shaders created at reused addresses.
    BoundedAtomicFlagGuard guard(g_shaderLock, std::numeric_limits<std::size_t>::max());
    if (!guard.OwnsLock()) return;
    ForEachList([](ShaderList& list) {
        for (auto& record : list.records) record.shader.store(nullptr, std::memory_order_release);
        list.used.store(0, std::memory_order_release);
    });
    g_registeredPasses.store(0, std::memory_order_release);
}

bool CreatedShaderIdentity::PipboyHashMismatch(PipboyScreenShader role, const DxbcIdentity& program)
{
    switch (role)
    {
    case PipboyScreenShader::producer:
        return !program.Is({0x28465710, 0x966a0df5, 0xd2c8c2d7, 0x56e8e66d});
    case PipboyScreenShader::consumer:
        return !program.Is({0x2ff863b6, 0xf45e6855, 0x9304fad4, 0xeb237c12});
    default: return false;
    }
}

void CreatedShaderIdentity::RecordKnownShader() const
{
    if (descriptor == nullptr)
    {
        g_evidence.unknownPixelShaderCreateCount.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_evidence.knownPixelShaderCreateCount.fetch_add(1, std::memory_order_relaxed);
    g_evidence.knownShaderMask.fetch_or(RenoDxShaderBit(descriptor->pass), std::memory_order_relaxed);
}

void CreatedShaderIdentity::MatchManifest(const RuntimeProfile& profile, const DxbcIdentity& program)
{
    lateGameUiComposite = program.Is(profile.lateGameUiCompositeHash);
    lateGameUiBackdrop = program.Is(profile.lateGameUiBackdropHash);
    nativeSceneComposite = profile.hasNativeSceneComposite && program.Is(profile.nativeSceneCompositeHash);
    copy = program.Is(profile.sceneCopyHash);
    neonTube = FindProgram(profile.neonTubeShaderHashes, program);
    if (descriptor == nullptr) descriptor = FindManifestShader(profile, program);
}

void CreatedShaderIdentity::Observe(const void* bytecode, std::size_t length, bool developerMode)
{
    if (bytecode == nullptr || length == 0) return;
    const std::span container{static_cast<const std::byte*>(bytecode), length};
    const auto program = IdentifyDxbc(container);
    const auto crc32 = ComputeRenoDxShaderCrc32(container);
    descriptor = FindRenoDxFallout4Shader(crc32);
    if (const auto* profile = ActiveRuntimeProfile()) MatchManifest(*profile, program);
    neonPrograms = neonTube ? 0U : NeonProgramsFor(container);
    if (developerMode)
    {
        diagnosticCrc = crc32;
        pipboyRole = IdentifyPipboyScreenShader(crc32, length);
        if (PipboyHashMismatch(pipboyRole, program)) pipboyRole = PipboyScreenShader::unknown;
    }
    RecordKnownShader();
}

ID3D11PixelShader* CreatedShaderIdentity::Created(HRESULT result, ID3D11PixelShader** shader) noexcept
{
    return SUCCEEDED(result) && shader != nullptr ? *shader : nullptr;
}

void CreatedShaderIdentity::AttachPipboyRole(ID3D11PixelShader* shader) const
{
    if (pipboyRole != PipboyScreenShader::unknown)
        (void)shader->SetPrivateData(kPipboyScreenShaderRole, sizeof(pipboyRole), &pipboyRole);
}

void CreatedShaderIdentity::AttachNativeSceneRole(ID3D11PixelShader* shader) const
{
    if (!nativeSceneComposite) return;
    constexpr BOOL role = TRUE;
    (void)shader->SetPrivateData(kNativeSceneCompositeShaderRole, sizeof(role), &role);
}

void CreatedShaderIdentity::AttachNeonPrograms(ID3D11PixelShader* shader) const
{
    if (neonPrograms != 0U) (void)shader->SetPrivateData(kNeonProgramsRole, sizeof(neonPrograms), &neonPrograms);
}

bool CreatedShaderIdentity::Listed() const noexcept
{
    const std::array roles{
        descriptor != nullptr, lateGameUiComposite, lateGameUiBackdrop, copy, neonTube.has_value()};
    return std::ranges::find(roles, true) != roles.end();
}

void CreatedShaderIdentity::Register(HRESULT result, ID3D11PixelShader** shader) const
{
    auto* const created = Created(result, shader);
    if (created == nullptr) return;
    if (diagnosticCrc != 0)
        (void)created->SetPrivateData(kFrameTraceShaderCrc, sizeof(diagnosticCrc), &diagnosticCrc);
    AttachPipboyRole(created);
    AttachNativeSceneRole(created);
    AttachNeonPrograms(created);
    if (descriptor != nullptr)
    {
        g_registeredPasses.fetch_or(RenoDxShaderBit(descriptor->pass), std::memory_order_acq_rel);
        RegisterShader(g_shaders, created, descriptor->pass);
    }
    for (const auto& [listed, list] : {std::pair{lateGameUiComposite, &g_lateGameUiShaders},
             std::pair{lateGameUiBackdrop, &g_lateGameUiBackdropShaders}, std::pair{copy, &g_copyShaders}})
        if (listed) RegisterShader(*list, created);
    if (neonTube) RegisterShader(g_neonTubeShaders[*neonTube], created);
    if (Listed()) ForgetWhenDestroyed(created);
}

}  // namespace fo4hdr
