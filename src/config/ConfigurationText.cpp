// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ConfigurationText.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iterator>
#include <ranges>
#include <system_error>

namespace fo4hdr {

std::string FormatNumber(double value, bool precise)
{
    std::array<char, 64> buffer{};
    auto* const end = buffer.data() + buffer.size();
    const auto result = precise ?
        std::to_chars(buffer.data(), end, value) :
        std::to_chars(buffer.data(), end, value, std::chars_format::fixed, 3);
    // Fixed notation overflows only far outside every range. Returning nothing
    // lets CanonicalNumber keep the value, which the clamp then bounds.
    if (result.ec != std::errc{}) return {};
    std::string text(buffer.data(), result.ptr);
    if (!precise)
    {
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
    }
    return text == "-0" ? std::string{"0"} : text;
}

std::optional<double> ParseNumber(std::string_view text) noexcept
{
    // from_chars takes no plus sign; strip one, but not before a minus sign.
    if (text.starts_with('+') && !text.starts_with("+-")) text.remove_prefix(1);
    double number{};
    const auto* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(number))
        return std::nullopt;
    return number;
}

double CanonicalNumber(double value, bool precise)
{
    return precise ? value : ParseNumber(FormatNumber(value, false)).value_or(value);
}

bool ParseBasecurveCurve(std::string_view text, BasecurveParameters& target)
{
    auto parsed = target;
    parsed.curvePoints = {};
    parsed.curvePointCount = 0;
    std::string compact;
    std::ranges::copy_if(text, std::back_inserter(compact), [](char letter) { return letter != ' ' && letter != '\t'; });
    for (const auto item : compact | std::views::split(','))
    {
        const std::string_view pair(item.begin(), item.end());
        const auto colon = pair.find(':');
        if (colon == std::string_view::npos || parsed.curvePointCount == kMaximumBasecurvePoints) return false;
        const auto input = ParseNumber(pair.substr(0, colon));
        const auto output = ParseNumber(pair.substr(colon + 1));
        if (!input || !output) return false;
        parsed.curvePoints[parsed.curvePointCount++] = {*input, *output};
    }
    if (!IsValidBasecurveCurve(parsed)) return false;
    target = parsed;
    return true;
}

std::string FormatBasecurveCurve(const BasecurveParameters& parameters)
{
    // Every digit: the menu stops a point within 1e-10 of where the curve would start to fall,
    // and a 0.001 rounding could move it past there.
    std::string text;
    for (const auto& point : parameters.curvePoints | std::views::take(parameters.curvePointCount))
        text += (text.empty() ? "" : ", ") + FormatNumber(point.inputPercent, true) + ':' +
            FormatNumber(point.outputPercent, true);
    return text;
}

}  // namespace fo4hdr
