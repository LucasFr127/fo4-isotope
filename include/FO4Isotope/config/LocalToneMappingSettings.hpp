// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's settings, in the menu's units.
#pragma once

namespace fo4hdr {

inline constexpr double kMaximumLocalToneMappingShadowExposureEv{4.0};
inline constexpr double kMaximumLocalToneMappingHighlightExposureEv{6.0};
inline constexpr double kMinimumLocalToneMappingMiddleGrayEv{-2.0};
inline constexpr double kMaximumLocalToneMappingMiddleGrayEv{2.0};

// Exposure fusion in front of the tone mapper. Shadow and Highlight Exposure place the
// brighter and darker synthetic exposures the fusion chooses between, in stops, and so
// bound how far it brightens shadows and darkens highlights; like RTX Remix's, the stage
// has no overall strength.
struct LocalToneMappingSettings
{
    bool enabled{};
    double shadowExposureEv{1.3};
    double highlightExposureEv{1.3};
    // The scene level the stage leaves as it is, in stops from 0.18, as Unreal's Local
    // Exposure Middle Grey Bias: it brightens what is darker and darkens what is brighter.
    double middleGrayEv{};
    bool operator==(const LocalToneMappingSettings&) const = default;
};

// The stage changes the image only while it is on.
[[nodiscard]] constexpr bool LocalToneMappingActive(const LocalToneMappingSettings& settings) noexcept
{
    return settings.enabled;
}

}  // namespace fo4hdr
