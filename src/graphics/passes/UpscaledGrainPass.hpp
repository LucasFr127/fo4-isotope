// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Film grain in SDR behind an upscaler that takes the picture after the LUT pass and would average grain away.
// doodlum's Upscaling copies its result into the back buffer, which is then drawn again with grain. Upscaling Custom
// keeps its result, clears the back buffer to transparent and blends what the game draws there, the UI, over it at
// Present, so there the grain becomes the UI's lowest layer.

#pragma once

#include "../DrawObservation.hpp"

#include <d3d11.h>

namespace fo4hdr {

// Whether doodlum's Upscaling or Upscaling Custom is loaded, both of which are an Upscaling.dll.
[[nodiscard]] bool UpscalerFollowsLut() noexcept;
// Before the draw of a known pass: whether this frame's picture still waits for its grain.
void ObserveUpscaledGrain(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
// After a copy that the context hook forwarded.
void AddGrainToUpscaledCopy(ID3D11DeviceContext* context, const DrawObservation& record, ID3D11Resource* destination,
    ID3D11Resource* source) noexcept;
// Before a clear that it is about to forward. True where the grain goes onto the cleared target.
[[nodiscard]] bool KeepClearedPicture(ID3D11DeviceContext* context, const DrawObservation& record,
    ID3D11RenderTargetView* target, const FLOAT* color) noexcept;
void AddGrainToClearedTarget(ID3D11DeviceContext* context, ID3D11RenderTargetView* target) noexcept;
// After the game's Present, once Film Grain is up to date: creates or releases what the draw needs.
void EndUpscaledGrainFrame(IDXGISwapChain* swapChain) noexcept;
void ResetUpscaledGrain() noexcept;

} // namespace fo4hdr
