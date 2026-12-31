// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageDrawing.hpp"

#include "FO4Isotope/tonemap/BasecurveCurve.hpp"

#include <DearModdingUI/Draw.h>
#include <DearModdingUI/UI.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

constexpr std::size_t kSamples{96};
// In lines of text, as the menu's rows are, so a wide page does not enlarge the graph.
constexpr float kSide{10.0F};
constexpr float kDotRadius{0.22F};
constexpr float kDotUnderPointer{0.3F};
constexpr float kRingRadius{0.44F};
constexpr float kRingWidth{0.0625F};
constexpr float kNumberSize{0.9F};
// How far the pointer travels before a press on a point becomes a drag.
constexpr float kDragStart{0.15F};

constexpr std::array<const char*, kMaximumBasecurvePoints> kNumbers{"1", "2", "3", "4", "5", "6", "7", "8"};

[[nodiscard]] ui::Vec2 At(const ui::CanvasArea& area, const BasecurvePoint& point) noexcept
{
    return area.At(static_cast<float>(point.inputPercent / 100.0), static_cast<float>(1.0 - point.outputPercent / 100.0));
}

// The nearest point within a line of text from the pointer.
[[nodiscard]] std::optional<std::size_t> PointUnder(const ui::CanvasArea& area)
{
    const auto& curve = ShownBasecurveCurve();
    std::optional<std::size_t> nearest;
    float reach = ui::Metrics().unit;
    for (std::size_t index = 0; index < curve.curvePointCount; ++index)
    {
        const auto at = At(area, curve.curvePoints[index]);
        const float distance = std::hypot(at.x - area.pointer.x, at.y - area.pointer.y);
        if (distance >= reach) continue;
        reach = distance;
        nearest = index;
    }
    return nearest;
}

// A press selects a point, one frame later: a number still being typed into Input or Output is applied after the graph
// in the frame of the press, and belongs to the point selected until then. The point moves once the pointer has
// travelled, and by that much, so that a click alone never changes the curve.
class PointDrag
{
public:
    void Update(const ui::CanvasArea& area)
    {
        if (const auto point = std::exchange(pressed_, std::nullopt)) Select(*point);
        if (area.pressed) Press(area);
        if (!area.held) return Release();
        if (holds_) Move(area);
    }

private:
    void Press(const ui::CanvasArea& area)
    {
        pressed_ = PointUnder(area);
        from_ = area.pointer;
        holds_ = moves_ = false;
    }
    void Select(std::size_t point)
    {
        SelectBasecurvePoint(point);
        start_ = ShownBasecurveCurve().curvePoints[SelectedBasecurvePoint()];
        holds_ = true;
    }
    void Release()
    {
        // Closing the page ends the drag too, and by then has published it.
        if (std::exchange(moves_, false) && SliderHeld()) PublishWhileDragging({.completed = true});
        holds_ = false;
    }
    void Move(const ui::CanvasArea& area)
    {
        const ui::Vec2 travel{area.pointer.x - from_.x, area.pointer.y - from_.y};
        moves_ = moves_ || std::hypot(travel.x, travel.y) >= kDragStart * ui::Metrics().unit;
        if (moves_)
            MoveBasecurvePoint(start_.inputPercent + 100.0 * static_cast<double>(travel.x / area.Width()),
                start_.outputPercent - 100.0 * static_cast<double>(travel.y / area.Height()));
    }

    std::optional<std::size_t> pressed_;
    bool holds_{};
    bool moves_{};
    ui::Vec2 from_{};
    BasecurvePoint start_{};
};

void DrawCurve(ui::Shapes& shapes, const ui::CanvasArea& area, const ui::ThemeTokens& theme)
{
    shapes.Rect(area.min, area.max, theme.muted);
    shapes.Line(area.At(0.0F, 1.0F), area.At(1.0F, 0.0F), theme.muted);
    const auto spline = FitBasecurveSpline(ShownBasecurveCurve());
    if (!spline) return;
    std::array<ui::Vec2, kSamples> line{};
    for (std::size_t sample = 0; sample < kSamples; ++sample)
    {
        const double input = static_cast<double>(sample) / static_cast<double>(kSamples - 1U);
        line[sample] = At(area, {100.0 * input, 100.0 * std::clamp(EvaluateBasecurveSpline(*spline, input), 0.0, 1.0)});
    }
    shapes.Polyline(line, theme.accent, 2.0F);
}

struct PointMark
{
    const char* number;
    ui::Vec2 at;
    std::uint32_t color;
};

// At the upper left of its dot, or at the lower right where the box ends above: a rising curve leaves both clear.
void DrawNumber(ui::Shapes& shapes, const ui::CanvasArea& area, const PointMark& mark)
{
    const float unit = ui::Metrics().unit;
    const auto measured = ui::MeasureText(mark.number);
    const ui::Vec2 size{measured.x * kNumberSize, measured.y * kNumberSize};
    const float gap = unit * (kRingRadius + kRingWidth);
    const float inset = unit * kRingWidth;
    const bool above = mark.at.y - gap - size.y >= area.min.y;
    const float x = above ? mark.at.x - gap - size.x : mark.at.x + gap;
    const float y = above ? mark.at.y - gap - size.y : mark.at.y + gap;
    shapes.Text({std::round(std::clamp(x, area.min.x + inset, area.max.x - inset - size.x)), std::round(y)}, mark.color,
        mark.number, unit * kNumberSize);
}

void DrawPoints(ui::Shapes& shapes, const ui::CanvasArea& area, const ui::ThemeTokens& theme)
{
    const auto& curve = ShownBasecurveCurve();
    const float unit = ui::Metrics().unit;
    const auto under = area.hovered && !area.held ? PointUnder(area) : std::nullopt;
    for (std::size_t index = 0; index < curve.curvePointCount; ++index)
    {
        const bool selected = index == SelectedBasecurvePoint();
        const PointMark mark{kNumbers[index], At(area, curve.curvePoints[index]), selected ? theme.accent : theme.muted};
        shapes.CircleFilled(mark.at, unit * (index == under ? kDotUnderPointer : kDotRadius), mark.color);
        if (selected) shapes.Circle(mark.at, unit * kRingRadius, mark.color, unit * kRingWidth);
        DrawNumber(shapes, area, mark);
    }
}

struct CountButton
{
    const char* id;
    const char* icon;
    const char* tooltip;
};
constexpr CountButton kPlus{"add", "plus",
    "Adds a point and spaces the points evenly from black to white, each read off the curve, so shapes between the "
    "even places can change. Unavailable at 8 points or where the curve would then fall."};
constexpr CountButton kMinus{"remove", "minus",
    "Removes a point and spaces the rest evenly from black to white, each read off the curve, so shapes between the "
    "even places can change. Unavailable at 2 points or where the curve would then fall."};

void DrawCountButton(const CountButton& button, std::size_t count)
{
    const bool pressed = ui::Button({.icon = button.icon, .id = button.id, .tooltip = WithLineBreaks(button.tooltip),
        .style = ui::ButtonStyle::kSubtle, .enabled = BasecurveTakesPointCount(count)});
    if (pressed) SetBasecurvePointCount(count);
}

}  // namespace

void DrawBasecurveGraph()
{
    static PointDrag drag;
    // A square in the middle of the line.
    auto area = ui::Canvas("curve", {.heightUnits = kSide});
    const float margin = std::max((area.Width() - area.Height()) / 2.0F, 0.0F);
    area.min.x += margin;
    area.max.x -= margin;
    drag.Update(area);
    const auto theme = ui::Theme();
    ui::Draw([&](ui::Shapes& shapes) {
        DrawCurve(shapes, area, theme);
        DrawPoints(shapes, area, theme);
    });
}

void DrawBasecurvePoints(const SettingRow& row, const std::string& id)
{
    const ui::Field field{id, {.label = row.label, .help = row.description, .fullSpan = true,
        .changed = SettingChanged(row), .onReset = [&row] { ResetBasecurvePoint(row); }}};
    if (!field) return;
    ui::Layout line{"points", {ui::Units(16.0F), ui::Fit(), ui::Fit(), ui::Fill()}};
    if (!line) return;
    const auto count = ShownBasecurveCurve().curvePointCount;
    // Always eight, so that plus and minus stay under the pointer.
    std::array<ui::ChoiceOption<std::size_t>, kNumbers.size()> points;
    for (std::size_t index = 0; index < points.size(); ++index)
        points[index] = {.value = index, .label = kNumbers[index], .enabled = index < count};
    line.Next();
    auto selected = SelectedBasecurvePoint();
    if (ui::Choice("point", selected, points, {.style = ui::ChoiceStyle::kButtons})) SelectBasecurvePoint(selected);
    line.Next();
    DrawCountButton(kPlus, count + 1U);
    line.Next();
    DrawCountButton(kMinus, count - 1U);
    line.Next();
}

}  // namespace fo4hdr
