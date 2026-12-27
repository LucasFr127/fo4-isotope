// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/output/RenderPipelineContract.hpp"
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace fo4hdr {

struct SceneView
{
    Microsoft::WRL::ComPtr<IUnknown> resourceIdentity;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    // Made only once AcquireSceneStore asks for it.
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
};

inline constexpr std::size_t kMaximumSceneViews = 8;

struct SceneResources
{
    std::array<SceneView, kMaximumSceneViews> sceneViews{};
    std::array<Microsoft::WRL::ComPtr<IUnknown>, kMaximumSceneViews> initializedTargets{};
    std::uint64_t initializationFrame{};
    std::uint64_t initializationGeneration{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> currentScene;
    LinearColorDomain currentSceneDomain{LinearColorDomain::unknown};
    std::size_t sceneViewCursor{};
    // The part of its target that the last tone map drew, or nothing.
    std::array<std::uint32_t, 2> toneMapRegion{};
    bool temporalPassObserved{};
    bool temporalSceneReady{};
    bool videoSceneReady{};
    bool productionOperatorApplied{};
};
extern SceneResources g_scene;
struct DrawObservation;

bool IsQualifiedSceneTarget(ID3D11RenderTargetView*) noexcept;
bool IsFirstFp16RenderTarget(ID3D11RenderTargetView*) noexcept;
// Mip zero of a 2D target in a format scene targets may have this device generation.
bool IsFirstSceneRenderTarget(ID3D11RenderTargetView*) noexcept;
// The format class a hosted-HDR draw writes; a null or non-2D target is other.
HostedTarget HostedTargetOf(ID3D11RenderTargetView*) noexcept;
bool SameResourceIdentity(ID3D11ShaderResourceView*, ID3D11ShaderResourceView*) noexcept;
std::uintptr_t CanonicalResourceIdentity(ID3D11Resource*) noexcept;
bool SameResourceObjects(ID3D11Resource*, ID3D11Resource*) noexcept;
bool RenderTargetMatchesResource(ID3D11RenderTargetView*, ID3D11Resource*) noexcept;
bool IsPresentationProxyTarget(ID3D11RenderTargetView*) noexcept;
bool IsPresentationBackBufferTarget(ID3D11RenderTargetView*) noexcept;
bool CurrentPassConsumesSelectedScene(ID3D11DeviceContext*, const DrawObservation&) noexcept;
ID3D11ShaderResourceView* AcquireSceneView(ID3D11RenderTargetView*) noexcept;
// The scene texture's view for unordered writes, or null where the game did not make it for them.
ID3D11UnorderedAccessView* AcquireSceneStore(ID3D11RenderTargetView*) noexcept;
// The draw writes a single-sample target of the screen's size, whose first viewport covers it
// or, under dynamic resolution, a region from its top-left corner: the region's pixels.
bool DrawRegion(ID3D11DeviceContext*, const DrawObservation&, std::array<std::uint32_t, 2>& region) noexcept;
void InitializeNativeSceneTarget(ID3D11DeviceContext*, const DrawObservation&) noexcept;
void ResetSceneTargetInitialization() noexcept;
void ResetSceneResources() noexcept;

} // namespace fo4hdr
