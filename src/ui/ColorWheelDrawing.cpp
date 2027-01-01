// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "PageDrawing.hpp"

#include "ColorWheel.hpp"
#include "DeclaredSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace fo4hdr {
namespace {

namespace ui = dmui::ui;

// In lines of text, as the menu's rows are.
constexpr float kHeight{9.4F};
constexpr float kHeightInWindow{7.2F};
constexpr float kMargin{0.3F};
constexpr float kReach{1.0F};
constexpr float kDotRadius{0.36F};
constexpr float kHandleRadius{0.24F};

constexpr float kResetReach{0.8F};
constexpr float kResetSize{0.95F};

constexpr std::uint32_t kGuide{0xFFFFFF50U};
// Phosphor's arrow-counter-clockwise.
constexpr char32_t kResetIcon{0xE038};

constexpr std::uint32_t kImageEdge{512};
// The gray that the disc tints: at the strongest blue its largest channel just reaches white.
constexpr double kDiscGray{0.3};
constexpr double kRingLevel{0.8};

using Rgb = std::array<double, 3>;

// sRGB's code.
[[nodiscard]] std::uint8_t Coded(double light) noexcept
{
    const double bounded = std::clamp(light, 0.0, 1.0);
    const double code = bounded <= 0.0031308 ? 12.92 * bounded : 1.055 * std::pow(bounded, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::lround(255.0 * code));
}

[[nodiscard]] Rgb DiscColor(const WheelColor& color) noexcept
{
    auto rgb = SplitToneGain(color.hueDegrees, color.strengthPercent);
    for (auto& channel : rgb) channel *= kDiscGray;
    return rgb;
}

// Stronger than any tint, to tell the hues apart.
[[nodiscard]] Rgb RingColor(double hueDegrees) noexcept
{
    auto rgb = SplitToneGain(hueDegrees, 120.0);
    const double largest = std::max({rgb[0], rgb[1], rgb[2]});
    for (auto& channel : rgb) channel *= kRingLevel / largest;
    return rgb;
}

// The disc shows a gray under each tint, and the ring its hue, both with soft edges.
[[nodiscard]] std::array<std::uint8_t, 4> WheelPixel(const WheelPoint& place) noexcept
{
    constexpr double pixels{kImageEdge / 2.0};
    const double radius = std::hypot(place.x, place.y);
    const auto cover = [](double inside) { return std::clamp(inside * pixels + 0.5, 0.0, 1.0); };
    const double disc = cover(kWheelDiscEdge - radius);
    const double ring = std::min(cover(radius - kWheelRingInside), cover(1.0 - 1.0 / pixels - radius));
    const double hue = std::atan2(place.y, place.x) * 180.0 / std::numbers::pi;
    const auto rgb = disc > 0.0 ? DiscColor({hue, 100.0 * std::min(radius / kWheelDiscEdge, 1.0)}) : RingColor(hue);
    return {Coded(rgb[0]), Coded(rgb[1]), Coded(rgb[2]), static_cast<std::uint8_t>(std::lround(255.0 * std::max(disc, ring)))};
}

[[nodiscard]] dmui::Image MakeWheelImage()
{
    std::vector<std::uint8_t> pixels(std::size_t{kImageEdge} * kImageEdge * 4U);
    auto* pixel = pixels.data();
    for (std::uint32_t row = 0; row < kImageEdge; ++row)
        for (std::uint32_t column = 0; column < kImageEdge; ++column)
        {
            const auto color = WheelPixel(
                {2.0 * (column + 0.5) / kImageEdge - 1.0, 1.0 - 2.0 * (row + 0.5) / kImageEdge});
            pixel = std::ranges::copy(color, pixel).out;
        }
    return MenuClient().CreateImage(
        {.width = kImageEdge, .height = kImageEdge, .data = pixels.data(), .byteCount = pixels.size()});
}

// Null where the menu has none. One that a new render device took away is made again.
[[nodiscard]] const dmui::Image* WheelImage()
{
    // Never destroyed: the menu can be gone when the game ends.
    static auto& image = *new dmui::Image(MakeWheelImage());
    if (ImageGone(image)) image = MakeWheelImage();
    return DrawnImage(image);
}

// A wheel on the screen.
struct Circle
{
    ui::Vec2 middle{};
    float radius{};

    [[nodiscard]] ui::Vec2 At(const WheelPoint& place) const noexcept
    {
        return {middle.x + radius * static_cast<float>(place.x), middle.y - radius * static_cast<float>(place.y)};
    }
    [[nodiscard]] WheelPoint PlaceOf(const ui::Vec2& at) const noexcept
    {
        return {(at.x - middle.x) / radius, (middle.y - at.y) / radius};
    }
};

// The two settings that a wheel edits.
struct WheelRows
{
    const SettingRow& hue;
    const SettingRow& strength;

    [[nodiscard]] WheelColor Color() const
    {
        return {std::get<double>(hue.binding.get()), std::get<double>(strength.binding.get())};
    }
    void Set(const WheelColor& color) const
    {
        const bool changed = color != Color();
        (void)hue.binding.set(color.hueDegrees);
        (void)strength.binding.set(color.strengthPercent);
        PublishWhileDragging({.changed = changed});
    }
    void Reset() const
    {
        ResetStoredValue(hue);
        ResetStoredValue(strength);
    }
    [[nodiscard]] bool Changed() const { return SettingChanged(hue) || SettingChanged(strength); }
};

struct WheelUse
{
    const SettingRow* row{};
    // A press acts one frame later: a number still being typed is applied after the wheels in the frame of the press.
    std::optional<WheelPoint> pressed{};
    bool resets{};
    WheelDrag drag{};
};
WheelUse g_use;

[[nodiscard]] WheelKeys KeysHeld() noexcept
{
    return {.keepsHue = KeyHeld(VK_SHIFT), .keepsStrength = KeyHeld(VK_CONTROL), .fine = KeyHeld(VK_MENU)};
}

[[nodiscard]] bool OnReset(const ui::CanvasArea& area, const Circle& circle)
{
    return OnWheelReset(circle.PlaceOf(area.pointer), kResetReach * ui::Metrics().unit / circle.radius);
}

void Press(const WheelRows& rows, const ui::CanvasArea& area, const Circle& circle)
{
    const auto place = circle.PlaceOf(area.pointer);
    if (OnReset(area, circle) && rows.Changed()) g_use = {.row = &rows.hue, .resets = true};
    else if (std::hypot(place.x, place.y) < 1.0 + kMargin * ui::Metrics().unit / circle.radius)
        g_use = {.row = &rows.hue, .pressed = place};
}

void Follow(const WheelRows& rows, const ui::CanvasArea& area, const Circle& circle)
{
    if (g_use.resets)
    {
        g_use = {};
        return rows.Reset();
    }
    const auto keys = KeysHeld();
    if (const auto pressed = std::exchange(g_use.pressed, std::nullopt))
        rows.Set(g_use.drag.Press(rows.Color(), *pressed, kReach * ui::Metrics().unit / circle.radius, keys));
    if (area.held) return rows.Set(g_use.drag.Move(circle.PlaceOf(area.pointer), keys));
    PublishWhileDragging({.completed = true});
    g_use = {};
}

void DrawColors(ui::Shapes& shapes, const Circle& circle)
{
    const float radius = circle.radius;
    if (const auto* const image = WheelImage())
        shapes.Image(*image, {circle.middle.x - radius, circle.middle.y - radius},
            {circle.middle.x + radius, circle.middle.y + radius});
    else
        for (const double edge : {kWheelDiscEdge, kWheelRingInside, 1.0})
            shapes.Circle(circle.middle, radius * static_cast<float>(edge), ui::Theme().muted);
    shapes.Line(circle.At({-kWheelDiscEdge, 0.0}), circle.At({kWheelDiscEdge, 0.0}), kGuide);
    shapes.Line(circle.At({0.0, -kWheelDiscEdge}), circle.At({0.0, kWheelDiscEdge}), kGuide);
}

void DrawDotAndHandle(ui::Shapes& shapes, const Circle& circle, const WheelColor& color, bool held)
{
    const auto dot = circle.At(WheelDot(color));
    const auto handle = circle.At(WheelHandle(color));
    shapes.Line(circle.middle, handle, held ? kCanvasWhite : kGuide, held ? 2.0F : 1.0F);
    DrawDot(shapes, handle, kHandleRadius, kCanvasWhite);
    DrawDot(shapes, dot, kDotRadius, kCanvasWhite);
    const auto fill = DiscColor(color);
    shapes.CircleFilled(dot, ui::Metrics().unit * (kDotRadius - 0.12F),
        std::uint32_t{Coded(fill[0])} << 24U | std::uint32_t{Coded(fill[1])} << 16U |
            std::uint32_t{Coded(fill[2])} << 8U | 0xFFU);
}

void DrawReset(ui::Shapes& shapes, const ui::CanvasArea& area, const Circle& circle)
{
    const float unit = ui::Metrics().unit;
    const auto theme = ui::Theme();
    const auto at = circle.At(kWheelReset);
    const bool under = area.hovered && OnReset(area, circle);
    const float size = unit * kResetSize * (under ? 1.15F : 1.0F);
    shapes.Text({at.x - size / 2.0F, at.y - size / 2.0F}, under ? theme.text : theme.icon, IconText(kResetIcon).data(), size);
}

void DrawWheel(const WheelRows& rows, const ui::CanvasArea& area, const Circle& circle)
{
    ui::Draw([&](ui::Shapes& shapes) {
        DrawColors(shapes, circle);
        DrawDotAndHandle(shapes, circle, rows.Color(), g_use.row == &rows.hue);
        if (rows.Changed()) DrawReset(shapes, area, circle);
    });
}

}  // namespace

void DrawSplitToneWheels(const SettingGroup& group, const PageView& view)
{
    const auto tones = group.table->columns.size();
    std::vector<DMUI_LayoutCell> cells(tones + 1U, ui::Fill());
    // A table's cells have a margin, which a layout's have not.
    cells.front() = ui::Units(TableNameWidth(view) + 0.7F);
    ui::Layout wheels{group.id + "-wheels", cells};
    if (!wheels) return;
    wheels.Next();
    for (std::size_t tone = 0; tone < tones; ++tone)
    {
        wheels.Next();
        const WheelRows rows{group.settings[tone], group.settings[tones + tone]};
        const auto area = ui::Canvas(rows.hue.id + "-wheel", {.heightUnits = view.window ? kHeightInWindow : kHeight});
        // The menu gives no place to a page that shows only what its search found.
        if (area.Width() <= 0.0F) continue;
        const float margin = kMargin * ui::Metrics().unit;
        const Circle circle{area.At(0.5F, 0.5F), std::max(std::min(area.Width(), area.Height()) / 2.0F - margin, 1.0F)};
        if (area.pressed) Press(rows, area, circle);
        else if (g_use.row == &rows.hue) Follow(rows, area, circle);
        DrawWheel(rows, area, circle);
    }
}

void EndWheelDrag() noexcept { g_use = {}; }

}  // namespace fo4hdr
