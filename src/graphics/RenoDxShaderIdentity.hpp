// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2024 Carlos Lopez
 *
 * FO4Isotope modification: reduced the pinned RenoDX hash helper to the
 * raw-bytecode CRC-32 operation used by the Fallout 4 shader matcher, a byte
 * at a time from a table.
 * Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/utils/hash.hpp
 * See THIRD_PARTY_NOTICES.md.
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr {

// The reflected IEEE CRC-32 of each byte value. Launch hashes every pixel shader the game
// creates, which took four times as long a bit at a time.
inline constexpr auto kCrc32Table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t value = 0; value < table.size(); ++value)
    {
        auto crc = value;
        for (unsigned bit = 0; bit < 8; ++bit)
        {
            const auto reflectedPolynomial = std::uint32_t{0xEDB88320u};
            const auto mask = std::uint32_t{0} - (crc & 1u);
            crc = (crc >> 1u) ^ (reflectedPolynomial & mask);
        }
        table[value] = crc;
    }
    return table;
}();

[[nodiscard]] constexpr std::uint32_t ComputeRenoDxShaderCrc32(
    std::span<const std::byte> bytecode) noexcept
{
    auto crc = std::uint32_t{0xFFFFFFFFu};
    for (const auto value : bytecode)
        crc = (crc >> 8u) ^ kCrc32Table[(crc ^ std::to_integer<std::uint32_t>(value)) & 0xFFu];
    return ~crc;
}

}  // namespace fo4hdr
