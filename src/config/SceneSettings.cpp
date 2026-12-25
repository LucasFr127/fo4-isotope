// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "FO4Isotope/config/SceneSettings.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"
#include "ConfigurationText.hpp"
#include "SceneKeys.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <complex>
#include <format>
#include <numbers>

namespace fo4hdr {
namespace {

// The game widens its climate's sunrise and sunset by this, but neither past midnight.
constexpr double kColorChangeMargin{0.5};
constexpr double kLastHour{23.99};
constexpr double kDegrees{std::numbers::pi / 180.0};

struct Span
{
    double begin;
    double end;
};

// 0 before the span and 1 after it.
[[nodiscard]] double Passed(const Span& hours, double hour) noexcept
{
    // A span without length is a step.
    return std::clamp((hour - hours.begin) / std::max(hours.end - hours.begin, 1.0e-6), 0.0, 1.0);
}

void Apply(HdrSettings& settings, const SceneValueList& values) noexcept
{
    for (const auto& [setting, value] : values) SetSceneSettingValue(settings, setting, value);
}

// A number by day and at night.
struct NightChange
{
    double day;
    double night;
};

[[nodiscard]] double Faded(SceneFade fade, const NightChange& change, double share) noexcept
{
    switch (fade)
    {
    case SceneFade::even: return std::lerp(change.day, change.night, share);
    case SceneFade::mired: return 1.0 / std::lerp(1.0 / change.day, 1.0 / change.night, share);
    default: return change.day;
    }
}

// How far the tints have turned to the night's. Split Tone's Amount scales them, so tints that it hides by day must
// not color the dusk.
[[nodiscard]] double TintShare(const NightChange& amount, double share) noexcept
{
    const double day = (1.0 - share) * std::abs(amount.day);
    const double night = share * std::abs(amount.night);
    return day + night > 0.0 ? night / (day + night) : share;
}

// Around the hue circle, the way from an orange tint to a blue one would pass through green.
void FadeTint(SplitToneTintSettings& tint, const SplitToneTintSettings& night, double share) noexcept
{
    if (tint.hueDegrees == night.hueDegrees && tint.strengthPercent == night.strengthPercent) return;
    const auto color = [](const SplitToneTintSettings& at, double weight) {
        return std::polar(at.strengthPercent * weight, at.hueDegrees * kDegrees);
    };
    const auto mixed = color(tint, 1.0 - share) + color(night, share);
    tint.strengthPercent = std::min(std::abs(mixed), 100.0);
    if (tint.strengthPercent > 0.0) tint.hueDegrees = std::fmod(std::arg(mixed) / kDegrees + 360.0, 360.0);
}

void FadeIn(HdrSettings& settings, const SceneValueList& values, double share) noexcept
{
    if (values.empty() || share <= 0.0) return;
    const auto day = settings;
    Apply(settings, values);
    if (share >= 1.0) return;
    const auto night = settings.splitTone;
    settings = day;
    for (const auto& [setting, value] : values)
        SetSceneSettingValue(settings, setting,
            Faded(SceneSettingFade(setting), {SceneSettingValue(day, setting), value}, share));
    const double tintShare = TintShare({day.splitTone.amountPercent, night.amountPercent}, share);
    for (std::size_t tone = 0; tone < night.tints.size(); ++tone)
        FadeTint(settings.splitTone.tints[tone], night.tints[tone], tintShare);
}

void ApplyPlace(HdrSettings& settings, const SceneSettings& scenes, std::optional<std::size_t> index, bool sdr) noexcept
{
    if (index && *index < scenes.places.size()) Apply(settings, scenes.places[*index].values.Of(sdr));
}

}  // namespace

bool GameRecord::Matches(const GameRecord& other) const noexcept
{
    if (!Known() || number != other.number) return false;
    return EqualsIgnoreCase(plugin, other.plugin);
}

double NightShare(double hour, const std::array<double, 4>& sunTimes) noexcept
{
    const auto [riseBegins, riseEnds, setBegins, setEnds] = sunTimes;
    const double risen = Passed({std::max(riseBegins - kColorChangeMargin, 0.0), riseEnds}, hour);
    const double set = Passed({setBegins, std::min(setEnds + kColorChangeMargin, kLastHour)}, hour);
    return 1.0 - risen * (1.0 - set);
}

std::optional<std::size_t> FindScenePlace(const SceneSettings& scenes, const GameRecord& record) noexcept
{
    const auto found = std::ranges::find_if(
        scenes.places, [&record](const ScenePlace& place) { return place.record.Matches(record); });
    if (found == scenes.places.end()) return std::nullopt;
    return static_cast<std::size_t>(found - scenes.places.begin());
}

ActiveScene FindActiveScene(const SceneSettings& scenes, const GameScene& game) noexcept
{
    ActiveScene scene{.room = FindScenePlace(scenes, game.room)};
    // A room keeps the place it was added with, by which the menu shows it too.
    scene.place = FindScenePlace(scenes, scene.room ? scenes.places[*scene.room].within : game.place);
    const bool chosen = scene.place || scene.room;
    scene.interior = game.interior || chosen;
    // Where Night sets nothing, its steps would only publish the same settings again.
    if (!scene.interior && scenes.night != SceneValues{}) scene.night = game.night;
    return scene;
}

ActiveScene SceneOf(const SceneSettings& scenes, const SceneSelection& selection) noexcept
{
    if (selection.level == SceneLevel::night) return {.night = 1.0};
    auto scene = SceneAbove(scenes, selection);
    if (selection.level == SceneLevel::interior) scene.interior = true;
    if (selection.level == SceneLevel::place) scene.room = selection.place;
    return scene;
}

ActiveScene SceneAbove(const SceneSettings& scenes, const SceneSelection& selection) noexcept
{
    if (selection.level != SceneLevel::place || selection.place >= scenes.places.size()) return {};
    return {.interior = true, .place = FindScenePlace(scenes, scenes.places[selection.place].within)};
}

ActiveScene SceneInPicture(
    const SceneSettings& scenes, const SceneSelection& edited, const GameScene& game) noexcept
{
    return edited.level == SceneLevel::everywhere ? FindActiveScene(scenes, game) : SceneOf(scenes, edited);
}

HdrSettings SettingsInScene(
    const HdrSettings& everyday, const SceneSettings& scenes, const ActiveScene& scene, bool sdr) noexcept
{
    auto settings = everyday;
    if (!scene.interior)
    {
        FadeIn(settings, scenes.night.Of(sdr), scene.night);
        return settings;
    }
    Apply(settings, scenes.interior.Of(sdr));
    ApplyPlace(settings, scenes, scene.place, sdr);
    ApplyPlace(settings, scenes, scene.room, sdr);
    return settings;
}

void KeepSceneEdit(SceneValueList& values, const SceneEdit& edit)
{
    for (std::size_t setting = 0; setting < SceneSettingCount(); ++setting)
    {
        const SceneValue value{setting, SceneSettingValue(edit.after, setting)};
        if (value.value == SceneSettingValue(edit.before, setting)) continue;
        const auto [held, after] = std::ranges::equal_range(values, setting, {}, &SceneValue::setting);
        const auto next = values.erase(held, after);
        const bool follows = value.value == SceneSettingValue(edit.above, setting);
        if (!follows || std::ranges::contains(edit.opened, value)) values.insert(next, value);
    }
}

std::size_t DifferingValueCount(const SceneValueList& values, const HdrSettings& above) noexcept
{
    return static_cast<std::size_t>(std::ranges::count_if(values, [&above](const SceneValue& value) {
        return value.value != SceneSettingValue(above, value.setting);
    }));
}

std::string FormatGameRecord(const GameRecord& record)
{
    return record.Known() ? std::format("{}|{:X}", record.plugin, record.number) : std::string{};
}

std::optional<GameRecord> ParseGameRecord(std::string_view text)
{
    const auto separator = text.rfind('|');
    if (separator == 0 || separator == std::string_view::npos) return std::nullopt;
    const auto digits = text.substr(separator + 1);
    GameRecord record{.plugin = std::string(text.substr(0, separator))};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), record.number, 16);
    if (error != std::errc{} || end != digits.data() + digits.size() || record.number == 0) return std::nullopt;
    return record;
}

}  // namespace fo4hdr
