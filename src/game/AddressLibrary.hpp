// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once
#include <REL/IDDB.h>
#include <span>

namespace fo4hdr::game {

// The running build's Address Library as CommonLib maps it, sorted by ID. CommonLib's own
// lookup ends the game on a missing ID, and its public inverse container copies and sorts
// the whole table, over a million entries on 1.10.163.
class AddressLibrary : REL::IDDB
{
public:
    using Entry = MAPPING;

    [[nodiscard]] static std::span<const Entry> Entries()
    {
        std::span<Entry> (IDDB::*entries)() const = &AddressLibrary::get_id2offset<Entry>;
        return (IDDB::GetSingleton()->*entries)();
    }
};

} // namespace fo4hdr::game
