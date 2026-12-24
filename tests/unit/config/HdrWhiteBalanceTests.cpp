// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "OperatorConstants.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <cstddef>
#include <limits>

namespace fo4hdr::tests {
namespace {

using Rgb = std::array<double, 3>;

[[nodiscard]] HdrSettings UnderLight(double kelvin, double tint)
{
    HdrSettings settings{};
    settings.lightTemperatureKelvin = kelvin;
    settings.lightTint = tint;
    return settings;
}

[[nodiscard]] Rgb Multiply(const std::array<double, 9>& matrix, const Rgb& color)
{
    Rgb result{};
    for (std::size_t row = 0; row < 3; ++row)
        for (std::size_t column = 0; column < 3; ++column)
            result[row] += matrix[3 * row + column] * color[column];
    return result;
}

[[nodiscard]] Rgb Balanced(const HdrSettings& settings, const Rgb& color)
{
    return Multiply(DeriveHdrSettingsMath(settings).colorAdaptationBt709, color);
}

[[nodiscard]] bool Near(const Rgb& actual, const Rgb& expected, double tolerance)
{
    bool near = true;
    for (std::size_t channel = 0; channel < 3; ++channel)
        near = near && test::Approx(actual[channel], expected[channel], tolerance);
    return near;
}

// BT.709 of a white of luminance 1 at a CIE 1931 chromaticity.
[[nodiscard]] Rgb White(double x, double y)
{
    constexpr std::array<double, 9> fromXyz{3.2409699419045226, -1.537383177570094, -0.4986107602930034,
        -0.9692436362808796, 1.8759675015077202, 0.04155505740717559,
        0.05563007969699366, -0.20397695888897652, 1.0569715142428786};
    return Multiply(fromXyz, {x / y, 1.0, (1.0 - x - y) / y});
}

struct Light
{
    double x, y, kelvin, tint;
};

// CIE 15's illuminants A, D50, D55, D75 and F2, each at its own temperature and F2 at the tint of
// its distance from the locus. The game renders a surface as its color times the light's per
// BT.709 channel, and each one, white included, gets its own color back. The 4500 K light is CIE
// 224's reference illuminant where it mixes daylight into a Planckian radiator, integrated from
// colour-science 0.4.7's spectrum.
void CheckPublishedLights()
{
    constexpr std::array surfaces{Rgb{1.0, 1.0, 1.0}, Rgb{0.75, 0.25, 0.125}, Rgb{0.0625, 0.5, 0.125},
        Rgb{0.03125, 0.125, 0.75}};
    constexpr std::array lights{Light{0.44758, 0.40745, 2856.0, 0.0}, Light{0.36144, 0.36714, 4500.0, 0.0},
        Light{0.34567, 0.35850, 5003.0, 0.0}, Light{0.33243, 0.34744, 5503.0, 0.0},
        Light{0.29903, 0.31488, 7504.0, 0.0}, Light{0.37208, 0.37529, 4220.0, 4.0}};
    for (const auto& light : lights)
        for (const auto& surface : surfaces)
        {
            auto lit = White(light.x, light.y);
            for (std::size_t channel = 0; channel < 3; ++channel) lit[channel] *= surface[channel];
            FO4HDR_CHECK(Near(Balanced(UnderLight(light.kelvin, light.tint), lit), surface, 3.0e-3));
        }
}

// An independent double model gives the color each light turns a gray to, at the ends of both
// sliders too. At 1800 K and Tint 100 the light has less than no blue in BT.709, so that gain
// is 20.
void CheckLightVectors()
{
    struct Case { double kelvin, tint; Rgb gray; };
    for (const auto& [kelvin, tint, gray] : {
             Case{2856.0, 0.0, {0.5421554518035046, 1.2101141751611506, 4.297961771011154}},
             Case{4500.0, -40.0, {0.6975697327134349, 1.1241808137257758, 1.223537241552379}},
             Case{12000.0, 30.0, {1.6177452262192038, 0.937642035645413, 0.6821705131957052}},
             Case{1800.0, 100.0, {0.3841093648678823, 1.4867785730452363, 20.0}},
             Case{1800.0, -100.0, {0.33594729470300055, 2.1793670227490156, 1.8562147569637433}},
             Case{20000.0, -100.0, {0.7714231477626233, 1.2336643701386933, 0.4991033903825419}}})
        FO4HDR_CHECK(Near(Balanced(UnderLight(kelvin, tint), {1.0, 1.0, 1.0}), gray, 1.0e-12));
}

// Temperature and Tint act on the balanced light: together they give the light's matrix, then
// theirs. More of either tint turns the picture the same way, toward magenta.
void CheckLightWithTemperature()
{
    auto warmed = UnderLight(3200.0, 10.0);
    warmed.temperature = 40.0;
    warmed.tint = -20.0;
    HdrSettings temperatureOnly{};
    temperatureOnly.temperature = 40.0;
    temperatureOnly.tint = -20.0;
    constexpr Rgb color{0.5, 0.25, 0.125};
    FO4HDR_CHECK(Near(Balanced(warmed, color),
        Balanced(temperatureOnly, Balanced(UnderLight(3200.0, 10.0), color)), 1.0e-12));
    HdrSettings tintOnly{};
    tintOnly.tint = 50.0;
    for (const auto& settings : {UnderLight(6500.0, 50.0), tintOnly})
    {
        const auto gray = Balanced(settings, {1.0, 1.0, 1.0});
        FO4HDR_CHECK(gray[1] < gray[0] && gray[1] < gray[2]);
    }
}

// Both profiles refuse a light out of range, and any change to it makes the SDR pass draw.
void CheckLightValidation()
{
    using Error = HdrSettingsValidationError;
    struct Case { HdrSettings settings; Error expected; };
    for (const auto& [settings, expected] : {
             Case{UnderLight(1799.0, 0.0), Error::lightTemperatureOutOfRange},
             Case{UnderLight(20001.0, 0.0), Error::lightTemperatureOutOfRange},
             Case{UnderLight(std::numeric_limits<double>::quiet_NaN(), 0.0), Error::lightTemperatureOutOfRange},
             Case{UnderLight(6500.0, 100.01), Error::lightTintOutOfRange},
             Case{UnderLight(1800.0, -100.0), Error::none}, Case{UnderLight(20000.0, 100.0), Error::none}})
    {
        FO4HDR_CHECK(ValidateHdrSettings(settings) == expected);
        FO4HDR_CHECK(ValidateProfileSettings(settings, true) == expected);
    }
    auto sdr = DefaultSdrSettings();
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.lightTemperatureKelvin = 6501.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
    sdr.lightTemperatureKelvin = kDefaultLightTemperatureKelvin;
    sdr.lightTint = -1.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
}

// Each profile keeps its own light, saved only where it differs from the default.
void CheckLightConfiguration()
{
    const auto parsed = ParseWith("[Image]\nLightTemperature=2856\nLightTint=-12.5\n"
        "[SdrImage]\nLightTemperature=25000\nLightTint=nan\n");
    FO4HDR_CHECK(parsed.value.lightTemperatureKelvin == 2856.0 && parsed.value.lightTint == -12.5);
    FO4HDR_CHECK(parsed.value.sdrSettings.lightTemperatureKelvin == kMaximumLightTemperatureKelvin);
    FO4HDR_CHECK(parsed.value.sdrSettings.lightTint == 0.0);
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::clamped) == 1 &&
        RepairCount(parsed, ConfigurationRepairKind::defaulted) == 1);
    const auto image = IniSection(parsed.text, "Image");
    FO4HDR_CHECK(HasIniLine(image, "LightTemperature=2856") && HasIniLine(image, "LightTint=-12.5"));
    FO4HDR_CHECK(IniSection(parsed.text, "SdrImage") == "[SdrImage]\r\nLightTemperature=20000\r\n");
    FO4HDR_CHECK(ParsePluginConfiguration("[Image]\nLightTemperature=6500\nLightTint=0\n").text.empty());
}

// Auto White Balance is off by default, keeps each profile's share, clamps and repairs it, and asks the
// tone maps for the game's light only above 0%.
void CheckAutoWhiteBalance()
{
    FO4HDR_CHECK(HdrSettings{}.autoWhiteBalancePercent == 0.0 && SurfaceControls(HdrSettings{}) == 0U);
    const auto parsed = ParseWith("[Image]\nAutoWhiteBalance=60\n[SdrImage]\nAutoWhiteBalance=101\n");
    FO4HDR_CHECK(parsed.value.autoWhiteBalancePercent == 60.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.autoWhiteBalancePercent == 100.0);
    FO4HDR_CHECK(SurfaceControls(parsed.value) == kSurfaceWhiteBalance);
    FO4HDR_CHECK(ParseWith("[Image]\nAutoWhiteBalance=nan\n").value.autoWhiteBalancePercent == 0.0);
    for (const auto percent : {-0.01, 100.01, std::numeric_limits<double>::quiet_NaN()})
    {
        HdrSettings settings{};
        settings.autoWhiteBalancePercent = percent;
        FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::autoWhiteBalanceOutOfRange);
    }
    auto sdr = DefaultSdrSettings();
    sdr.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    sdr.localToneMapping.enabled = false;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.autoWhiteBalancePercent = 1.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
}

}  // namespace

void TestWhiteBalanceLight()
{
    CheckAutoWhiteBalance();
    CheckPublishedLights();
    CheckLightVectors();
    CheckLightWithTemperature();
    CheckLightValidation();
    CheckLightConfiguration();
}

}  // namespace fo4hdr::tests
