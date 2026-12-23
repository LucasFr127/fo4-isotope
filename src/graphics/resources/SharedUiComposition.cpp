// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "SharedUiComposition.hpp"
#include "ScenePromotionPolicy.hpp"
#include "../d3d11/BorrowedComputeState.hpp"
#include "../d3d11/BorrowedFullscreenState.hpp"
#include <FO4Isotope/ShippingShaders.generated.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

struct SharedUiSeedConstants
{
    SharedUiWhite white;
    SharedUiSeedMode mode{};
    std::uint32_t reserved{};
    std::array<std::uint32_t, 2> grainOffset{};
    float grainScale{};
    float grainPeak{};
};
static_assert(sizeof(SharedUiSeedConstants) == 32);

bool SameObject(IUnknown* left, IUnknown* right) noexcept
{
    if (!left || !right) return false;
    ComPtr<IUnknown> leftIdentity, rightIdentity;
    return SUCCEEDED(left->QueryInterface(IID_PPV_ARGS(&leftIdentity))) &&
        SUCCEEDED(right->QueryInterface(IID_PPV_ARGS(&rightIdentity))) &&
        leftIdentity.Get() == rightIdentity.Get();
}

bool WhiteValid(SharedUiWhite white) noexcept
{
    const std::array valid{std::isfinite(white.sceneWhiteNits), white.sceneWhiteNits > 0,
        std::isfinite(white.uiWhiteNits), white.uiWhiteNits > 0,
        std::isfinite(white.sceneWhiteNits / white.uiWhiteNits)};
    return std::ranges::all_of(valid, [](bool value) { return value; });
}

bool ViewsValid(const SharedUiSeedInputs& inputs) noexcept
{
    if (!inputs.scene || !inputs.output) return false;
    if (!WhiteValid(inputs.white)) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC scene{};
    inputs.scene->GetDesc(&scene);
    D3D11_RENDER_TARGET_VIEW_DESC output{};
    inputs.output->GetDesc(&output);
    if (scene.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) return false;
    if (output.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D) return false;
    // The seed only samples the scene, so a game-format scene target is a valid source.
    const std::array valid{IsSceneTargetFormat(scene.Format),
        scene.Texture2D.MostDetailedMip == 0, scene.Texture2D.MipLevels == 1,
        output.Format == DXGI_FORMAT_R16G16B16A16_FLOAT,
        output.Texture2D.MipSlice == 0};
    return std::ranges::all_of(valid, [](bool value) { return value; });
}
} // namespace

bool SharedUiComposition::Create(ID3D11Device* device,
    std::uint32_t width, std::uint32_t height, bool outputUav) noexcept
{
    if (!device) return false;
    if (width == 0 || height == 0) return false;
    SharedUiComposition candidate;
    candidate.device_ = device;
    candidate.width_ = width;
    candidate.height_ = height;
    if (!candidate.CreatePipeline() || !candidate.CreateConstants()) return false;
    // Optional: without it, every aliased seed copies its source first.
    if (FAILED(device->CreateComputeShader(generated::kSharedUiSeedCs.data(),
            generated::kSharedUiSeedCs.size(), nullptr, &candidate.compute_)))
        candidate.compute_.Reset();
    (void)device->CreateComputeShader(generated::kSharedUiSeedGrainCs.data(),
        generated::kSharedUiSeedGrainCs.size(), nullptr, &candidate.grainCompute_);
    (void)device->CreatePixelShader(generated::kSharedUiSeedGrainPs.data(),
        generated::kSharedUiSeedGrainPs.size(), nullptr, &candidate.grainPixel_);
    if (!candidate.CreateScratch(outputUav)) return false;
    *this = std::move(candidate);
    return true;
}

bool SharedUiComposition::CreateScratch(bool outputUav) noexcept
{
    if (outputUav && compute_) return true;
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width_;
    description.Height = height_;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&description, nullptr, &scratch_))) return false;
    constexpr char name[] = "FO4Isotope shared UI seed source";
    (void)scratch_->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(sizeof(name) - 1), name);
    return SUCCEEDED(device_->CreateShaderResourceView(scratch_.Get(), nullptr, &scratchSrv_));
}

bool SharedUiComposition::CreatePipeline() noexcept
{
    D3D11_RASTERIZER_DESC rasterizer{};
    rasterizer.FillMode = D3D11_FILL_SOLID;
    rasterizer.CullMode = D3D11_CULL_NONE;
    rasterizer.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    return SUCCEEDED(device_->CreateVertexShader(generated::kPresentFullscreenVs.data(),
            generated::kPresentFullscreenVs.size(), nullptr, &vertex_)) &&
        SUCCEEDED(device_->CreatePixelShader(generated::kSharedUiSeedPs.data(),
            generated::kSharedUiSeedPs.size(), nullptr, &pixel_)) &&
        SUCCEEDED(device_->CreateRasterizerState(&rasterizer, &rasterizer_)) &&
        SUCCEEDED(device_->CreateDepthStencilState(&depth, &depth_)) &&
        SUCCEEDED(device_->CreateBlendState(&blend, &blend_));
}

bool SharedUiComposition::CreateConstants() noexcept
{
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = sizeof(SharedUiSeedConstants);
    description.Usage = D3D11_USAGE_DYNAMIC;
    description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(device_->CreateBuffer(&description, nullptr, &constants_));
}

bool SharedUiComposition::ContextMatches(ID3D11DeviceContext* context,
    ID3D11DeviceContext1* context1) const noexcept
{
    if (!device_ || !SameObject(context, context1)) return false;
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    return context->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE &&
        SameObject(device.Get(), device_.Get());
}

bool SharedUiComposition::TextureMatches(ID3D11Resource* resource, DXGI_FORMAT format) const noexcept
{
    if (!resource) return false;
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(resource->QueryInterface(IID_PPV_ARGS(&texture)))) return false;
    ComPtr<ID3D11Device> device;
    texture->GetDevice(&device);
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    const std::array valid{SameObject(device.Get(), device_.Get()), description.Width == width_,
        description.Height == height_, description.Format == format,
        description.MipLevels == 1, description.ArraySize == 1,
        description.SampleDesc.Count == 1, description.SampleDesc.Quality == 0};
    return std::ranges::all_of(valid, [](bool value) { return value; });
}

bool SharedUiComposition::ResolveInputs(const SharedUiSeedInputs& inputs,
    ComPtr<ID3D11Resource>& scene, ComPtr<ID3D11Resource>& output) const noexcept
{
    if (!ViewsValid(inputs)) return false;
    inputs.scene->GetResource(&scene);
    inputs.output->GetResource(&output);
    D3D11_SHADER_RESOURCE_VIEW_DESC sceneView{};
    inputs.scene->GetDesc(&sceneView);
    return TextureMatches(scene.Get(), sceneView.Format) &&
        TextureMatches(output.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT);
}

bool SharedUiComposition::InputsCompatible(const SharedUiSeedInputs& inputs) const noexcept
{
    ComPtr<ID3D11Resource> scene, output;
    return ResolveInputs(inputs, scene, output);
}

bool SharedUiComposition::UploadConstants(
    ID3D11DeviceContext* context, const SharedUiSeedInputs& inputs) noexcept
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    const SharedUiSeedConstants constants{.white = inputs.white, .mode = inputs.mode,
        .grainOffset = inputs.grain.offset, .grainScale = inputs.grain.scale,
        .grainPeak = inputs.grain.peakNits / inputs.white.sceneWhiteNits};
    std::memcpy(mapped.pData, &constants, sizeof(constants));
    context->Unmap(constants_.Get(), 0);
    return true;
}

bool SharedUiComposition::InPlaceAvailable(const SharedUiSeedInputs& inputs,
    ID3D11Resource* output) const noexcept
{
    if (!compute_ || !inputs.outputUav) return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
    inputs.outputUav->GetDesc(&view);
    ComPtr<ID3D11Resource> resource;
    inputs.outputUav->GetResource(&resource);
    const std::array valid{view.ViewDimension == D3D11_UAV_DIMENSION_TEXTURE2D,
        view.Format == DXGI_FORMAT_R16G16B16A16_FLOAT, view.Texture2D.MipSlice == 0,
        SameObject(resource.Get(), output)};
    return std::ranges::all_of(valid, [](bool value) { return value; });
}

bool SharedUiComposition::SeedInPlace(ID3D11DeviceContext* context,
    ID3D11DeviceContext1* context1, const SharedUiSeedInputs& inputs,
    ID3D11Resource* output) noexcept
{
    BorrowedComputeState borrowed(context, context1, output);
    if (!UploadConstants(context, inputs)) return false;
    auto* constants = constants_.Get();
    auto* target = inputs.outputUav;
    auto* grain = grainCompute_ ? inputs.grain.sheet : nullptr;
    context->CSSetShader(grain ? grainCompute_.Get() : compute_.Get(), nullptr, 0);
    context->CSSetShaderResources(1, 1, &grain);
    context->CSSetConstantBuffers(0, 1, &constants);
    context->CSSetUnorderedAccessViews(0, 1, &target, nullptr);
    context->Dispatch((width_ + 7) / 8, (height_ + 7) / 8, 1);
    return true;
}

ID3D11ShaderResourceView* SharedUiComposition::CopyScene(
    ID3D11DeviceContext* context, ID3D11Resource* scene) noexcept
{
    if (scratch_) context->CopyResource(scratch_.Get(), scene);
    return scratchSrv_.Get();
}

bool SharedUiComposition::Draw(ID3D11DeviceContext* context,
    ID3D11ShaderResourceView* source, const SharedUiSeedInputs& inputs) noexcept
{
    if (!source) return false;
    auto* constants = constants_.Get();
    auto* grain = grainPixel_ ? inputs.grain.sheet : nullptr;
    const std::array textures{source, grain};
    context->PSSetShaderResources(0, static_cast<UINT>(textures.size()), textures.data());
    context->OMSetRenderTargets(1, &inputs.output, nullptr);
    context->PSSetConstantBuffers(0, 1, &constants);
    context->VSSetShader(vertex_.Get(), nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(grain ? grainPixel_.Get() : pixel_.Get(), nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    context->RSSetState(rasterizer_.Get());
    context->RSSetViewports(1, &viewport);
    context->OMSetDepthStencilState(depth_.Get(), 0);
    context->OMSetBlendState(blend_.Get(), nullptr, UINT(-1));
    context->Draw(3, 0);
    return true;
}

bool SharedUiComposition::Seed(ID3D11DeviceContext* context,
    ID3D11DeviceContext1* context1, const SharedUiSeedInputs& inputs) noexcept
{
    if (!ContextMatches(context, context1)) return false;
    ComPtr<ID3D11Resource> scene, output;
    if (!ResolveInputs(inputs, scene, output)) return false;
    const bool aliased = SameObject(scene.Get(), output.Get());
    if (aliased && InPlaceAvailable(inputs, output.Get()))
        return SeedInPlace(context, context1, inputs, output.Get());
    BorrowedFullscreenState borrowed(context, context1, output.Get());
    if (!borrowed.Ready() || !UploadConstants(context, inputs)) return false;
    // A private copy permits seeding the same image that currently holds the scene.
    return Draw(context, aliased ? CopyScene(context, scene.Get()) : inputs.scene, inputs);
}

void SharedUiComposition::Reset() noexcept
{
    *this = {};
}

} // namespace fo4hdr
