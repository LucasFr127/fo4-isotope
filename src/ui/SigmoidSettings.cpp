// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <cstdio>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

[[nodiscard]] SigmoidParameters& LookSettings(HdrSettings& settings, SigmoidLook look) noexcept
{
    return SigmoidLookParameters(settings.toneMapperParameters, look);
}

// One of sigmoid's sliders. Each changes only shader constants, so it publishes while
// dragged.
struct SigmoidControl
{
    const char* suffix;
    const char* label;
    const char* description;
    double& (*value)(SigmoidParameters&) noexcept;
    SliderRange range;
    // Greys the row out under RGB Ratio, which ignores it.
    bool perChannelOnly{};
};

constexpr SliderRange kAttenuationRange{
    0.0, kMaximumSigmoidAttenuationPercent, "%.1f%%", 1.0, Publish::whileDragging};
constexpr SliderRange kRotationRange{
    -kMaximumSigmoidRotationDegrees, kMaximumSigmoidRotationDegrees, "%+.1f deg", 1.0, Publish::whileDragging};

constexpr std::array<SigmoidControl, 11> kSigmoidControls{{
    {"contrast", "Curve Contrast", "Slope of the curve around middle gray.",
        [](SigmoidParameters& p) noexcept -> double& { return p.contrast; },
        {kMinimumSigmoidContrast, kMaximumSigmoidContrast, "%.2f", 1.0, Publish::whileDragging}},
    {"skew", "Skew",
        "Moves contrast between shadows and highlights: negative values add it to the shadows, positive values to "
        "the highlights.",
        [](SigmoidParameters& p) noexcept -> double& { return p.skew; },
        {-kMaximumSigmoidSkew, kMaximumSigmoidSkew, "%.2f", 1.0, Publish::whileDragging}},
    {"preserve-hue", "Preserve Hue", "How much of each color's hue the per-channel curve keeps. Per Channel only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.preserveHuePercent; },
        {0.0, kMaximumSigmoidPreserveHuePercent, "%.0f%%", 1.0, Publish::whileDragging}, true},
    {"target-black", "Target Black", "Brightness of black, as a share of white.",
        [](SigmoidParameters& p) noexcept -> double& { return p.targetBlack; },
        {0.0, kMaximumSigmoidTargetBlack, "%.4f%%", 0.01, Publish::whileDragging}},
    {"red-attenuation", "Red Attenuation",
        "Pulls the red primary toward white before the curve, so bright reds fade to white sooner. Per Channel only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.attenuationPercent[0]; }, kAttenuationRange, true},
    {"green-attenuation", "Green Attenuation",
        "Pulls the green primary toward white before the curve, so bright greens fade to white sooner. Per Channel "
        "only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.attenuationPercent[1]; }, kAttenuationRange, true},
    {"blue-attenuation", "Blue Attenuation",
        "Pulls the blue primary toward white before the curve, so bright blues fade to white sooner. Per Channel only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.attenuationPercent[2]; }, kAttenuationRange, true},
    {"red-rotation", "Red Rotation",
        "Turns the red primary's hue before the curve, so bright reds shift hue as they near white. Per Channel only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.rotationDegrees[0]; }, kRotationRange, true},
    {"green-rotation", "Green Rotation",
        "Turns the green primary's hue before the curve, so bright greens shift hue as they near white. Per Channel "
        "only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.rotationDegrees[1]; }, kRotationRange, true},
    {"blue-rotation", "Blue Rotation",
        "Turns the blue primary's hue before the curve, so bright blues shift hue as they near white. Per Channel "
        "only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.rotationDegrees[2]; }, kRotationRange, true},
    {"recover-purity", "Recover Purity",
        "Restores, after the curve, the saturation the attenuations removed. Per Channel only.",
        [](SigmoidParameters& p) noexcept -> double& { return p.recoverPurityPercent; },
        {0.0, kMaximumSigmoidRecoverPurityPercent, "%.0f%%", 1.0, Publish::whileDragging}, true},
}};

// sigmoid's Channel Mode, upstream's color processing, Per Channel first.
constexpr std::array<ChoiceEntry<SigmoidChannelMode>, kSigmoidChannelModeCount> kSigmoidChannelMode{{
    {SigmoidChannelMode::perChannel, "per-channel", "Per Channel"},
    {SigmoidChannelMode::rgbRatio, "rgb-ratio", "RGB Ratio"}}};

// One look's rows, shown while sigmoid and that look are selected. Standard's ids
// keep the plain "sigmoid-" prefix; the others add their look's key.
void AddLookRows(SettingsPageBuilder& page, const ChoiceEntry<SigmoidLook>& entry)
{
    const auto look = entry.value;
    std::array<char, 64> id{};
    const auto rowId = [&id, &entry, look](const char* suffix) {
        if (look == SigmoidLook::standard)
            std::snprintf(id.data(), id.size(), "sigmoid-%s", suffix);
        else
            std::snprintf(id.data(), id.size(), "sigmoid-%s-%s", entry.key, suffix);
        return id.data();
    };
    const auto visible = [look] {
        const auto& draft = Draft();
        return draft.productionAlgorithm == ProductionToneMapperAlgorithm::sigmoid &&
            draft.toneMapperParameters.sigmoidLook == look;
    };
    page.Choice<SigmoidChannelMode>({rowId("channel-mode"), "Channel Mode",
        "How the curve treats each color. Per Channel shapes each channel, then restores hue; RGB Ratio "
        "shapes their mean and keeps their ratios."},
        [look](HdrSettings& settings) -> SigmoidChannelMode& {
            return LookSettings(settings, look).channelMode;
        },
        kSigmoidChannelMode).isVisible = visible;
    for (const auto& control : kSigmoidControls)
    {
        auto& setting = page.Number({rowId(control.suffix), control.label, control.description}, control.range,
            [look, value = control.value](HdrSettings& settings) -> double& {
                return value(LookSettings(settings, look));
            });
        setting.isVisible = visible;
        if (control.perChannelOnly)
            setting.isEnabled = [look] {
                return LookSettings(Draft(), look).channelMode == SigmoidChannelMode::perChannel;
            };
    }
}

}  // namespace

void AddSigmoidSettings(SettingsPageBuilder& page)
{
    for (const auto& entry : kSigmoidLooks) AddLookRows(page, entry);
}

}  // namespace fo4hdr
