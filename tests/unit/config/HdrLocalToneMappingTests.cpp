// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <array>
#include <utility>

namespace fo4hdr::tests {

// Local Tone Mapping loads from [LocalToneMapping] and [SdrLocalToneMapping] apart, off
// by default at 50%, 2 EV and 2 EV in both profiles. A value out of range is clamped,
// validation refuses one, and in SDR an active stage keeps Isotope's tone-map program.
void TestLocalToneMappingConfiguration()
{
    using enum ConfigurationRepairKind;
    const LocalToneMappingSettings defaults{};
    FO4HDR_CHECK(HdrSettings{}.localToneMapping == defaults && DefaultSdrSettings().localToneMapping == defaults);
    FO4HDR_CHECK(!defaults.enabled && defaults.strengthPercent == 50.0);
    FO4HDR_CHECK(defaults.shadowExposureEv == 2.0 && defaults.highlightExposureEv == 2.0);

    const auto parsed = ParseWith("[LocalToneMapping]\nEnabled=1\nStrength=75\nShadowExposure=3\n"
        "HighlightExposure=1.5\n[SdrLocalToneMapping]\nStrength=150\nShadowExposure=-1\n");
    const auto& hdr = parsed.value.localToneMapping;
    FO4HDR_CHECK(hdr == (LocalToneMappingSettings{true, 75.0, 3.0, 1.5}));
    const auto& sdr = parsed.value.sdrSettings.localToneMapping;
    FO4HDR_CHECK(sdr == (LocalToneMappingSettings{false, kMaximumLocalToneMappingStrengthPercent, 0.0, 2.0}));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "LocalToneMapping"), "Strength=75"));
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "SdrLocalToneMapping"), "Strength=100"));
    FO4HDR_CHECK(ExtraRepairs("[LocalToneMapping]\nHighlightExposure=7\n", clamped) == 1);
    FO4HDR_CHECK(ParseWith("[LocalToneMapping]\nHighlightExposure=7\n").value.localToneMapping
        .highlightExposureEv == kMaximumLocalToneMappingHighlightExposureEv);

    // Strength 0 leaves the stage off even when it is switched on.
    FO4HDR_CHECK(LocalToneMappingActive({true, 1.0, 0.0, 0.0}));
    FO4HDR_CHECK(!LocalToneMappingActive({true, 0.0, 2.0, 2.0}) && !LocalToneMappingActive(defaults));

    // Each field's own maximum is valid and just past it is not.
    using Field = double LocalToneMappingSettings::*;
    const std::array<std::pair<Field, double>, 3> bounds{{{&LocalToneMappingSettings::strengthPercent, 100.0},
        {&LocalToneMappingSettings::shadowExposureEv, 4.0}, {&LocalToneMappingSettings::highlightExposureEv, 6.0}}};
    for (const auto& [field, maximum] : bounds)
    {
        HdrSettings settings;
        settings.localToneMapping.*field = -0.01;
        FO4HDR_CHECK(ValidateHdrSettings(settings) == HdrSettingsValidationError::localToneMappingOutOfRange);
        auto profile = DefaultSdrSettings();
        profile.localToneMapping.*field = maximum;
        FO4HDR_CHECK(ValidateProfileSettings(profile, true) == HdrSettingsValidationError::none);
        profile.localToneMapping.*field = maximum + 0.01;
        FO4HDR_CHECK(ValidateProfileSettings(profile, true) == HdrSettingsValidationError::localToneMappingOutOfRange);
    }

    auto neutral = DefaultSdrSettings();
    neutral.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
    neutral.localToneMapping.enabled = true;
    FO4HDR_CHECK(!SdrSceneControlsNeutral(neutral));
    neutral.localToneMapping.strengthPercent = 0.0;
    FO4HDR_CHECK(SdrSceneControlsNeutral(neutral));
}

}  // namespace fo4hdr::tests
