// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace fo4hdr {
namespace {

using Matrix = std::array<std::array<double, 3>, 3>;

// Derived from the specified primaries and D65 by solving the XYZ white scale.
// Binary32 coefficients keep CPU operator construction aligned with GPU math.
// https://www.itu.int/rec/R-REC-BT.709-6-201506-I/en
// https://www.itu.int/rec/R-REC-BT.2020-2-201510-I/en
constexpr Matrix primaryTransform{{
    {0.627403895934699F, 0.329283038377884F, 0.043313065687417F},
    {0.069097289358232F, 0.919540395075459F, 0.011362315566309F},
    {0.016391438875150F, 0.088013307877226F, 0.895595253247624F}
}};

// Invert the rounded forward transform for comparison round trips.
constexpr Matrix comparisonTransform{{
    {1.6604909457791666, -0.5876410948776531, -0.0728498646690886},
    {-0.12455046636659303, 1.1328998802803918, -0.008349422033247976},
    {-0.01815076427030725, -0.10057889487266629, 1.118729662272663}
}};

LinearRgb Transform(const Matrix& matrix, LinearRgb rgb) noexcept
{
    const auto channel = [&](const auto& row) {
        return row[0] * rgb.red + row[1] * rgb.green + row[2] * rgb.blue;
    };
    return {channel(matrix[0]), channel(matrix[1]), channel(matrix[2])};
}

double BoundLight(double nits, double ceiling) noexcept
{
    return nits > 0.0 ? std::min(nits, ceiling) : 0.0;
}

bool IsMetricInput(LinearRgb value) noexcept
{
    const auto valid = [](double channel) {
        return std::isfinite(channel) && channel >= 0.0 && channel <= 10000.0;
    };
    return valid(value.red) && valid(value.green) && valid(value.blue);
}

LinearRgb ConvertToItp(LinearRgb value) noexcept
{
    // Normative double-precision BT.2124 matrices; T is one-half Ct.
    // https://www.itu.int/rec/R-REC-BT.2124-0-201901-I/en
    constexpr Matrix rgbToLms{{
        {1688.0 / 4096.0, 2146.0 / 4096.0, 262.0 / 4096.0},
        {683.0 / 4096.0, 2951.0 / 4096.0, 462.0 / 4096.0},
        {99.0 / 4096.0, 309.0 / 4096.0, 3688.0 / 4096.0}
    }};
    constexpr Matrix lmsToItp{{
        {2048.0 / 4096.0, 2048.0 / 4096.0, 0.0},
        {6610.0 / 8192.0, -13613.0 / 8192.0, 7003.0 / 8192.0},
        {17933.0 / 4096.0, -17390.0 / 4096.0, -543.0 / 4096.0}
    }};
    return Transform(lmsToItp, EncodeSt2084Pq(Transform(rgbToLms, value)));
}

}  // namespace

LinearRgb ConvertBt709ToBt2020(LinearRgb value) noexcept
{
    return Transform(primaryTransform, value);
}

LinearRgb ConvertBt2020ToBt709(LinearRgb value) noexcept
{
    return Transform(comparisonTransform, value);
}

LinearRgb ContainBt2020Nits(LinearRgb value, double displayPeakNits) noexcept
{
    if (!(displayPeakNits > 0.0 && displayPeakNits <= 10000.0)) return {};
    return {BoundLight(value.red, displayPeakNits),
        BoundLight(value.green, displayPeakNits),
        BoundLight(value.blue, displayPeakNits)};
}

namespace {

// Moves the color toward its own luminance until the lowest channel is zero.
[[nodiscard]] LinearRgb ContractToNonNegative(LinearRgb value) noexcept
{
    const double luminance = 0.2126 * value.red + 0.7152 * value.green + 0.0722 * value.blue;
    if (!(luminance > 0.0)) return {};
    const double lowest = std::min({value.red, value.green, value.blue});
    if (lowest >= 0.0) return value;
    const double scale = luminance / (luminance - lowest);
    // The contraction zeroes the lowest channel only up to rounding.
    const auto contract = [luminance, scale](double channel) {
        return std::max(luminance + (channel - luminance) * scale, 0.0);
    };
    return {contract(value.red), contract(value.green), contract(value.blue)};
}

[[nodiscard]] double EncodeSignedGamma22(double value) noexcept
{
    return std::copysign(std::pow(std::abs(value), 1.0 / 2.2), value);
}

}  // namespace

LinearRgb EncodeHostedScene(
    LinearRgb bt2020Nits, double hostPaperWhiteNits, bool containBt709) noexcept
{
    if (!(std::isfinite(hostPaperWhiteNits) && hostPaperWhiteNits > 0.0)) return {};
    // Contain storage as the shader does: NaN to zero, the rest to FP16's finite range.
    const auto relative = [hostPaperWhiteNits](double nits) {
        const double value = nits / hostPaperWhiteNits;
        return std::isnan(value) ? 0.0 : std::clamp(value, -65504.0, 65504.0);
    };
    auto linear = ConvertBt2020ToBt709(
        {relative(bt2020Nits.red), relative(bt2020Nits.green), relative(bt2020Nits.blue)});
    if (containBt709) linear = ContractToNonNegative(linear);
    return {EncodeSignedGamma22(linear.red), EncodeSignedGamma22(linear.green),
        EncodeSignedGamma22(linear.blue)};
}

double EncodeSt2084Pq(double nits) noexcept
{
    // Inverse display EOTF, BT.2100 Table 4; the scene operator runs earlier.
    // https://www.itu.int/rec/R-REC-BT.2100-3-202502-I/en
    const double light = BoundLight(nits, 10000.0) / 10000.0;
    const double power = std::pow(light, 2610.0 / 16384.0);
    const double ratio = (3424.0 / 4096.0 + power * (2413.0 / 128.0)) /
        (1.0 + power * (2392.0 / 128.0));
    return std::clamp(std::pow(ratio, 2523.0 / 32.0), 0.0, 1.0);
}

LinearRgb EncodeSt2084Pq(LinearRgb nits) noexcept
{
    return {EncodeSt2084Pq(nits.red), EncodeSt2084Pq(nits.green),
        EncodeSt2084Pq(nits.blue)};
}

double DeltaEItpBt2020Nits(LinearRgb reference, LinearRgb candidate) noexcept
{
    if (!IsMetricInput(reference) || !IsMetricInput(candidate))
        return std::numeric_limits<double>::infinity();
    const auto a = ConvertToItp(reference);
    const auto b = ConvertToItp(candidate);
    return 720.0 * std::hypot(a.red - b.red, a.green - b.green, a.blue - b.blue);
}

std::uint16_t QuantizeR10Unorm(double encoded) noexcept
{
    // D3D FLOAT-to-UNORM uses nearest integer after range containment.
    // https://learn.microsoft.com/en-us/windows/win32/direct3d10/d3d10-graphics-programming-guide-resources-data-conversion
    return static_cast<std::uint16_t>(
        std::floor(BoundLight(encoded, 1.0) * 1023.0 + 0.5));
}

double NormalizeR10Unorm(std::uint16_t code) noexcept
{
    return std::min<double>(code, 1023.0) / 1023.0;
}

}  // namespace fo4hdr
