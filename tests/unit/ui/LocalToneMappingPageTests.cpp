// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "../UnitTestSuite.hpp"
#include "SettingsPages.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <variant>

namespace fo4hdr::tests {

namespace {

constexpr std::string_view kSwitch{"local-tone-mapping-enabled"};
constexpr std::array<std::string_view, 6> kSliders{"local-tone-mapping-shadow-exposure",
    "local-tone-mapping-shadow-threshold", "local-tone-mapping-highlight-exposure",
    "local-tone-mapping-highlight-threshold", "local-tone-mapping-middle-gray", "local-tone-mapping-regional-contrast"};

[[nodiscard]] std::string SwitchNote(TestPage& page)
{
    if (!page.Noted(kSwitch)) return {};
    return page.Row(kSwitch).resolveFeedback()->message;
}

// In HDR the two highlight sliders, and no other row, say that no highlight is darkened from the peak in use
// of 1000 nits, which on Auto is the display's.
void CheckHighlightNote(TestPage& page, bool sdr)
{
    const auto noted = [&page] {
        Ids ids;
        for (const auto id : kSliders)
            if (page.Noted(id)) ids.emplace_back(id);
        return ids;
    };
    const auto both = sdr ? Ids{} : Ids{std::string(kSliders[2]), std::string(kSliders[3])};
    page.draft.displayPeakAuto = false;
    page.draft.displayPeakNits = 999.0;
    FO4HDR_CHECK(noted().empty());
    page.draft.displayPeakNits = 1000.0;
    FO4HDR_CHECK(noted() == both);
    page.draft.displayPeakAuto = true;
    page.view.display.usablePeakNits = 460.0;
    FO4HDR_CHECK(noted().empty());
    page.view.display.usablePeakNits = 1500.0;
    FO4HDR_CHECK(noted() == both);
    page.draft.localToneMapping.enabled = false;
    FO4HDR_CHECK(noted().empty());
}

}  // namespace

// Local Tone Mapping's page in both profiles: its switch, then Shadow Exposure and Threshold,
// Highlight Exposure and Threshold, Middle Gray and Regional Contrast as free sliders,
// disabled without a note while it is off. Reset all still restores them. Only HDR's
// Highlight Exposure says how Peak Brightness scales it. While on, the switch notes only why
// the stage could not run: running and waiting need no note, and the page's own note covers
// ENB.
void TestLocalToneMappingPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildLocalToneMappingPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"master"}));
        Ids rows{std::string(kSwitch)};
        for (const auto id : kSliders) rows.emplace_back(id);
        FO4HDR_CHECK(page.RowIds("master") == rows);
        for (const auto id : kSliders)
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(id).control);
            FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value());
            FO4HDR_CHECK(page.Row(id).description.contains("Peak Brightness") == (!sdr && id == kSliders[2]));
        }
        // The page opens at its profile's defaults, where the stage is on.
        const auto defaults = page.draft.localToneMapping;
        FO4HDR_CHECK(defaults.enabled);
        page.draft.localToneMapping.enabled = false;
        FO4HDR_CHECK(std::ranges::none_of(kSliders, [&](auto id) { return page.Enabled(id) || page.Noted(id); }));
        page.view.localToneMappingStatus = {"Paused.", StatusSeverity::warning};
        FO4HDR_CHECK(SwitchNote(page).empty());

        page.draft.localToneMapping = {false, 3.0, 3.5, -1.5, 2.0, 0.5, 60.0};
        page.ResetAll();
        FO4HDR_CHECK(page.draft.localToneMapping == defaults);

        page.draft.localToneMapping.enabled = true;
        FO4HDR_CHECK(std::ranges::all_of(kSliders, [&](auto id) { return page.Enabled(id); }));
        FO4HDR_CHECK(SwitchNote(page) == "Paused.");
        page.view.localToneMappingStatus = {"Active."};
        FO4HDR_CHECK(!page.Noted(kSwitch));
        page.view.enbDetected = true;
        FO4HDR_CHECK(!page.Noted(kSwitch));
        CheckHighlightNote(page, sdr);
    }
}

}  // namespace fo4hdr::tests
