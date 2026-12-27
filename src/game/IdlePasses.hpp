// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Has the game leave out full-screen effects that would not change the picture.
#pragma once

#include <cstdint>

namespace fo4hdr::game {

// Each takes the slot in which the game asks that effect whether it runs.
[[nodiscard]] bool InitializeIdleDistanceBlur(bool requested) noexcept;
[[nodiscard]] bool InitializeIdleMotionBlur(bool requested) noexcept;

namespace detail {

// Whether the game's depth of field is about to blur the distance alone, for which it has a shader of its own. The
// image space's number also holds the blur's size. Under water, where fogged is set, the game takes other shaders.
[[nodiscard]] constexpr bool BlursDistanceAlone(float mode, bool fogged) noexcept
{
    return !fogged && (static_cast<std::int64_t>(mode) & 3) == 2;
}

}  // namespace detail
}  // namespace fo4hdr::game
