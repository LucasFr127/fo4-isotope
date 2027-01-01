// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "ColorWheel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace fo4hdr {
namespace {

constexpr double kDegrees{std::numbers::pi / 180.0};
constexpr double kFinePace{0.2};
// Closer to the middle than this a place has no hue of its own.
constexpr double kMiddle{0.005};

[[nodiscard]] WheelPoint At(double hueDegrees, double radius) noexcept
{
    return {radius * std::cos(hueDegrees * kDegrees), radius * std::sin(hueDegrees * kDegrees)};
}

[[nodiscard]] double HueOf(const WheelPoint& place, double otherwise) noexcept
{
    if (std::hypot(place.x, place.y) < kMiddle) return otherwise;
    return std::fmod(std::atan2(place.y, place.x) / kDegrees + 360.0, 360.0);
}

[[nodiscard]] double StrengthAt(double radius) noexcept
{
    return std::clamp(100.0 * radius / kWheelDiscEdge, 0.0, 100.0);
}

}  // namespace

WheelPoint WheelDot(const WheelColor& color) noexcept
{
    return At(color.hueDegrees, kWheelDiscEdge * color.strengthPercent / 100.0);
}

WheelPoint WheelHandle(const WheelColor& color) noexcept
{
    return At(color.hueDegrees, (kWheelRingInside + 1.0) / 2.0);
}

bool OnWheelReset(const WheelPoint& pointer, double reach) noexcept
{
    return std::hypot(pointer.x, pointer.y) > 1.0 &&
        std::hypot(pointer.x - kWheelReset.x, pointer.y - kWheelReset.y) < reach;
}

WheelColor WheelDrag::Press(
    const WheelColor& color, const WheelPoint& pointer, double reach, const WheelKeys& keys) noexcept
{
    ring_ = std::hypot(pointer.x, pointer.y) > (kWheelDiscEdge + kWheelRingInside) / 2.0;
    keys_ = keys;
    pointer_ = pointer;
    color_ = color;
    place_ = ring_ ? WheelHandle(color) : WheelDot(color);
    if (std::hypot(pointer.x - place_.x, pointer.y - place_.y) <= reach) return color_;
    place_ = pointer;
    Take(keys);
    return color_;
}

WheelColor WheelDrag::Move(const WheelPoint& pointer, const WheelKeys& keys) noexcept
{
    // Rounding would change a color that nobody moves.
    if (pointer == pointer_) return color_;
    // A key pressed or let go in the middle of a drag goes on from the dot, which may have left the pointer's way.
    const bool sameHold = keys.keepsHue == keys_.keepsHue && keys.keepsStrength == keys_.keepsStrength;
    if (!ring_ && !sameHold) place_ = WheelDot(color_);
    keys_ = keys;
    const double pace = keys.fine ? kFinePace : 1.0;
    place_.x += pace * (pointer.x - pointer_.x);
    place_.y += pace * (pointer.y - pointer_.y);
    pointer_ = pointer;
    Take(keys);
    return color_;
}

void WheelDrag::Take(const WheelKeys& keys) noexcept
{
    if (!ring_ && keys.keepsHue)
    {
        const auto spoke = At(color_.hueDegrees, 1.0);
        color_.strengthPercent = StrengthAt(place_.x * spoke.x + place_.y * spoke.y);
        return;
    }
    color_.hueDegrees = HueOf(place_, color_.hueDegrees);
    if (!ring_ && !keys.keepsStrength) color_.strengthPercent = StrengthAt(std::hypot(place_.x, place_.y));
}

}  // namespace fo4hdr
