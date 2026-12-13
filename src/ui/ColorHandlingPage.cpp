// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

constexpr auto kMethodDescription = "How tone-mapped colors keep their saturation and hue.";

struct MethodEntry
{
    ChoiceEntry<ColorHandlingMethod> choice;
    const char* description;
    // In SDR, where the peak is SDR white; null keeps the description.
    const char* sdrDescription{};
};

// The default first, then the methods in alphabetical order.
constexpr std::array<MethodEntry, kColorHandlingMethodCount> kMethods{{
    {{ColorHandlingMethod::toneMapper, "tone-mapper", "Tone Mapper"},
        "Tone Mapper keeps the color handling of the selected tone mapper."},
    {{ColorHandlingMethod::evils, "evils", "EVILS"},
        "EVILS, Troy Sobotka's method as Google's Filament implements it, keeps each color's "
        "brightness and fades too-bright colors straight to white."},
    {{ColorHandlingMethod::lpm, "lpm", "LPM"},
        "LPM, AMD FidelityFX's Luma Preserving Mapper, keeps each color's brightness and turns "
        "too-bright reds white through orange and yellow."},
    {{ColorHandlingMethod::maxRgb, "maxrgb", "MaxRGB"},
        "MaxRGB, the maxRGB method of ITU-R BT.2408, tone maps each color by its largest channel "
        "and keeps bright colors saturated until near the peak.",
        "MaxRGB, the maxRGB method of ITU-R BT.2408, tone maps each color by its largest channel "
        "and keeps bright colors saturated until near SDR white."}}};

constexpr auto kMethodChoices = [] {
    std::array<ChoiceEntry<ColorHandlingMethod>, kColorHandlingMethodCount> choices{};
    for (std::size_t index = 0; index < kMethods.size(); ++index) choices[index] = kMethods[index].choice;
    return choices;
}();

[[nodiscard]] const MethodEntry& Method(ColorHandlingMethod method) noexcept
{
    const auto found = std::ranges::find(kMethods, method, [](const MethodEntry& entry) { return entry.choice.value; });
    return found == kMethods.end() ? kMethods.front() : *found;
}

// SDR's Vanilla keeps the game's own curve, which Color Handling cannot change.
[[nodiscard]] bool OperatorSelected() noexcept
{
    return Draft().productionAlgorithm != ProductionToneMapperAlgorithm::native;
}

[[nodiscard]] bool MethodSelected() noexcept
{
    return OperatorSelected() && Draft().colorHandling.method != ColorHandlingMethod::toneMapper;
}

[[nodiscard]] bool Selected(ColorHandlingMethod method) noexcept
{
    return OperatorSelected() && Draft().colorHandling.method == method;
}

// The rows change only constants, so they publish while dragged.
[[nodiscard]] constexpr SliderRange Percent() noexcept
{
    return {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging};
}

struct CrosstalkRow
{
    FieldText text;
    double ColorHandlingSettings::* value;
};

constexpr std::array<CrosstalkRow, 3> kCrosstalkRows{{
    {{"crosstalk-red", "Crosstalk Red",
         "Red's share of the white added to too-bright colors. Below Crosstalk Green, blues turn "
         "cyan on the way to white."},
        &ColorHandlingSettings::crosstalkRed},
    {{"crosstalk-green", "Crosstalk Green",
         "Green's share of the white added to too-bright colors. Below Crosstalk Red, blues turn "
         "purple on the way to white."},
        &ColorHandlingSettings::crosstalkGreen},
    {{"crosstalk-blue", "Crosstalk Blue",
         "Blue's share of the white added to too-bright colors. Below the other two, reds and "
         "greens turn yellow on the way to white."},
        &ColorHandlingSettings::crosstalkBlue}}};

[[nodiscard]] StatusList ColorHandlingMessages() noexcept
{
    auto messages = ColorSettingsMessages();
    if (!OperatorSelected())
        messages.back() = {"Color Handling has no effect while Global Tone Mapping's Method is Vanilla.",
            StatusSeverity::info};
    return messages;
}

// MaxRGB's Path to White and Cross Saturation.
void AddMaxRgbRows(SettingsPageBuilder& page)
{
    const auto maxRgb = [] { return Selected(ColorHandlingMethod::maxRgb); };
    page.Number({"path-to-white", "Path to White", "How early bright colors fade to white. 0% never fades them."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorHandling.pathToWhitePercent; })
        .isVisible = maxRgb;
    page.Number({"cross-saturation", "Cross Saturation",
        "Saturation kept on the path to white, by raising each color's brighter channels first. "
        "1 fades straight to white."},
        {kMinimumCrossSaturation, kMaximumCrossSaturation, "%.1f", 1.0, Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.colorHandling.crossSaturation; })
        .isVisible = maxRgb;
}

// LPM's crosstalk, one row per channel.
void AddLpmRows(SettingsPageBuilder& page)
{
    for (const auto& row : kCrosstalkRows)
        page.Number(row.text, {kMinimumLpmCrosstalk, 1.0, "%.3f", 1.0, Publish::whileDragging},
            [value = row.value](HdrSettings& settings) -> double& { return settings.colorHandling.*value; })
            .isVisible = [] { return Selected(ColorHandlingMethod::lpm); };
}

// The method's own group, such as "MaxRGB Settings"; Tone Mapper shows no row in it, so it hides.
void LabelMethodSettings(dmui::SettingsPage& page)
{
    std::array<char, 64> label{};
    std::snprintf(label.data(), label.size(), "%s Settings", Method(Draft().colorHandling.method).choice.label);
    for (auto& group : page.groups)
        if (group.id == "method-settings" && group.label != label.data()) group.label = label.data();
}

}  // namespace

std::optional<dmui::FieldFeedback> ColorHandlingFeedback()
{
    const auto& processing = Draft().colorHandling;
    if (!OperatorSelected() || !ColorHandlingActive(processing)) return std::nullopt;
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), "Color Handling uses %s at %.0f%%.", Method(processing.method).choice.label,
        processing.amountPercent);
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
        [dots = IconText(DearModdingUI::FindPhosphorSlugGlyphOrZero("dots-three-outline")), sdr = page.Sdr()] {
            const auto& selected = Method(Draft().colorHandling.method);
            const auto* description = sdr && selected.sdrDescription ? selected.sdrDescription : selected.description;
            return std::string{kMethodDescription} + "\n" + dots.data() + "\n" + description;
        };
    page.Group("method-settings", "Settings", "sliders-horizontal");
    page.BeforeEachDraw(LabelMethodSettings);
    page.Number({"color-handling-amount", "Amount", "Strength of the method. 0% keeps the tone mapper's own color."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorHandling.amountPercent; })
        .isVisible = MethodSelected;
    AddMaxRgbRows(page);
    AddLpmRows(page);
}

}  // namespace fo4hdr
