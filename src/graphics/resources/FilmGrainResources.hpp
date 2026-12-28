// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "FO4Isotope/tonemap/FilmGrain.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <optional>

namespace fo4hdr {

// Film Grain's sheet, with where and how strongly the current film frame lays it over the picture.
struct FilmGrainResources
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    // What the last sheet was built from. A failed build keeps it, so the next attempt waits for
    // another source or a reset.
    std::optional<FilmGrainSource> source;
    // Null adds no grain: Film Grain is off, or its sheet could not be built.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sheet;
    float sheetScale{};
    std::array<std::uint32_t, 2> offset{};
    // Display codes per product of a noise and a strength texel, at the picture's size and Grain
    // Amount.
    float scale{};
    // An upscaler took SDR's last picture after the LUT pass, so its grain follows the upscaler.
    bool upscaled{};
};

struct FilmGrainRequest
{
    // None turns the grain off.
    std::optional<FilmGrainSource> source;
    double amountPercent{};
    // The picture's longer edge in pixels.
    std::uint32_t longEdge{};
    std::uint64_t filmFrame{};
};

extern FilmGrainResources g_filmGrain;

// The pixel slot of the sheet in temporal AA's and the LUT pass's grain programs. The tone maps
// read the developer exposure there.
inline constexpr unsigned kFilmGrainSlot = 17;

// Builds the sheet when its source changes, on the calling thread, and moves the grain to the
// requested film frame. True when the offset or the scale changed.
bool UpdateFilmGrain(ID3D11Device* device, const FilmGrainRequest& request) noexcept;
void ResetFilmGrainResources() noexcept;

} // namespace fo4hdr
