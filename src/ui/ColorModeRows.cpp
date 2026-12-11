// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <span>
#include <string>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

constexpr auto kColorModeDescription = "How the tone mapper handles color.";

struct ColorModeEntry
{
    ChoiceEntry<ColorMode> choice;
    const char* description;
};

constexpr std::array<ColorModeEntry, kColorModeCount> kColorModes{{
    {{ColorMode::toneMapper, "tone-mapper", "Tone Mapper"},
        "The tone mapper's own color handling; Color Mode does nothing."},
    {{ColorMode::maxRgb, "maxrgb", "MaxRGB"},
        "Tone maps each color by its largest channel (ITU-R BT.2408 maxRGB), so bright colors stay "
        "saturated and never pass the peak; Path to White fades them toward white (Lottes)."},
    {{ColorMode::evils, "evils", "EVILS"},
        "Exposure Value Invariant Luminance Scaling (Troy Sobotka, as in Filament): keeps each "
        "color's brightness and adds white only when the display can't show the color."},
    {{ColorMode::lpm, "lpm", "LPM"},
        "AMD's Luma Preserving Mapper: keeps brightness like EVILS, but over-bright colors turn "
        "white through warmer tones."}}};

constexpr auto kColorModeChoices = [] {
    std::array<ChoiceEntry<ColorMode>, kColorModeCount> choices{};
    for (std::size_t index = 0; index < kColorModes.size(); ++index) choices[index] = kColorModes[index].choice;
    return choices;
}();

// SDR's Vanilla keeps the game's own curve, which has no color mode.
[[nodiscard]] bool OperatorSelected() noexcept
{
    return Draft().productionAlgorithm != ProductionToneMapperAlgorithm::native;
}

[[nodiscard]] bool ModeSelected() noexcept
{
    return OperatorSelected() && Draft().colorMode.mode != ColorMode::toneMapper;
}

// Amount and Path to White change only constants, so they publish while dragged.
[[nodiscard]] constexpr SliderRange Percent() noexcept
{
    return {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging};
}

}  // namespace

void AddColorMode(SettingsPageBuilder& page)
{
    const std::span<const ChoiceEntry<ColorMode>> entries{kColorModeChoices};
    auto& mode = page.Choice<ColorMode>({"color-mode", "Color Mode", kColorModeDescription},
        [](HdrSettings& settings) -> ColorMode& { return settings.colorMode.mode; }, entries);
    mode.isVisible = OperatorSelected;
    mode.resolveDescription =
        [dots = IconText(DearModdingUI::FindPhosphorSlugGlyphOrZero("dots-three-outline"))] {
            const auto selected = static_cast<std::size_t>(Draft().colorMode.mode);
            const auto* description = selected < kColorModes.size() ? kColorModes[selected].description : "";
            return std::string{kColorModeDescription} + "\n" + dots.data() + "\n" + description;
        };
    page.Number({"color-mode-amount", "Amount",
        "How much the color mode replaces the tone mapper's own color. Lower keeps more of its "
        "shadow and mid-tone saturation."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorMode.amountPercent; })
        .isVisible = ModeSelected;
    page.Number({"path-to-white", "Path to White",
        "How early very bright colors fade to white (Lottes' crosstalk). 0% never fades."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorMode.pathToWhitePercent; })
        .isVisible = [] { return ModeSelected() && Draft().colorMode.mode == ColorMode::maxRgb; };
}

}  // namespace fo4hdr
