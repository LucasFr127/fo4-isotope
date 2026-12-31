// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsPages.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

constexpr auto kMethodDescription =
    "Color handling used in place of the tone mapper's own. The methods take only how the tone "
    "mapper renders gray and set each color's hue and saturation themselves.";

struct MethodEntry
{
    ChoiceEntry<ColorProcessingMethod> choice;
    const char* description;
    // In SDR, where the peak is SDR white; null keeps the description.
    const char* sdrDescription{};
};

// The default first, then the methods in alphabetical order.
constexpr std::array<MethodEntry, kColorProcessingMethodCount> kMethods{{
    {{ColorProcessingMethod::toneMapper, "tone-mapper", "Tone Mapper"},
        "The selected tone mapper's own color handling, unchanged."},
    {{ColorProcessingMethod::evils, "evils", "EVILS"},
        "Troy Sobotka's Exposure Value Invariant Luminance Scaling, as in Google's Filament, made to "
        "avoid hue skews. It tone maps luminance at fixed channel ratios, adding as white what a "
        "color cannot carry."},
    {{ColorProcessingMethod::lpm, "lpm", "LPM"},
        "AMD FidelityFX's Luma Preserving Mapper, made for HDR and wide-gamut games. It tone maps "
        "luminance, and its crosstalk whitens too-bright reds through orange and yellow."},
    {{ColorProcessingMethod::maxRgb, "maxrgb", "MaxRGB"},
        "ITU-R BT.2408's tone mapping by each color's largest channel, which keeps bright colored "
        "lights in gamut. Timothy Lottes' crosstalk fades colors to white near the peak, brighter "
        "channels first.",
        "ITU-R BT.2408's tone mapping by each color's largest channel, which keeps bright colored "
        "lights in gamut. Timothy Lottes' crosstalk fades colors to white near SDR white, brighter "
        "channels first."}}};

constexpr auto kMethodChoices = [] {
    std::array<ChoiceEntry<ColorProcessingMethod>, kColorProcessingMethodCount> choices{};
    for (std::size_t index = 0; index < kMethods.size(); ++index) choices[index] = kMethods[index].choice;
    return choices;
}();

[[nodiscard]] const MethodEntry& Method(ColorProcessingMethod method) noexcept
{
    const auto found = std::ranges::find(kMethods, method, [](const MethodEntry& entry) { return entry.choice.value; });
    return found == kMethods.end() ? kMethods.front() : *found;
}

[[nodiscard]] const char* Description(const MethodEntry& method, bool sdr) noexcept
{
    return sdr && method.sdrDescription != nullptr ? method.sdrDescription : method.description;
}

// SDR's Vanilla keeps the game's own curve, which Color Processing cannot change.
[[nodiscard]] bool OperatorSelected() noexcept
{
    return Draft().productionAlgorithm != ProductionToneMapperAlgorithm::native;
}

[[nodiscard]] bool Selected(ColorProcessingMethod method) noexcept
{
    return OperatorSelected() && Draft().colorProcessing.method == method;
}

// The rows change only constants, so they publish while dragged.
[[nodiscard]] constexpr SliderRange Percent() noexcept
{
    return {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging};
}

struct CrosstalkRow
{
    FieldText text;
    double ColorProcessingSettings::* value;
};

constexpr std::array<CrosstalkRow, 3> kCrosstalkRows{{
    {{"crosstalk-red", "Crosstalk Red",
         "Red's share of the white added to too-bright colors. Below Crosstalk Green, blues turn "
         "cyan on the way to white."},
        &ColorProcessingSettings::crosstalkRed},
    {{"crosstalk-green", "Crosstalk Green",
         "Green's share of the white added to too-bright colors. Below Crosstalk Red, blues turn "
         "purple on the way to white."},
        &ColorProcessingSettings::crosstalkGreen},
    {{"crosstalk-blue", "Crosstalk Blue",
         "Blue's share of the white added to too-bright colors. Below the other two, reds and "
         "greens turn yellow on the way to white."},
        &ColorProcessingSettings::crosstalkBlue}}};

struct AmountRow
{
    ColorProcessingMethod method;
    const char* id;
};

constexpr std::array<AmountRow, 3> kAmountRows{{
    {ColorProcessingMethod::evils, "evils-amount"},
    {ColorProcessingMethod::lpm, "lpm-amount"},
    {ColorProcessingMethod::maxRgb, "maxrgb-amount"}}};

[[nodiscard]] StatusList ColorProcessingMessages() noexcept
{
    auto messages = ColorSettingsMessages();
    if (!OperatorSelected())
        messages.back() = {"Color Processing has no effect while Global Tone Mapping's Method is Vanilla.",
            StatusSeverity::info};
    return messages;
}

// Each method's own Amount, shown while it is selected.
void AddAmountRows(SettingsPageBuilder& page)
{
    for (const auto& row : kAmountRows)
        page.Number({row.id, "Amount", "Strength of the method. 0% keeps the tone mapper's own color."}, Percent(),
            [field = ColorProcessingAmountField(row.method)](HdrSettings& settings) -> double& {
                return settings.colorProcessing.*field;
            })
            .isVisible = [method = row.method] { return Selected(method); };
}

// MaxRGB's Path to White and Cross Saturation.
void AddMaxRgbRows(SettingsPageBuilder& page)
{
    const auto maxRgb = [] { return Selected(ColorProcessingMethod::maxRgb); };
    page.Number({"path-to-white", "Path to White", "How early bright colors fade to white. 0% never fades them."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorProcessing.pathToWhitePercent; })
        .isVisible = maxRgb;
    page.Number({"cross-saturation", "Cross Saturation",
        "Saturation kept on the path to white, by raising each color's brighter channels first. "
        "1 fades straight to white."},
        {kMinimumCrossSaturation, kMaximumCrossSaturation, "%.1f", 1.0, Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.colorProcessing.crossSaturation; })
        .isVisible = maxRgb;
}

// LPM's crosstalk, one row per channel.
void AddLpmRows(SettingsPageBuilder& page)
{
    for (const auto& row : kCrosstalkRows)
        page.Number(row.text, {kMinimumLpmCrosstalk, 1.0, "%.3f", 1.0, Publish::whileDragging, 0.0, true},
            [value = row.value](HdrSettings& settings) -> double& { return settings.colorProcessing.*value; })
            .isVisible = [] { return Selected(ColorProcessingMethod::lpm); };
}

// HDR only, with every method; Hosted Presentation leaves it off.
void AddGamutExpansionRow(SettingsPageBuilder& page)
{
    auto& row = page.Number({"gamut-expansion", "Gamut Expansion",
                                "Moves saturated colors toward the wider P3 gamut, keeping their hue and "
                                "brightness. 0% keeps the tone mapper's colors."},
        Percent(), [](HdrSettings& settings) -> double& { return settings.colorProcessing.gamutExpansionPercent; });
    row.isEnabled = [] { return !CurrentSettingsFrame().view->hostedHdr; };
    row.noteNow = []() -> std::optional<RowNote> {
        if (!CurrentSettingsFrame().view->hostedHdr) return std::nullopt;
        return InfoNote("Hosted Presentation keeps the tone mapper's colors.", HostedPresentationLink());
    };
}

// The method's own group, such as "MaxRGB Settings"; Tone Mapper shows no row in it, so it hides.
void LabelMethodSettings(SettingsPage& page)
{
    std::array<char, 64> label{};
    std::snprintf(label.data(), label.size(), "%s Settings", Method(Draft().colorProcessing.method).choice.label);
    for (auto& group : page.groups)
        if (group.id == "method-settings" && group.label != label.data()) group.label = label.data();
}

}  // namespace

std::optional<RowNote> ColorProcessingNote()
{
    const auto& processing = Draft().colorProcessing;
    if (!OperatorSelected() || !ColorProcessingActive(processing)) return std::nullopt;
    std::array<char, 128> text{};
    std::snprintf(text.data(), text.size(),
        "Color Processing replaces the tone mapper's color handling with %s at %.0f%%.",
        Method(processing.method).choice.label, ColorProcessingAmountPercent(processing));
    return InfoNote(text.data(), SettingLink{"color-processing", "color-processing-method", "Color Processing"});
}

void BuildColorProcessingPage(SettingsPageBuilder& page)
{
    page.Status(ColorProcessingMessages);
    page.StatusLink([]() -> std::optional<SettingLink> {
        if (OperatorSelected()) return std::nullopt;
        return SettingLink{"global-tone-mapping", "method", "Method"};
    });
    page.Group("master", "Master", "faders");
    const std::span<const ChoiceEntry<ColorProcessingMethod>> entries{kMethodChoices};
    auto& method = page.Choice<ColorProcessingMethod>({"color-processing-method", "Method", kMethodDescription},
        [](HdrSettings& settings) -> ColorProcessingMethod& { return settings.colorProcessing.method; }, entries);
    method.isVisible = OperatorSelected;
    auto& options = std::get<ChoiceControl>(method.control).options;
    for (std::size_t index = 0; index < options.size(); ++index)
        options[index].description = Description(kMethods[index], page.Sdr());
    method.descriptionNow =
        [dots = IconText(kDotsIcon), sdr = page.Sdr()] {
            return std::string{kMethodDescription} + "\n" + dots.data() + "\n" +
                Description(Method(Draft().colorProcessing.method), sdr);
        };
    if (!page.Sdr()) AddGamutExpansionRow(page);
    page.Group("method-settings", "Settings", "sliders-horizontal");
    page.BeforeEachDraw(LabelMethodSettings);
    AddAmountRows(page);
    AddMaxRgbRows(page);
    AddLpmRows(page);
}

}  // namespace fo4hdr
