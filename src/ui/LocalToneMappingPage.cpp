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
    bool darkensHighlights{};
};

// Highlight Exposure says that HDR's headroom scales it; SDR darkens highlights
// the same at every setting.
constexpr auto kHighlightExposureText = "Limit on how far highlights darken. Each frame uses only what its "
    "brightest areas need.";
constexpr auto kHdrHighlightExposureText = "Limit on how far highlights darken. Each frame uses only what its "
    "brightest areas need. A higher Peak Brightness darkens them less, and from 1000 nits not at all.";

[[nodiscard]] std::array<LocalToneMappingControl, 6> Controls(bool sdr) noexcept
{
    return {{
        {{"local-tone-mapping-shadow-exposure", "Shadow Exposure",
             "Limit on how far shadows brighten. Each frame uses only what its darkest areas need."},
            &LocalToneMappingSettings::shadowExposureEv,
            {0.0, kMaximumLocalToneMappingShadowExposureEv, "%.1f EV", 1.0, Publish::whileDragging}},
        {{"local-tone-mapping-shadow-threshold", "Shadow Threshold",
             "How much darker than Middle Gray an area must be before it brightens. Higher values leave "
             "soft shadows as they are."},
            &LocalToneMappingSettings::shadowThresholdEv,
            {0.0, kMaximumLocalToneMappingThresholdEv, "%.2f EV", 1.0, Publish::whileDragging}},
        {{"local-tone-mapping-highlight-exposure", "Highlight Exposure",
             sdr ? kHighlightExposureText : kHdrHighlightExposureText},
            &LocalToneMappingSettings::highlightExposureEv,
            {0.0, kMaximumLocalToneMappingHighlightExposureEv, "%.1f EV", 1.0, Publish::whileDragging}, true},
        {{"local-tone-mapping-highlight-threshold", "Highlight Threshold",
             "How much brighter than Middle Gray an area must be before it darkens. Higher values leave "
             "soft highlights as they are."},
            &LocalToneMappingSettings::highlightThresholdEv,
            {0.0, kMaximumLocalToneMappingThresholdEv, "%.2f EV", 1.0, Publish::whileDragging}, true},
        {{"local-tone-mapping-middle-gray", "Middle Gray",
             "Brightness that stays as it is. Darker areas brighten and brighter ones darken, so "
             "higher values brighten the picture."},
            &LocalToneMappingSettings::middleGrayEv,
            {kMinimumLocalToneMappingMiddleGrayEv, kMaximumLocalToneMappingMiddleGrayEv, "%+.1f EV", 1.0,
                Publish::whileDragging}},
        {{"local-tone-mapping-regional-contrast", "Regional Contrast",
             "How much contrast lamps and other small bright or dark areas keep against their "
             "surroundings. Higher values keep more and sharpen detail slightly, but darken the edges "
             "beside large bright areas such as windows."},
            &LocalToneMappingSettings::regionalContrastPercent, {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging}},
    }};
}

// While on, the switch shows why the stage could not run. Running needs no note, and the
// page's own note covers ENB.
[[nodiscard]] std::optional<dmui::FieldFeedback> EnabledFeedback()
{
    if (!LocalToneMappingEnabled()) return std::nullopt;
    const auto& status = CurrentSettingsFrame().view->localToneMappingStatus;
    if (status.text == nullptr || status.severity == StatusSeverity::info) return std::nullopt;
    return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
}

// HDR's highlight sliders while no highlight is darkened.
[[nodiscard]] std::optional<dmui::FieldFeedback> HighlightFeedback()
{
    static_assert(kLocalToneMappingHighlightEndNits == 1000.0);
    if (!LocalToneMappingEnabled() || DisplayPeakInUse() < kLocalToneMappingHighlightEndNits) return std::nullopt;
    return dmui::FieldFeedback{
        dmui::FieldFeedbackSeverity::kInfo,
        "With a Peak Brightness of 1000 nits or more, highlights are not darkened."};
}

}  // namespace

void BuildLocalToneMappingPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("master", "Master", "faders");
    auto& enabled = page.Toggle({"local-tone-mapping-enabled", "Enabled",
        "Compresses the scene's dynamic range area by area, before the tone mapper. Dark areas brighten "
        "and bright ones darken, while detail keeps its local contrast."},
        [](HdrSettings& settings) -> bool& { return settings.localToneMapping.enabled; });
    enabled.resolveFeedback = EnabledFeedback;
    for (const auto& control : Controls(page.Sdr()))
    {
        auto& row = page.Number(control.text, control.range,
            [value = control.value](HdrSettings& settings) -> double& { return settings.localToneMapping.*value; });
        row.isEnabled = LocalToneMappingEnabled;
        if (control.darkensHighlights && !page.Sdr()) row.resolveFeedback = HighlightFeedback;
    }
    // Rows disabled while the stage is off skip the host's Reset all, so reset them here.
    page.AlsoOnReset([defaults = page.Defaults().localToneMapping] { Draft().localToneMapping = defaults; });
}

}  // namespace fo4hdr
