// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace fo4hdr::tests {
namespace {

constexpr std::array<double, 3> kLuma{0.212500006, 0.715399981, 0.0720999986};

[[nodiscard]] double Luminance(const std::array<double, 3>& gain)
{
    return gain[0] * kLuma[0] + gain[1] * kLuma[1] + gain[2] * kLuma[2];
}

[[nodiscard]] HdrSettingsMath SplitToneMath(const SplitToneSettings& split)
{
    HdrSettings colors{};
    colors.splitTone = split;
    return DeriveHdrSettingsMath(colors);
}

// Split Tone gains are HSV colors at value 1 and saturation 0.75 at 100%, scaled to
// luminance 1, and Smoothness 75% widens the crossover from 4 to 4 * 2^0.5 stops; the
// Colors page's values reach the shaders as set.
void CheckColorControlsMath()
{
    HdrSettings colors{};
    colors.saturationMethod = SaturationMethod::perceptual;
    colors.colorBoostPercent = 40.0;
    colors.filmSaturationPercent = 30.0;
    colors.neonColorsPercent = 20.0;
    colors.densityPercent = 100.0;
    colors.densityRange = -50.0;
    colors.densityPreserveLuminance = true;
    colors.splitTone = {.tints = {{{0.0, 100.0}, {}, {120.0, 50.0}}}, .balance = 50.0,
        .smoothnessPercent = 75.0, .preserveLuminance = true};
    colors.colorBalance[1] = {0.02, 1.5, 0.75};
    const auto math = DeriveHdrSettingsMath(colors);
    FO4HDR_CHECK(math.saturationMethod == SaturationMethod::perceptual);
    FO4HDR_CHECK(math.colorBoost == 0.4 && math.filmSaturation == 0.3 && math.neonColors == 0.2);
    FO4HDR_CHECK(math.densityExponent == 2.0);
    FO4HDR_CHECK(math.densityRange == -0.5 && math.densityPreserveLuminance);
    FO4HDR_CHECK(math.splitTonePivot == 0.36);
    FO4HDR_CHECK(test::Approx(math.splitToneFades[3], 0.25 / std::sqrt(2.0), 1.0e-12));
    FO4HDR_CHECK(math.splitTonePreserveLuminance);
    // Red at saturation 0.75 is (1, 0.25, 0.25); green at 0.375 is (0.625, 1, 0.625).
    const auto& shadow = math.splitToneShadowGain;
    const auto& highlight = math.splitToneHighlightGain;
    FO4HDR_CHECK(test::Approx(Luminance(shadow), 1.0, 1.0e-12));
    FO4HDR_CHECK(test::Approx(shadow[0] / shadow[1], 4.0, 1.0e-12) && shadow[1] == shadow[2]);
    FO4HDR_CHECK(test::Approx(Luminance(highlight), 1.0, 1.0e-12));
    FO4HDR_CHECK(test::Approx(highlight[1] / highlight[0], 1.0 / 0.625, 1.0e-12));
    FO4HDR_CHECK(highlight[0] == highlight[2]);
    colors.splitTone.tints[0].hueDegrees = 360.0;
    FO4HDR_CHECK(DeriveHdrSettingsMath(colors).splitToneShadowGain == shadow);
    FO4HDR_CHECK(math.colorBalanceOffset == (std::array<double, 3>{0.0, 0.02, 0.0}));
    FO4HDR_CHECK(math.colorBalancePower == (std::array<double, 3>{1.0, 1.5, 1.0}));
    FO4HDR_CHECK(math.colorBalanceSlope == (std::array<double, 3>{1.0, 0.75, 1.0}));
}

// Between the sextant edges the partial channel is halfway: at 100%, 30 degrees is
// HSV (1, 0.625, 0.25), scaled to luminance 1.
void CheckSplitToneHues()
{
    constexpr std::array<std::pair<double, std::array<double, 3>>, 6> hues{{
        {30.0, {1.0, 0.625, 0.25}}, {90.0, {0.625, 1.0, 0.25}}, {150.0, {0.25, 1.0, 0.625}},
        {210.0, {0.25, 0.625, 1.0}}, {270.0, {0.625, 0.25, 1.0}}, {330.0, {1.0, 0.25, 0.625}}}};
    for (const auto& [hue, hsv] : hues)
    {
        const auto gain = SplitToneMath({.tints = {{{hue, 100.0}, {}, {}}}}).splitToneShadowGain;
        for (std::size_t channel = 0; channel < hsv.size(); ++channel)
            FO4HDR_CHECK(test::Approx(gain[channel], hsv[channel] / Luminance(hsv), 1.0e-12));
    }
}

[[nodiscard]] bool SameTints(const HdrSettingsMath& left, const HdrSettingsMath& right)
{
    return left.splitToneShadowGain == right.splitToneShadowGain &&
        left.splitToneMidtoneGain == right.splitToneMidtoneGain &&
        left.splitToneHighlightGain == right.splitToneHighlightGain;
}

// Amount scales all three strengths and brightness values. Below 0 the shadow and highlight tints
// trade hue, strength and brightness while each Range stays with its tone, and at 0 no tint is left.
void CheckSplitToneAmount()
{
    const SplitToneSettings split{
        .tints = {{{210.0, 80.0, 1.0, 0.25}, {120.0, 60.0, -1.0, -0.125}, {40.0, 40.0, 3.0, 0.5}}}};
    auto swapped = split;
    swapped.amountPercent = -50.0;
    const auto math = SplitToneMath(swapped);
    FO4HDR_CHECK(SameTints(math, SplitToneMath({.tints = {{{40.0, 20.0}, {120.0, 30.0}, {210.0, 40.0}}}})));
    FO4HDR_CHECK((math.splitToneBrightness == std::array{0.25, -0.0625, 0.125}));
    FO4HDR_CHECK((math.splitToneFades == std::array{0.75, 1.0, 1.25, 0.25}));
    auto removed = split;
    removed.amountPercent = 0.0;
    for (const bool colorize : {false, true})
    {
        removed.colorize = colorize;
        FO4HDR_CHECK(SameTints(SplitToneMath(removed), HdrSettingsMath{}));
        FO4HDR_CHECK(SplitToneMath(removed).splitToneBrightness == HdrSettingsMath{}.splitToneBrightness);
    }
}

// A gray's brightness, in stops from the pivot, as the tints leave it.
[[nodiscard]] double TonedStops(const HdrSettingsMath& math, double stops)
{
    const auto& fades = math.splitToneFades;
    const auto weight = [](double share) {
        const double t = std::clamp(share, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    const double shadows = weight(fades[0] - stops * fades[3]);
    const double highlights = weight(fades[2] + stops * fades[3]);
    const auto& [shadow, midtone, highlight] = math.splitToneBrightness;
    return stops + (shadows * shadow + highlights * highlight) / std::max(1.0, shadows + highlights) +
        weight(1.0 - std::abs(stops) * fades[1]) * midtone;
}

// One of the 729 mixes of brightness and Range.
[[nodiscard]] SplitToneSettings BrightnessMix(std::size_t mix)
{
    constexpr std::array brightness{-1.0, 0.0, 1.0};
    constexpr std::array ranges{-2.0, 0.0, 4.0};
    const auto next = [&mix](const auto& values) { return values[std::exchange(mix, mix / 3) % 3]; };
    SplitToneSettings split{};
    for (auto& tint : split.tints) tint.brightnessEv = next(brightness);
    for (auto& tint : split.tints) tint.rangeEv = next(ranges);
    return split;
}

// Whatever the brightness values, Ranges and Smoothness, no tone passes a brighter one.
void CheckTonesKeepOrder()
{
    for (std::size_t mix = 0; mix < 729; ++mix)
        for (const double smoothness : {0.0, 50.0, 100.0})
        {
            auto split = BrightnessMix(mix);
            split.smoothnessPercent = smoothness;
            const auto math = SplitToneMath(split);
            double darker = TonedStops(math, -9.0);
            for (double stops = -9.0 + 1.0 / 128.0; stops <= 9.0; stops += 1.0 / 128.0)
            {
                const double tone = TonedStops(math, stops);
                FO4HDR_CHECK(tone > darker);
                darker = tone;
            }
        }
}

// A value that is safe stays as it was set, and one that is not is held to its share. Brightness needs no strength, and
// colorizes nothing.
void CheckTintBrightness()
{
    const SplitToneSettings safe{.tints = {{{.brightnessEv = 1.0}, {}, {.brightnessEv = -0.25}}}, .colorize = true};
    FO4HDR_CHECK((SplitToneMath(safe).splitToneBrightness == std::array{1.0, 0.0, -0.25}));
    FO4HDR_CHECK(SplitToneBrightnessShare(safe) == 1.0);
    const SplitToneSettings steep{.tints = {{{.brightnessEv = 1.0}, {.brightnessEv = -1.0}, {.brightnessEv = 1.0}}},
        .smoothnessPercent = 0.0};
    // The midtones fall by 1.5 stops a stop, of which the picture keeps 0.9.
    const double share = SplitToneBrightnessShare(steep);
    FO4HDR_CHECK(test::Approx(share, 0.6, 1.0e-3));
    FO4HDR_CHECK(SplitToneMath(steep).splitToneBrightness[1] == -share);
}

// The midtone tint reaches as far as Smoothness lets the other two cross, moved by its Range,
// and never less than half a stop.
void CheckSplitToneReach()
{
    struct Case { double smoothnessPercent, rangeEv, reach; };
    for (const auto& [smoothness, range, reach] : {Case{50.0, 0.0, 2.0}, Case{100.0, 4.0, 8.0},
             Case{0.0, 0.0, 1.0}, Case{50.0, -1.0, 1.0}, Case{50.0, -2.0, 0.5}, Case{0.0, -2.0, 0.5}})
        FO4HDR_CHECK(SplitToneMath({.tints = {{{}, {40.0, 10.0, range}, {}}}, .smoothnessPercent = smoothness})
            .splitToneFades[1] == 1.0 / reach);
}

// Colorize's gains are the full-strength ones scaled by each tint's strength, which is then
// their luminance; without a tint they stay the neutral ones.
void CheckColorizeGains()
{
    const std::array<SplitToneTintSettings, kSplitToneTintCount> tints{{{210.0, 80.0}, {120.0, 0.0}, {40.0, 25.0}}};
    auto full = tints;
    for (auto& tint : full) tint.strengthPercent = 100.0;
    const auto math = SplitToneMath({.tints = tints, .colorize = true});
    const auto fullMath = SplitToneMath({.tints = full});
    FO4HDR_CHECK(math.splitToneColorize && !fullMath.splitToneColorize);
    FO4HDR_CHECK(test::Approx(Luminance(math.splitToneShadowGain), 0.8, 1.0e-12));
    FO4HDR_CHECK(test::Approx(Luminance(math.splitToneHighlightGain), 0.25, 1.0e-12));
    FO4HDR_CHECK((math.splitToneMidtoneGain == std::array{0.0, 0.0, 0.0}));
    for (std::size_t channel = 0; channel < 3; ++channel)
        FO4HDR_CHECK(test::Approx(
            math.splitToneShadowGain[channel], 0.8 * fullMath.splitToneShadowGain[channel], 1.0e-12));
    const auto untinted = SplitToneMath({.colorize = true});
    FO4HDR_CHECK(!untinted.splitToneColorize && SameTints(untinted, HdrSettingsMath{}));
}

// Each control of the Colors and Split Tone pages rejects a value past its range.
void CheckColorControlsValidation()
{
    using Error = HdrSettingsValidationError;
    using Edit = void (*)(HdrSettings&);
    struct Case { Edit edit; Error expected; };
    for (const auto& [edit, expected] : {
             Case{[](HdrSettings& s) { s.saturationMethod = static_cast<SaturationMethod>(7); },
                 Error::unsupportedSaturationMethod},
             Case{[](HdrSettings& s) { s.shadowSaturationPercent = 200.01; },
                 Error::shadowSaturationOutOfRange},
             Case{[](HdrSettings& s) {
                 s.shadowSaturationPercent = std::numeric_limits<double>::quiet_NaN();
             }, Error::shadowSaturationOutOfRange},
             Case{[](HdrSettings& s) { s.colorBoostPercent = 100.01; },
                 Error::colorBoostOutOfRange},
             Case{[](HdrSettings& s) { s.filmSaturationPercent = 100.01; },
                 Error::filmSaturationOutOfRange},
             Case{[](HdrSettings& s) {
                 s.filmSaturationPercent = std::numeric_limits<double>::quiet_NaN();
             }, Error::filmSaturationOutOfRange},
             Case{[](HdrSettings& s) { s.neonColorsPercent = -0.01; }, Error::neonColorsOutOfRange},
             Case{[](HdrSettings& s) { s.densityPercent = -0.01; }, Error::densityOutOfRange},
             Case{[](HdrSettings& s) { s.densityRange = 100.01; }, Error::densityRangeOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.tints[0].hueDegrees = 360.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.tints[2].strengthPercent = -1.0; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.tints[1].rangeEv = 4.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.tints[1].rangeEv = -2.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.tints[0].brightnessEv = -1.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) {
                 s.splitTone.tints[2].brightnessEv = std::numeric_limits<double>::quiet_NaN();
             }, Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.amountPercent = -100.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.balance = -100.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.splitTone.smoothnessPercent = 100.01; },
                 Error::splitToneOutOfRange},
             Case{[](HdrSettings& s) { s.colorBalance[0].offset = 0.0201; },
                 Error::colorBalanceOutOfRange},
             Case{[](HdrSettings& s) { s.colorBalance[1].power = 0.49; },
                 Error::colorBalanceOutOfRange},
             Case{[](HdrSettings& s) {
                 s.colorBalance[2].slope = std::numeric_limits<double>::quiet_NaN();
             }, Error::colorBalanceOutOfRange},
             Case{[](HdrSettings& s) { s.toneCurve.saturationPercent = 100.01; }, Error::toneCurveOutOfRange},
             Case{[](HdrSettings& s) { s.toneCurve.nightShare = 1.01; }, Error::toneCurveOutOfRange},
             Case{[](HdrSettings& s) { s.toneCurve.curves[1].points[0].outputPercent = 101.0; },
                 Error::toneCurveOutOfRange},
             Case{[](HdrSettings& s) { s.toneCurve.nightCurves[3].count = 1; }, Error::toneCurveOutOfRange}})
    {
        HdrSettings candidate{};
        edit(candidate);
        FO4HDR_CHECK(ValidateHdrSettings(candidate) == expected);
    }
}

// Each profile keeps its own Film Saturation and Neon Colors. Film Saturation alone changes
// nothing: it only shapes a raise in saturation, so the SDR pass keeps the game's shader.
void CheckSaturationConfiguration()
{
    const auto parsed = ParseWith("[Image]\nFilmSaturation=35\nNeonColors=-1\n"
        "[SdrImage]\nFilmSaturation=101\nNeonColors=45\n");
    FO4HDR_CHECK(parsed.value.filmSaturationPercent == 35.0 && parsed.value.neonColorsPercent == 0.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.filmSaturationPercent == 100.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.neonColorsPercent == 45.0);
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::clamped) == 2);
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "Image"), "FilmSaturation=35"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrImage"), "FilmSaturation=100"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrImage"), "NeonColors=45"));
    auto sdr = VanillaSdrSettings();
    sdr.filmSaturationPercent = 100.0;
    FO4HDR_CHECK(SdrSceneControlsNeutral(sdr));
    sdr.saturationPercent = 101.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
    sdr.saturationPercent = 100.0;
    sdr.neonColorsPercent = 1.0;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(sdr));
}

// The released Split Tone keys keep their names, meanings and defaults, so an old look loads as
// it was, with no midtone tint, no Range and Amount at 100%. The new keys load, clamp and save
// in each profile, and a strength at Amount 0% leaves the SDR pass to the game's shader.
void CheckSplitToneConfiguration()
{
    const auto old = ParseWith("[Image]\nSplitToneShadowHue=200\nSplitToneShadowStrength=25\nSplitToneHighlightHue=45\n"
        "SplitToneHighlightStrength=35\nSplitToneBalance=10\nSplitToneSmoothness=60\nSplitTonePreserveLuminance=1\n");
    FO4HDR_CHECK((old.value.splitTone == SplitToneSettings{.tints = {{{200.0, 25.0}, {40.0}, {45.0, 35.0}}},
        .balance = 10.0, .smoothnessPercent = 60.0, .preserveLuminance = true}));
    const auto parsed = ParseWith("[SdrImage]\nSplitToneAmount=-60\nSplitToneMidtoneHue=300\nSplitToneMidtoneStrength=45\n"
        "SplitToneShadowRangeEV=1.5\nSplitToneMidtoneRangeEV=-3\nSplitToneHighlightRangeEV=9\nSplitToneColorize=1\n"
        "SplitToneShadowBrightnessEV=0.35\nSplitToneMidtoneBrightnessEV=-0.2\nSplitToneHighlightBrightnessEV=1.5\n");
    const auto& sdr = parsed.value.sdrSettings.splitTone;
    FO4HDR_CHECK((sdr == SplitToneSettings{.tints = {{{210.0, 0.0, 1.5, 0.35}, {300.0, 45.0, -2.0, -0.2},
        {40.0, 0.0, 4.0, 1.0}}}, .amountPercent = -60.0, .colorize = true}));
    FO4HDR_CHECK(parsed.value.splitTone == SplitToneSettings{});
    FO4HDR_CHECK(RepairCount(parsed, ConfigurationRepairKind::clamped) == 3);
    const auto saved = IniSection(parsed.text, "SdrImage");
    for (const auto* line : {"SplitToneAmount=-60", "SplitToneShadowRangeEV=1.5", "SplitToneMidtoneHue=300",
             "SplitToneMidtoneStrength=45", "SplitToneMidtoneRangeEV=-2", "SplitToneHighlightRangeEV=4",
             "SplitToneShadowBrightnessEV=0.35", "SplitToneMidtoneBrightnessEV=-0.2",
             "SplitToneHighlightBrightnessEV=1", "SplitToneColorize=1"})
        FO4HDR_CHECK(HasIniLine(saved, line));
    auto neutral = VanillaSdrSettings();
    neutral.splitTone = sdr;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(neutral));
    neutral.splitTone.amountPercent = 0.0;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
}

}  // namespace

void TestColorControls()
{
    CheckColorControlsMath();
    CheckSplitToneHues();
    CheckSplitToneAmount();
    CheckTonesKeepOrder();
    CheckTintBrightness();
    CheckSplitToneReach();
    CheckColorizeGains();
    CheckSplitToneConfiguration();
    CheckColorControlsValidation();
    CheckSaturationConfiguration();
}

}  // namespace fo4hdr::tests
