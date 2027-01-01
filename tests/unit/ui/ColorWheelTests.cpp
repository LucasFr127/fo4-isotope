// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "ColorWheel.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cmath>

namespace fo4hdr::tests {
namespace {

constexpr double kReach{0.1};

[[nodiscard]] bool Near(const WheelColor& color, double hueDegrees, double strengthPercent)
{
    const double turn = std::abs(std::remainder(color.hueDegrees - hueDegrees, 360.0));
    return turn < 1.0e-9 && std::abs(color.strengthPercent - strengthPercent) < 1.0e-9;
}

// The place of a color some way from its dot.
[[nodiscard]] WheelPoint Beside(const WheelPoint& place, double right, double up) { return {place.x + right, place.y + up}; }

// Red lies to the right, a quarter turn up is 90 degrees, and full strength ends on the disc's edge.
void CheckWheelPlaces()
{
    const auto right = WheelDot({0.0, 50.0});
    FO4HDR_CHECK(std::abs(right.x - kWheelDiscEdge / 2.0) < 1.0e-12 && std::abs(right.y) < 1.0e-12);
    const auto top = WheelDot({90.0, 100.0});
    FO4HDR_CHECK(std::abs(top.x) < 1.0e-12 && std::abs(top.y - kWheelDiscEdge) < 1.0e-12);
    const auto handle = WheelHandle({180.0, 0.0});
    FO4HDR_CHECK(handle.x < -kWheelRingInside && handle.x > -1.0);
}

// The reset takes what is near it, but never the ring, which a small wheel brings into its reach.
void CheckWheelReset()
{
    FO4HDR_CHECK(OnWheelReset({0.95, 0.9}, 0.25));
    FO4HDR_CHECK(!OnWheelReset({1.3, 0.9}, 0.25));
    const auto handle = WheelHandle({40.0, 50.0});
    FO4HDR_CHECK(OnWheelReset(Beside(handle, 0.1, 0.1), 0.5));
    FO4HDR_CHECK(!OnWheelReset(handle, 0.5));
}

// A press near the dot takes it as it is, and it then moves as far as the pointer. A press elsewhere brings it there.
void CheckDotDrag()
{
    const WheelColor color{40.0, 50.0};
    const auto dot = WheelDot(color);
    WheelDrag drag;
    FO4HDR_CHECK(drag.Press(color, Beside(dot, 0.05, 0.0), kReach, {}) == color);
    FO4HDR_CHECK(drag.Move(Beside(dot, 0.05, 0.0), {}) == color);
    const auto moved = drag.Move(Beside(dot, 0.05, 0.2), {});
    const auto expected = Beside(dot, 0.0, 0.2);
    FO4HDR_CHECK(Near(moved, std::atan2(expected.y, expected.x) * 180.0 / std::acos(-1.0),
        100.0 * std::hypot(expected.x, expected.y) / kWheelDiscEdge));
    FO4HDR_CHECK(Near(drag.Press(color, {0.0, -kWheelDiscEdge / 2.0}, kReach, {}), 270.0, 50.0));
    // Past the edge the strength stays at 100%, and the way back begins where the pointer comes back.
    FO4HDR_CHECK(Near(drag.Move({0.0, -3.0}, {}), 270.0, 100.0));
    FO4HDR_CHECK(Near(drag.Move({0.0, -kWheelDiscEdge / 4.0}, {}), 270.0, 25.0));
    // Over the middle a color keeps the hue it came with.
    FO4HDR_CHECK(Near(drag.Move({0.0, 0.0}, {}), 270.0, 0.0));
}

// The ring turns the hue and leaves the strength, wherever the pointer goes.
void CheckRingDrag()
{
    WheelDrag drag;
    const WheelColor color{0.0, 30.0};
    FO4HDR_CHECK(drag.Press(color, WheelHandle(color), kReach, {}) == color);
    FO4HDR_CHECK(Near(drag.Move(WheelHandle({120.0, 0.0}), {}), 120.0, 30.0));
    FO4HDR_CHECK(Near(drag.Move({0.0, 0.3}, {}), 90.0, 30.0));
    FO4HDR_CHECK(Near(drag.Press(color, WheelHandle({200.0, 0.0}), kReach, {}), 200.0, 30.0));
}

// Shift keeps the hue and Ctrl the strength, and letting go of either does not make the dot jump. Alt slows the dot.
void CheckWheelKeys()
{
    const WheelColor color{0.0, 50.0};
    const auto dot = WheelDot(color);
    WheelDrag drag;
    (void)drag.Press(color, dot, kReach, {});
    const auto stronger = drag.Move(Beside(dot, 0.2, 0.3), {.keepsHue = true});
    FO4HDR_CHECK(Near(stronger, 0.0, 50.0 + 20.0 / kWheelDiscEdge));
    FO4HDR_CHECK(Near(drag.Move(Beside(dot, 0.2, 0.3), {}), stronger.hueDegrees, stronger.strengthPercent));
    (void)drag.Press(color, dot, kReach, {});
    const auto turned = drag.Move(Beside(dot, -dot.x, 0.6), {.keepsStrength = true});
    FO4HDR_CHECK(Near(turned, 90.0, 50.0));
    FO4HDR_CHECK(Near(drag.Move(Beside(dot, -dot.x, 0.6), {}), 90.0, 50.0));
    (void)drag.Press(color, dot, kReach, {});
    FO4HDR_CHECK(Near(drag.Move(Beside(dot, 0.2, 0.0), {.fine = true}), 0.0, 50.0 + 4.0 / kWheelDiscEdge));
    // Without a strength only a hue is left to keep.
    (void)drag.Press({30.0, 0.0}, {0.0, 0.0}, kReach, {});
    FO4HDR_CHECK(Near(drag.Move({0.0, 0.0}, {.keepsStrength = true}), 30.0, 0.0));
}

}  // namespace

void TestColorWheel()
{
    CheckWheelPlaces();
    CheckWheelReset();
    CheckDotDrag();
    CheckRingDrag();
    CheckWheelKeys();
}

}  // namespace fo4hdr::tests
