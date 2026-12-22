// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "HdrSettingsTestSupport.hpp"
#include "TestHarness.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <limits>
#include <optional>

namespace fo4hdr::tests {
namespace {

// A reported peak is rounded and kept within the supported range; no brightness, and the pair
// Windows fills in for a panel that sends none, count as no report.
void TestUsableDisplayPeak()
{
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    constexpr double infinity = std::numeric_limits<double>::infinity();
    FO4HDR_CHECK(UsableDisplayPeakNits(430.4, 250.0) == 430.0);
    FO4HDR_CHECK(UsableDisplayPeakNits(1015.6, 400.0) == 1016.0);
    FO4HDR_CHECK(UsableDisplayPeakNits(270.0, 270.0) == 400.0);
    FO4HDR_CHECK(UsableDisplayPeakNits(4000.0, 800.0) == 2000.0);
    for (const double none : {0.0, -400.0, nan, infinity, -infinity})
        FO4HDR_CHECK(!UsableDisplayPeakNits(none, 400.0));
    FO4HDR_CHECK(!UsableDisplayPeakNits(1499.0, 799.0) && !UsableDisplayPeakNits(1499.2, 798.9));
    // Either value alone is a real report.
    FO4HDR_CHECK(UsableDisplayPeakNits(1499.0, 600.0) == 1499.0 && UsableDisplayPeakNits(1500.0, 799.0) == 1500.0);
    FO4HDR_CHECK(UsableDisplayPeakNits(1499.0, nan) == 1499.0);
}

// Auto is HDR's default. It renders with the display's peak and with Peak Brightness where the
// display has none to give; off, Peak Brightness always renders.
void TestPeakInUse()
{
    HdrSettings settings{};
    settings.displayPeakNits = 700.0;
    FO4HDR_CHECK(settings.displayPeakAuto && !DefaultSdrSettings().displayPeakAuto);
    FO4HDR_CHECK(PeakNitsInUse(settings, 430.0) == 430.0 && PeakNitsInUse(settings, std::nullopt) == 700.0);
    settings.displayPeakAuto = false;
    FO4HDR_CHECK(PeakNitsInUse(settings, 430.0) == 700.0 && PeakNitsInUse(settings, std::nullopt) == 700.0);
}

struct StoredPeak
{
    std::string_view output;
    bool autoOn;
    double peakNits;
    // The keys the next save writes.
    std::string_view saved;
};

// Releases before Auto stored the peak alone, so one they stored stays manual unless it is their
// default of 1000. A save writes the switch only where the peak does not already say it, and
// reads back the same.
void TestStoredPeaks()
{
    constexpr StoredPeak cases[]{
        {"", true, 1000.0, ""},
        {"DisplayPeakNits=1000\n", true, 1000.0, ""},
        {"DisplayPeakNits=430\n", false, 430.0, "DisplayPeakNits=430\r\n"},
        {"DisplayPeakAuto=0\n", false, 1000.0, "DisplayPeakAuto=0\r\n"},
        {"DisplayPeakAuto=0\nDisplayPeakNits=430\n", false, 430.0, "DisplayPeakNits=430\r\n"},
        {"DisplayPeakAuto=1\nDisplayPeakNits=430\n", true, 430.0, "DisplayPeakAuto=1\r\nDisplayPeakNits=430\r\n"},
        {"displaypeakauto=1\ndisplaypeaknits=430\n", true, 430.0, "DisplayPeakAuto=1\r\nDisplayPeakNits=430\r\n"}};
    for (const auto& stored : cases)
    {
        const auto parsed = ParsePluginConfiguration("[Output]\n" + std::string(stored.output));
        FO4HDR_CHECK(parsed.valid && parsed.repairs.counts == ConfigurationRepairs{}.counts);
        FO4HDR_CHECK(parsed.value.displayPeakAuto == stored.autoOn && parsed.value.displayPeakNits == stored.peakNits);
        FO4HDR_CHECK(parsed.text == (stored.saved.empty() ? "" : "[Output]\r\n" + std::string(stored.saved)));
        const auto reread = ParsePluginConfiguration(parsed.text);
        FO4HDR_CHECK(reread.stored == parsed.stored && !reread.rewriteNeeded);
    }
    // Every released file held the default peak, so each upgrades to Auto.
    for (const auto* released : {"1.3.1", "1.3.2", "1.4.1"})
        FO4HDR_CHECK(ParsePluginConfiguration(ReadText(
            "tests/unit/config/FO4Isotope-" + std::string(released) + ".ini")).value.displayPeakAuto);
}

}  // namespace

void TestDisplayPeakAuto()
{
    TestUsableDisplayPeak();
    TestPeakInUse();
    TestStoredPeaks();
}

}  // namespace fo4hdr::tests
