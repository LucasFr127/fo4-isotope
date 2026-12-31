// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsPages.hpp"

#include "FO4Isotope/tonemap/BasecurveCurve.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

// The Look group's row, under Look: upstream's look opacity.
constexpr BasecurveControl kLookIntensity{"look-intensity", "Look Intensity",
    "Strength of the look. 0% removes it.", nullptr, &BasecurveParameters::lookIntensityPercent,
    {0.0, 100.0, "%.0f%%"}, Shown::all};

// Upstream lists its controls after the look on one page; the Tone and Colors sections split
// them as 3DCF's tabs split its own, in upstream's order.
constexpr std::array<BasecurveControl, 3> kToneControls{{
    {"highlight-gain", "Highlight Gain", "Brightness of the image before the tone curve. 0% leaves it unchanged.",
        "Brightness of the image before the tone curve. 0% keeps Cinematic DRT's own.",
        &BasecurveParameters::highlightGainPercent,
        {-kMaximumBasecurveHighlightGainPercent, kMaximumBasecurveHighlightGainPercent, "%+.0f%%"}, Shown::all},
    {"shadow-correction", "Shadow Correction",
        "Brightens or darkens shadows and midtones with a power on each color before the tone curve. "
        "0% leaves them unchanged.",
        nullptr, &BasecurveParameters::shadowCorrectionPercent,
        {-kMaximumBasecurveShadowCorrectionPercent, kMaximumBasecurveShadowCorrectionPercent, "%+.0f%%"},
        Shown::fits},
    {"contrast", "Contrast",
        "Contrast of the curve about a bright highlight, so it also darkens or brightens middle gray. 0% keeps "
        "Cinematic DRT's own.",
        nullptr, &BasecurveParameters::contrastPercent,
        {-kMaximumBasecurveContrastPercent, kMaximumBasecurveContrastPercent, "%+.0f%%"}, Shown::cinematic},
}};

constexpr std::array<BasecurveControl, 4> kColorsControls{{
    {"saturation-boost", "Saturation Boost",
        "Raises or lowers color saturation, with an extra push on the red and blue channels. 0% leaves it "
        "unchanged.",
        "Raises or lowers the saturation of midtones and muted colors, with an extra push on the red and blue "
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
        "Fades the brightest highlights toward gray of the same brightness. 0% removes the roll-off.",
        "Fades the brightest highlights to white. 0% removes the roll-off.",
        &BasecurveParameters::highlightRollOffPercent,
        {0.0, kMaximumBasecurveHighlightRollOffPercent, "%.0f%%"}, Shown::all},
}};

constexpr SliderRange kGamutRange{0.0, kMaximumBasecurveGamutPercent, "%.0f%%"};

// Upstream's gamut section without its purity boost, in its order.
constexpr std::array<BasecurveControl, 7> kGamutControls{{
    {"gamut-compression", "Gamut Compression",
        "Strength of the gamut compression, which lowers saturation, most in saturated and bright colors. 0% "
        "removes it.",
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

// A group of the base curve's rows.
struct BasecurveSection
{
    const char* group;
    const char* label;
    bool expanded;
    std::span<const BasecurveControl> controls;
};

// Tone and Colors as 3DCF's tabs, then upstream's gamut and options section.
constexpr std::array<BasecurveSection, 3> kSections{{
    {"base-curve-tone", "Tone", true, kToneControls},
    {"base-curve-colors", "Colors", true, kColorsControls},
    {"base-curve-gamut", "Gamut", false, kGamutControls}}};

[[nodiscard]] std::string RowId(const char* suffix)
{
    return std::string("base-curve-").append(suffix);
}

// A shared row, shown while a workflow that reads it is selected.
SettingRow& AddRow(SettingsPageBuilder& page, const BasecurveControl& control)
{
    auto range = control.range;
    range.publish = Publish::whileDragging;
    const auto id = RowId(control.suffix);
    auto& row = page.Number({id.c_str(), control.label, control.description}, range,
        [value = control.value](HdrSettings& settings) -> double& { return BaseCurve(settings).*value; });
    row.isVisible = [shown = control.shown] { return Shows(shown); };
    if (control.cinematicDescription == nullptr) return row;
    row.descriptionNow = [control] {
        return std::string(Draft().productionAlgorithm == cinematicDrt ? control.cinematicDescription :
                                                                         control.description);
    };
    return row;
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
    headroom.binding.get = []() -> SettingValue {
        return CinematicHdrHeadroomEv(BaseCurve(Draft()), DisplayPeakInUse());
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

// Upstream's workflow modes without its display one: the default, Dynamic, first, then the
// others alphabetically.
constexpr std::array<ChoiceEntry<BasecurveWorkflow>, kBasecurveWorkflowCount> kBasecurveWorkflows{{
    {BasecurveWorkflow::dynamic, "dynamic", "Dynamic"},
    {BasecurveWorkflow::cinematicDrt, "cinematic-drt", "Cinematic DRT"},
    {BasecurveWorkflow::kinematic, "kinematic", "Kinematic"}}};

constexpr auto kWorkflowDescription = "How Basecurve fits scene colors and highlights to the display.";

// Each workflow's text below the row's own, in the enum's order, under Method's description rule.
constexpr std::array<const char*, kBasecurveWorkflowCount> kWorkflowDescriptions{
    "An OpenDRT-inspired color appearance pipeline in Oklab. Hill's ACES fit maps the vector norm "
    "of lightness and chroma, and bright saturated colors fade toward white.",
    "Stephen Hill's fit of the ACES 1 RRT and ODT from BakingLab, or in HDR the ACES 1.1 tone "
    "scale, applied to luminance. A JzAzBz shoulder that adapts to brightness protects bright "
    "areas from crushing.",
    "Krzysztof Narkowicz's fit of the ACES 1 curve, or in HDR the ACES 1.1 tone scale, applied to "
    "luminance. A JzAzBz shoulder that adapts to brightness protects bright areas from crushing."};

// The tone mapper Method shows: any workflow shows as Basecurve's one entry.
[[nodiscard]] ProductionToneMapperAlgorithm MethodChoice(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return IsBasecurveWorkflow(algorithm) ? cinematicDrt : algorithm;
}

// The Curve section: upstream's base curve, its node sliders for the point a Point row
// selects in place of a click on its graph.
constexpr auto kInputRow = "base-curve-point-input";
constexpr auto kOutputRow = "base-curve-point-output";

// Middle gray, scene 0.18, as the curve reads it, 0.7 EV under upstream's input, in percent.
const double kMiddleGrayInputPercent{18.0 * std::exp2(-0.7)};

// The point Input and Output move, the menu's own and not saved; it starts at upstream's
// default selection, the middle of its three points.
std::size_t g_selectedPoint{1};
// The value a slider drag moves, Input or Output, while the drag lasts: its range stays as the
// drag found it, so it can't shift under the pointer; null between drags.
double BasecurvePoint::* g_draggedValue{};

[[nodiscard]] std::size_t SelectedPoint(const BasecurveParameters& curve) noexcept
{
    return std::min(g_selectedPoint, std::max<std::size_t>(curve.curvePointCount, 1U) - 1U);
}

[[nodiscard]] bool SameCurve(const BasecurveParameters& left, const BasecurveParameters& right) noexcept
{
    return left.curvePointCount == right.curvePointCount && left.curvePoints == right.curvePoints;
}

void CopyCurve(const BasecurveParameters& source, BasecurveParameters& destination) noexcept
{
    destination.curvePoints = source.curvePoints;
    destination.curvePointCount = source.curvePointCount;
}

[[nodiscard]] bool IsInnerPoint(const BasecurveParameters& curve, std::size_t point) noexcept
{
    return point > 0U && point + 1U < curve.curvePointCount;
}

[[nodiscard]] bool InnerPointSelected() noexcept
{
    const auto& curve = BaseCurve(Draft());
    return IsInnerPoint(curve, SelectedPoint(curve));
}

// Point's keys: each point by its number, from black. Buttons show them in place of a list.
[[nodiscard]] std::vector<ChoiceOption> PointOptions()
{
    std::vector<ChoiceOption> options;
    for (std::size_t point = 1; point <= kMaximumBasecurvePoints; ++point)
        options.push_back({std::to_string(point), std::to_string(point)});
    return options;
}

[[nodiscard]] std::string PointKey() { return std::to_string(SelectedPoint(BaseCurve(Draft())) + 1U); }

void SelectPoint(std::string_view key) noexcept
{
    std::size_t number{};
    (void)std::from_chars(key.data(), key.data() + key.size(), number);
    SelectBasecurvePoint(std::max<std::size_t>(number, 1U) - 1U);
}

// Upstream's straight line with its middle point selected.
void RestoreStraightLine(const BasecurveParameters& straight) noexcept
{
    CopyCurve(straight, BaseCurve(Draft()));
    ResetBasecurveCurveSelection();
    RequestSettingsCommit();
}

// Point selects the point Input and Output move. Its default, an empty key, is no point's and
// stands for upstream's straight line, which a double-click on upstream's graph restores too.
void AddPointRow(SettingsPageBuilder& page)
{
    const auto straight = page.Defaults().toneMapperParameters.baseCurve;
    SettingRow setting{.id = kBasecurvePointRow, .label = "Point",
        .description = "The curve point that Input and Output move, numbered from black. Plus and minus add and "
                       "remove a point and space the points evenly.",
        .control = ChoiceControl{.options = PointOptions()}, .defaultValue = std::string{}};
    setting.binding = BindSetting(PointKey, [straight](std::string selected) {
        if (selected.empty()) RestoreStraightLine(straight);
        else SelectPoint(selected);
        return PointKey();
    });
    setting.isChanged = [straight] { return !SameCurve(BaseCurve(Draft()), straight); };
    setting.changedInVisit = [] {
        const auto& frame = CurrentSettingsFrame();
        return !SameCurve(BaseCurve(*frame.draft), BaseCurve(*frame.session));
    };
    setting.isVisible = [] { return Shows(Shown::all); };
    setting.afterEdit = PublishOnRelease;
    page.Custom(std::move(setting), [] {
        const auto& frame = CurrentSettingsFrame();
        CopyCurve(BaseCurve(*frame.session), BaseCurve(*frame.draft));
    });
}

// The curve and point a limit was fitted for.
struct LimitsKey
{
    std::array<BasecurvePoint, kMaximumBasecurvePoints> points{};
    std::size_t count{};
    std::size_t point{};
    bool operator==(const LimitsKey&) const = default;
};

struct CachedLimits
{
    LimitsKey key;
    BasecurveLimits limits{};
};

// Input's and Output's limits, refitted only when the curve or the point changes, as each draw,
// each Reset check and each drag step reads them.
std::array<CachedLimits, 2> g_cachedLimits{};

[[nodiscard]] BasecurveLimits PointLimits(
    const BasecurveParameters& curve, std::size_t point, double BasecurvePoint::* member) noexcept
{
    const bool input = member == &BasecurvePoint::inputPercent;
    auto& cached = g_cachedLimits[input ? 0U : 1U];
    const LimitsKey key{curve.curvePoints, curve.curvePointCount, point};
    if (!(cached.key == key))
        cached = {key, input ? BasecurveInputLimits(curve, point) : BasecurveOutputLimits(curve, point)};
    return cached.limits;
}

// Input's and Output's Reset for a point: its default, the same for both, its even place from
// black to white on the straight line, or the nearest value short of it that keeps the curve
// rising, so a Reset always lands where it aims and then greys.
[[nodiscard]] double ResetValue(
    const BasecurveParameters& curve, std::size_t point, double BasecurvePoint::* member) noexcept
{
    const auto limits = PointLimits(curve, point, member);
    return std::clamp(BasecurvePlacePercent(point, curve.curvePointCount), limits.minimum, limits.maximum);
}

// The selected point's input or output, kept within its limits, so the curve keeps rising. The
// section's Reset skips a row already at its Reset value, which the restored straight line
// leaves both rows at.
SettingRow& AddPointValueRow(SettingsPageBuilder& page, const FieldText& text, double BasecurvePoint::* member)
{
    SettingRow setting{.id = text.id, .label = text.label, .description = text.description,
        .control = SliderControl{.minimum = 0.0, .maximum = 100.0, .format = "%.2f%%"},
        .defaultValue = 0.0};
    setting.binding = BindSetting(
        [member] {
            const auto& curve = BaseCurve(Draft());
            return curve.curvePoints[SelectedPoint(curve)].*member;
        },
        [member](double shown) {
            auto& curve = BaseCurve(Draft());
            const auto point = SelectedPoint(curve);
            const auto limits = PointLimits(curve, point, member);
            auto& value = curve.curvePoints[point].*member;
            value = std::clamp(shown, limits.minimum, limits.maximum);
            return value;
        });
    setting.isChanged = [member] {
        const auto& curve = BaseCurve(Draft());
        const auto point = SelectedPoint(curve);
        return std::abs(curve.curvePoints[point].*member - ResetValue(curve, point, member)) > 1e-9;
    };
    setting.isVisible = [] { return Shows(Shown::all); };
    setting.afterEdit = [member](const SettingEdit& edit) {
        g_draggedValue = edit.completed ? nullptr : member;
        PublishWhileDragging(edit);
    };
    return page.Custom(std::move(setting), {});
}

// The selected input's level in stops from middle gray.
[[nodiscard]] std::optional<RowNote> InputStops()
{
    const auto& curve = BaseCurve(Draft());
    const double input = curve.curvePoints[SelectedPoint(curve)].inputPercent;
    std::array<char, 64> text{};
    const double stops = input > 0.0 ? std::log2(input / kMiddleGrayInputPercent) : 0.0;
    if (!(input > 0.0)) std::snprintf(text.data(), text.size(), "Black.");
    else std::snprintf(text.data(), text.size(), "%.1f stops %s middle gray.", std::abs(stops), stops < 0.0 ? "below" : "above");
    return InfoNote(text.data());
}

// The selection after a count change keeps its kind of point: black and white stay selected,
// and an inner point stays inner, at the last inner place at most.
[[nodiscard]] std::size_t KeptSelection(std::size_t selected, std::size_t from, std::size_t to) noexcept
{
    if (selected == 0U) return 0U;
    if (selected + 1U >= from || to < 3U) return to - 1U;
    return std::min(selected, to - 2U);
}

// Curve, before Tone: Point with its plus and minus, Input and Output, under the graph. Open at first,
// as upstream always shows its graph.
void AddCurveSection(SettingsPageBuilder& page)
{
    page.Subsection(kBasecurveCurveGroup, "Curve");
    AddPointRow(page);
    auto& input = AddPointValueRow(page, {kInputRow, "Input",
        "Scene level of the selected point, as a share of the curve's range. The points at black and white "
        "stay at 0% and 100%."},
        &BasecurvePoint::inputPercent);
    input.isEnabled = InnerPointSelected;
    input.noteNow = InputStops;
    input.noteFollowsDrag = true;
    (void)AddPointValueRow(page, {kOutputRow, "Output",
        "Level the curve gives the selected point's input. It stops where the curve would start to fall."},
        &BasecurvePoint::outputPercent);
}

void SetRange(SettingRow& setting, BasecurveLimits limits)
{
    auto& control = std::get<SliderControl>(setting.control);
    control.minimum = limits.minimum;
    control.maximum = limits.maximum;
}

// Input's or Output's Reset value and limits for the selected point; the limits stay while a
// drag moves that value.
void PrepareValueRow(SettingRow& setting, const BasecurveParameters& curve, double BasecurvePoint::* member)
{
    const auto point = SelectedPoint(curve);
    setting.defaultValue = ResetValue(curve, point, member);
    if (g_draggedValue != member) SetRange(setting, PointLimits(curve, point, member));
}

void PrepareCurveRow(SettingRow& setting, const BasecurveParameters& curve)
{
    if (setting.id == kInputRow) PrepareValueRow(setting, curve, &BasecurvePoint::inputPercent);
    if (setting.id == kOutputRow) PrepareValueRow(setting, curve, &BasecurvePoint::outputPercent);
}

}  // namespace

// Input's and Output's limits refit the curve up to some 80 times each, once per curve and
// point, as PointLimits keeps them.
void PrepareBasecurveCurve(SettingsPage& page)
{
    if (!Shows(Shown::all)) return;
    auto* const group = FindGroup(page, kBasecurveCurveGroup);
    if (group == nullptr) return;
    // A profile switch or Revert can shorten the curve; keep the selection on a point it has.
    const auto& curve = BaseCurve(Draft());
    g_selectedPoint = SelectedPoint(curve);
    for (auto& setting : group->settings) PrepareCurveRow(setting, curve);
}

void ResetBasecurveCurveSelection() noexcept
{
    g_selectedPoint = 1U;
    g_draggedValue = nullptr;
}

// The host reports a drag's end only while its row draws, which a closing page stops.
void EndBasecurveCurveDrag() noexcept
{
    g_draggedValue = nullptr;
}

const BasecurveParameters& ShownBasecurveCurve() noexcept { return BaseCurve(Draft()); }

std::size_t SelectedBasecurvePoint() noexcept { return SelectedPoint(BaseCurve(Draft())); }

void SelectBasecurvePoint(std::size_t point) noexcept
{
    g_selectedPoint = point;
    g_draggedValue = nullptr;
}

void MoveBasecurvePoint(double inputPercent, double outputPercent) noexcept
{
    auto& curve = BaseCurve(Draft());
    const auto point = SelectedPoint(curve);
    const auto before = curve.curvePoints[point];
    const auto move = [&](double BasecurvePoint::* member, double percent) {
        const auto limits = PointLimits(curve, point, member);
        curve.curvePoints[point].*member = std::clamp(percent, limits.minimum, limits.maximum);
    };
    if (IsInnerPoint(curve, point)) move(&BasecurvePoint::inputPercent, inputPercent);
    move(&BasecurvePoint::outputPercent, outputPercent);
    PublishWhileDragging({.changed = curve.curvePoints[point] != before});
}

bool BasecurveTakesPointCount(std::size_t count)
{
    return ResampleBasecurveCurve(BaseCurve(Draft()), count).has_value();
}

void SetBasecurvePointCount(std::size_t count) noexcept
{
    auto& curve = BaseCurve(Draft());
    const auto resampled = ResampleBasecurveCurve(curve, count);
    if (!resampled) return;
    g_selectedPoint = KeptSelection(SelectedPoint(curve), curve.curvePointCount, count);
    CopyCurve(*resampled, curve);
    g_draggedValue = nullptr;
    RequestSettingsCommit();
}

// Straight to the line, too, where three points would make the curve fall.
void ResetBasecurvePoint(const SettingRow& row)
{
    constexpr auto count = BasecurveParameters{}.curvePointCount;
    if (BaseCurve(Draft()).curvePointCount == count || !BasecurveTakesPointCount(count)) return ResetStoredValue(row);
    SetBasecurvePointCount(count);
    ResetBasecurveCurveSelection();
}

void AddBasecurveLooks(SettingsPageBuilder& page)
{
    page.Choice<BasecurveLook>({"base-curve-look", "Look", "Color look applied to the scene's colors before the tone curve."},
        [](HdrSettings& settings) -> BasecurveLook& { return BaseCurve(settings).look; }, kBasecurveLooks)
        .isVisible = [] { return Shows(Shown::all); };
    // Greyed at Neutral, whose matrix is the identity, where upstream hides it.
    AddRow(page, kLookIntensity).isEnabled = [] { return BaseCurve(Draft()).look != BasecurveLook::neutral; };
}

void AddBasecurveHeadroom(SettingsPageBuilder& page)
{
    if (!page.Sdr()) AddHeadroomRows(page);
}

void AddBasecurveSections(SettingsPageBuilder& page)
{
    AddCurveSection(page);
    for (const auto& section : kSections)
    {
        page.Subsection(section.group, section.label, section.expanded);
        for (const auto& control : section.controls) AddRow(page, control);
    }
    // Kinematic's and Dynamic's final step ends Gamut; Cinematic DRT keeps upstream's clip.
    page.Toggle({"base-curve-preserve-color", "Preserve Color", kPreserveColorDescription},
        [](HdrSettings& settings) -> bool& { return BaseCurve(settings).preserveColor; })
        .isVisible = [] { return Shows(Shown::fits); };
}

void GroupBasecurveWorkflows(SettingRow& method, std::string key)
{
    method.binding.get = [get = std::move(method.binding.get), key = std::move(key)]() -> SettingValue {
        return IsBasecurveWorkflow(Draft().productionAlgorithm) ? SettingValue{key} : get();
    };
    // Choosing Basecurve runs the workflow its Workflow setting holds.
    method.binding.set = [set = std::move(method.binding.set)](SettingValue value) {
        auto applied = set(std::move(value));
        FollowBasecurveWorkflow(Draft());
        return applied;
    };
    method.changedInVisit = [] {
        const auto& frame = CurrentSettingsFrame();
        return MethodChoice(frame.draft->productionAlgorithm) != MethodChoice(frame.session->productionAlgorithm);
    };
}

void AddBasecurveWorkflow(SettingsPageBuilder& page)
{
    auto& workflow = page.Choice<BasecurveWorkflow>({"base-curve-workflow", "Workflow", kWorkflowDescription},
        [](HdrSettings& settings) -> BasecurveWorkflow& { return BaseCurve(settings).workflow; },
        kBasecurveWorkflows);
    workflow.isVisible = [] { return Shows(Shown::all); };
    auto& options = std::get<ChoiceControl>(workflow.control).options;
    for (std::size_t index = 0; index < options.size(); ++index)
        options[index].description = kWorkflowDescriptions[static_cast<std::size_t>(kBasecurveWorkflows[index].value)];
    workflow.descriptionNow = [dots = IconText(kDotsIcon)] {
        const auto selected = static_cast<std::size_t>(BaseCurve(Draft()).workflow);
        return std::string{kWorkflowDescription} + "\n" + dots.data() + "\n" +
            kWorkflowDescriptions[std::min(selected, kBasecurveWorkflowCount - 1U)];
    };
    // The workflow runs at once, under upstream's switching rules.
    workflow.binding.set = [set = std::move(workflow.binding.set)](SettingValue value) {
        auto& draft = Draft();
        const auto previous = draft.productionAlgorithm;
        auto applied = set(std::move(value));
        FollowBasecurveWorkflow(draft);
        FollowWorkflowSwitch(previous, draft);
        return applied;
    };
}

}  // namespace fo4hdr
