// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// A color wheel's geometry and what a drag does on it. Nothing here knows the program that draws it.
#pragma once

namespace fo4hdr {

// From the wheel's middle to the right and up, in shares of its radius.
struct WheelPoint
{
    double x{};
    double y{};
    bool operator==(const WheelPoint&) const = default;
};

struct WheelColor
{
    double hueDegrees{};
    double strengthPercent{};
    bool operator==(const WheelColor&) const = default;
};

// A strength of 100% lies on the disc's edge. The ring around the disc turns the hue alone.
inline constexpr double kWheelDiscEdge{0.84};
inline constexpr double kWheelRingInside{0.905};

// Red lies to the right, and the hue rises against the clock.
[[nodiscard]] WheelPoint WheelDot(const WheelColor& color) noexcept;
[[nodiscard]] WheelPoint WheelHandle(const WheelColor& color) noexcept;

// Beside the ring's upper right.
inline constexpr WheelPoint kWheelReset{0.92, 0.88};
// Whether the pointer is on the reset, which reaches this far in shares of the radius. On a small wheel that goes over the
// ring, whose handle must stay free.
[[nodiscard]] bool OnWheelReset(const WheelPoint& pointer, double reach) noexcept;

struct WheelKeys
{
    bool keepsHue{};
    bool keepsStrength{};
    bool fine{};
};

// The dot or the handle moves from where it is, by as much as the pointer does, so that a press on it changes nothing.
// A press elsewhere brings it to the pointer first.
class WheelDrag
{
public:
    // How near the pointer takes the dot or the handle as it is, in shares of the radius.
    [[nodiscard]] WheelColor Press(
        const WheelColor& color, const WheelPoint& pointer, double reach, const WheelKeys& keys) noexcept;
    [[nodiscard]] WheelColor Move(const WheelPoint& pointer, const WheelKeys& keys) noexcept;

private:
    void Take(const WheelKeys& keys) noexcept;

    bool ring_{};
    WheelKeys keys_{};
    WheelPoint pointer_{};
    // Where the dot or the handle would be without its limits.
    WheelPoint place_{};
    WheelColor color_{};
};

}  // namespace fo4hdr
