// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.

#include "SettingsPages.hpp"

#include <array>

namespace fo4hdr {
namespace {

struct LightingControl
{
    FieldText text;
    double LightingSettings::* value;
    SliderRange range;
};

void AddLightingControl(SettingsPageBuilder& page, const LightingControl& control)
{
    (void)page.Number(control.text, control.range,
        [value = control.value](HdrSettings& settings) -> double& { return settings.lighting.*value; });
}

constexpr std::array kSceneLightControls{
    LightingControl{{"lamp-brightness", "Lamp Brightness",
        "Brightness of lamps, signs and screens themselves. The light they cast and the glow around them "
        "stay the same. 100% is the game's own."},
        &LightingSettings::lampBrightnessPercent,
        {0.0, kMaximumLampBrightnessPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"light-contrast", "Light Contrast",
        "Makes bright light brighter and dim light dimmer, while surfaces keep their own color and "
        "contrast. Negative values even the light out."},
        &LightingSettings::lightContrastPercent,
        {kMinimumLightContrastPercent, kMaximumLightContrastPercent, "%+.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"highlight-strength", "Highlight Strength",
        "Strength of the shine on metal, wet ground and glossy paint. 100% is the game's own."},
        &LightingSettings::highlightStrengthPercent,
        {0.0, kMaximumHighlightStrengthPercent, "%.0f%%", 1.0, Publish::whileDragging}}};

constexpr auto kPipBoyText = "Brightness of the Pip-Boy's screen. 100% is the game's own. The Pip-Boy inside power "
    "armor stays as it is.";
constexpr auto kSdrPipBoyText = "Dims the Pip-Boy's screen. 100% is the game's own, which SDR cannot exceed. The "
    "Pip-Boy inside power armor stays as it is.";

[[nodiscard]] LightingControl PipBoyControl(bool sdr) noexcept
{
    return {{"pip-boy-brightness", "Pip-Boy Brightness", sdr ? kSdrPipBoyText : kPipBoyText},
        &LightingSettings::pipBoyBrightnessPercent,
        {kMinimumPipBoyBrightnessPercent,
            sdr ? kMaximumSdrPipBoyBrightnessPercent : kMaximumPipBoyBrightnessPercent, "%.0f%%", 1.0,
            Publish::whileDragging}};
}

[[nodiscard]] StatusList Messages() noexcept
{
    auto messages = ColorSettingsMessages();
    messages[1] = CurrentSettingsFrame().view->sceneLightStatus;
    return messages;
}

}  // namespace

void BuildLightingPage(SettingsPageBuilder& page)
{
    page.Status(Messages);
    page.Group("scene-light", "Scene Light", "lightbulb");
    for (const auto& control : kSceneLightControls) AddLightingControl(page, control);
    page.Group("pip-boy", "Pip-Boy", "monitor");
    AddLightingControl(page, PipBoyControl(page.Sdr()));
}

}  // namespace fo4hdr
