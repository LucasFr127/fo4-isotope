// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The INI sections of scenes: [Night], [Interior], [Place1] and on, and their Sdr twins.
#pragma once

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fo4hdr {

// A loaded INI, which must outlive what is read from it.
struct IniText
{
    // In the file's order.
    std::vector<const char*> sections;
    // A key's text, or null.
    std::function<const char*(const char* section, const char* key)> find;
};

struct SceneSectionsRead
{
    SceneSettings scenes;
    // The sections and keys that were taken; the rest of the file is not theirs.
    std::vector<std::pair<std::string_view, std::string_view>> taken;
    std::vector<ConfigurationRepair> repairs;
};
// A section holds only what its scene changes. One of a place without a record, or with one that an earlier
// section has, is left out, as are Night's keys of settings that cannot fade.
[[nodiscard]] SceneSectionsRead ReadSceneSections(const IniText& ini);

struct SceneEntry
{
    std::string section;
    std::string key;
    std::string text;
};
// What the file holds of the scenes for one profile, in its order. The places' own keys go with the HDR one.
[[nodiscard]] std::vector<SceneEntry> SceneEntries(const SceneSettings& scenes, bool sdr);

}  // namespace fo4hdr
