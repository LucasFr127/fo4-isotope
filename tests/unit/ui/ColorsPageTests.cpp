// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace fo4hdr::tests {
namespace {

[[nodiscard]] std::string Choice(const TestPage& page, std::string_view id)
{
    return std::get<std::string>(page.Row(id).binding.get());
}

// Light Source stores nothing: it names the light both sliders match, reads Custom beside any
// other, and a choice sets both. The row counts as changed only while a slider is.
void TestLightSource()
{
    TestPage colors(BuildColorsPage);
    FO4HDR_CHECK((colors.RowIds("white-balance") ==
        Ids{"temperature", "tint", "auto-white-balance", "light-source", "light-temperature", "light-tint"}));
    const auto& source = colors.Row("light-source");
    const auto& control = std::get<dmui::ChoiceSettingControl>(source.control);
    Ids lights;
    for (const auto& option : control.options) lights.push_back(option.label);
    FO4HDR_CHECK((lights == Ids{"Tungsten", "Fluorescent", "Sunlight", "Daylight", "Shade"}));
    FO4HDR_CHECK(control.unmatchedLabel == "Custom" && Choice(colors, "light-source") == "daylight");
    FO4HDR_CHECK(!source.isModified() && !source.isDirty());
    (void)source.binding.set(std::string{"shade"});
    FO4HDR_CHECK(source.isModified() && source.isDirty());
    colors.draft.lightTint = 1.0;
    FO4HDR_CHECK(Choice(colors, "light-source").empty() && source.isModified());
}

// Every light sets both sliders to its own white, and choosing one publishes it.
void TestLightSourceValues()
{
    TestPage colors(BuildColorsPage);
    const auto& source = colors.Row("light-source");
    const auto& lights = std::get<dmui::ChoiceSettingControl>(source.control).options;
    constexpr std::array<std::pair<double, double>, 5> whites{
        {{2856.0, 0.0}, {4220.0, 4.0}, {5500.0, 0.0}, {6500.0, 0.0}, {7500.0, 0.0}}};
    for (std::size_t i = 0; i < whites.size(); ++i)
    {
        const auto& light = lights[i].value;
        FO4HDR_CHECK(std::get<std::string>(source.binding.set(light)) == light);
        FO4HDR_CHECK((std::pair{colors.draft.lightTemperatureKelvin, colors.draft.lightTint} == whites[i]));
    }
    FO4HDR_CHECK(!colors.commitRequested);
    source.onEdit({lights[0].value, true, true});
    FO4HDR_CHECK(colors.commitRequested);
}

// Auto White Balance says that the game's light is missing only while it is used, and only for itself.
void TestAutoWhiteBalanceRow()
{
    TestPage colors(BuildColorsPage);
    colors.view.sceneLightStatus = {"Not found.", StatusSeverity::warning};
    FO4HDR_CHECK(colors.Enabled("auto-white-balance") && !colors.Noted("auto-white-balance"));
    (void)colors.Row("auto-white-balance").binding.set(40.0);
    FO4HDR_CHECK(colors.draft.autoWhiteBalancePercent == 40.0 && colors.Noted("auto-white-balance"));
    const auto note = colors.Row("auto-white-balance").resolveFeedback();
    FO4HDR_CHECK(note && note->message.contains("so Auto White Balance has no effect"));
    colors.view.sceneLightStatus = {};
    FO4HDR_CHECK(!colors.Noted("auto-white-balance"));
}

// Light Source's own Reset returns to Daylight and leaves Temperature, White Balance's takes all
// six rows, and Reset all the page.
void TestLightSourceResets()
{
    for (const bool sdr : {false, true})
    {
        TestPage colors(BuildColorsPage, sdr);
        const auto defaults = colors.draft;
        colors.draft.lightTint = 1.0;
        colors.draft.temperature = 30.0;
        colors.draft.autoWhiteBalancePercent = 50.0;
        colors.ResetRows({"light-source"});
        FO4HDR_CHECK(Choice(colors, "light-source") == "daylight" && colors.draft.temperature == 30.0);
        colors.draft.lightTemperatureKelvin = 3000.0;
        FO4HDR_CHECK(colors.ResetEnabled("white-balance"));
        colors.PressReset("white-balance");
        FO4HDR_CHECK(colors.draft == defaults && !colors.ResetEnabled("white-balance"));
        colors.draft.lightTint = -40.0;
        colors.ResetAll();
        FO4HDR_CHECK(colors.draft == defaults);
    }
}

// Colorize keeps luminance by itself, so it disables Preserve Luminance, and only that row, even
// at Amount 0%. Reset all still restores it, with the tints the table edits.
void TestSplitToneRows()
{
    TestPage colors(BuildColorsPage);
    colors.draft.splitTone.amountPercent = 0.0;
    constexpr std::string_view rows[]{"split-tone-amount", "split-tone-balance", "split-tone-smoothness",
        "split-tone-colorize"};
    for (const bool colorize : {false, true})
    {
        colors.draft.splitTone.colorize = colorize;
        FO4HDR_CHECK(std::ranges::all_of(rows, [&](auto id) { return colors.Enabled(id); }));
        FO4HDR_CHECK(colors.Enabled("split-tone-preserve-luminance") != colorize);
    }
    colors.draft.splitTone.preserveLuminance = true;
    colors.draft.splitTone.tints[1] = {120.0, 60.0, 2.5};
    const auto& range = colors.Row("split-tone-midtones-range");
    FO4HDR_CHECK(std::get<double>(range.binding.get()) == 2.5 && range.isModified());
    colors.ResetAll();
    FO4HDR_CHECK(colors.draft == HdrSettings{});
}

// A panel's Reset covers its table, and only its own: Split Tone's takes the tints with the
// rows below them, the one Colorize disables included, and Hues' works while Per Hue is off.
void TestTablePanelResets()
{
    TestPage colors(BuildColorsPage);
    for (const auto* section : {"split-tone", "color-balance"})
        FO4HDR_CHECK(colors.HasReset(section) && !colors.ResetEnabled(section));
    colors.draft.splitTone.tints[2].strengthPercent = 40.0;
    FO4HDR_CHECK(colors.ResetEnabled("split-tone") && !colors.ResetEnabled("color-balance"));
    colors.draft.splitTone.preserveLuminance = true;
    colors.draft.splitTone.colorize = true;
    colors.draft.colorBalance[1].offset = 0.01;
    colors.PressReset("split-tone");
    FO4HDR_CHECK((colors.draft.splitTone == SplitToneSettings{}));
    FO4HDR_CHECK(colors.draft.colorBalance[1].offset == 0.01 && colors.commitRequested);
    colors.PressReset("color-balance");
    FO4HDR_CHECK((colors.draft == HdrSettings{}));

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.regions[3].hueDegrees = 5.0;
    FO4HDR_CHECK(!perHue.draft.perHue.enabled && perHue.ResetEnabled("hues"));
    perHue.PressReset("hues");
    FO4HDR_CHECK((perHue.draft == HdrSettings{}));
}

// The new sliders reach both ends of their settings, and each cell of the tints' table edits its
// own part of its own tint.
void TestColorSliders()
{
    TestPage colors(BuildColorsPage);
    struct Slider { std::string_view id; double minimum; double maximum; };
    for (const auto& [id, minimum, maximum] : {Slider{"light-temperature", 1800.0, 20000.0},
             Slider{"light-tint", -100.0, 100.0}, Slider{"film-saturation", 0.0, 100.0},
             Slider{"neon-colors", 0.0, 100.0}, Slider{"split-tone-amount", -100.0, 100.0},
             Slider{"split-tone-midtones-hue", 0.0, 360.0},
             Slider{"split-tone-midtones-strength", 0.0, 100.0},
             Slider{"split-tone-midtones-range", -2.0, 4.0}})
    {
        const auto& range = std::get<dmui::DoubleSettingControl>(colors.Row(id).control).range;
        FO4HDR_CHECK(range && range->minimum == minimum && range->maximum == maximum);
    }
    auto& tints = colors.draft.splitTone.tints;
    tints = {{{10.0, 20.0, -1.0}, {120.0, 60.0, 2.5}, {200.0, 30.0, 1.5}}};
    constexpr std::array<std::string_view, kSplitToneTintCount> tones{"shadows", "midtones", "highlights"};
    for (std::size_t i = 0; i < tones.size(); ++i)
    {
        const auto cell = [&](std::string_view column) {
            const auto id = std::string{"split-tone-"}.append(tones[i]).append(column);
            return std::get<double>(colors.Row(id).binding.get());
        };
        FO4HDR_CHECK((SplitToneTintSettings{cell("-hue"), cell("-strength"), cell("-range")} == tints[i]));
    }
}

// Each of the bloom's rows edits its own setting over the whole range that the file takes.
void TestBloomRows()
{
    TestPage effects(BuildEffectsPage);
    struct Slider { std::string_view id; double HdrSettings::*setting; double minimum; double maximum; };
    for (const auto& [id, setting, minimum, maximum] :
        {Slider{"bloom", &HdrSettings::bloomStrengthPercent, 0.0, 100.0},
            Slider{"bloom-threshold", &HdrSettings::bloomThresholdPercent, 0.0, 400.0},
            Slider{"bloom-saturation", &HdrSettings::bloomSaturationPercent, 0.0, 200.0},
            Slider{"soft-glow", &HdrSettings::softGlowPercent, 0.0, 100.0},
            Slider{"soft-glow-size", &HdrSettings::softGlowSizePercent, 25.0, 400.0}})
    {
        const auto& range = std::get<dmui::DoubleSettingControl>(effects.Row(id).control).range;
        FO4HDR_CHECK(range && range->minimum == minimum && range->maximum == maximum);
        for (const double value : {minimum, maximum})
        {
            (void)effects.Row(id).binding.set(value);
            FO4HDR_CHECK(effects.draft.*setting == value);
        }
    }
}

}  // namespace

void TestColorsPage()
{
    TestLightSource();
    TestLightSourceValues();
    TestLightSourceResets();
    TestAutoWhiteBalanceRow();
    TestSplitToneRows();
    TestTablePanelResets();
    TestColorSliders();
    TestBloomRows();
}

}  // namespace fo4hdr::tests
