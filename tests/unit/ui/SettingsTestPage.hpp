// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#pragma once

#include "PageSearch.hpp"
#include "SettingsPages.hpp"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace fo4hdr::tests {

using Ids = std::vector<std::string>;

// One page built as the menu builds it, against a client with no host, so the
// rows' callbacks read this page's draft.
class TestPage
{
public:
    TestPage(void (*build)(SettingsPageBuilder&), bool sdr = false) :
        draft(sdr ? DefaultSdrSettings() : HdrSettings{}), session_(draft)
    {
        Activate();
        SettingsPageBuilder builder(built, draft, sdr);
        build(builder);
    }
    TestPage(const TestPage&) = delete;
    TestPage& operator=(const TestPage&) = delete;
    ~TestPage() { CurrentSettingsFrame() = {}; }

    // The page's groups in order, without its Status group.
    [[nodiscard]] Ids GroupIds() const
    {
        Ids ids;
        for (const auto& group : built.page.groups)
            if (group.id != "status") ids.push_back(group.id);
        return ids;
    }

    // The rows a group shows, its table's cells first.
    [[nodiscard]] Ids RowIds(std::string_view groupId) const
    {
        Ids ids;
        for (const auto& setting : Group(groupId).settings)
            if (!setting.isVisible || setting.isVisible()) ids.push_back(setting.id);
        return ids;
    }

    // Those of them the host draws, which leaves the table's cells to the table.
    [[nodiscard]] Ids HostRowIds(std::string_view groupId) const
    {
        Ids ids;
        for (const auto& row : HostRows(built, Group(groupId)))
            ids.push_back(std::get<dmui::setting_detail::EvaluatedSetting>(row).setting->id);
        return ids;
    }

    // How many lines the group's heading counts.
    [[nodiscard]] std::size_t LineCount(std::string_view groupId) const
    {
        return ShownLineCount(built, Group(groupId));
    }

    [[nodiscard]] const dmui::SettingGroup& Group(std::string_view id) const
    {
        const auto& groups = built.page.groups;
        const auto found = std::ranges::find(groups, id, &dmui::SettingGroup::id);
        if (found == groups.end()) throw std::runtime_error("missing group " + std::string(id));
        return *found;
    }

    [[nodiscard]] const dmui::SettingDescriptor& Row(std::string_view id) const
    {
        for (const auto& group : built.page.groups)
            for (const auto& setting : group.settings)
                if (setting.id == id) return setting;
        throw std::runtime_error("missing row " + std::string(id));
    }

    // The header's Reset all, as the menu runs it: the page's own reset, else the host's.
    void ResetAll()
    {
        Activate();
        if (built.page.actions.reset) built.page.actions.reset();
        else built.page.ResetToDefaults();
    }

    [[nodiscard]] bool ResetAllEnabled()
    {
        Activate();
        return fo4hdr::ResetAllEnabled(built);
    }

    [[nodiscard]] bool Enabled(std::string_view id)
    {
        Activate();
        const auto& row = Row(id);
        return !row.isEnabled || row.isEnabled();
    }

    [[nodiscard]] bool Noted(std::string_view id)
    {
        Activate();
        const auto& row = Row(id);
        return row.resolveFeedback && row.resolveFeedback().has_value();
    }

    [[nodiscard]] std::string Notice(std::string_view groupId)
    {
        Activate();
        return GroupNoticeText(built, groupId);
    }

    void ResetRows(std::initializer_list<std::string_view> ids)
    {
        Activate();
        dmui::SettingGroup group;
        for (const auto id : ids) group.settings.push_back(Row(id));
        ResetCategory(group);
    }

    [[nodiscard]] bool HasReset(std::string_view groupId)
    {
        Activate();
        return HasCategoryReset(Group(groupId));
    }

    [[nodiscard]] bool ResetEnabled(std::string_view groupId)
    {
        Activate();
        return CategoryModified(Group(groupId));
    }

    void PressReset(std::string_view groupId)
    {
        Activate();
        ResetCategory(Group(groupId));
    }

    // The Reset of the panel a group heads, over every group on that panel, as the menu runs it.
    void PressPanelReset(std::string_view groupId)
    {
        Activate();
        const std::span groups{built.page.groups};
        const auto first = static_cast<std::size_t>(std::ranges::find(groups, groupId, &dmui::SettingGroup::id) -
            groups.begin());
        ResetCategory(groups.subspan(first, PanelGroupCount(built, first)));
    }

    HdrSettings draft;
    HdrInterfaceSettings interfaceDraft{};
    BuiltSettingsPage built;
    SettingsMenuView view{};
    // A row asked the renderer to commit, as a live edit does.
    bool commitRequested{};

private:
    void Activate()
    {
        auto& frame = CurrentSettingsFrame();
        frame = {};
        frame.client = &client_;
        frame.draft = &draft;
        frame.session = &session_;
        frame.interfaceDraft = &interfaceDraft;
        frame.view = &view;
        frame.commitRequested = &commitRequested;
    }

    dmui::Client client_{"fo4isotope-tests", "FO4Isotope tests", {1, 0}};
    HdrSettings session_;
};

}  // namespace fo4hdr::tests
