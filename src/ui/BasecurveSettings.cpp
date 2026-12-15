// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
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
dmui::SettingDescriptor& AddRow(SettingsPageBuilder& page, const BasecurveControl& control)
{
    auto range = control.range;
    range.publish = Publish::whileDragging;
    const auto id = RowId(control.suffix);
    auto& row = page.Number({id.c_str(), control.label, control.description}, range,
        [value = control.value](HdrSettings& settings) -> double& { return BaseCurve(settings).*value; });
    row.isVisible = [shown = control.shown] { return Shows(shown); };
    if (control.cinematicDescription == nullptr) return row;
    row.resolveDescription = [control] {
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

// Upstream's workflow modes without its display one: its default, Cinematic DRT, first,
// then the others alphabetically.
constexpr std::array<ChoiceEntry<BasecurveWorkflow>, kBasecurveWorkflowCount> kBasecurveWorkflows{{
    {BasecurveWorkflow::cinematicDrt, "cinematic-drt", "Cinematic DRT"},
    {BasecurveWorkflow::dynamic, "dynamic", "Dynamic"},
    {BasecurveWorkflow::kinematic, "kinematic", "Kinematic"}}};

constexpr auto kWorkflowDescription = "How Bouhon BaseCurve fits scene colors and highlights to the display.";

// Each workflow's text below the row's own, in workflow order, under Method's description rule.
constexpr std::array<const char*, kBasecurveWorkflowCount> kWorkflowDescriptions{
    "An OpenDRT-inspired color appearance pipeline in Oklab with gamut-safe chroma compression. "
    "Hill's ACES fit tone maps a vector norm of lightness and chroma, and purity compression fades "
    "bright saturated colors toward white.",
    "Stephen Hill's fit of the ACES 1 RRT and ODT from BakingLab, the ACES 1.1 tone scale in HDR, "
    "applied to luminance. A JzAzBz shoulder that adapts to brightness protects bright areas from "
    "crushing, and colors past the display keep their hue.",
    "Krzysztof Narkowicz's fit of the ACES 1 curve, the ACES 1.1 tone scale in HDR, applied to "
    "luminance. A JzAzBz shoulder that adapts to brightness protects bright areas from crushing, "
    "and colors past the display keep their hue."};

// The tone mapper Method shows: any workflow shows as Bouhon BaseCurve's one entry.
[[nodiscard]] ProductionToneMapperAlgorithm MethodChoice(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return IsBasecurveWorkflow(algorithm) ? cinematicDrt : algorithm;
}

// The Curve section: upstream's base curve, its node sliders for the point a Point row
// selects in place of a click on its graph.
constexpr auto kPointRow = "base-curve-point";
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

// Point's keys: each point by its number, from black. The row draws icons in place of a list.
[[nodiscard]] std::vector<dmui::ChoiceSettingOption> PointOptions()
{
    std::vector<dmui::ChoiceSettingOption> options;
    for (std::size_t point = 1; point <= kMaximumBasecurvePoints; ++point)
        options.push_back({std::to_string(point), std::to_string(point)});
    return options;
}

[[nodiscard]] std::string PointKey() { return std::to_string(SelectedPoint(BaseCurve(Draft())) + 1U); }

void SelectPointIndex(std::size_t point) noexcept
{
    g_selectedPoint = point;
    g_draggedValue = nullptr;
}

void SelectPoint(std::string_view key) noexcept
{
    std::size_t number{};
    (void)std::from_chars(key.data(), key.data() + key.size(), number);
    SelectPointIndex(std::max<std::size_t>(number, 1U) - 1U);
}

// The section's Reset: upstream's straight line with its middle point selected, published
// here, as the host publishes a Reset only when the row's key changes, which it may not.
void RestoreStraightLine(const BasecurveParameters& straight) noexcept
{
    CopyCurve(straight, BaseCurve(Draft()));
    ResetBasecurveCurveSelection();
    RequestSettingsCommit();
}

// Point selects the point Input and Output move; DrawOwnSettingRow draws it as icons. Its own
// Reset there selects point 2, while the descriptor's, which the section's Reset runs, restores
// upstream's straight line, as a double-click on upstream's graph does: its default, an empty
// key, is no point's.
void AddPointRow(SettingsPageBuilder& page)
{
    const auto straight = page.Defaults().toneMapperParameters.baseCurve;
    dmui::SettingDescriptor setting{.id = kPointRow, .label = "Point",
        .description = "The curve point that Input and Output move, numbered from black. Plus and minus add and "
                       "remove a point and space the points evenly.",
        .control = dmui::ChoiceSettingControl{.options = PointOptions()}, .defaultValue = std::string{}};
    setting.binding = dmui::BindSetting(PointKey, [straight](std::string selected) {
        if (selected.empty()) RestoreStraightLine(straight);
        else SelectPoint(selected);
        return PointKey();
    });
    setting.isModified = [straight] { return !SameCurve(BaseCurve(Draft()), straight); };
    setting.isDirty = [] {
        const auto& frame = CurrentSettingsFrame();
        return !SameCurve(BaseCurve(*frame.draft), BaseCurve(*frame.session));
    };
    setting.isVisible = [] { return Shows(Shown::all); };
    setting.onEdit = PublishOnRelease;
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
dmui::SettingDescriptor& AddPointValueRow(SettingsPageBuilder& page, const FieldText& text, double BasecurvePoint::* member)
{
    dmui::SettingDescriptor setting{.id = text.id, .label = text.label, .description = text.description,
        .control = dmui::DoubleSettingControl{.range = dmui::NumericSettingRange<double>{0.0, 100.0}, .format = "%.2f%%"},
        .defaultValue = 0.0};
    setting.binding = dmui::BindSetting(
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
    setting.isModified = [member] {
        const auto& curve = BaseCurve(Draft());
        const auto point = SelectedPoint(curve);
        return std::abs(curve.curvePoints[point].*member - ResetValue(curve, point, member)) > 1e-9;
    };
    setting.isVisible = [] { return Shows(Shown::all); };
    setting.onEdit = [member](const dmui::SettingEditEvent& edit) {
        g_draggedValue = edit.completed ? nullptr : member;
        PublishWhileDragging(edit);
    };
    return page.Custom(std::move(setting), {});
}

// The selected input's level in stops from middle gray.
[[nodiscard]] std::optional<dmui::FieldFeedback> InputStops()
{
    const auto& curve = BaseCurve(Draft());
    const double input = curve.curvePoints[SelectedPoint(curve)].inputPercent;
    std::array<char, 64> text{};
    const double stops = input > 0.0 ? std::log2(input / kMiddleGrayInputPercent) : 0.0;
    if (!(input > 0.0)) std::snprintf(text.data(), text.size(), "Black.");
    else std::snprintf(text.data(), text.size(), "%.1f stops %s middle gray.", std::abs(stops), stops < 0.0 ? "below" : "above");
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo, text.data()};
}

// Point's icons: a number for each point the curve can hold, then plus and minus, upstream's
// Ctrl+click and right-click on its graph. They copy Phosphor's Regular number-circle,
// plus-circle and minus-circle outlines, drawn here as the host's icon font is Fill only.
struct PointIcon
{
    const char* id;
    // The number inside the ring, or "+" or "-" for a sign drawn as lines.
    const char* text;
};

constexpr std::array<PointIcon, kMaximumBasecurvePoints> kPointIcons{{{"##number-circle-one", "1"},
    {"##number-circle-two", "2"}, {"##number-circle-three", "3"}, {"##number-circle-four", "4"},
    {"##number-circle-five", "5"}, {"##number-circle-six", "6"}, {"##number-circle-seven", "7"},
    {"##number-circle-eight", "8"}}};
constexpr PointIcon kAddIcon{"##plus-circle", "+"};
constexpr PointIcon kRemoveIcon{"##minus-circle", "-"};

// Phosphor's 256-unit icon grid as shares of the font size: ring radius, line width and a
// sign's half length, to where its round ends reach, as the host's lines end square.
constexpr float kIconRingRadius{96.0F / 256.0F};
constexpr float kIconStroke{16.0F / 256.0F};
constexpr float kIconSignHalfLength{48.0F / 256.0F};
// The number's font size as a share of the text's: Jost's digits, 0.49 of a font size tall,
// then match Phosphor's 0.43 to 0.47.
constexpr float kIconNumberScale{0.9F};

// Whether the curve takes count points, plus's and minus's test.
[[nodiscard]] bool TakesPointCount(std::size_t count)
{
    return ResampleBasecurveCurve(BaseCurve(Draft()), count).has_value();
}

// The selection after a count change keeps its kind of point: black and white stay selected,
// and an inner point stays inner, at the last inner place at most.
[[nodiscard]] std::size_t KeptSelection(std::size_t selected, std::size_t from, std::size_t to) noexcept
{
    if (selected == 0U) return 0U;
    if (selected + 1U >= from || to < 3U) return to - 1U;
    return std::min(selected, to - 2U);
}

// The curve through count points at their places, read off the curve as it was, published;
// false, changing nothing, where the curve refuses.
bool SetPointCount(std::size_t count) noexcept
{
    auto& curve = BaseCurve(Draft());
    const auto resampled = ResampleBasecurveCurve(curve, count);
    if (!resampled) return false;
    g_selectedPoint = KeptSelection(SelectedPoint(curve), curve.curvePointCount, count);
    CopyCurve(*resampled, curve);
    g_draggedValue = nullptr;
    RequestSettingsCommit();
    return true;
}

// Lays buttons out left to right and starts a new line where the next would pass the cell's
// right edge, so a narrow panel wraps them rather than cutting them off. Without the host's
// metrics it cannot measure, so each button takes a line of its own.
class ButtonFlow
{
public:
    explicit ButtonFlow(const std::optional<DMUI_StyleMetrics>& style) noexcept :
        right_(dmui::ui::GetCursorScreenPos().x + (style ? dmui::ui::GetContentRegionAvail().x : 0.0F)),
        padding_(style ? style->framePadding.x : 0.0F), spacing_(style ? style->itemSpacing.x : 0.0F)
    {}

    // An icon button's size, as the host sized one around a glyph a font size wide.
    [[nodiscard]] dmui::ui::Vec2 Button() const noexcept
    {
        return {dmui::ui::GetFontSize() + 2.0F * padding_, dmui::ui::GetFrameHeight()};
    }

    // The width of count icon buttons side by side.
    [[nodiscard]] float Width(std::size_t count) const noexcept
    {
        return static_cast<float>(count) * Button().x + spacing_ * static_cast<float>(count - 1U);
    }

    // Before the next width-wide item: on this line where it fits, else on a new one.
    void Next(float width) noexcept
    {
        if (placed_ && end_ + spacing_ + width <= right_) dmui::ui::SameLine();
        end_ = dmui::ui::GetCursorScreenPos().x + width;
        placed_ = true;
    }

private:
    float right_;
    float padding_;
    float spacing_;
    float end_{};
    bool placed_{};
};

// A tooltip on the last item, a greyed one included, which most needs to say why.
void DrawItemTooltip(const char* text)
{
    namespace ui = dmui::ui;
    if (!ui::IsItemHovered(ui::HoveredFlags::kForTooltip | ui::HoveredFlags::kAllowWhenDisabled) || !ui::BeginTooltip())
        return;
    ui::PushTextWrapPos(ui::GetFontSize() * 24.0F);
    ui::TextUnformatted(text);
    ui::PopTextWrapPos();
    ui::EndTooltip();
}

// Draws icon's outline centred in the box at min: the ring, then the number, or the sign as
// lines, which sit centred where a text sign would not.
void DrawIconOutline(const PointIcon& icon, dmui::ui::Vec2 min, dmui::ui::Vec2 size, dmui::ui::Color32 color)
{
    namespace ui = dmui::ui;
    const auto list = ui::WindowDrawList();
    const float font = ui::GetFontSize();
    const float stroke = font * kIconStroke;
    const ui::Vec2 center{min.x + size.x * 0.5F, min.y + size.y * 0.5F};
    list.AddCircle(center, font * kIconRingRadius, color, 0U, stroke);
    const std::string_view text{icon.text};
    if (text == "+" || text == "-")
    {
        const float half = font * kIconSignHalfLength;
        list.AddLine({center.x - half, center.y}, {center.x + half, center.y}, color, stroke);
        if (text == "+") list.AddLine({center.x, center.y - half}, {center.x, center.y + half}, color, stroke);
        return;
    }
    const auto box = ui::CalcTextSize(icon.text);
    const float scale = kIconNumberScale * 0.5F;
    // Rounded, as the host cuts a text position down to whole pixels.
    const ui::Vec2 at{std::round(center.x - box.x * scale), std::round(center.y - box.y * scale)};
    list.AddText(at, color, text, font * kIconNumberScale);
}

// An icon button size wide, greyed while it takes no press, its outline in the accent while
// chosen; true when pressed.
[[nodiscard]] bool DrawIconButton(const PointIcon& icon, dmui::ui::Vec2 size, bool enabled, bool chosen)
{
    namespace ui = dmui::ui;
    const dmui::DisabledScope disabled{!enabled};
    const auto min = ui::GetCursorScreenPos();
    const bool pressed = ui::Button(icon.id, size);
    // Read inside the scope, so a greyed button's outline takes the host's disabled alpha.
    const auto color = chosen ? ui::GetColorU32(&DMUI_ThemeColors::accent, 1.0F) : ui::GetColorU32(ui::Color::kText);
    DrawIconOutline(icon, min, size, color);
    return pressed;
}

// Point's value: the numbers side by side, greyed past the curve's last point, the selected one
// in the accent as on the graph, then plus and minus, which stay together; a narrow panel
// wraps them onto more lines.
void DrawPointIcons(dmui::Client& client)
{
    namespace ui = dmui::ui;
    const auto& curve = BaseCurve(Draft());
    const auto selected = SelectedPoint(curve);
    ButtonFlow flow{client.GetStyleMetrics()};
    const auto size = flow.Button();
    for (std::size_t point = 0; point < kPointIcons.size(); ++point)
    {
        flow.Next(flow.Width(1U));
        if (DrawIconButton(kPointIcons[point], size, point < curve.curvePointCount, point == selected))
            SelectPointIndex(point);
    }
    flow.Next(flow.Width(2U));
    const bool add = DrawIconButton(kAddIcon, size, TakesPointCount(curve.curvePointCount + 1U), false);
    DrawItemTooltip("Adds a point and spaces the points evenly from black to white, each read off the curve, so "
                    "shapes between the even places can change. Unavailable at 8 points or where the curve would "
                    "then fall.");
    if (add) (void)PressBasecurvePointAdd();
    ui::SameLine();
    const bool remove = DrawIconButton(kRemoveIcon, size, TakesPointCount(curve.curvePointCount - 1U), false);
    DrawItemTooltip("Removes a point and spaces the rest evenly from black to white, each read off the curve, so "
                    "shapes between the even places can change. Unavailable at 2 points or where the curve would "
                    "then fall.");
    if (remove) (void)PressBasecurvePointRemove();
}

// Point's value, greyed with its row while the row takes no edits; whether it takes them.
[[nodiscard]] bool DrawPointValue(dmui::Client& client, const dmui::SettingDescriptor& setting)
{
    const bool enabled = !setting.isEnabled || setting.isEnabled();
    const dmui::DisabledScope disabled{!enabled};
    DrawPointIcons(client);
    return enabled;
}

constexpr std::size_t kGraphSamples{96};
// In font sizes.
constexpr float kGraphSide{10.0F};
constexpr float kGraphDotRadius{0.22F};
constexpr float kGraphRingRadius{0.44F};

// The graph's box on screen: the curve's input across and its output up, 0% to 100%.
struct GraphBox
{
    dmui::ui::Vec2 origin;
    dmui::ui::Vec2 size;

    [[nodiscard]] dmui::ui::Vec2 At(double inputPercent, double outputPercent) const noexcept
    {
        const auto share = [](double percent) { return static_cast<float>(std::clamp(percent, 0.0, 100.0) / 100.0); };
        return {origin.x + share(inputPercent) * size.x, origin.y + (1.0F - share(outputPercent)) * size.y};
    }
};

void DrawCurveLine(const GraphBox& box, const BasecurveSpline& spline)
{
    std::array<dmui::ui::Vec2, kGraphSamples> line{};
    for (std::size_t sample = 0; sample < kGraphSamples; ++sample)
    {
        const double input = static_cast<double>(sample) / static_cast<double>(kGraphSamples - 1U);
        line[sample] = box.At(100.0 * input, 100.0 * EvaluateBasecurveSpline(spline, input));
    }
    dmui::ui::WindowDrawList().AddPolyline(line, dmui::ui::GetColorU32(&DMUI_ThemeColors::accent, 1.0F), false, 2.0F);
}

[[nodiscard]] float GraphRingReach() noexcept
{
    return dmui::ui::GetFontSize() * (kGraphRingRadius + kIconStroke);
}

// A point's number goes at the upper left of its dot, which a rising curve leaves clear; held
// inside the box, the end points' numbers move beside them.
void DrawPointNumber(const GraphBox& box, std::size_t point, dmui::ui::Vec2 at, dmui::ui::Color32 color)
{
    namespace ui = dmui::ui;
    const char* text = kPointIcons[point].text;
    const auto measured = ui::CalcTextSize(text);
    const ui::Vec2 size{measured.x * kIconNumberScale, measured.y * kIconNumberScale};
    const float gap = GraphRingReach();
    const float inset = ui::GetFontSize() * kIconStroke;
    // Not std::clamp: a box narrower than the number gives bounds out of order.
    const auto inside = [inset](float value, float low, float high) {
        return std::max(std::min(value, high - inset), low + inset);
    };
    const float x = inside(at.x - gap - size.x, box.origin.x, box.origin.x + box.size.x - size.x);
    const float y = inside(at.y - gap - size.y, box.origin.y, box.origin.y + box.size.y - size.y);
    // Rounded, as the host cuts a text position down to whole pixels.
    ui::WindowDrawList().AddText({std::round(x), std::round(y)}, color, text, ui::GetFontSize() * kIconNumberScale);
}

// The selected point is marked as its icon in the Point row is, so a number there finds its
// dot here.
void DrawGraphPoints(const GraphBox& box, const BasecurveParameters& curve)
{
    namespace ui = dmui::ui;
    const auto list = ui::WindowDrawList();
    const float font = ui::GetFontSize();
    const auto selected = SelectedPoint(curve);
    const auto accent = ui::GetColorU32(&DMUI_ThemeColors::accent, 1.0F);
    for (std::size_t point = 0; point < curve.curvePointCount; ++point)
    {
        const auto& value = curve.curvePoints[point];
        const auto at = box.At(value.inputPercent, value.outputPercent);
        const bool chosen = point == selected;
        list.AddCircleFilled(at, font * kGraphDotRadius, chosen ? accent : ui::GetColorU32(&DMUI_ThemeColors::muted, 0.6F));
        if (chosen) list.AddCircle(at, font * kGraphRingRadius, accent, 0U, font * kIconStroke);
        DrawPointNumber(box, point, at, chosen ? accent : ui::GetColorU32(&DMUI_ThemeColors::muted, 1.0F));
    }
}

// The curve on linear axes, upstream's default view. Square, so the straight line runs at 45
// degrees, and sized in lines of text, as the menu's rows are, so a wide panel doesn't enlarge
// it. Centered on the panel: the host's full-span row starts a cell padding in from the panel's
// left but runs to its right edge, and its value area stops short of the Reset column and the
// two cell paddings before it. The ring's reach above and below keeps an end point's ring off
// the rows around it.
void DrawCurveGraph()
{
    namespace ui = dmui::ui;
    const auto& curve = BaseCurve(Draft());
    const auto spline = FitBasecurveSpline(curve);
    const auto style = CurrentSettingsFrame().client->GetStyleMetrics();
    if (!spline || !style) return;
    const auto available = ui::GetContentRegionAvail().x;
    const float margin = ResetButtonWidth() + 2.0F * style->cellPadding.x;
    const float side = std::min(ui::GetFontSize() * kGraphSide, std::max(available - margin, 0.0F));
    const float reach = GraphRingReach();
    const auto start = ui::GetCursorScreenPos();
    const float center = start.x + (available + margin - style->cellPadding.x) * 0.5F;
    const GraphBox box{{center - side * 0.5F, start.y + reach}, {side, side}};
    ui::Dummy({available, side + 2.0F * reach});
    const auto list = ui::WindowDrawList();
    const auto muted = ui::GetColorU32(&DMUI_ThemeColors::muted, 0.6F);
    list.AddRect(box.origin, {box.origin.x + box.size.x, box.origin.y + box.size.y}, muted);
    list.AddLine(box.At(0.0, 0.0), box.At(100.0, 100.0), muted);
    DrawCurveLine(box, *spline);
    DrawGraphPoints(box, curve);
}

// Curve, before Tone: the graph, Point with its plus and minus, Input and Output. Open at first,
// as upstream always shows its graph.
void AddCurveSection(SettingsPageBuilder& page)
{
    page.Subsection("base-curve-curve", "Curve");
    auto& graph = page.Value({"base-curve-graph", "Graph"}, DrawCurveGraph);
    graph.presentation = {dmui::RowPresentation::LabelMode::kHidden, dmui::RowPresentation::Layout::kFullSpan};
    graph.isVisible = [] { return Shows(Shown::all); };
    AddPointRow(page);
    auto& input = AddPointValueRow(page, {kInputRow, "Input",
        "Scene level of the selected point, as a share of the curve's range. The points at black and white "
        "stay at 0% and 100%."},
        &BasecurvePoint::inputPercent);
    input.isEnabled = InnerPointSelected;
    input.resolveFeedback = InputStops;
    (void)AddPointValueRow(page, {kOutputRow, "Output",
        "Level the curve gives the selected point's input. It stops where the curve would start to fall."},
        &BasecurvePoint::outputPercent);
}

void SetRange(dmui::SettingDescriptor& setting, BasecurveLimits limits)
{
    auto& control = std::get<dmui::DoubleSettingControl>(setting.control);
    control.range = dmui::NumericSettingRange<double>{limits.minimum, limits.maximum};
}

// Input's or Output's Reset value and limits for the selected point; the limits stay while a
// drag moves that value.
void PrepareValueRow(dmui::SettingDescriptor& setting, const BasecurveParameters& curve, double BasecurvePoint::* member)
{
    const auto point = SelectedPoint(curve);
    setting.defaultValue = ResetValue(curve, point, member);
    if (g_draggedValue != member) SetRange(setting, PointLimits(curve, point, member));
}

void PrepareCurveRow(dmui::SettingDescriptor& setting, const BasecurveParameters& curve)
{
    if (setting.id == kInputRow) PrepareValueRow(setting, curve, &BasecurvePoint::inputPercent);
    if (setting.id == kOutputRow) PrepareValueRow(setting, curve, &BasecurvePoint::outputPercent);
}

}  // namespace

// Input's and Output's limits refit the curve up to some 80 times each, once per curve and
// point, as PointLimits keeps them.
void PrepareBasecurveCurve(dmui::SettingsPage& view)
{
    if (!Shows(Shown::all)) return;
    const auto found = std::ranges::find(view.groups, std::string_view{"base-curve-curve"}, &dmui::SettingGroup::id);
    if (found == view.groups.end()) return;
    // A profile switch or Revert can shorten the curve; keep the selection on a point it has.
    const auto& curve = BaseCurve(Draft());
    g_selectedPoint = SelectedPoint(curve);
    // A folded section draws no rows; the first draw after it opens shows the last limits.
    if (!found->expanded) return;
    for (auto& setting : found->settings) PrepareCurveRow(setting, curve);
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

bool PressBasecurvePointAdd() noexcept
{
    return SetPointCount(BaseCurve(Draft()).curvePointCount + 1U);
}

bool PressBasecurvePointRemove() noexcept
{
    return SetPointCount(BaseCurve(Draft()).curvePointCount - 1U);
}

// Back to upstream's three points, read off the curve, or to its straight line where three
// points would make the curve fall, then point 2 selected.
void ResetBasecurvePointCount() noexcept
{
    const BasecurveParameters defaults;
    auto& curve = BaseCurve(Draft());
    if (curve.curvePointCount != defaults.curvePointCount && !SetPointCount(defaults.curvePointCount))
    {
        CopyCurve(defaults, curve);
        RequestSettingsCommit();
    }
    ResetBasecurveCurveSelection();
}

bool BasecurvePointResetEnabled() noexcept
{
    const auto& curve = BaseCurve(Draft());
    return curve.curvePointCount != BasecurveParameters{}.curvePointCount || SelectedPoint(curve) != 1U;
}

// Point in the host's row frame, as the host draws a row: its layout, label, description,
// greying, feedback and Reset. Its changes publish themselves, so it calls no onEdit.
std::optional<bool> DrawOwnSettingRow(dmui::Client& client, const dmui::setting_detail::EvaluatedSetting& row)
{
    const auto& setting = *row.setting;
    if (setting.id != kPointRow) return std::nullopt;
    const auto description = dmui::ResolveSettingDescription(setting);
    dmui::FieldScope field{
        client, setting.id.c_str(), row.label.c_str(), description.c_str(), setting.presentation.layout};
    if (field.Result() != DMUI_RESULT_OK) return false;
    if (!field.Visible()) return true;
    const bool enabled = DrawPointValue(client, setting);
    const auto reset = dmui::setting_detail::EndSettingRow(
        setting, field, setting.showReset, setting.showReset && enabled && BasecurvePointResetEnabled());
    if (!reset) return false;
    if (*reset) ResetBasecurvePointCount();
    return true;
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

void GroupBasecurveWorkflows(dmui::SettingDescriptor& method, std::string key)
{
    method.binding.get = [get = std::move(method.binding.get), key = std::move(key)]() -> dmui::SettingValue {
        return IsBasecurveWorkflow(Draft().productionAlgorithm) ? dmui::SettingValue{key} : get();
    };
    // Choosing Bouhon BaseCurve runs the workflow its Workflow setting holds.
    method.binding.set = [set = std::move(method.binding.set)](dmui::SettingValue value) {
        auto applied = set(std::move(value));
        FollowBasecurveWorkflow(Draft());
        return applied;
    };
    method.isDirty = [] {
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
    workflow.resolveDescription = [dots = IconText(DearModdingUI::FindPhosphorSlugGlyphOrZero("dots-three-outline"))] {
        const auto selected = static_cast<std::size_t>(BaseCurve(Draft()).workflow);
        return std::string{kWorkflowDescription} + "\n" + dots.data() + "\n" +
            kWorkflowDescriptions[std::min(selected, kBasecurveWorkflowCount - 1U)];
    };
    // The workflow runs at once, under upstream's switching rules.
    workflow.binding.set = [set = std::move(workflow.binding.set)](dmui::SettingValue value) {
        auto& draft = Draft();
        const auto previous = draft.productionAlgorithm;
        auto applied = set(std::move(value));
        FollowBasecurveWorkflow(draft);
        FollowWorkflowSwitch(previous, draft);
        return applied;
    };
}

}  // namespace fo4hdr
