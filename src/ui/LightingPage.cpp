// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.

#include "SettingsPages.hpp"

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

}  // namespace

void BuildLightingPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("pip-boy", "Pip-Boy", "monitor");
    AddLightingControl(page, PipBoyControl(page.Sdr()));
}

}  // namespace fo4hdr
