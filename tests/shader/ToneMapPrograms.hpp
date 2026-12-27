// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's tone maps as the renderer replaces them, for the cases that draw all of them.
#pragma once

#include "d3d11/GpuHarness.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"

#include <array>
#include <string_view>

namespace fo4hdr::tests::gpu {

struct ToneMap
{
    std::string_view name;
    ComPtr<ID3D11PixelShader> shader;
    // New A and New B read the scene at t0 and bloom at t1.
    bool newLayout{};
};

[[nodiscard]] inline std::array<ToneMap, 8> EveryToneMap(ID3D11Device& gpu)
{
    return {{{"ToneMapA", CreatePixelShader(gpu, generated::kToneMapA)},
        {"ToneMapB", CreatePixelShader(gpu, generated::kToneMapB)},
        {"ToneMapNewA", CreatePixelShader(gpu, generated::kToneMapNewA), true},
        {"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB), true},
        {"ToneMapASdr", CreatePixelShader(gpu, generated::kToneMapASdr)},
        {"ToneMapBSdr", CreatePixelShader(gpu, generated::kToneMapBSdr)},
        {"ToneMapNewASdr", CreatePixelShader(gpu, generated::kToneMapNewASdr), true},
        {"ToneMapNewBSdr", CreatePixelShader(gpu, generated::kToneMapNewBSdr), true}}};
}

}  // namespace fo4hdr::tests::gpu
