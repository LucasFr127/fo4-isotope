// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <cstdio>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

// The three base curve workflows and their row ids' prefixes.
struct Workflow
{
    ProductionToneMapperAlgorithm algorithm;
    const char* key;
};

constexpr std::array<Workflow, 3> kWorkflows{{{ProductionToneMapperAlgorithm::kinematic, "kinematic"},
    {ProductionToneMapperAlgorithm::dynamic, "dynamic"},
    {ProductionToneMapperAlgorithm::cinematicDrt, "cinematic-drt"}}};

[[nodiscard]] bool IsCinematic(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return algorithm == ProductionToneMapperAlgorithm::cinematicDrt;
}

[[nodiscard]] bool Selected(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return Draft().productionAlgorithm == algorithm;
}

// One of a workflow's sliders. Every workflow runs per pixel, so each publishes while
// dragged.
struct BasecurveControl
{
    const char* suffix;
    const char* label;
    const char* description;
    double BasecurveParameters::* value;
    SliderRange range;
    // Which workflows show the row: Kinematic and Dynamic, and Cinematic DRT.
    bool fits;
    bool cinematic;
};

constexpr auto kHighlightHueSatFits =
    "Desaturates highlights and turns their hue, one way for positive values and the other for negative. "
    "0% leaves them unchanged.";
constexpr auto kHighlightHueSatCinematic =
    "How much color highlights keep: positive values keep more and negative values fade it sooner, both "
    "also turning their hue slightly. 0% leaves them unchanged.";

constexpr std::array<BasecurveControl, 8> kControls{{
    {"look-intensity", "Look Intensity", "Strength of the look. 0% removes it.",
        &BasecurveParameters::lookIntensityPercent, {0.0, 100.0, "%.0f%%"}, true, true},
    {"contrast", "Contrast",
        "Contrast of the curve about a bright highlight, so it also darkens or brightens middle gray. 0% keeps "
        "Cinematic DRT's own.",
        &BasecurveParameters::contrastPercent,
        {-kMaximumBasecurveContrastPercent, kMaximumBasecurveContrastPercent, "%+.0f%%"}, false, true},
    {"highlight-gain", "Highlight Gain", "Brightness of the image before the curve. 100% keeps Cinematic DRT's own.",
        &BasecurveParameters::highlightGainPercent,
        {kMinimumBasecurveHighlightGainPercent, kMaximumBasecurveHighlightGainPercent, "%.0f%%"}, false, true},
    {"saturation-balance", "Saturation Balance",
        "Moves saturation between shadows and highlights: positive values add it to shadows and take it from "
        "highlights. 0% leaves both unchanged.",
        &BasecurveParameters::saturationBalancePercent,
        {-kMaximumBasecurveSaturationBalancePercent, kMaximumBasecurveSaturationBalancePercent, "%+.0f%%"}, true,
        true},
    {"shadow-correction", "Shadow Correction",
        "Brightens or darkens shadows and mid-tones with a power on each color before the curve. 100% leaves "
        "them unchanged.",
        &BasecurveParameters::shadowCorrectionPercent,
        {kMinimumBasecurveShadowCorrectionPercent, kMaximumBasecurveShadowCorrectionPercent, "%.0f%%"}, true, false},
    {"highlight-hue-sat", "Highlight Hue/Sat", kHighlightHueSatFits, &BasecurveParameters::highlightHueSatPercent,
        {-kMaximumBasecurveHighlightHueSatPercent, kMaximumBasecurveHighlightHueSatPercent, "%+.0f%%"}, true, false},
    {"highlight-hue-sat", "Highlight Hue/Sat", kHighlightHueSatCinematic,
        &BasecurveParameters::highlightHueSatPercent,
        {-kMaximumBasecurveHighlightHueSatPercent, kMaximumBasecurveHighlightHueSatPercent, "%+.0f%%"}, false, true},
    {"highlight-roll-off", "Highlight Roll-off", nullptr, &BasecurveParameters::highlightRollOffPercent,
        {0.0, kMaximumBasecurveHighlightRollOffPercent, "%.0f%%"}, true, true},
}};

constexpr auto kRollOffFits = "Fades the brightest highlights toward gray of the same brightness. 0% turns it off.";
constexpr auto kRollOffCinematic = "Fades the brightest highlights to white. 0% turns it off.";

[[nodiscard]] std::array<char, 64> RowId(const Workflow& workflow, const char* suffix) noexcept
{
    std::array<char, 64> id{};
    std::snprintf(id.data(), id.size(), "%s-%s", workflow.key, suffix);
    return id;
}

// A workflow's row, shown while that workflow is selected; Look Intensity, as upstream's
// look opacity, only while a look other than Neutral is.
void AddRow(SettingsPageBuilder& page, const Workflow& workflow, const BasecurveControl& control)
{
    const auto algorithm = workflow.algorithm;
    const bool cinematic = IsCinematic(algorithm);
    if (cinematic ? !control.cinematic : !control.fits) return;
    auto range = control.range;
    range.publish = Publish::whileDragging;
    const auto* description =
        control.description != nullptr ? control.description : (cinematic ? kRollOffCinematic : kRollOffFits);
    const bool lookStrength = control.value == &BasecurveParameters::lookIntensityPercent;
    page.Number({RowId(workflow, control.suffix).data(), control.label, description}, range,
        [algorithm, value = control.value](HdrSettings& settings) -> double& {
            return BasecurveWorkflowParameters(settings.toneMapperParameters, algorithm).*value;
        }).isVisible = [algorithm, lookStrength] {
        return Selected(algorithm) &&
            (!lookStrength ||
                BasecurveWorkflowParameters(Draft().toneMapperParameters, algorithm).look != BasecurveLook::neutral);
    };
}

// HDR Headroom for Cinematic DRT's gain, HDR only, as flim's: it follows Peak
// Brightness while Auto HDR Headroom is on, and then shows the headroom in use.
void AddHeadroomRows(SettingsPageBuilder& page, const Workflow& workflow)
{
    const auto algorithm = workflow.algorithm;
    page.Toggle({RowId(workflow, "hdr-headroom-auto").data(), "Auto HDR Headroom",
        "Sets HDR Headroom to the display's own headroom, from Peak Brightness."},
        [algorithm](HdrSettings& settings) -> bool& {
            return BasecurveWorkflowParameters(settings.toneMapperParameters, algorithm).hdrHeadroomAuto;
        }).isVisible = [algorithm] { return Selected(algorithm); };
    auto& headroom = page.Number({RowId(workflow, "hdr-headroom").data(), "HDR Headroom",
        "Limit on how far highlights brighten over SDR. Past the display's own headroom, higher values dim "
        "the picture's white."},
        {.minimum = kMinimumBasecurveHdrHeadroomEv, .maximum = kMaximumBasecurveHdrHeadroomEv, .format = "%.1f EV",
            .publish = Publish::whileDragging, .step = 0.1},
        [algorithm](HdrSettings& settings) -> double& {
            return BasecurveWorkflowParameters(settings.toneMapperParameters, algorithm).hdrHeadroomEv;
        });
    headroom.isVisible = [algorithm] { return Selected(algorithm); };
    headroom.isEnabled = [algorithm] {
        return !BasecurveWorkflowParameters(Draft().toneMapperParameters, algorithm).hdrHeadroomAuto;
    };
    headroom.binding.get = [algorithm]() -> dmui::SettingValue {
        auto& draft = Draft();
        return CinematicHdrHeadroomEv(
            BasecurveWorkflowParameters(draft.toneMapperParameters, algorithm), draft.displayPeakNits);
    };
}

}  // namespace

void AddBasecurveLooks(SettingsPageBuilder& page)
{
    for (const auto& workflow : kWorkflows)
    {
        const auto algorithm = workflow.algorithm;
        page.Choice<BasecurveLook>({RowId(workflow, "look").data(), "Look",
            "Color look applied to the scene's colors before the curve."},
            [algorithm](HdrSettings& settings) -> BasecurveLook& {
                return BasecurveWorkflowParameters(settings.toneMapperParameters, algorithm).look;
            }, kBasecurveLooks).isVisible = [algorithm] { return Selected(algorithm); };
    }
}

void AddBasecurveSettings(SettingsPageBuilder& page)
{
    for (const auto& workflow : kWorkflows)
    {
        for (const auto& control : kControls) AddRow(page, workflow, control);
        if (IsCinematic(workflow.algorithm) && !page.Sdr()) AddHeadroomRows(page, workflow);
    }
}

}  // namespace fo4hdr
