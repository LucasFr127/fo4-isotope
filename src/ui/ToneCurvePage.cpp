// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The Tone Curve page and what its graph edits.
#include "SettingsPages.hpp"

#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace fo4hdr {
namespace {

constexpr auto kInputRow = "tone-curve-input";
constexpr auto kOutputRow = "tone-curve-output";

// A curve to start from, as SDR has it.
struct CurveShape
{
    const char* key;
    const char* label;
    const char* description;
    ToneCurve curve;
};

[[nodiscard]] constexpr ToneCurve Through(std::initializer_list<ToneCurvePoint> points) noexcept
{
    ToneCurve curve{.points = {}, .count = points.size()};
    std::copy(points.begin(), points.end(), curve.points.begin());
    return curve;
}

constexpr std::array kShapes{
    CurveShape{"straight", "Straight", "Leaves the picture as it is.", Through({{0.0, 0.0}, {100.0, 100.0}})},
    CurveShape{"medium-contrast", "Medium Contrast", "Deepens the shadows and brightens the light tones a little.",
        Through({{0.0, 0.0}, {12.5, 8.5}, {25.0, 22.0}, {50.0, 50.0}, {75.0, 77.0}, {100.0, 100.0}})},
    CurveShape{"strong-contrast", "Strong Contrast", "Medium Contrast, but stronger.",
        Through({{0.0, 0.0}, {12.5, 6.0}, {25.0, 19.5}, {50.0, 50.0}, {75.0, 79.5}, {100.0, 100.0}})},
    CurveShape{"lifted-shadows", "Lifted Shadows", "Brightens the shadows and keeps black.",
        Through({{0.0, 0.0}, {15.0, 23.0}, {40.0, 46.0}, {70.0, 72.0}, {100.0, 100.0}})},
    CurveShape{"faded-film", "Faded Film", "Turns black to dark gray and dims white, like an old print.",
        Through({{0.0, 8.0}, {25.0, 26.0}, {50.0, 51.0}, {75.0, 74.5}, {100.0, 93.0}})}};
static_assert(std::ranges::all_of(kShapes, IsValidToneCurve, &CurveShape::curve));

constexpr std::array<FieldText, kToneCurveCount> kCurves{{
    {"tone-curve-main", "Main Curve", "Shapes the brightness of the whole picture after the tone mapper."},
    {"tone-curve-red", "Red Curve",
        "Shapes red alone, after the main curve. Above the straight line tones turn redder, below it more cyan."},
    {"tone-curve-green", "Green Curve",
        "Shapes green alone, after the main curve. Above the straight line tones turn greener, below it more magenta."},
    {"tone-curve-blue", "Blue Curve",
        "Shapes blue alone, after the main curve. Above the straight line tones turn bluer, below it more yellow."}}};

// The curve on the graph and its point that Input and Output move, the menu's own and not saved. In HDR white is the first
// one that moves both ways.
std::size_t g_curve{};
std::size_t g_point{1};

[[nodiscard]] ToneCurve& CurveIn(HdrSettings& settings, std::size_t curve) noexcept { return settings.toneCurve.curves[curve]; }

[[nodiscard]] ToneCurve& EditedCurve() noexcept { return CurveIn(*CurrentSettingsFrame().draft, g_curve); }

// None for a curve that the player drew.
[[nodiscard]] const CurveShape* ShapeOf(const ToneCurve& curve) noexcept
{
    const auto found = std::ranges::find_if(kShapes, [&curve](const CurveShape& shape) {
        return ToneCurveEndingAt(shape.curve, ToneCurveEndPercent(curve), {}) == curve;
    });
    return found == kShapes.end() ? nullptr : &*found;
}

[[nodiscard]] std::string ShapeKey(const ToneCurve& curve)
{
    const auto* const shape = ShapeOf(curve);
    return shape == nullptr ? std::string{} : std::string{shape->key};
}

void SetShape(ToneCurve& curve, std::string_view key) noexcept
{
    const auto found = std::ranges::find(kShapes, key, [](const CurveShape& shape) { return std::string_view{shape.key}; });
    if (found != kShapes.end()) curve = ToneCurveEndingAt(found->curve, ToneCurveEndPercent(curve), {});
}

[[nodiscard]] ChoiceControl ShapeChoice()
{
    ChoiceControl control{.otherLabel = "Custom"};
    for (const auto& shape : kShapes) control.options.push_back({shape.key, shape.label, shape.description});
    return control;
}

void AddCurveRow(SettingsPageBuilder& page, std::size_t curve)
{
    const auto& text = kCurves[curve];
    // On a scene's page the curve that it follows, which can be the player's own and then has no key.
    const auto standard = page.Defaults().toneCurve.curves[curve];
    SettingRow setting{.id = text.id, .label = text.label, .description = text.description, .control = ShapeChoice(),
        .defaultValue = ShapeKey(standard)};
    setting.binding = BindSetting([curve] { return ShapeKey(CurveIn(*CurrentSettingsFrame().draft, curve)); },
        [curve, standard](const std::string& key) {
            auto& edited = CurveIn(*CurrentSettingsFrame().draft, curve);
            if (key.empty()) edited = standard;
            else SetShape(edited, key);
            return ShapeKey(edited);
        });
    setting.isChanged = [curve, standard] { return CurveIn(*CurrentSettingsFrame().draft, curve) != standard; };
    setting.changedInVisit = [curve] {
        const auto& frame = CurrentSettingsFrame();
        return CurveIn(*frame.draft, curve) != CurveIn(*frame.session, curve);
    };
    // Reset all runs this for every curve and must leave the one on the graph there.
    setting.afterEdit = [curve, standard](const SettingEdit& edit) {
        if (CurveIn(*CurrentSettingsFrame().draft, curve) != standard) SelectToneCurve(curve);
        PublishOnRelease(edit);
    };
    setting.scene = SceneUse{.text = [curve](HdrSettings& settings) {
        const auto* const shape = ShapeOf(CurveIn(settings, curve));
        return std::string{"uses "}.append(shape == nullptr ? "a curve of its own" : shape->label);
    }, .fades = true, .copy = [curve](HdrSettings& to, HdrSettings& from) {
        auto& target = CurveIn(to, curve);
        // HDR's own peak: the one in use belongs to the output on the page.
        const double peak = PeakNitsInUse(from, CurrentSettingsFrame().view->display.usablePeakNits);
        target = ToneCurveEndingAt(CurveIn(from, curve), ToneCurveEndPercent(target), ToneCurveScale::UpTo(peak));
    }, .differs = [curve](HdrSettings& one, HdrSettings& other) { return CurveIn(one, curve) != CurveIn(other, curve); }};
    (void)page.Custom(std::move(setting), [curve] {
        const auto& frame = CurrentSettingsFrame();
        CurveIn(*frame.draft, curve) = CurveIn(*frame.session, curve);
    });
}

struct PointRange
{
    ToneCurvePoint lowest;
    ToneCurvePoint highest;
};

// How far a point can go while the others stay: the ends only up and down, and the curve must not fall.
[[nodiscard]] PointRange RangeOf(const ToneCurve& curve, std::size_t point) noexcept
{
    const auto last = curve.count - 1U;
    PointRange range{curve.points[point], curve.points[point]};
    range.lowest.outputPercent = point == 0U ? 0.0 : curve.points[point - 1U].outputPercent;
    range.highest.outputPercent = point == last ? ToneCurveEndPercent(curve) : curve.points[point + 1U].outputPercent;
    if (point == 0U || point == last) return range;
    range.lowest.inputPercent = curve.points[point - 1U].inputPercent + kMinimumToneCurveGapPercent;
    range.highest.inputPercent = curve.points[point + 1U].inputPercent - kMinimumToneCurveGapPercent;
    return range;
}

// To the 0.1% that the menu shows, or to a limit, which other points can have put on the INI's 0.001%. Two points at the
// smallest distance leave no room, and rounding must not turn those limits around.
[[nodiscard]] double Placed(double percent, double lowest, double highest) noexcept
{
    const double shown = std::round(10.0 * percent) / 10.0;
    return std::round(1000.0 * std::max(lowest, std::min(shown, highest))) / 1000.0;
}

// The selected point's input or output.
SettingRow& AddPointRow(SettingsPageBuilder& page, const FieldText& text, double ToneCurvePoint::* member)
{
    SettingRow setting{.id = text.id, .label = text.label, .description = text.description,
        .control = SliderControl{.maximum = kToneCurvePeakPercent, .format = "%.1f%%"}, .defaultValue = 0.0};
    setting.binding = BindSetting([member] { return EditedCurve().points[SelectedToneCurvePoint()].*member; },
        [member](double percent) {
            auto to = EditedCurve().points[SelectedToneCurvePoint()];
            to.*member = percent;
            return MoveToneCurvePoint(to).*member;
        });
    // The point is the curve's, whose own Reset gives it back.
    setting.isChanged = [] { return false; };
    setting.hasReset = false;
    setting.afterEdit = PublishWhileDragging;
    return page.Custom(std::move(setting), {});
}

void PreparePointRows(SettingsPage& page)
{
    const auto range = RangeOf(EditedCurve(), SelectedToneCurvePoint());
    auto& rows = FindGroup(page, kToneCurveGroup)->settings;
    for (const auto& [id, member] :
        {std::pair{kInputRow, &ToneCurvePoint::inputPercent}, std::pair{kOutputRow, &ToneCurvePoint::outputPercent}})
    {
        auto& slider = std::get<SliderControl>(std::ranges::find(rows, id, &SettingRow::id)->control);
        // A slider needs some room even where the point has none.
        slider.minimum = range.lowest.*member;
        slider.maximum = std::max(range.highest.*member, slider.minimum + 0.01);
    }
}

}  // namespace

std::size_t SelectedToneCurve() noexcept { return g_curve; }

void SelectToneCurve(std::size_t curve) noexcept { g_curve = std::min(curve, kToneCurveCount - 1U); }

const ToneCurve& ShownToneCurve(std::size_t curve) noexcept { return CurveIn(*CurrentSettingsFrame().draft, curve); }

ToneCurveScale ToneCurveScaleInUse() noexcept
{
    const bool sdr = ToneCurveEndPercent(EditedCurve()) == kToneCurveWhitePercent;
    return sdr ? ToneCurveScale{} : ToneCurveScale::UpTo(DisplayPeakInUse());
}

// Another curve, output or Revert can leave fewer points than there were.
std::size_t SelectedToneCurvePoint() noexcept { return std::min(g_point, EditedCurve().count - 1U); }

void SelectToneCurvePoint(std::size_t point) noexcept { g_point = point; }

ToneCurvePoint MoveToneCurvePoint(const ToneCurvePoint& to) noexcept
{
    auto& curve = EditedCurve();
    const auto point = SelectedToneCurvePoint();
    const auto [lowest, highest] = RangeOf(curve, point);
    auto& moved = curve.points[point];
    moved = {Placed(to.inputPercent, lowest.inputPercent, highest.inputPercent),
        Placed(to.outputPercent, lowest.outputPercent, highest.outputPercent)};
    return moved;
}

std::optional<double> WidestToneCurveGap() noexcept
{
    const auto& curve = EditedCurve();
    if (curve.count == kMaximumToneCurvePoints) return std::nullopt;
    std::size_t widest = 1;
    const auto width = [&curve](std::size_t right) {
        return curve.points[right].inputPercent - curve.points[right - 1U].inputPercent;
    };
    for (std::size_t right = 2; right < curve.count; ++right)
        if (width(right) > width(widest)) widest = right;
    return curve.points[widest - 1U].inputPercent + width(widest) / 2.0;
}

bool AddToneCurvePoint(double inputPercent) noexcept
{
    auto& curve = EditedCurve();
    if (curve.count == kMaximumToneCurvePoints) return false;
    const double inside = std::clamp(inputPercent, kMinimumToneCurveGapPercent,
        ToneCurveEndPercent(curve) - kMinimumToneCurveGapPercent);
    const auto right = std::ranges::upper_bound(curve.points.begin(), curve.points.begin() + curve.count, inside, {},
        &ToneCurvePoint::inputPercent);
    const auto [left, next] = std::pair{*(right - 1), *right};
    if (next.inputPercent - left.inputPercent < 2.0 * kMinimumToneCurveGapPercent) return false;
    const double input = Placed(inside, left.inputPercent + kMinimumToneCurveGapPercent,
        next.inputPercent - kMinimumToneCurveGapPercent);
    const auto scale = ToneCurveScaleInUse();
    const double output = scale.Percent(EvaluateToneCurve(FitToneCurve(curve, scale), scale.Level(input)));
    std::shift_right(right, curve.points.end(), 1);
    *right = {input, Placed(output, left.outputPercent, next.outputPercent)};
    ++curve.count;
    g_point = static_cast<std::size_t>(right - curve.points.begin());
    return true;
}

bool ToneCurvePointRemovable(std::size_t point) noexcept { return point > 0U && point + 1U < EditedCurve().count; }

void RemoveToneCurvePoint(std::size_t point) noexcept
{
    if (!ToneCurvePointRemovable(point)) return;
    auto& curve = EditedCurve();
    std::shift_left(curve.points.begin() + static_cast<std::ptrdiff_t>(point), curve.points.end(), 1);
    curve.points[--curve.count] = {};
}

void BuildToneCurvePage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group(kToneCurveGroup, "Curves", "chart-line-up");
    page.GroupAlsoCalled("point curve, RGB curves, S-curve, levels, fade, faded blacks");
    page.Note("Click a curve's name to show it. Click its line to add a point, and drag it. Double-click a point to remove "
              "it. Shift moves a point only up and down, Ctrl only sideways, and Alt finely.");
    for (std::size_t curve = 0; curve < kToneCurveCount; ++curve) AddCurveRow(page, curve);
    AddPointRow(page, {kInputRow, "Input", page.Sdr() ?
        "Brightness of the selected point before the curve. 0% is black and 100% white. The first and the last point keep "
        "theirs." :
        "Brightness of the selected point before the curve. 0% is black, 100% white and 200% the display's peak. The first "
        "and the last point keep theirs."},
        &ToneCurvePoint::inputPercent).isEnabled = [] { return ToneCurvePointRemovable(SelectedToneCurvePoint()); };
    (void)AddPointRow(page, {kOutputRow, "Output", "Brightness that the curve gives the selected point."},
        &ToneCurvePoint::outputPercent);
    page.Table({.lineNames = {"Main Curve", "Red Curve", "Green Curve", "Blue Curve", "Input", "Output"}, .columns = {""}});
    (void)page.Number({"tone-curve-saturation", "Curve Saturation",
        "How much the main curve also changes saturation: more contrast then makes colors stronger, as in photo editors. "
        "0% changes only brightness."},
        {0.0, 100.0, "%.0f%%", 1.0, Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.toneCurve.saturationPercent; });
    page.BeforeEachDraw(PreparePointRows);
}

}  // namespace fo4hdr
