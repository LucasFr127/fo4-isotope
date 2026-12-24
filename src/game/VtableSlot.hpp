// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Checked replacement of one entry of a virtual table in the game's image.
#pragma once

#include <REX/FModule.h>
#include <cstddef>
#include <cstdint>

namespace fo4hdr::game::vtable_slot {

enum class Swap { installed, conflicting, failed };

[[nodiscard]] bool Read(const void* source, void* destination, std::size_t size) noexcept;
// Whether the bytes lie in this section of the game's image and are readable.
[[nodiscard]] bool InSection(const REX::FModule& module, const char* name, std::uintptr_t address, std::size_t size);
// Whether the address is game code, which must not be writable.
[[nodiscard]] bool IsGameCode(const REX::FModule& module, std::uintptr_t address);
[[nodiscard]] bool ReadSlot(void** slot, void*& original);
// Swaps the slot only while it still holds the original; the hook must stay callable for the process's
// lifetime, since a failed rollback may leave it reachable.
[[nodiscard]] Swap SwapSlot(void** slot, void* original, void* hook);
// Puts the original back while the slot still holds the hook.
void RestoreSlot(void** slot, void* original, void* hook);

}  // namespace fo4hdr::game::vtable_slot
