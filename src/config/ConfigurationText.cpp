// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ConfigurationText.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/config/PluginConfiguration.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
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

namespace {

// Pairs of numbers, Input:Output, separated by commas; nullopt for more than there is room for and for anything else.
template <class Point, std::size_t Count>
[[nodiscard]] std::optional<std::size_t> ParsePoints(std::string_view text, std::array<Point, Count>& points)
{
    std::string compact;
    std::ranges::copy_if(text, std::back_inserter(compact), [](char letter) { return letter != ' ' && letter != '\t'; });
    std::size_t count = 0;
    for (const auto item : compact | std::views::split(','))
    {
        const std::string_view pair(item.begin(), item.end());
        const auto colon = pair.find(':');
        if (colon == std::string_view::npos || count == Count) return std::nullopt;
        const auto input = ParseNumber(pair.substr(0, colon));
        const auto output = ParseNumber(pair.substr(colon + 1));
        if (!input || !output) return std::nullopt;
        points[count++] = {*input, *output};
    }
    return count;
}

}  // namespace

bool ParseBasecurveCurve(std::string_view text, BasecurveParameters& target)
{
    auto parsed = target;
    parsed.curvePoints = {};
    const auto count = ParsePoints(text, parsed.curvePoints);
    parsed.curvePointCount = count.value_or(0);
    if (!count || !IsValidBasecurveCurve(parsed)) return false;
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

bool ParseToneCurve(std::string_view text, double endPercent, ToneCurve& target)
{
    ToneCurve parsed{.points = {}};
    const auto count = ParsePoints(text, parsed.points);
    if (!count || *count == 0U) return false;
    parsed.count = *count;
    for (auto& [input, output] : parsed.points)
    {
        input = CanonicalNumber(input, false);
        output = CanonicalNumber(output, false);
    }
    if (!IsValidToneCurve(parsed) || ToneCurveEndPercent(parsed) != endPercent) return false;
    target = parsed;
    return true;
}

std::string FormatToneCurve(const ToneCurve& curve)
{
    std::string text;
    for (const auto& point : curve.points | std::views::take(curve.count))
        text += (text.empty() ? "" : ", ") + FormatNumber(point.inputPercent, false) + ':' +
            FormatNumber(point.outputPercent, false);
    return text;
}

namespace {

// The name of a choice from a list in enumeration order.
template <class Choice, std::size_t Count>
[[nodiscard]] std::string_view NameOf(const std::string_view (&names)[Count], Choice choice) noexcept
{
    const auto index = static_cast<std::size_t>(choice);
    return index < Count ? names[index] : "unknown";
}

}  // namespace

std::string_view ToString(ProductionToneMapperAlgorithm algorithm) noexcept
{
    // Basecurve's three workflows share one token, and its Workflow key selects among them.
    static constexpr std::string_view names[kProductionToneMapperAlgorithmCount]{"ACES2", "AgX", "GT7", "Vanilla",
        "OpenDRT", "spektrafilm", "Sigmoid", "flim", "Basecurve", "Basecurve", "Basecurve", "3DCF"};
    return NameOf(names, algorithm);
}

std::string_view ToString(ColorGradingMethod method) noexcept { return NameOf({"RgbRatio", "Affine"}, method); }
std::string_view ToString(ColorGradingCurve curve) noexcept { return NameOf({"Gamma22", "sRGB"}, curve); }
std::string_view ToString(SaturationMethod method) noexcept { return NameOf({"Luminance", "Perceptual"}, method); }
std::string_view ToString(AgxLook look) noexcept { return NameOf({"Standard", "Punchy"}, look); }
std::string_view ToString(OpenDrtLook look) noexcept
{
    return NameOf({"Standard", "Arriba", "Sylvan", "Colorful", "Aery", "Dystopic", "Umbra"}, look);
}
std::string_view ToString(SigmoidLook look) noexcept
{
    return NameOf({"Standard", "Aces100NitLike", "NeutralGray", "Reinhard", "Smooth"}, look);
}
std::string_view ToString(FlimLook look) noexcept { return NameOf({"Standard", "Nostalgia", "Silver"}, look); }
std::string_view ToString(SigmoidChannelMode mode) noexcept { return NameOf({"PerChannel", "RgbRatio"}, mode); }
std::string_view ToString(PluginConfigurationError error) noexcept
{
    return NameOf({"none", "file-unavailable"}, error);
}
std::string_view ToString(ConfigurationRepairKind kind) noexcept
{
    return NameOf({"renamed", "defaulted", "clamped", "dropped", "updated"}, kind);
}

}  // namespace fo4hdr
