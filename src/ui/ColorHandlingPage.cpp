// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <cstdio>
#include <span>
#include <string>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

constexpr auto kMethodDescription = "How the tone mapper treats color.";

struct MethodEntry
{
    ChoiceEntry<ColorHandlingMethod> choice;
    const char* description;
};

constexpr std::array<MethodEntry, kColorHandlingMethodCount> kMethods{{
    {{ColorHandlingMethod::toneMapper, "tone-mapper", "Tone Mapper"},
        "The tone mapper's own color handling; Color Handling does nothing."},
    {{ColorHandlingMethod::maxRgb, "maxrgb", "MaxRGB"},
        "Tone maps each color by its largest channel (ITU-R BT.2408 maxRGB), so bright colors stay "
        "saturated and never pass the peak; Path to White fades them toward white (Lottes)."},
    {{ColorHandlingMethod::evils, "evils", "EVILS"},
        "Exposure Value Invariant Luminance Scaling (Troy Sobotka, as in Filament): keeps each "
        "color's brightness and adds white only when the display can't show the color."},
    {{ColorHandlingMethod::lpm, "lpm", "LPM"},
        "AMD's Luma Preserving Mapper: keeps brightness like EVILS, but over-bright colors turn "
        "white through warmer tones."}}};

constexpr auto kMethodChoices = [] {
    std::array<ChoiceEntry<ColorHandlingMethod>, kColorHandlingMethodCount> choices{};
    for (std::size_t index = 0; index < kMethods.size(); ++index) choices[index] = kMethods[index].choice;
    return choices;
}();

// SDR's Vanilla keeps the game's own curve, which Color Handling cannot change.
[[nodiscard]] bool OperatorSelected() noexcept
{
    return Draft().productionAlgorithm != ProductionToneMapperAlgorithm::native;
}

[[nodiscard]] bool MethodSelected() noexcept
{
    return OperatorSelected() && Draft().colorHandling.method != ColorHandlingMethod::toneMapper;
}

// Amount and Path to White change only constants, so they publish while dragged.
[[nodiscard]] constexpr SliderRange Percent() noexcept
{
    return {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging};
}

[[nodiscard]] StatusList ColorHandlingMessages() noexcept
{
    auto messages = ColorSettingsMessages();
    if (!OperatorSelected())
        messages.back() = {"Color Handling has no effect while Global Tone Mapping's Method is Vanilla.",
            StatusSeverity::info};
    return messages;
}

}  // namespace

std::optional<dmui::FieldFeedback> ColorHandlingFeedback()
{
    const auto& processing = Draft().colorHandling;
    if (!OperatorSelected() || !ColorHandlingActive(processing)) return std::nullopt;
    const auto index = static_cast<std::size_t>(processing.method);
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), "Color Handling uses %s at %.0f%%.",
        index < kMethods.size() ? kMethods[index].choice.label : "", processing.amountPercent);
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo, text.data()};
}

void BuildColorHandlingPage(SettingsPageBuilder& page)
{
    page.Status(ColorHandlingMessages);
    page.Group("master", "Master", "faders");
    const std::span<const ChoiceEntry<ColorHandlingMethod>> entries{kMethodChoices};
    auto& method = page.Choice<ColorHandlingMethod>({"color-handling-method", "Method", kMethodDescription},
        [](HdrSettings& settings) -> ColorHandlingMethod& { return settings.colorHandling.method; }, entries);
    method.isVisible = OperatorSelected;
    method.resolveDescription =
        [dots = IconText(DearModdingUI::FindPhosphorSlugGlyphOrZero("dots-three-outline"))] {
            const auto selected = static_cast<std::size_t>(Draft().colorHandling.method);
            const auto* description = selected < kMethods.size() ? kMethods[selected].description : "";
            return std::string{kMethodDescription} + "\n" + dots.data() + "\n" + description;
        };
    page.Number({"color-handling-amount", "Amount",
        "How much the method replaces the tone mapper's own color. Lower keeps more of its "
        "shadow and mid-tone saturation."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorHandling.amountPercent; })
        .isVisible = MethodSelected;
    page.Number({"path-to-white", "Path to White",
        "How early very bright colors fade to white (Lottes' crosstalk). 0% never fades."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorHandling.pathToWhitePercent; })
        .isVisible = [] { return MethodSelected() && Draft().colorHandling.method == ColorHandlingMethod::maxRgb; };
    // Hidden rows skip the host's Reset all, so reset them here.
    page.AlsoOnReset([defaults = page.Defaults().colorHandling] { Draft().colorHandling = defaults; });
}

}  // namespace fo4hdr
