// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

namespace fo4hdr::tests {

// spektrafilm's settings load from [spektrafilm] and [SdrSpektrafilm] apart,
// Film and Print by profile id in any case, PrintAuto on unless set. An unknown
// id keeps the default, a value out of range is clamped, and the file is
// rewritten with the ids.
void TestSpektrafilmConfiguration()
{
    using enum ConfigurationRepairKind;
    const auto edited = ParseWith(
        "[spektrafilm]\nFilm=KODAK_VISION3_500T\nPrintAuto=0\nPrint=kodak_2383\nFilmExposureEV=1.25\n"
        "CouplersEnabled=0\nPreflashExposure=0.02\nWhiteLevel=0.95\n"
        "HdrHeadroomAuto=1\nHdrHeadroomEV=3.5\n"
        "[SdrSpektrafilm]\nFilm=fujifilm_c200\nGammaFactorRed=1.2\nBlackCorrection=0\n");
    const auto& hdr = edited.value.toneMapperParameters.spektrafilm;
    FO4HDR_CHECK(hdr.film == SpektrafilmFilm::kodakVision3_500t);
    FO4HDR_CHECK(hdr.print == SpektrafilmPrint::kodak2383 && !hdr.printAuto);
    FO4HDR_CHECK(edited.value.sdrSettings.toneMapperParameters.spektrafilm.printAuto);
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "spektrafilm"), "PrintAuto=0"));
    FO4HDR_CHECK(hdr.filmExposureEv == 1.25 && !hdr.couplersEnabled);
    FO4HDR_CHECK(hdr.preflashExposure == 0.02 && hdr.whiteLevel == 0.95);
    FO4HDR_CHECK(hdr.hdrHeadroomAuto && hdr.hdrHeadroomEv == 3.5);
    const auto& sdr = edited.value.sdrSettings.toneMapperParameters.spektrafilm;
    FO4HDR_CHECK(sdr.film == SpektrafilmFilm::fujifilmC200);
    FO4HDR_CHECK(sdr.print == SpektrafilmPrint::kodakPortraEndura);
    FO4HDR_CHECK(sdr.gammaFactorRed == 1.2 && !sdr.blackCorrection && sdr.whiteCorrection && sdr.couplersEnabled);
    FO4HDR_CHECK(HasIniLine(IniSection(edited.text, "spektrafilm"), "Film=kodak_vision3_500t"));
    FO4HDR_CHECK(ExtraRepairs("[spektrafilm]\nFilm=kodak_portra_401\n", defaulted) == 1);
    FO4HDR_CHECK(ExtraRepairs("[SdrSpektrafilm]\nPrint=kodak_2384\n", defaulted) == 1);
    FO4HDR_CHECK(ParseWith("[spektrafilm]\nPreflashExposure=0.2\n").value.toneMapperParameters
        .spektrafilm.preflashExposure == kMaximumSpektrafilmPreflashExposure);
    FO4HDR_CHECK(ExtraRepairs("[SdrSpektrafilm]\nWhiteLevel=1\n", clamped) == 1);
    FO4HDR_CHECK(ParseWith("[spektrafilm]\nHdrHeadroomEV=5\n").value.toneMapperParameters
        .spektrafilm.hdrHeadroomEv == kMaximumSpektrafilmHdrHeadroomEv);
}

// Grade Share, GradeShare in each profile's section, 50% by default and clamped to
// 0-100%, scales Grade Luminance and Grade Color while spektrafilm is selected and
// leaves the response and the Fallback Grade alone; the saved values apply in full
// at 100% or with another tone mapper. In SDR with the response off, a share below
// 100% keeps Isotope's grade pass, which a saved 100% would leave to the game.
void TestSpektrafilmGradeShare()
{
    using enum ProductionToneMapperAlgorithm;
    const auto parsed = ParseWith("[spektrafilm]\nGradeShare=30\n[SdrSpektrafilm]\nGradeShare=150\n");
    FO4HDR_CHECK(parsed.value.spektrafilmGradeSharePercent == 30.0);
    FO4HDR_CHECK(parsed.value.sdrSettings.spektrafilmGradeSharePercent == 100.0);
    FO4HDR_CHECK(HasIniLine(IniSection(parsed.text, "spektrafilm"), "GradeShare=30"));
    for (auto settings : {HdrSettings{}, DefaultSdrSettings()})
    {
        FO4HDR_CHECK(settings.spektrafilmGradeSharePercent == 50.0);
        settings.productionAlgorithm = spektrafilm;
        settings.vanillaColorGradingColorPercent = 90.0;
        FO4HDR_CHECK(EffectiveGrade(settings) == (ResolvedLutGrade{50.0, 45.0}));
        FO4HDR_CHECK(DeriveHdrSettingsMath(settings).gradeColorRemoval == 1.0 - 45.0 / 100.0);
        FO4HDR_CHECK(EffectiveWeatherGradeResponse(settings).color == settings.weatherGradeResponse.color);
        FO4HDR_CHECK(EffectiveFallbackGrade(settings).colorPercent == settings.fallbackGradeColorPercent);
        settings.spektrafilmGradeSharePercent = 100.0;
        FO4HDR_CHECK(EffectiveGrade(settings) == (ResolvedLutGrade{100.0, 90.0}));
        settings.spektrafilmGradeSharePercent = 50.0;
        settings.productionAlgorithm = gt7;
        FO4HDR_CHECK(EffectiveGrade(settings) == (ResolvedLutGrade{100.0, 90.0}));
    }
    auto sdr = DefaultSdrSettings();
    sdr.productionAlgorithm = spektrafilm;
    OperatorWeatherResponse(sdr, spektrafilm) = false;
    FO4HDR_CHECK(!SdrGradeControlsNeutral(sdr));
    sdr.spektrafilmGradeSharePercent = 100.0;
    FO4HDR_CHECK(SdrGradeControlsNeutral(sdr));
    sdr.spektrafilmGradeSharePercent = 101.0;
    FO4HDR_CHECK(ValidateProfileSettings(sdr, true) != HdrSettingsValidationError::none);
}

}  // namespace fo4hdr::tests
