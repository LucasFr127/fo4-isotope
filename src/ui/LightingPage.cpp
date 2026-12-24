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
    LightingControl{{"light-effects-brightness", "Light Effects Brightness",
        "Brightness of neon, lasers, sparks, muzzle flashes and other effects that give light, with the glow "
        "around them. 100% is the game's own, and 0% still leaves them lit."},
        &LightingSettings::lightEffectsPercent,
        {0.0, kMaximumLightEffectsPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"neon-roundness", "Neon Roundness",
        "Shades neon tubes like lit glass, bright along the middle and deeper at the edges, instead of in one "
        "flat color. Their light as a whole stays the same."},
        &LightingSettings::neonRoundnessPercent, {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"light-contrast", "Light Contrast",
        "Makes bright light brighter and dim light dimmer, while surfaces keep their own color and "
        "contrast. Negative values even the light out."},
        &LightingSettings::lightContrastPercent,
        {kMinimumLightContrastPercent, kMaximumLightContrastPercent, "%+.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"highlight-strength", "Highlight Strength",
        "Strength of the shine on metal, wet ground and glossy paint. 100% is the game's own."},
        &LightingSettings::highlightStrengthPercent,
        {0.0, kMaximumHighlightStrengthPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    LightingControl{{"character-light", "Character Light",
        "Strength of the outline light the game adds to people and creatures, which can glow in the dark. "
        "100% is the game's own, 0% turns it off."},
        &LightingSettings::characterLightPercent,
        {0.0, kMaximumCharacterLightPercent, "%.0f%%", 1.0, Publish::whileDragging}}};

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
    messages[2] = CurrentSettingsFrame().view->lightEffectsStatus;
    messages[3] = CurrentSettingsFrame().view->characterLightStatus;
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
