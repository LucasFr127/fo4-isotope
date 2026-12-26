// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// God Rays, over the light shafts that the game has a library of its own draw.
#pragma once

#include <array>
#include <cstring>

namespace fo4hdr::game {

// Takes the game's two calls into that library which draw the shafts and put them over the picture.
[[nodiscard]] bool InitializeGodRays(bool requested) noexcept;

namespace detail {

// What the game tells the library about the second of them. The strength is a factor over the shafts' light.
struct alignas(16) GodRaysLook
{
    std::array<float, 3> first{};
    float strength{};
    std::array<float, 20> rest{};
};
static_assert(sizeof(GodRaysLook) == 0x60);

[[nodiscard]] inline GodRaysLook ChangeGodRays(const void* own, float gain) noexcept
{
    GodRaysLook look;
    std::memcpy(&look, own, sizeof(look));
    look.strength *= gain;
    return look;
}

}  // namespace detail
}  // namespace fo4hdr::game
