// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "../resources/ComputeImage.hpp"
#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace fo4hdr {

// Steady Exposure's level. It stays out of the game's own texture, which the light on actors and
// the blood on the screen read too: at night a lamp in view would dim them, while the exposure stood at its limit.
struct SteadyExposure
{
    // One texel: the level, the light that it heads for and the mark that LightMeter.hlsli describes.
    ComputeImage level;
    // The game's texture that the level stands in for, and the frame in which the game wrote it.
    Microsoft::WRL::ComPtr<ID3D11Resource> gameLevel;
    std::uint64_t frame{};
    // The performance counter when the level last moved.
    std::int64_t counter{};
};

extern SteadyExposure g_steadyExposure;
// Why the last gameplay picture went by the game's own level; no text while it did not, or was meant to.
extern StatusMessage g_steadyExposureStatus;
inline constexpr StatusMessage kSteadyExposureMissingStatus{
    "Isotope did not find the game's light meter in this picture, so Steady Exposure has no effect.",
    StatusSeverity::warning};

// For Steady Exposure, keeps the average of the scene that the game's light meter starts from.
void ObserveLightMeter(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;

// While Auto Exposure's Speed is not 100%, the game's eye adaptation draw stores the light level that
// EyeAdaptation.cs.hlsl works out. Everything that reads the game's level then follows. Steady Exposure's level is
// worked out at the same time and leaves the draw as it is.
class ScopedEyeAdaptation
{
public:
    ScopedEyeAdaptation(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
    ~ScopedEyeAdaptation() noexcept;
    ScopedEyeAdaptation(const ScopedEyeAdaptation&) = delete;
    ScopedEyeAdaptation& operator=(const ScopedEyeAdaptation&) = delete;

private:
    // Set while the draw reads our level.
    ID3D11DeviceContext* context_{};
    std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 2> gameInputs_;
};

// A tone map that would read the level the game wrote in this frame reads Steady Exposure's instead, and so do our
// passes around it.
class ScopedSteadyExposure
{
public:
    ScopedSteadyExposure(ID3D11DeviceContext* context, const DrawObservation& record) noexcept;
    ~ScopedSteadyExposure() noexcept;
    ScopedSteadyExposure(const ScopedSteadyExposure&) = delete;
    ScopedSteadyExposure& operator=(const ScopedSteadyExposure&) = delete;

private:
    // Set while the draw reads our level.
    ID3D11DeviceContext* context_{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> gameLevel_;
};

// At the end of Present: gives the game its textures back, and creates or releases what the draws need as the settings
// do.
void CommitEyeAdaptationAtEndPresent(ID3D11Device* device, const HdrSettings& active) noexcept;
void ResetEyeAdaptation() noexcept;

} // namespace fo4hdr
