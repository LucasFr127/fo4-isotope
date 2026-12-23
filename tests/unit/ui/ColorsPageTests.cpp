// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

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
        Ids{"light-source", "light-temperature", "light-tint", "temperature", "tint"}));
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

// Light Source's own Reset returns to Daylight and leaves Temperature, White Balance's takes all
// five rows, and Reset all the page.
void TestLightSourceResets()
{
    for (const bool sdr : {false, true})
    {
        TestPage colors(BuildColorsPage, sdr);
        const auto defaults = colors.draft;
        colors.draft.lightTint = 1.0;
        colors.draft.temperature = 30.0;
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

// A panel's Reset covers its table, and only its own; Hues' works while Per Hue is off.
void TestTablePanelResets()
{
    TestPage colors(BuildColorsPage);
    FO4HDR_CHECK(colors.HasReset("color-balance") && !colors.ResetEnabled("color-balance"));
    colors.draft.densityPercent = 40.0;
    colors.draft.colorBalance[1].offset = 0.01;
    colors.PressReset("color-balance");
    FO4HDR_CHECK((colors.draft.colorBalance == HdrSettings{}.colorBalance));
    FO4HDR_CHECK(colors.draft.densityPercent == 40.0 && colors.commitRequested);

    TestPage perHue(BuildPerHuePage);
    perHue.draft.perHue.regions[3].hueDegrees = 5.0;
    FO4HDR_CHECK(!perHue.draft.perHue.enabled && perHue.ResetEnabled("hues"));
    perHue.PressReset("hues");
    FO4HDR_CHECK((perHue.draft == HdrSettings{}));
}

// The new sliders reach both ends of their settings.
void TestColorSliders()
{
    TestPage colors(BuildColorsPage);
    struct Slider { std::string_view id; double minimum; double maximum; };
    for (const auto& [id, minimum, maximum] : {Slider{"light-temperature", 1800.0, 20000.0},
             Slider{"light-tint", -100.0, 100.0}, Slider{"film-saturation", 0.0, 100.0}})
    {
        const auto& range = std::get<dmui::DoubleSettingControl>(colors.Row(id).control).range;
        FO4HDR_CHECK(range && range->minimum == minimum && range->maximum == maximum);
    }
}

}  // namespace

void TestColorsPage()
{
    TestLightSource();
    TestLightSourceValues();
    TestLightSourceResets();
    TestTablePanelResets();
    TestColorSliders();
}

}  // namespace fo4hdr::tests
