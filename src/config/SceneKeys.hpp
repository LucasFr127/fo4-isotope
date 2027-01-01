// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The settings a scene can change, as the INI schema in PluginConfiguration.cpp orders them.
#pragma once

#include "FO4Isotope/config/SceneSettings.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fo4hdr {

// How a setting moves between day and night.
enum class SceneFade : std::uint8_t
{
    even,
    // Evenly in mired, as Temperature's slider moves.
    mired,
    // A tint's hue and strength fade together, as the color they make, and with its brightness by how much Amount
    // shows of either.
    tint,
    // A Tone Curve, whose mix with the night's is worked out where the shaders' values are.
    curve,
    // Night leaves it alone: a switch would jump in the middle of dusk, and each step of the grain's size or
    // color would rebuild its texture.
    fixed
};

[[nodiscard]] std::size_t SceneSettingCount() noexcept;
[[nodiscard]] SceneFade SceneSettingFade(std::size_t setting) noexcept;
[[nodiscard]] SceneValue SceneValueOf(const HdrSettings& settings, std::size_t setting) noexcept;
void SetSceneValue(HdrSettings& settings, const SceneValue& value) noexcept;

// Its key in a scene's section, where Per Hue's own names would say too little.
[[nodiscard]] const std::string& SceneSettingName(std::size_t setting);

struct SceneSettingRead
{
    // None for text that is no value.
    std::optional<SceneValue> value;
    // It was past the range's end.
    bool clamped{};
};
// A Tone Curve ends at white in SDR and at the display's peak in HDR.
[[nodiscard]] SceneSettingRead ReadSceneSetting(std::size_t setting, std::string_view text, bool sdr);
[[nodiscard]] std::string FormatSceneSetting(const SceneValue& value);

}  // namespace fo4hdr
