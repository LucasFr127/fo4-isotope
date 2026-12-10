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
constexpr std::array<std::string_view, 3> kSliders{"local-tone-mapping-shadow-exposure",
    "local-tone-mapping-highlight-exposure", "local-tone-mapping-middle-gray"};

[[nodiscard]] std::string SwitchNote(TestPage& page)
{
    if (!page.Noted(kSwitch)) return {};
    return page.Row(kSwitch).resolveFeedback()->message;
}

}  // namespace

// Local Tone Mapping's page in both profiles: its switch, then Shadow Exposure, Highlight
// Exposure and Middle Gray as free sliders, disabled without a note while it is off. Reset
// all still restores them. Only HDR's Highlight Exposure says how Peak Brightness scales
// it. While on, the switch notes only why the stage could not run: running and waiting
// need no note, and the page's own note covers ENB.
void TestLocalToneMappingPage()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildLocalToneMappingPage, sdr);
        FO4HDR_CHECK((page.GroupIds() == Ids{"master"}));
        FO4HDR_CHECK((page.RowIds("master") == Ids{std::string(kSwitch), std::string(kSliders[0]),
            std::string(kSliders[1]), std::string(kSliders[2])}));
        for (const auto id : kSliders)
        {
            const auto* slider = std::get_if<dmui::DoubleSettingControl>(&page.Row(id).control);
            FO4HDR_CHECK(slider != nullptr && !slider->quantization.has_value());
        }
        FO4HDR_CHECK(page.Row(kSliders[1]).description.contains("Peak Brightness") == !sdr);
        FO4HDR_CHECK(std::ranges::none_of(kSliders, [&](auto id) { return page.Enabled(id) || page.Noted(id); }));
        page.view.localToneMappingStatus = {"Paused.", StatusSeverity::warning};
        FO4HDR_CHECK(SwitchNote(page).empty());

        page.draft.localToneMapping = {false, 3.0, 4.5, -1.5};
        page.ResetAll();
        FO4HDR_CHECK(page.draft.localToneMapping == LocalToneMappingSettings{});

        page.draft.localToneMapping.enabled = true;
        FO4HDR_CHECK(std::ranges::all_of(kSliders, [&](auto id) { return page.Enabled(id); }));
        FO4HDR_CHECK(SwitchNote(page) == "Paused.");
        page.view.localToneMappingStatus = {"Active."};
        FO4HDR_CHECK(!page.Noted(kSwitch));
        page.view.enbDetected = true;
        FO4HDR_CHECK(!page.Noted(kSwitch));
    }
}

}  // namespace fo4hdr::tests
