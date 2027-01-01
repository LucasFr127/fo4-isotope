// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageDrawing.hpp"

#include "DeclaredSettings.hpp"
#include "ToneCurveDrag.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

// In lines of text, as the menu's rows are.
constexpr float kSide{17.5F};
constexpr float kSideInWindow{14.5F};
// Around the graph, for the halves of the points on its corners, which a press must reach too.
constexpr float kEdge{0.4F};
constexpr float kBarHeight{0.45F};
constexpr float kNameSize{0.72F};
constexpr float kUnderGraph{0.25F + kBarHeight + 0.2F + kNameSize};
constexpr float kLabelSize{0.85F};
constexpr float kDotRadius{0.24F};
constexpr float kSelectedRadius{0.32F};
constexpr std::array<std::uint32_t, kToneCurveCount> kColors{0U, 0xF05050FFU, 0x40C850FFU, 0x5088FFFFU};

[[nodiscard]] constexpr std::uint32_t WithAlpha(std::uint32_t color, std::uint32_t alpha) noexcept
{
    return (color & 0xFFFFFF00U) | alpha;
}

[[nodiscard]] const ToneCurve& EditedCurve() noexcept { return ShownToneCurve(SelectedToneCurve()); }

// The graph on the screen.
struct Plot
{
    ui::Vec2 min{};
    float side{};

    [[nodiscard]] ui::Vec2 At(const GraphPlace& place) const noexcept
    {
        return {min.x + side * static_cast<float>(place.x), min.y + side * static_cast<float>(1.0 - place.y)};
    }
    [[nodiscard]] ui::Vec2 Max() const noexcept { return {min.x + side, min.y + side}; }
};

[[nodiscard]] GraphPointer PointerOn(const Plot& plot, const ui::CanvasArea& area) noexcept
{
    return {.at = {(area.pointer.x - plot.min.x) / plot.side, 1.0 - (area.pointer.y - plot.min.y) / plot.side},
        .line = ui::Metrics().unit / plot.side, .pressed = area.pressed, .held = area.held,
        .seconds = ui::Time().seconds, .keepsInput = KeyHeld(VK_SHIFT), .keepsOutput = KeyHeld(VK_CONTROL),
        .fine = KeyHeld(VK_MENU)};
}

// How much of the picture that the curve gets has each level, which Isotope measures only while a page asks for it.
// Null until then, and where the menu has no image.
[[nodiscard]] const dmui::Image* Histogram()
{
    // Never destroyed: the menu can be gone when the game ends.
    static auto& image = *new dmui::Image;
    static const ID3D11ShaderResourceView* shown{};
    const auto& frame = CurrentSettingsFrame();
    frame.renderer->requestToneCurveHistogram(static_cast<std::uint32_t>(SelectedToneCurve()));
    auto* const view = frame.view->toneCurveHistogram;
    if (view == nullptr) return nullptr;
    if (view != std::exchange(shown, view) || ImageGone(image)) image = MenuClient().CreateImageFromD3D11(view);
    return DrawnImage(image);
}

// One frame of the graph.
class GraphPainter
{
public:
    GraphPainter(ui::Shapes& shapes, const Plot& plot) noexcept : shapes_(shapes), plot_(plot) {}

    void Paint(const dmui::Image* histogram)
    {
        shapes_.RectFilled(plot_.min, plot_.Max(), theme_.rowAlt);
        const auto color = ColorOf(SelectedToneCurve());
        if (histogram != nullptr) shapes_.Image(*histogram, plot_.min, plot_.Max(), {.tint = WithAlpha(color, 0x40U)});
        DrawGrid();
        DrawGrays();
        DrawNames();
        for (std::size_t curve = 0; curve < kToneCurveCount; ++curve)
            if (curve != SelectedToneCurve()) DrawOther(curve);
        DrawLine(EditedCurve(), color, 2.5F);
    }

    // The points, with what the pointer would do to them.
    void PaintPoints(const ui::CanvasArea& area)
    {
        const auto pointer = PointerOn(plot_, area);
        const auto under = area.hovered || area.held ? ToneCurvePointUnder(pointer) : std::nullopt;
        const auto& curve = EditedCurve();
        for (std::size_t point = 0; point < curve.count; ++point) DrawPoint(curve.points[point], under == point);
        const auto& selected = curve.points[SelectedToneCurvePoint()];
        DrawDot(shapes_, plot_.At(PlaceOnGraph(selected)), kSelectedRadius, theme_.accent);
        if (area.held || under == SelectedToneCurvePoint()) DrawLabel(selected);
        else if (area.hovered && !under) DrawNewPoint(pointer);
    }

private:
    [[nodiscard]] std::uint32_t ColorOf(std::size_t curve) const noexcept
    {
        return curve == 0U ? theme_.text : kColors[curve];
    }
    [[nodiscard]] double PlaceOf(double level) const noexcept { return level / top_; }
    [[nodiscard]] double PlaceOfStops(double stops) const noexcept { return PlaceOf(ToneCurveLevel(std::exp2(stops))); }

    void DrawLine(const ToneCurve& curve, std::uint32_t color, float thickness)
    {
        std::array<ui::Vec2, kToneCurveSamples> line{};
        std::ranges::transform(ToneCurveLine(curve), line.begin(), [this](const GraphPlace& place) { return plot_.At(place); });
        shapes_.Polyline(line, color, thickness);
    }
    void DrawOther(std::size_t curve)
    {
        if (IsStraightToneCurve(ShownToneCurve(curve))) return;
        DrawLine(ShownToneCurve(curve), WithAlpha(ColorOf(curve), 0x70U), 1.5F);
    }
    void DrawPoint(const ToneCurvePoint& point, bool underPointer)
    {
        DrawDot(shapes_, plot_.At(PlaceOnGraph(point)), underPointer ? kSelectedRadius : kDotRadius,
            ColorOf(SelectedToneCurve()));
    }
    // Where a press would add one.
    void DrawNewPoint(const GraphPointer& pointer)
    {
        if (const auto place = ToneCurveLineUnder(pointer))
            shapes_.Circle(plot_.At(*place), unit_ * kSelectedRadius, ColorOf(SelectedToneCurve()), 1.5F);
    }

    void Cross(double place, std::uint32_t alpha)
    {
        const auto color = WithAlpha(theme_.muted, alpha);
        shapes_.Line(plot_.At({place, 0.0}), plot_.At({place, 1.0}), color);
        shapes_.Line(plot_.At({0.0, place}), plot_.At({1.0, place}), color);
    }
    // Lines at quarters of white and, above white, at every stop.
    void DrawGrid()
    {
        for (const double quarter : {0.25, 0.5, 0.75}) Cross(PlaceOf(quarter), 0x38U);
        if (top_ > 1.0) Cross(PlaceOf(1.0), 0x90U);
        for (double stops = 1.0; PlaceOfStops(stops) < 1.0; ++stops) Cross(PlaceOfStops(stops), 0x38U);
        shapes_.Line(plot_.At({0.0, 0.0}), plot_.At({1.0, 1.0}), WithAlpha(theme_.muted, 0x70U));
        shapes_.Rect(plot_.min, plot_.Max(), theme_.muted);
    }

    // The grays that the levels are, up to white, which is all that the menu can show. Each step goes on to the right
    // end, since steps that only touch would leave seams.
    void DrawGrays()
    {
        constexpr std::size_t steps{64};
        const float bar = plot_.Max().y + 0.25F * unit_;
        for (std::size_t step = 0; step < steps; ++step)
        {
            const double place = static_cast<double>(step) / static_cast<double>(steps);
            const auto gray = static_cast<std::uint32_t>(std::lround(255.0 * std::min(top_ * place, 1.0)));
            shapes_.RectFilled({plot_.At({place, 0.0}).x, bar}, {plot_.Max().x, bar + kBarHeight * unit_},
                gray << 24U | gray << 16U | gray << 8U | 0xFFU);
        }
    }

    // The most telling names first: one that would touch another is left out.
    void DrawNames()
    {
        DrawName(top_ > 1.0 ? "Peak" : "White", 1.0);
        DrawName("Black", 0.0);
        if (top_ > 1.0) DrawName("White", PlaceOf(1.0));
        DrawName("Middle gray", PlaceOf(ToneCurveLevel(0.18)));
        for (int stops = 1; PlaceOfStops(stops) < 1.0; ++stops) DrawName(std::format("+{} EV", stops), PlaceOfStops(stops));
    }
    void DrawName(const std::string& name, double place)
    {
        const float width = kNameSize * ui::MeasureText(name).x;
        const float left = std::clamp(plot_.At({place, 0.0}).x - width / 2.0F, plot_.min.x, plot_.Max().x - width);
        const float gap = 0.4F * unit_;
        const bool touches = std::ranges::any_of(names_, [&](const auto& other) {
            return left < other.second + gap && left + width + gap > other.first;
        });
        if (touches) return;
        names_.emplace_back(left, left + width);
        shapes_.Text({std::round(left), std::round(plot_.Max().y + (0.45F + kBarHeight) * unit_)}, theme_.muted, name,
            kNameSize * unit_);
    }

    // What the point does. The line, which never falls, passes neither under it to the right nor over it to the left.
    void DrawLabel(const ToneCurvePoint& point)
    {
        const auto text = std::format("{:.1f}% to {:.1f}%", point.inputPercent, point.outputPercent);
        const auto measured = ui::MeasureText(text);
        const ui::Vec2 size{kLabelSize * measured.x + 0.6F * unit_, kLabelSize * measured.y + 0.3F * unit_};
        const auto at = plot_.At(PlaceOnGraph(point));
        const float gap = 0.7F * unit_;
        const bool right = at.x + gap + size.x < plot_.Max().x;
        const float x = right ? at.x + gap : std::max(at.x - gap - size.x, plot_.min.x);
        const float under = at.y + gap;
        const float over = at.y - gap - size.y;
        const float y = (right ? under + size.y < plot_.Max().y : over < plot_.min.y) ? under : over;
        shapes_.RectFilled({x, y}, {x + size.x, y + size.y}, kCanvasShade, 0.25F * unit_);
        shapes_.Text({std::round(x + 0.3F * unit_), std::round(y + 0.15F * unit_)}, kCanvasWhite, text, kLabelSize * unit_);
    }

    ui::Shapes& shapes_;
    const Plot& plot_;
    double top_{ToneCurveScaleInUse().top};
    ui::ThemeTokens theme_{ui::Theme()};
    float unit_{ui::Metrics().unit};
    // From where to where the names under the graph go.
    std::vector<std::pair<float, float>> names_;
};

void DrawGraph(bool window)
{
    const float unit = ui::Metrics().unit;
    // As wide as its cell was in the frame before, which the menu only tells with the canvas.
    static float width{kSide};
    const float side = std::min(width - 2.0F * kEdge, window ? kSideInWindow : kSide);
    const auto area = ui::Canvas("tone-curve-graph", {.heightUnits = kEdge + side + kUnderGraph});
    // The menu gives no place to a page that shows only what its search found.
    if (area.Width() <= 0.0F) return;
    width = area.Width() / unit;
    const Plot plot{{area.min.x + std::max(area.Width() - side * unit, 0.0F) / 2.0F, area.min.y + kEdge * unit}, side * unit};
    DragOnToneCurve(PointerOn(plot, area));
    const auto* const histogram = Histogram();
    ui::Draw([&](ui::Shapes& shapes) {
        GraphPainter painter(shapes, plot);
        painter.Paint(histogram);
        painter.PaintPoints(area);
    });
}

[[nodiscard]] bool PointButton(const char* id, const char* icon, const char* tooltip, bool enabled)
{
    return ui::Button({.icon = icon, .id = id, .tooltip = tooltip, .style = ui::ButtonStyle::kSubtle, .enabled = enabled});
}

// The same on buttons, for players without a mouse.
void DrawPointButtons()
{
    ui::Layout buttons{"points", {ui::Fit(), ui::Fit(), ui::Fit(), ui::Fit(), ui::Fill()}};
    if (!buttons) return;
    const auto point = SelectedToneCurvePoint();
    const auto gap = WidestToneCurveGap();
    buttons.Next();
    if (PointButton("previous", "caret-left", "Selects the point before.", point > 0U)) SelectToneCurvePoint(point - 1U);
    buttons.Next();
    const bool more = point + 1U < EditedCurve().count;
    if (PointButton("next", "caret-right", "Selects the next point.", more)) SelectToneCurvePoint(point + 1U);
    buttons.Next();
    if (PointButton("add", "plus", "Adds a point where the others leave the most room, up to 8.", gap.has_value()) &&
        AddToneCurvePoint(*gap))
        RequestSettingsCommit();
    buttons.Next();
    if (PointButton("remove", "minus", "Removes this point. The two at the ends stay.", ToneCurvePointRemovable(point)))
    {
        RemoveToneCurvePoint(point);
        RequestSettingsCommit();
    }
    buttons.Next();
}

void DrawControls(const SettingGroup& group, const PageView& view)
{
    const std::array columns{ui::Column{.cell = ui::Units(TableNameWidth(view) + 0.5F)}, ui::Column{}};
    ui::Table lines{"tone-curve-lines", {.noHeader = true, .columns = columns}};
    if (!lines) return;
    for (std::size_t line = 0; line < group.table->Cells(); ++line)
    {
        const auto& row = group.settings[line];
        lines.Next();
        if (line == kToneCurveCount)
        {
            ui::Text(std::format("Point {} of {}", SelectedToneCurvePoint() + 1U, EditedCurve().count));
            lines.Next();
            DrawPointButtons();
            lines.Next();
        }
        if (line >= kToneCurveCount) ui::Text(row.label);
        else if (ui::Selectable(row.label, line == SelectedToneCurve())) SelectToneCurve(line);
        lines.Next();
        const auto id = ListedId(view.id, row.id);
        if (view.declared.Contains(id)) DrawDeclaredSetting(row, id, std::nullopt, true);
    }
}

}  // namespace

void DrawToneCurve(const SettingGroup& group, const PageView& view)
{
    ui::Layout halves{"tone-curve", {ui::Fill(1.05F), ui::Fill()}};
    if (!halves) return;
    halves.Next();
    DrawGraph(view.window);
    halves.Next();
    DrawControls(group, view);
}

}  // namespace fo4hdr
