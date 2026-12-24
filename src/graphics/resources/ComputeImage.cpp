// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ComputeImage.hpp"

namespace fo4hdr {

bool CreateComputeImage(
    ID3D11Device* device, ImageExtent size, DXGI_FORMAT format, ComputeImage& image) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = size[0];
    description.Height = size[1];
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &image.texture)) &&
        SUCCEEDED(device->CreateShaderResourceView(image.texture.Get(), nullptr, &image.srv)) &&
        SUCCEEDED(device->CreateUnorderedAccessView(image.texture.Get(), nullptr, &image.uav));
}

bool CreateDynamicConstants(
    ID3D11Device* device, UINT bytes, Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer) noexcept
{
    D3D11_BUFFER_DESC description{};
    description.ByteWidth = bytes;
    description.Usage = D3D11_USAGE_DYNAMIC;
    description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(device->CreateBuffer(&description, nullptr, &buffer));
}

bool CreateLinearClampSampler(
    ID3D11Device* device, Microsoft::WRL::ComPtr<ID3D11SamplerState>& sampler) noexcept
{
    D3D11_SAMPLER_DESC description{};
    description.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.ComparisonFunc = D3D11_COMPARISON_NEVER;
    description.MaxLOD = D3D11_FLOAT32_MAX;
    return SUCCEEDED(device->CreateSamplerState(&description, &sampler));
}

} // namespace fo4hdr
