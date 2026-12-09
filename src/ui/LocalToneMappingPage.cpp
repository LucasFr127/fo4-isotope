// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.

#include "SettingsPages.hpp"
#include "SettingsStatus.hpp"
#include <array>
#include <optional>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }
[[nodiscard]] bool LocalToneMappingEnabled() noexcept { return Draft().localToneMapping.enabled; }

struct LocalToneMappingControl
{
    FieldText text;
    double LocalToneMappingSettings::* value;
    SliderRange range;
};

constexpr std::array kControls{
    LocalToneMappingControl{{"local-tone-mapping-strength", "Strength",
        "How much of the fused exposure applies. 0% leaves the image unchanged."},
        &LocalToneMappingSettings::strengthPercent,
        {0.0, kMaximumLocalToneMappingStrengthPercent, "%.0f%%", 1.0, Publish::whileDragging}},
    LocalToneMappingControl{{"local-tone-mapping-shadow-exposure", "Shadow Exposure",
        "The most the exposure for dark areas brightens. Each frame uses only what its darkest "
        "areas need. Higher values lift deep shadows more."},
        &LocalToneMappingSettings::shadowExposureEv,
        {0.0, kMaximumLocalToneMappingShadowExposureEv, "%.1f EV", 1.0, Publish::whileDragging}},
    LocalToneMappingControl{{"local-tone-mapping-highlight-exposure", "Highlight Exposure",
        "The most the exposure for bright areas darkens. Each frame uses only what its brightest "
        "areas need. Higher values pull very bright areas further down."},
        &LocalToneMappingSettings::highlightExposureEv,
        {0.0, kMaximumLocalToneMappingHighlightExposureEv, "%.1f EV", 1.0, Publish::whileDragging}}};

// While on, the switch shows whether the stage reaches the scene.
[[nodiscard]] std::optional<dmui::FieldFeedback> EnabledFeedback()
{
    if (!LocalToneMappingEnabled()) return std::nullopt;
    const auto& view = *CurrentSettingsFrame().view;
    if (view.enbDetected)
        return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kWarning, "Has no effect while ENB is loaded."};
    const auto& status = view.localToneMappingStatus;
    if (status.text == nullptr) return std::nullopt;
    return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
}

}  // namespace

void BuildLocalToneMappingPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("master", "Master", "faders");
    auto& enabled = page.Toggle({"local-tone-mapping-enabled", "Enabled",
        "Lifts dark areas and pulls bright ones down, each by its own amount, before the tone "
        "mapper. It blends a brighter and a darker exposure of the scene where each looks best."},
        [](HdrSettings& settings) -> bool& { return settings.localToneMapping.enabled; });
    enabled.resolveFeedback = EnabledFeedback;
    for (const auto& control : kControls)
        page.Number(control.text, control.range,
            [value = control.value](HdrSettings& settings) -> double& {
                return settings.localToneMapping.*value;
            }).isEnabled = LocalToneMappingEnabled;
    // Rows disabled while the stage is off skip the host's Reset all, so reset them here.
    page.AlsoOnReset([defaults = page.Defaults().localToneMapping] { Draft().localToneMapping = defaults; });
}

}  // namespace fo4hdr
