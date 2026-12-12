// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace fo4hdr {
namespace {

using enum ProductionToneMapperAlgorithm;

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }

[[nodiscard]] BasecurveParameters& BaseCurve(HdrSettings& settings) noexcept
{
    return settings.toneMapperParameters.baseCurve;
}

// Which workflows show a row: all three, Kinematic and Dynamic, or Cinematic DRT.
enum class Shown : std::uint8_t
{
    all,
    fits,
    cinematic
};

[[nodiscard]] bool Shows(Shown shown) noexcept
{
    const auto algorithm = Draft().productionAlgorithm;
    if (!IsBasecurveWorkflow(algorithm)) return false;
    return shown == Shown::all || (shown == Shown::cinematic) == (algorithm == cinematicDrt);
}

// One of the base curve's sliders, which its workflows share. Every workflow runs per
// pixel, so each publishes while dragged.
struct BasecurveControl
{
    const char* suffix;
    const char* label;
    // Kinematic's and Dynamic's description, and Cinematic DRT's where it differs.
    const char* description;
    const char* cinematicDescription;
    double BasecurveParameters::* value;
    SliderRange range;
    Shown shown;
};

constexpr auto kHighlightHueSatFits =
    "Desaturates highlights and turns their hue, one way for positive values and the other for negative. "
    "0% leaves them unchanged.";
constexpr auto kHighlightHueSatCinematic =
    "How much color highlights keep: positive values keep more and negative values fade it sooner, both "
    "also turning their hue slightly. 0% leaves them unchanged.";

// In upstream's order, the look first.
constexpr std::array<BasecurveControl, 8> kControls{{
    {"look-intensity", "Look Intensity", "Strength of the look. 0% removes it.", nullptr,
        &BasecurveParameters::lookIntensityPercent, {0.0, 100.0, "%.0f%%"}, Shown::all},
    {"highlight-gain", "Highlight Gain", "Brightness of the image before the curve. 0% leaves it unchanged.",
        "Brightness of the image before the curve. 0% keeps Cinematic DRT's own.",
        &BasecurveParameters::highlightGainPercent,
        {-kMaximumBasecurveHighlightGainPercent, kMaximumBasecurveHighlightGainPercent, "%+.0f%%"}, Shown::all},
    {"shadow-correction", "Shadow Correction",
        "Brightens or darkens shadows and mid-tones with a power on each color before the curve. 0% leaves "
        "them unchanged.",
        nullptr, &BasecurveParameters::shadowCorrectionPercent,
        {-kMaximumBasecurveShadowCorrectionPercent, kMaximumBasecurveShadowCorrectionPercent, "%+.0f%%"},
        Shown::fits},
    {"contrast", "Contrast",
        "Contrast of the curve about a bright highlight, so it also darkens or brightens middle gray. 0% keeps "
        "Cinematic DRT's own.",
        nullptr, &BasecurveParameters::contrastPercent,
        {-kMaximumBasecurveContrastPercent, kMaximumBasecurveContrastPercent, "%+.0f%%"}, Shown::cinematic},
    {"saturation-boost", "Saturation Boost",
        "Raises or lowers color saturation, with an extra push on the red and blue channels. 0% leaves it "
        "unchanged.",
        "Raises or lowers the saturation of mid-tones and muted colors, with an extra push on the red and blue "
        "channels. 0% leaves it unchanged.",
        &BasecurveParameters::saturationBoostPercent,
        {-kMaximumBasecurveSaturationBoostPercent, kMaximumBasecurveSaturationBoostPercent, "%+.0f%%"}, Shown::all},
    {"saturation-balance", "Saturation Balance",
        "Moves saturation between shadows and highlights: positive values add it to shadows and take it from "
        "highlights. 0% leaves both unchanged.",
        nullptr, &BasecurveParameters::saturationBalancePercent,
        {-kMaximumBasecurveSaturationBalancePercent, kMaximumBasecurveSaturationBalancePercent, "%+.0f%%"},
        Shown::all},
    {"highlight-hue-sat", "Highlight Hue/Sat", kHighlightHueSatFits, kHighlightHueSatCinematic,
        &BasecurveParameters::highlightHueSatPercent,
        {-kMaximumBasecurveHighlightHueSatPercent, kMaximumBasecurveHighlightHueSatPercent, "%+.0f%%"}, Shown::all},
    {"highlight-roll-off", "Highlight Roll-off",
        "Fades the brightest highlights toward gray of the same brightness. 0% turns it off.",
        "Fades the brightest highlights to white. 0% turns it off.", &BasecurveParameters::highlightRollOffPercent,
        {0.0, kMaximumBasecurveHighlightRollOffPercent, "%.0f%%"}, Shown::all},
}};

constexpr SliderRange kGamutRange{0.0, kMaximumBasecurveGamutPercent, "%.0f%%"};

// Upstream's gamut section without its purity boost, in its order.
constexpr std::array<BasecurveControl, 7> kGamutControls{{
    {"gamut-compression", "Gamut Compression",
        "Strength of the gamut compression, which lowers saturation, most in saturated and bright colors. 0% "
        "turns it off.",
        nullptr, &BasecurveParameters::gamutCompressionPercent, kGamutRange, Shown::all},
    {"cyan-threshold", "Cyan Threshold",
        "Where the compression starts on colors low in red (toward cyan). Higher values compress more colors.",
        nullptr, &BasecurveParameters::cyanThresholdPercent, kGamutRange, Shown::all},
    {"magenta-threshold", "Magenta Threshold",
        "Where the compression starts on colors low in green (toward magenta). Higher values compress more colors.",
        nullptr, &BasecurveParameters::magentaThresholdPercent, kGamutRange, Shown::all},
    {"yellow-threshold", "Yellow Threshold",
        "Where the compression starts on colors low in blue (toward yellow). Higher values compress more colors.",
        nullptr, &BasecurveParameters::yellowThresholdPercent, kGamutRange, Shown::all},
    {"cyan-limit", "Cyan Limit",
        "How strongly colors low in red (toward cyan) are compressed. Higher values compress more.", nullptr,
        &BasecurveParameters::cyanLimitPercent, kGamutRange, Shown::all},
    {"magenta-limit", "Magenta Limit",
        "How strongly colors low in green (toward magenta) are compressed. Higher values compress more.", nullptr,
        &BasecurveParameters::magentaLimitPercent, kGamutRange, Shown::all},
    {"yellow-limit", "Yellow Limit",
        "How strongly colors low in blue (toward yellow) are compressed. Higher values compress more.", nullptr,
        &BasecurveParameters::yellowLimitPercent, kGamutRange, Shown::all},
}};

[[nodiscard]] std::string RowId(const char* suffix)
{
    return std::string("base-curve-").append(suffix);
}

// A shared row, shown while a workflow that reads it is selected; Look Intensity, as
// upstream's look opacity, only while a look other than Neutral is.
void AddRow(SettingsPageBuilder& page, const BasecurveControl& control)
{
    auto range = control.range;
    range.publish = Publish::whileDragging;
    const auto id = RowId(control.suffix);
    auto& row = page.Number({id.c_str(), control.label, control.description}, range,
        [value = control.value](HdrSettings& settings) -> double& { return BaseCurve(settings).*value; });
    const bool lookStrength = control.value == &BasecurveParameters::lookIntensityPercent;
    row.isVisible = [shown = control.shown, lookStrength] {
        return Shows(shown) && (!lookStrength || BaseCurve(Draft()).look != BasecurveLook::neutral);
    };
    if (control.cinematicDescription == nullptr) return;
    row.resolveDescription = [control] {
        return std::string(Draft().productionAlgorithm == cinematicDrt ? control.cinematicDescription :
                                                                         control.description);
    };
}

// HDR Headroom for Cinematic DRT's gain, HDR only, as flim's: it follows Peak Brightness
// while Auto HDR Headroom is on, and then shows the headroom in use.
void AddHeadroomRows(SettingsPageBuilder& page)
{
    const auto cinematic = [] { return Shows(Shown::cinematic); };
    page.Toggle({"base-curve-hdr-headroom-auto", "Auto HDR Headroom",
        "Sets HDR Headroom to the display's own headroom, from Peak Brightness."},
        [](HdrSettings& settings) -> bool& { return BaseCurve(settings).hdrHeadroomAuto; }).isVisible = cinematic;
    auto& headroom = page.Number({"base-curve-hdr-headroom", "HDR Headroom",
        "Limit on how far highlights brighten over SDR. Past the display's own headroom, higher values dim "
        "the picture's white."},
        {.minimum = kMinimumBasecurveHdrHeadroomEv, .maximum = kMaximumBasecurveHdrHeadroomEv, .format = "%.1f EV",
            .publish = Publish::whileDragging, .step = 0.1},
        [](HdrSettings& settings) -> double& { return BaseCurve(settings).hdrHeadroomEv; });
    headroom.isVisible = cinematic;
    headroom.isEnabled = [] { return !BaseCurve(Draft()).hdrHeadroomAuto; };
    headroom.binding.get = []() -> dmui::SettingValue {
        auto& draft = Draft();
        return CinematicHdrHeadroomEv(BaseCurve(draft), draft.displayPeakNits);
    };
}

// Upstream's gui_changed when the workflow moves between scene workflows: entering
// Cinematic DRT turns Highlight Roll-off off, and leaving it returns Shadow Correction,
// which Cinematic DRT fixes, to its default.
void FollowWorkflowSwitch(ProductionToneMapperAlgorithm previous, HdrSettings& settings) noexcept
{
    const auto selected = settings.productionAlgorithm;
    if (!IsBasecurveWorkflow(previous) || !IsBasecurveWorkflow(selected)) return;
    const bool entered = selected == cinematicDrt && previous != cinematicDrt;
    const bool left = previous == cinematicDrt && selected != cinematicDrt;
    auto& baseCurve = BaseCurve(settings);
    if (entered) baseCurve.highlightRollOffPercent = 0.0;
    if (left) baseCurve.shadowCorrectionPercent = BasecurveParameters{}.shadowCorrectionPercent;
}

}  // namespace

void AddBasecurveLooks(SettingsPageBuilder& page)
{
    page.Choice<BasecurveLook>({"base-curve-look", "Look", "Color look applied to the scene's colors before the curve."},
        [](HdrSettings& settings) -> BasecurveLook& { return BaseCurve(settings).look; }, kBasecurveLooks)
        .isVisible = [] { return Shows(Shown::all); };
}

void AddBasecurveSettings(SettingsPageBuilder& page)
{
    for (const auto& control : kControls) AddRow(page, control);
    if (!page.Sdr()) AddHeadroomRows(page);
}

void AddBasecurveSections(SettingsPageBuilder& page)
{
    page.Group("base-curve-gamut", "Gamut", "triangle", false);
    for (const auto& control : kGamutControls) AddRow(page, control);
}

void FollowBasecurveWorkflowSwitch(dmui::SettingDescriptor& method)
{
    method.binding.set = [set = std::move(method.binding.set)](dmui::SettingValue value) {
        const auto previous = Draft().productionAlgorithm;
        auto applied = set(std::move(value));
        FollowWorkflowSwitch(previous, Draft());
        return applied;
    };
}

}  // namespace fo4hdr
