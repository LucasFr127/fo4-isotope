// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's settings, in the menu's units.
#pragma once

namespace fo4hdr {

inline constexpr double kMaximumLocalToneMappingStrengthPercent{100.0};
inline constexpr double kMaximumLocalToneMappingShadowExposureEv{4.0};
inline constexpr double kMaximumLocalToneMappingHighlightExposureEv{6.0};

// Exposure fusion in front of the tone mapper. Shadow and Highlight Exposure place the
// brighter and darker synthetic exposures the fusion chooses between, in stops.
struct LocalToneMappingSettings
{
    bool enabled{};
    double strengthPercent{50.0};
    double shadowExposureEv{2.0};
    double highlightExposureEv{2.0};
    bool operator==(const LocalToneMappingSettings&) const = default;
};

// The stage changes the image only while it is on with some strength.
[[nodiscard]] constexpr bool LocalToneMappingActive(const LocalToneMappingSettings& settings) noexcept
{
    return settings.enabled && settings.strengthPercent > 0.0;
}

}  // namespace fo4hdr
