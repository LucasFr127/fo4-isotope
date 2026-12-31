// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "SettingsPages.hpp"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr::tests {

using Ids = std::vector<std::string>;

// One page built as the menu builds it, whose rows' callbacks read this page's draft.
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

    [[nodiscard]] Ids GroupIds() const
    {
        Ids ids;
        for (const auto& group : built.groups) ids.push_back(group.id);
        return ids;
    }

    // The rows a group shows, its table's cells first.
    [[nodiscard]] Ids RowIds(std::string_view groupId) const
    {
        Ids ids;
        for (const auto& setting : Group(groupId).settings)
            if (RowShown(setting)) ids.push_back(setting.id);
        return ids;
    }

    // Those of them under the group's table.
    [[nodiscard]] Ids RowIdsUnderTable(std::string_view groupId) const
    {
        Ids ids;
        for (const auto* const row : RowsUnderTable(Group(groupId))) ids.push_back(row->id);
        return ids;
    }

    [[nodiscard]] std::size_t LineCount(std::string_view groupId) const { return fo4hdr::LineCount(Group(groupId)); }

    [[nodiscard]] const SettingGroup& Group(std::string_view id) const
    {
        const auto& groups = built.groups;
        const auto found = std::ranges::find(groups, id, &SettingGroup::id);
        if (found == groups.end()) throw std::runtime_error("missing group " + std::string(id));
        return *found;
    }

    [[nodiscard]] const SettingRow& Row(std::string_view id) const
    {
        for (const auto& group : built.groups)
            for (const auto& setting : group.settings)
                if (setting.id == id) return setting;
        throw std::runtime_error("missing row " + std::string(id));
    }

    void ResetAll()
    {
        Activate();
        fo4hdr::ResetAll(built);
    }

    [[nodiscard]] bool ResetAllEnabled()
    {
        Activate();
        return fo4hdr::ResetAllEnabled(built);
    }

    [[nodiscard]] bool Enabled(std::string_view id)
    {
        Activate();
        return RowEnabled(Row(id));
    }

    [[nodiscard]] bool Noted(std::string_view id)
    {
        Activate();
        const auto& row = Row(id);
        return row.noteNow && row.noteNow().has_value();
    }

    [[nodiscard]] std::vector<StatusMessage> Messages()
    {
        Activate();
        return PageMessages(built);
    }

    [[nodiscard]] std::string Notice(std::string_view groupId)
    {
        Activate();
        const auto& notice = Group(groupId).notice;
        return notice ? notice() : std::string{};
    }

    void ResetRows(std::initializer_list<std::string_view> ids)
    {
        Activate();
        SettingGroup group;
        for (const auto id : ids) group.settings.push_back(Row(id));
        ResetCategory(group);
    }

    [[nodiscard]] bool HasReset(std::string_view groupId)
    {
        Activate();
        return OffersCategoryReset(std::span{&Group(groupId), 1});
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
        const std::span groups{built.groups};
        const auto first = static_cast<std::size_t>(std::ranges::find(groups, groupId, &SettingGroup::id) -
            groups.begin());
        ResetCategory(groups.subspan(first, PanelGroupCount(built, first)));
    }

    HdrSettings draft;
    HdrInterfaceSettings interfaceDraft{};
    SettingsPage built;
    SettingsMenuView view{};
    // A row asked the renderer to commit, as a live edit does.
    bool commitRequested{};

private:
    void Activate()
    {
        auto& frame = CurrentSettingsFrame();
        frame = {};
        frame.draft = &draft;
        frame.session = &session_;
        frame.interfaceDraft = &interfaceDraft;
        frame.view = &view;
        frame.commitRequested = &commitRequested;
    }

    HdrSettings session_;
};

}  // namespace fo4hdr::tests
