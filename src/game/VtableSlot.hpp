// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Checked replacement of one entry of a virtual table in the game's image.
#pragma once

#include <REX/FModule.h>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fo4hdr::game::vtable_slot {

enum class Swap { installed, conflicting, failed };

[[nodiscard]] bool Read(const void* source, void* destination, std::size_t size) noexcept;
// Whether the bytes lie in this section of the game's image and are readable.
[[nodiscard]] bool InSection(const REX::FModule& module, const char* name, std::uintptr_t address, std::size_t size);
// Whether the address is game code, which must not be writable.
[[nodiscard]] bool IsGameCode(const REX::FModule& module, std::uintptr_t address);
[[nodiscard]] bool ReadSlot(void** slot, void*& original);
// Gives the startup log what a slot holds in place of the expected function.
void RecordHeld(void** slot, void* found) noexcept;
// Swaps the slot only while it still holds the original; the hook must stay callable for the process's
// lifetime, since a failed rollback may leave it reachable.
[[nodiscard]] Swap SwapSlot(void** slot, void* original, void* hook);
// Puts the original back while the slot still holds the hook.
void RestoreSlot(void** slot, void* original, void* hook);

// A virtual function of the game by its table and place there, and the function that must be in it, with its first
// bytes.
struct VirtualFunction
{
    std::uint64_t tableId{};
    std::size_t index{};
    std::uint64_t functionId{};
    std::span<const std::uint8_t> functionBytes;
};
struct FoundSlot
{
    void** slot{};
    void* function{};
};
// Nothing unless the slot holds exactly that function; the startup log then gets the first place that is wrong.
[[nodiscard]] FoundSlot Find(const REX::FModule& module, const VirtualFunction& expected);
// The slot of a function that CommonLibF4 declares, where nothing but that is taken from it: any code of the game's
// will do.
[[nodiscard]] FoundSlot FindDeclared(const REX::FModule& module, std::uint64_t tableId, std::size_t index);
// The same, but another mod's function may be in the slot already. Only for a hook that changes nothing for it, because
// that function then gets each call after the hook.
[[nodiscard]] FoundSlot FindShared(const REX::FModule& module, std::uint64_t tableId, std::size_t index);
// SwapSlot for a found one, with the slot's address in the startup log where that fails.
[[nodiscard]] bool Install(const FoundSlot& found, void* hook);

}  // namespace fo4hdr::game::vtable_slot
