// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "ToneCurveDrag.hpp"
#include "SettingsPages.hpp"

#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fo4hdr {
namespace {

// In lines of the menu's text: how near the pointer takes a point or the line, and how far it travels before a press
// becomes a drag, so that a click alone never moves a point.
constexpr double kReach{0.8};
constexpr double kDragStart{0.15};
constexpr double kFinePace{0.2};
constexpr double kDoubleClickSeconds{0.4};

[[nodiscard]] const ToneCurve& EditedCurve() noexcept { return ShownToneCurve(SelectedToneCurve()); }

[[nodiscard]] double Distance(const GraphPlace& from, const GraphPlace& to) noexcept
{
    return std::hypot(to.x - from.x, to.y - from.y);
}

[[nodiscard]] ToneCurvePoint PointAt(const GraphPlace& place) noexcept
{
    const auto scale = ToneCurveScaleInUse();
    return {scale.Percent(scale.top * place.x), scale.Percent(scale.top * place.y)};
}

// A press acts one frame later: a number still being typed is applied after the graph in the frame of the press, and
// belongs to the point selected until then.
class PointDrag
{
public:
    void Follow(const GraphPointer& pointer)
    {
        if (const auto press = std::exchange(press_, std::nullopt)) Take(*press);
        if (pointer.pressed)
        {
            press_ = Press{pointer, ToneCurvePointUnder(pointer)};
            holds_ = false;
        }
        if (!pointer.held) Release();
        else if (holds_) Move(pointer);
    }

private:
    struct Press
    {
        GraphPointer pointer;
        // Before a typed number moves it away.
        std::optional<std::size_t> point;
    };
    struct Click
    {
        std::size_t point{kMaximumToneCurvePoints};
        double seconds{};
    };

    void Take(const Press& press)
    {
        if (press.point)
        {
            if (ClicksAgain({*press.point, press.pointer.seconds}) && ToneCurvePointRemovable(*press.point))
                return Remove(*press.point);
            SelectToneCurvePoint(*press.point);
        }
        else if (!Add(press.pointer)) return;
        holds_ = true;
        moves_ = false;
        last_ = press.pointer;
        StartFromPoint();
    }
    // Whether this is the second of two clicks on a point.
    [[nodiscard]] bool ClicksAgain(const Click& click) noexcept
    {
        const auto last = std::exchange(click_, click);
        return last.point == click.point && click.seconds - last.seconds < kDoubleClickSeconds;
    }
    void Remove(std::size_t point) noexcept
    {
        click_ = {};
        RemoveToneCurvePoint(point);
        RequestSettingsCommit();
    }
    [[nodiscard]] bool Add(const GraphPointer& pointer)
    {
        // The click that adds a point is not the first of two that remove it.
        click_ = {};
        const auto place = ToneCurveLineUnder(pointer);
        const bool added = place && AddToneCurvePoint(PointAt(*place).inputPercent);
        if (added) PublishWhileDragging({.changed = true});
        return added;
    }
    void StartFromPoint() noexcept { start_ = place_ = PlaceOnGraph(EditedCurve().points[SelectedToneCurvePoint()]); }
    void Move(const GraphPointer& pointer)
    {
        moves_ = moves_ || Distance(last_.at, pointer.at) >= kDragStart * pointer.line;
        if (!moves_) return;
        // Neither is a drag.
        click_ = {};
        // A key pressed or let go in the middle of a drag goes on from the point, which may have left the pointer's way.
        const bool sameHold = pointer.keepsInput == last_.keepsInput && pointer.keepsOutput == last_.keepsOutput;
        if (!sameHold) StartFromPoint();
        const double pace = pointer.fine ? kFinePace : 1.0;
        place_.x += pace * (pointer.at.x - last_.at.x);
        place_.y += pace * (pointer.at.y - last_.at.y);
        last_ = pointer;
        const auto before = EditedCurve().points[SelectedToneCurvePoint()];
        const auto after = MoveToneCurvePoint(
            PointAt({pointer.keepsInput ? start_.x : place_.x, pointer.keepsOutput ? start_.y : place_.y}));
        PublishWhileDragging({.changed = after != before});
    }
    void Release()
    {
        // Closing the page ends the drag too, and by then has published it.
        if (std::exchange(holds_, false) && SliderHeld()) PublishWhileDragging({.completed = true});
    }

    std::optional<Press> press_;
    Click click_{};
    bool holds_{};
    bool moves_{};
    GraphPointer last_{};
    // Where the point was, and where it would be without its limits.
    GraphPlace start_{};
    GraphPlace place_{};
};
PointDrag g_drag;

}  // namespace

GraphPlace PlaceOnGraph(const ToneCurvePoint& point) noexcept
{
    const auto scale = ToneCurveScaleInUse();
    return {scale.Level(point.inputPercent) / scale.top, scale.Level(point.outputPercent) / scale.top};
}

GraphLine ToneCurveLine(const ToneCurve& curve) noexcept
{
    GraphLine line{};
    const auto scale = ToneCurveScaleInUse();
    const auto fit = FitToneCurve(curve, scale);
    for (std::size_t sample = 0; sample < line.size(); ++sample)
    {
        const double x = static_cast<double>(sample) / static_cast<double>(line.size() - 1U);
        line[sample] = {x, std::min(EvaluateToneCurve(fit, scale.top * x) / scale.top, 1.0)};
    }
    return line;
}

std::optional<std::size_t> ToneCurvePointUnder(const GraphPointer& pointer) noexcept
{
    const auto& curve = EditedCurve();
    std::optional<std::size_t> nearest;
    double reach = kReach * pointer.line;
    for (std::size_t point = 0; point < curve.count; ++point)
    {
        const double distance = Distance(PlaceOnGraph(curve.points[point]), pointer.at);
        if (distance >= reach) continue;
        reach = distance;
        nearest = point;
    }
    return nearest;
}

std::optional<GraphPlace> ToneCurveLineUnder(const GraphPointer& pointer) noexcept
{
    if (EditedCurve().count == kMaximumToneCurvePoints) return std::nullopt;
    const auto nearest = std::ranges::min(ToneCurveLine(EditedCurve()), {},
        [&pointer](const GraphPlace& place) { return Distance(place, pointer.at); });
    if (Distance(nearest, pointer.at) >= kReach * pointer.line) return std::nullopt;
    return nearest;
}

void DragOnToneCurve(const GraphPointer& pointer) noexcept { g_drag.Follow(pointer); }

void EndToneCurveDrag() noexcept { g_drag = {}; }

}  // namespace fo4hdr
