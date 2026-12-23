// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace fo4hdr {

struct SharedUiWhite
{
    float sceneWhiteNits{};
    float uiWhiteNits{};
};

enum class SharedUiSeedMode : std::uint32_t
{
    linearScene,
    scaleVanillaSdr
};

// Film grain for a scene that temporal AA stored without it. No sheet adds none.
struct SharedUiGrain
{
    ID3D11ShaderResourceView* sheet{};
    std::array<std::uint32_t, 2> offset{};
    float scale{};
    // The luminance of the grain's display code 1.
    float peakNits{};
};

struct SharedUiSeedInputs
{
    ID3D11ShaderResourceView* scene{};
    ID3D11RenderTargetView* output{};
    SharedUiWhite white;
    SharedUiSeedMode mode{};
    // Optional UAV of the output texture. With it, a scene that already occupies
    // the output is seeded in place instead of copied first.
    ID3D11UnorderedAccessView* outputUav{};
    SharedUiGrain grain{};
};

class SharedUiComposition
{
public:
    // With outputUav, every later seed of a scene that occupies the output supplies its UAV and
    // runs in place, so the full-size copy the other path reads is not made.
    [[nodiscard]] bool Create(ID3D11Device*, std::uint32_t width, std::uint32_t height,
        bool outputUav = false) noexcept;
    [[nodiscard]] bool InputsCompatible(const SharedUiSeedInputs&) const noexcept;
    // The caller rejects active queries and owns the context observation scope.
    // A false result leaves the public output untouched.
    [[nodiscard]] bool Seed(ID3D11DeviceContext*, ID3D11DeviceContext1*,
        const SharedUiSeedInputs&) noexcept;
    void Reset() noexcept;

private:
    bool CreateScratch(bool outputUav) noexcept;
    bool CreatePipeline() noexcept;
    bool CreateConstants() noexcept;
    bool ContextMatches(ID3D11DeviceContext*, ID3D11DeviceContext1*) const noexcept;
    bool TextureMatches(ID3D11Resource*, DXGI_FORMAT) const noexcept;
    bool ResolveInputs(const SharedUiSeedInputs&,
        Microsoft::WRL::ComPtr<ID3D11Resource>& scene,
        Microsoft::WRL::ComPtr<ID3D11Resource>& output) const noexcept;
    bool UploadConstants(ID3D11DeviceContext*, const SharedUiSeedInputs&) noexcept;
    bool InPlaceAvailable(const SharedUiSeedInputs&, ID3D11Resource* output) const noexcept;
    bool SeedInPlace(ID3D11DeviceContext*, ID3D11DeviceContext1*,
        const SharedUiSeedInputs&, ID3D11Resource* output) noexcept;
    // Null when Create made no copy source.
    ID3D11ShaderResourceView* CopyScene(ID3D11DeviceContext*, ID3D11Resource* scene) noexcept;
    // False without a source.
    bool Draw(ID3D11DeviceContext*, ID3D11ShaderResourceView* source,
        const SharedUiSeedInputs&) noexcept;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> scratch_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> scratchSrv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> compute_;
    // The seed that also adds film grain; without them it adds none.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> grainPixel_;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> grainCompute_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    std::uint32_t width_{}, height_{};
};

} // namespace fo4hdr
