// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace fo4hdr {

// Defaults that releases 1.3.0 to 1.4.1 wrote into every INI and a later release changed, by
// current section in file order. Later releases write only changed values, so changing a default
// that they introduced adds nothing here.
struct ReleasedDefault { std::string_view section; std::string_view key; std::string_view text; };
inline constexpr ReleasedDefault kReleasedDefaults[]{
    {"AgX", "Contrast", "2.7"},
    {"Effects", "FallbackGradeLuminance", "67"}, {"Effects", "FallbackGradeColor", "67"},
    {"Effects", "BloomStrength", "50"},
    {"WeatherLutResponse", "LuminanceGain", "1"}, {"WeatherLutResponse", "ColorGain", "1"},
    {"SdrGlobalToneMapping", "Algorithm", "Vanilla"},
    {"SdrACES2", "LookIntensity", "0.44"}, {"SdrACES2", "LookIntensity", "0.45"},
    {"SdrAgX", "MiddleGrayOffsetEV", "-0.39"}, {"SdrAgX", "Contrast", "2.7"},
    {"SdrGT7", "ShoulderStart", "0.28"}, {"SdrGT7", "ShoulderStart", "0.292"},
    {"SdrOpenDRT", "MiddleGrayNits", "10.3"}, {"SdrOpenDRT", "Contrast", "2"},
    {"SdrOpenDRT", "ShadowToe", "0.003"},
    {"SdrOpenDRTAery", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTAery", "Contrast", "1.34"},
    {"SdrOpenDRTAery", "ShadowToe", "0.044"},
    {"SdrOpenDRTArriba", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTArriba", "Contrast", "1.34"},
    {"SdrOpenDRTArriba", "ShadowToe", "0.048"},
    {"SdrOpenDRTColorful", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTColorful", "Contrast", "1.76"},
    {"SdrOpenDRTColorful", "ShadowToe", "0.004"},
    {"SdrOpenDRTDystopic", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTDystopic", "Contrast", "2"},
    {"SdrOpenDRTDystopic", "ShadowToe", "0.005"},
    {"SdrOpenDRTSylvan", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTSylvan", "Contrast", "1.93"},
    {"SdrOpenDRTSylvan", "ShadowToe", "0.009"},
    {"SdrOpenDRTUmbra", "MiddleGrayNits", "10.3"}, {"SdrOpenDRTUmbra", "Contrast", "2"},
    {"SdrOpenDRTUmbra", "ShadowToe", "0.002"},
    {"SdrEffects", "FallbackGradeLuminance", "100"}, {"SdrEffects", "FallbackGradeColor", "100"},
    {"SdrWeatherLutResponse", "LuminanceGain", "1"}, {"SdrWeatherLutResponse", "ColorGain", "1"}};

// Whether text, as the INI writes it, is a default that one of those releases wrote for the key.
[[nodiscard]] constexpr bool IsReleasedDefault(
    std::string_view section, std::string_view key, std::string_view text) noexcept
{
    return std::ranges::any_of(kReleasedDefaults, [&](const ReleasedDefault& entry) {
        return entry.section == section && entry.key == key && entry.text == text;
    });
}

// The sections where a changed setting keeps a section's released defaults: its own, and for
// SDR's tone mapper also SDR GT7's, so SDR never moves to GT7 with GT7's old settings.
[[nodiscard]] constexpr std::array<std::string_view, 2> ReleasedDefaultsHeldBy(std::string_view section) noexcept
{
    return {section, section == "SdrGlobalToneMapping" ? std::string_view{"SdrGT7"} : section};
}

}  // namespace fo4hdr
