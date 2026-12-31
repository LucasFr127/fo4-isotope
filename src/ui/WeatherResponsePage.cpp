// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SettingsPages.hpp"

#include "SettingsStatus.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <optional>
#include <string_view>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }
[[nodiscard]] const WeatherLutResponseView& Response() noexcept
{
    return CurrentSettingsFrame().view->weatherLutResponse;
}

[[nodiscard]] bool ResponseActive() noexcept
{
    return EffectiveWeatherGradeResponse(Draft()).enabled;
}

using ChannelField = WeatherGradeChannel& (*)(HdrSettings&);

// One channel's names and row ids, so both channels share one layout.
struct ChannelText
{
    const char* group;
    const char* name;
    const char* icon;
    const char* advancedGroup;
    const char* advancedLabel;
    const char* base;
    const char* gain;
    const char* minimum;
    const char* maximum;
    const char* intercept;
    std::array<const char*, 4> coefficients;
    ChannelField channel;
};

constexpr ChannelText kLuminance{"luminance", "Luminance", "circle", "advanced-luminance", "Advanced Luminance",
    "luminance-base", "luminance-gain", "luminance-minimum", "luminance-maximum",
    "luminance-intercept",
    {"luminance-sunlight", "luminance-glare", "luminance-ambient", "luminance-color-change"},
    [](HdrSettings& settings) -> WeatherGradeChannel& {
        return settings.weatherGradeResponse.luminance;
    }};
constexpr ChannelText kColor{"color", "Color", "circle", "advanced-color", "Advanced Color",
    "color-base", "color-gain", "color-minimum", "color-maximum", "color-intercept",
    {"color-sunlight", "color-glare", "color-ambient", "color-color-change"},
    [](HdrSettings& settings) -> WeatherGradeChannel& {
        return settings.weatherGradeResponse.color;
    }};
constexpr std::array<const char*, 4> kCoefficientLabels{
    "Sunlight", "Glare", "Ambient", "Sunlight Color Change"};
constexpr SliderRange kCoefficientRange{
    -kMaximumWeatherGradeCoefficient, kMaximumWeatherGradeCoefficient, "%+.3f"};

// One of the formula's numbers. They reach so far both ways that a slider would step over most useful changes.
SettingRow& AddFormulaRow(SettingsPageBuilder& page, const FieldText& text, SettingField<double> field)
{
    auto& row = page.Number(text, kCoefficientRange, std::move(field));
    std::get<SliderControl>(row.control).dragSpeed = 0.1F;
    row.isEnabled = ResponseActive;
    return row;
}

[[nodiscard]] SettingField<double> ChannelValue(ChannelField channel, double WeatherGradeChannel::* value)
{
    return [channel, value](HdrSettings& settings) -> double& { return channel(settings).*value; };
}

// Minimum Retention never passes Maximum Retention, and the reverse.
void Bound(SettingRow& setting, ChannelField channel, bool minimum)
{
    setting.binding = BindSetting(
        [channel, minimum] {
            const auto& value = channel(Draft());
            return minimum ? value.minimum : value.maximum;
        },
        [channel, minimum](double requested) {
            auto& value = channel(Draft());
            return minimum ? value.minimum = std::min(requested, value.maximum) :
                value.maximum = std::max(requested, value.minimum);
        });
}

void AddChannel(SettingsPageBuilder& page, const ChannelText& text)
{
    page.Group(text.group, text.name, text.icon);
    page.Number({text.base, "Baseline",
        "Retention at 0x Response Amount. 100% keeps the full grade."},
        {0.0, 100.0, "%.1f%%"}, ChannelValue(text.channel, &WeatherGradeChannel::base))
        .isEnabled = ResponseActive;
    page.Number({text.gain, "Response Amount",
        "Scales the calibrated change added to Baseline. 0x adds none; 1x adds it in full."},
        {0.0, kMaximumWeatherGradeGain, "%.2fx"},
        ChannelValue(text.channel, &WeatherGradeChannel::gain))
        .isEnabled = ResponseActive;
    auto& minimum = page.Number({text.minimum, "Minimum Retention",
        "The lowest retention allowed."}, {0.0, 100.0, "%.1f%%"},
        ChannelValue(text.channel, &WeatherGradeChannel::minimum));
    Bound(minimum, text.channel, true);
    minimum.isEnabled = ResponseActive;
}

void AddAdvancedChannel(SettingsPageBuilder& page, const ChannelText& text, bool explain)
{
    page.Group(text.advancedGroup, text.advancedLabel, "wrench", false);
    if (explain)
        page.Note("Retention = Baseline + Response Amount x (formula - 100), "
            "kept between Minimum and Maximum Retention. The formula is Intercept plus each "
            "weather input times its weight.");
    auto& maximum = page.Number({text.maximum, "Maximum Retention",
        "The highest retention allowed."}, {0.0, 100.0, "%.1f%%"},
        ChannelValue(text.channel, &WeatherGradeChannel::maximum));
    Bound(maximum, text.channel, false);
    maximum.isEnabled = ResponseActive;
    AddFormulaRow(page, {text.intercept, "Intercept", "The formula value before the weather inputs are added."},
        ChannelValue(text.channel, &WeatherGradeChannel::intercept));
    for (std::size_t index = 0; index < kCoefficientLabels.size(); ++index)
        AddFormulaRow(page, {text.coefficients[index], kCoefficientLabels[index],
            "Weight of this averaged weather input. Negative values lower the retention as the "
            "input rises."},
            [channel = text.channel, index](HdrSettings& settings) -> double& {
                return channel(settings).coefficients[index];
            });
}

[[nodiscard]] TextLine Muted(std::string text) { return {std::move(text), TextTone::muted}; }

template <std::size_t Size>
[[nodiscard]] std::string_view BoundedText(const std::array<char, Size>& text) noexcept
{
    const auto end = std::find(text.begin(), text.end(), '\0');
    if (end == text.end()) return {};
    return {text.data(), static_cast<std::size_t>(end - text.begin())};
}

[[nodiscard]] TextTable::Cell ContributorIdentity(const ImageSpaceIdentity& identity, std::uint32_t contexts)
{
    const auto key = BoundedText(identity.key);
    const auto editorId = BoundedText(identity.editorId);
    const auto name = editorId.empty() ? key : editorId;
    if (name.empty()) return {Muted("ImageSpace unavailable")};
    return {{std::string{name}},
        Muted(std::format("{:08X}, {} weather slot{}", identity.formId, contexts, contexts == 1U ? "" : "s"))};
}

[[nodiscard]] bool IsValidNativeWeight(float weight) noexcept
{
    return std::isfinite(weight) && weight >= 0.0F && weight <= 1.0F;
}

[[nodiscard]] TextTable::Cell ContributorResponse(const WeatherLutResponseView& view, std::size_t index)
{
    TextTable::Cell lines;
    if (view.gradingBypassed) lines = {Muted("Bypassed")};
    else
    {
        const auto& response = view.resolved[index];
        if (std::isfinite(response.luminancePercent) && std::isfinite(response.colorPercent))
            lines = {{std::format("L {:.1f}% / C {:.1f}%", response.luminancePercent, response.colorPercent)}};
        else lines = {Muted("Response unavailable")};
        const bool automatic = (view.automaticSlots & (1U << index)) != 0;
        lines.push_back(Muted(automatic ? "Automatic" : "Fallback Grade"));
        if (automatic) return lines;
    }
    const auto* const reason = view.fallbackReasons[index];
    if (reason != nullptr && reason[0] != '\0') lines.push_back({reason});
    return lines;
}

// The draw skips the LUT identity checks that fill the table while the response is off.
[[nodiscard]] std::string NoContributors()
{
    return ResponseActive() ? "" : "Contributors are not checked while Weather Response is off.";
}

[[nodiscard]] std::vector<std::vector<TextTable::Cell>> Contributors()
{
    const auto& view = Response();
    std::vector<std::vector<TextTable::Cell>> lines;
    for (std::size_t index = 0; index < view.currentLuts.size(); ++index)
    {
        const auto weight = view.currentLuts[index].weight;
        lines.push_back({ContributorIdentity(view.currentImageSpaces[index], view.referencingContexts[index]),
            {IsValidNativeWeight(weight) ? TextLine{std::format("{:.1f}%", static_cast<double>(weight) * 100.0)} :
                                           Muted("Invalid")},
            ContributorResponse(view, index)});
    }
    return lines;
}

// The scene state takes its explanation's tone; Active alone is a success.
[[nodiscard]] TextTone SceneTone(StatusSeverity severity, bool success) noexcept
{
    if (severity == StatusSeverity::error) return TextTone::error;
    if (severity == StatusSeverity::warning) return TextTone::warning;
    return success ? TextTone::success : TextTone::normal;
}

// While an SDR operator holds the response on, the switch shows on and cannot change.
void AddEnabled(SettingsPageBuilder& page)
{
    auto& enabled = page.Toggle({"weather-enabled", "Enabled",
        "Sets the grade's luminance and color response per weather ImageSpace. "
        "Other scenes use the Fallback Grade settings. When off, only Grade Luminance and "
        "Grade Color set how much grading applies."},
        [](HdrSettings& settings) -> bool& { return settings.weatherGradeResponse.enabled; });
    enabled.binding.get = [] { return SettingValue{ResponseActive()}; };
    enabled.isEnabled = [] { return !OperatorForcesWeatherResponse(Draft()); };
    enabled.noteNow = []() -> std::optional<RowNote> {
        if (!OperatorForcesWeatherResponse(Draft())) return std::nullopt;
        return InfoNote("Kept on by Weather Response (Recommended) on the Global Tone Mapping page.",
            SettingLink{"global-tone-mapping", SdrWeatherResponseRow(Draft().productionAlgorithm),
                "Weather Response (Recommended)"});
    };
}

// The current scene's state, with its explanation as the row's feedback. While the
// response is off the switch above says so, and the row shows only a bypass, which
// no other row reports.
void AddCurrentScene(SettingsPageBuilder& page)
{
    auto& scene = page.Value({"current-scene", "Current Scene",
        "Whether Weather Response reaches the current scene's color grading."}, [] {
            const auto state = WeatherResponseStatus(Response());
            // No success tone while the page says the settings have no effect.
            const auto success = state.detail.text == nullptr &&
                ColorSettingsStatus(*CurrentSettingsFrame().view).text == nullptr;
            return TextLine{state.value, SceneTone(state.detail.severity, success)};
        });
    scene.isVisible = [] { return ResponseActive() || Response().gradingBypassed; };
    scene.noteNow = []() -> std::optional<RowNote> {
        const auto detail = WeatherResponseStatus(Response()).detail;
        if (detail.text == nullptr) return std::nullopt;
        return NoteOf(detail);
    };
}

}  // namespace

void BuildWeatherResponsePage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.Group("master", "Master", "faders");
    AddEnabled(page);
    AddCurrentScene(page);
    AddChannel(page, kLuminance);
    AddChannel(page, kColor);
    AddAdvancedChannel(page, kLuminance, true);
    AddAdvancedChannel(page, kColor, false);
    page.Group("contributors", "Current Contributors", "list", false);
    page.Table(TextTable{.columns = {"ImageSpace", "Weight", "Response"}, .lines = Contributors,
        .instead = NoContributors});
}

}  // namespace fo4hdr
