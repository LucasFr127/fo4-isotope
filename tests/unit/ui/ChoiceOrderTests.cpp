// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <string_view>
#include <variant>

namespace fo4hdr::tests {
namespace {

// A choice row's labels in the order the menu lists them.
[[nodiscard]] Ids Labels(const TestPage& page, std::string_view id)
{
    Ids labels;
    for (const auto& option : std::get<dmui::ChoiceSettingControl>(page.Row(id).control).options)
        labels.emplace_back(option.label);
    return labels;
}

const Ids kFilms{"Kodak Portra 400", "Fujifilm C200", "Fujifilm Pro 400H", "Fujifilm X-Tra 400",
    "Kodak Ektar 100", "Kodak Gold 200", "Kodak Portra 160", "Kodak Portra 800", "Kodak Portra 800 (Push 1)",
    "Kodak Portra 800 (Push 2)", "Kodak Ultramax 400", "Kodak Verita 200D", "Kodak Vision3 50D",
    "Kodak Vision3 200T", "Kodak Vision3 250D", "Kodak Vision3 500T"};
const Ids kPrints{"Kodak Professional Portra Endura", "Fujifilm Crystal Archive Type II", "Kodak Ektacolor Edge",
    "Kodak Professional Endura Premier", "Kodak Professional Supra Endura", "Kodak Professional Ultra Endura",
    "Kodak Vision 2383", "Kodak Vision Premier 2393"};
const Ids kLibreDtLabLooks{"Neutral", "Authentic Cinema", "Blue Sky", "Bright Atmosphere", "Deep Cool",
    "Natural Look", "Nature", "Portrait", "Soft", "Soft Warm", "Vibrant"};

}  // namespace

// Every Method, Workflow, Look, Film and Print list starts with its default and lists the
// others alphabetically; Method has Vanilla in SDR only.
void TestChoiceOrder()
{
    Ids methods{"GT7", "3DCF", "ACES 2.0", "AgX", "Bouhon Base Curve", "flim", "OpenDRT", "Sigmoid", "spektrafilm"};
    {
        TestPage hdr(BuildGlobalToneMappingPage);
        FO4HDR_CHECK(Labels(hdr, "method") == methods);
        FO4HDR_CHECK((Labels(hdr, "look") == Ids{"Standard", "Punchy"}));
        FO4HDR_CHECK((Labels(hdr, "opendrt-look") ==
            Ids{"Standard", "Aery", "Arriba", "Colorful", "Dystopic", "Sylvan", "Umbra"}));
        FO4HDR_CHECK((Labels(hdr, "sigmoid-look") ==
            Ids{"Standard", "ACES 100-nit Like", "Neutral Gray", "Reinhard", "Smooth"}));
        FO4HDR_CHECK((Labels(hdr, "flim-look") == Ids{"Standard", "Nostalgia", "Silver"}));
        FO4HDR_CHECK(Labels(hdr, "spektrafilm-film") == kFilms && Labels(hdr, "spektrafilm-print") == kPrints);
        FO4HDR_CHECK((Labels(hdr, "base-curve-workflow") == Ids{"Cinematic DRT", "Dynamic", "Kinematic"}));
        FO4HDR_CHECK(Labels(hdr, "base-curve-look") == kLibreDtLabLooks);
        auto dcfLooks = kLibreDtLabLooks;
        dcfLooks.insert(dcfLooks.begin() + 5, "Monochrome");
        FO4HDR_CHECK(Labels(hdr, "3dcf-look") == dcfLooks);
    }
    methods.emplace_back("Vanilla");
    TestPage sdr(BuildGlobalToneMappingPage, true);
    FO4HDR_CHECK(Labels(sdr, "method") == methods);
}

}  // namespace fo4hdr::tests
