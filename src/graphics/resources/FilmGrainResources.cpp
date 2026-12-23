// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FilmGrainResources.hpp"

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

[[nodiscard]] bool UploadSheet(
    ID3D11Device* device, const FilmGrainSheet& sheet, ComPtr<ID3D11ShaderResourceView>& view) noexcept
{
    D3D11_TEXTURE2D_DESC description{};
    description.Width = kFilmGrainTileEdge;
    description.Height = kFilmGrainTileEdge + 1U;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_R8G8B8A8_SNORM;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA texels{sheet.texels.data(), kFilmGrainTileEdge * 4U, 0};
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(device->CreateTexture2D(&description, &texels, &texture))) return false;
    constexpr char name[] = "FO4Isotope film grain";
    (void)texture->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(sizeof(name) - 1), name);
    return SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &view));
}

void BuildSheet(ID3D11Device* device, const FilmGrainSource& source) noexcept
{
    g_filmGrain = {};
    g_filmGrain.device = device;
    g_filmGrain.source = source;
    const auto sheet = BuildFilmGrainSheet(source);
    if (sheet && UploadSheet(device, *sheet, g_filmGrain.sheet)) g_filmGrain.sheetScale = sheet->scale;
}

} // namespace

FilmGrainResources g_filmGrain;

bool UpdateFilmGrain(ID3D11Device* device, const FilmGrainRequest& request) noexcept
{
    const auto offset = g_filmGrain.offset;
    const auto scale = g_filmGrain.scale;
    if (!request.source || device == nullptr) ResetFilmGrainResources();
    else if (g_filmGrain.device.Get() != device || g_filmGrain.source != request.source)
        BuildSheet(device, *request.source);
    if (g_filmGrain.sheet)
    {
        g_filmGrain.offset = FilmGrainOffset(request.filmFrame);
        g_filmGrain.scale = static_cast<float>(g_filmGrain.sheetScale * (request.amountPercent / 100.0) *
            (request.longEdge / kFilmGrainReferenceEdge));
    }
    return g_filmGrain.offset != offset || g_filmGrain.scale != scale;
}

void ResetFilmGrainResources() noexcept
{
    g_filmGrain = {};
}

} // namespace fo4hdr
