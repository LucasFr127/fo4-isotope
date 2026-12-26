// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's settings, in the menu's units.
#pragma once

namespace fo4hdr {

// Both exposures stop at the gain's own ±4 EV bound, past which a larger cap changes nothing.
inline constexpr double kMaximumLocalToneMappingShadowExposureEv{4.0};
inline constexpr double kMaximumLocalToneMappingHighlightExposureEv{4.0};
// In HDR the stage darkens highlights less the higher Peak Brightness is, and from here not at all.
inline constexpr double kLocalToneMappingHighlightEndNits{1000.0};
inline constexpr double kMinimumLocalToneMappingMiddleGrayEv{-2.0};
inline constexpr double kMaximumLocalToneMappingMiddleGrayEv{2.0};
inline constexpr double kMaximumLocalToneMappingThresholdEv{4.0};

// Exposure fusion in front of the tone mapper. Shadow and Highlight Exposure place the
// brighter and darker synthetic exposures the fusion chooses between, in stops, and so
// bound how far it brightens shadows and darkens highlights; like RTX Remix's, the stage
// has no overall strength.
struct LocalToneMappingSettings
{
    bool enabled{true};
    double shadowExposureEv{1.7};
    double highlightExposureEv{1.3};
    // The scene level the stage leaves as it is, in stops from 0.18, as Unreal's Local
    // Exposure Middle Grey Bias: it brightens what is darker and darkens what is brighter.
    double middleGrayEv{};
    // How far under and over mid grey, in stops, a region must sit before the shadow or the
    // highlight exposure opens for it, as Unreal's Local Exposure Shadow and Highlight
    // Threshold: a frame whose regions all sit nearer keeps its tone.
    double shadowThresholdEv{1.0};
    // HDR's; SDR's is 1.6 (DefaultSdrSettings).
    double highlightThresholdEv{3.0};
    // How deep the exposures blend, and so how much contrast areas tens to hundreds of
    // pixels wide keep against their surroundings: 0 blends one level below the base, 100
    // three, with RTX Remix's local contrast boost growing alongside.
    double regionalContrastPercent{100.0};
    bool operator==(const LocalToneMappingSettings&) const = default;
};

// The stage changes the image only while it is on.
[[nodiscard]] constexpr bool LocalToneMappingActive(const LocalToneMappingSettings& settings) noexcept
{
    return settings.enabled;
}

}  // namespace fo4hdr
