// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <optional>

namespace fo4hdr::game::detail {

// One of the game's values, changed where it lies. The game and its console can set it at any time, so a value other
// than the last one stored is the game's new own.
template <class Value>
class ChangedValue
{
public:
    // The game's own value, given what lies there now.
    [[nodiscard]] const Value& Own(const Value& current) noexcept
    {
        if (stored_ != current) own_ = current;
        return own_;
    }
    // Takes note of what is about to lie there.
    [[nodiscard]] Value Store(const Value& value) noexcept
    {
        stored_ = value;
        return value;
    }
    // What to store there now: the game's own value as change turns it.
    template <class Change>
    [[nodiscard]] Value Next(const Value& current, Change change) noexcept
    {
        return Store(change(Own(current)));
    }

private:
    Value own_{};
    std::optional<Value> stored_;
};

}  // namespace fo4hdr::game::detail
