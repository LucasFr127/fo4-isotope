// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <tuple>

namespace fo4hdr::tests {

// Local Tone Mapping loads from [LocalToneMapping] and [SdrLocalToneMapping] apart, off by
// default at 1.3 EV, 1.3 EV and a Middle Gray offset of 0 in both profiles, with no Strength.
// A value out of range is clamped, validation refuses one, and in SDR an active stage keeps
// Isotope's tone-map program.
void TestLocalToneMappingConfiguration()
{
    using enum ConfigurationRepairKind;
    const LocalToneMappingSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.localToneMapping == defaults && DefaultSdrSettings().localToneMapping == defaults);
    FO4HDR_CHECK(!defaults.enabled && defaults.shadowExposureEv == 1.3 && defaults.highlightExposureEv == 1.3);
    FO4HDR_CHECK(defaults.middleGrayEv == 0.0);

    const auto parsed = ParseWith("[LocalToneMapping]\nEnabled=1\nShadowExposure=3\nHighlightExposure=1.5\n"
        "MiddleGrayOffsetEV=-0.5\n[SdrLocalToneMapping]\nShadowExposure=-1\nMiddleGrayOffsetEV=3\n");
    const auto& hdr = parsed.value.localToneMapping;
    FO4HDR_CHECK(hdr == (LocalToneMappingSettings{true, 3.0, 1.5, -0.5}));
    const auto& sdr = parsed.value.sdrSettings.localToneMapping;
    FO4HDR_CHECK(sdr == (LocalToneMappingSettings{false, 0.0, 1.3, kMaximumLocalToneMappingMiddleGrayEv}));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "LocalToneMapping"), "MiddleGrayOffsetEV=-0.5"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrLocalToneMapping"), "MiddleGrayOffsetEV=2"));
    // Strength never shipped, so an INI that still has it loses it.
    const auto withStrength = ParseWith("[LocalToneMapping]\nStrength=75\n[SdrLocalToneMapping]\nStrength=75\n");
    FO4HDR_CHECK(!IniSection(withStrength.text, "LocalToneMapping").contains("Strength"));
    FO4HDR_CHECK(!IniSection(withStrength.text, "SdrLocalToneMapping").contains("Strength"));
    FO4HDR_CHECK(ExtraRepairs("[LocalToneMapping]\nHighlightExposure=7\n", clamped) == 1);
    FO4HDR_CHECK(ParseWith("[LocalToneMapping]\nHighlightExposure=7\n").value.localToneMapping
        .highlightExposureEv == kMaximumLocalToneMappingHighlightExposureEv);

    // The switch alone turns the stage on.
    FO4HDR_CHECK(LocalToneMappingActive({true, 0.0, 0.0}) && !LocalToneMappingActive(defaults));

    // Each field's own limits are valid and just past them is not.
    using Field = double LocalToneMappingSettings::*;
    const std::array<std::tuple<Field, double, double>, 3> bounds{{
        {&LocalToneMappingSettings::shadowExposureEv, 0.0, kMaximumLocalToneMappingShadowExposureEv},
        {&LocalToneMappingSettings::highlightExposureEv, 0.0, kMaximumLocalToneMappingHighlightExposureEv},
        {&LocalToneMappingSettings::middleGrayEv, kMinimumLocalToneMappingMiddleGrayEv,
            kMaximumLocalToneMappingMiddleGrayEv}}};
    for (const auto& [field, minimum, maximum] : bounds)
    {
        HdrSettings settings;
        settings.localToneMapping.*field = minimum - 0.01;
        FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::localToneMappingOutOfRange);
        auto profile = DefaultSdrSettings();
        for (const double edge : {minimum, maximum})
        {
            profile.localToneMapping.*field = edge;
            FO4HDR_CHECK(ValidateProfileSettings(profile, true) == HdrSettingsValidationError::none);
        }
        profile.localToneMapping.*field = maximum + 0.01;
        FO4HDR_CHECK(ValidateProfileSettings(profile, true) == HdrSettingsValidationError::localToneMappingOutOfRange);
    }

    auto neutral = DefaultSdrSettings();
    neutral.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
    neutral.localToneMapping.enabled = true;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(neutral));
}

}  // namespace fo4hdr::tests
