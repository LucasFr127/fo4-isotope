// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace fo4hdr {

// A width and height in texels.
using ImageExtent = std::array<std::uint32_t, 2>;

// An image that compute passes write and shaders read.
struct ComputeImage
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
};

[[nodiscard]] bool CreateComputeImage(
    ID3D11Device* device, ImageExtent size, DXGI_FORMAT format, ComputeImage& image) noexcept;
// A buffer the renderer rewrites with Map, of a whole number of registers.
[[nodiscard]] bool CreateDynamicConstants(
    ID3D11Device* device, UINT bytes, Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer) noexcept;
[[nodiscard]] bool CreateLinearClampSampler(
    ID3D11Device* device, Microsoft::WRL::ComPtr<ID3D11SamplerState>& sampler) noexcept;

} // namespace fo4hdr
