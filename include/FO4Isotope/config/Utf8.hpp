// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Tells UTF-8 from other bytes, which names from mods and from the INI can hold.
#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace fo4hdr {
namespace utf8 {

[[nodiscard]] constexpr std::size_t SequenceLength(unsigned char lead) noexcept
{
    if (lead >= 0xC2U && lead <= 0xDFU) return 2;
    if (lead >= 0xE0U && lead <= 0xEFU) return 3;
    if (lead >= 0xF0U && lead <= 0xF4U) return 4;
    return 0;
}

[[nodiscard]] constexpr bool IsSecondByte(unsigned char lead, unsigned char second) noexcept
{
    unsigned char minimum = 0x80U;
    unsigned char maximum = 0xBFU;
    switch (lead)
    {
    case 0xE0U: minimum = 0xA0U; break;
    case 0xEDU: maximum = 0x9FU; break;
    case 0xF0U: minimum = 0x90U; break;
    case 0xF4U: maximum = 0x8FU; break;
    default: break;
    }
    return second >= minimum && second <= maximum;
}

}  // namespace utf8

// The length of the letter outside ASCII that the text starts with; 0 when that is not UTF-8.
[[nodiscard]] constexpr std::size_t ValidUtf8Prefix(std::string_view text) noexcept
{
    const auto lead = static_cast<unsigned char>(text.front());
    const auto length = utf8::SequenceLength(lead);
    if (length == 0 || length > text.size()) return 0;
    if (!utf8::IsSecondByte(lead, static_cast<unsigned char>(text[1]))) return 0;
    const auto tail = text.substr(2, length - 2);
    if (!std::ranges::all_of(tail, [](unsigned char byte) {
            return (byte & 0xC0U) == 0x80U;
        })) return 0;
    return length;
}

// The text with a question mark in place of every byte that is not UTF-8.
[[nodiscard]] inline std::string ValidUtf8Text(std::string_view text)
{
    std::string valid{text};
    for (std::size_t index = 0; index < text.size();)
    {
        const bool ascii = static_cast<unsigned char>(text[index]) <= 0x7FU;
        const auto length = ascii ? std::size_t{1} : ValidUtf8Prefix(text.substr(index));
        if (length == 0) valid[index] = '?';
        index += std::max(length, std::size_t{1});
    }
    return valid;
}

}  // namespace fo4hdr
