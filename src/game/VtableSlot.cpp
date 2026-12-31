// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "VtableSlot.hpp"

#include "AddressLibrary.hpp"
#include "DirectCallPatch.hpp"

#include <Windows.h>

namespace fo4hdr::game::vtable_slot {
namespace {

bool ReadableRegion(const MEMORY_BASIC_INFORMATION& info) noexcept
{
    return info.State == MEM_COMMIT && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

bool ContainsBytes(std::uintptr_t base, std::size_t extent, std::uintptr_t address, std::size_t size) noexcept
{
    return address >= base && address - base < extent && size <= extent - (address - base);
}

bool Region(const void* address, std::size_t size, MEMORY_BASIC_INFORMATION& info) noexcept
{
    if (!address || !size) return false;
    if (!::VirtualQuery(address, &info, sizeof(info))) return false;
    if (!ReadableRegion(info)) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    const auto base = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    return ContainsBytes(base, info.RegionSize, start, size);
}

// Whether a call to the address runs code, the game's or another mod's.
[[nodiscard]] bool IsCode(const void* address) noexcept
{
    constexpr DWORD kExecutable =
        PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    MEMORY_BASIC_INFORMATION info{};
    return Region(address, 1, info) && (info.Protect & kExecutable) != 0;
}

// The place in the game if it qualified, otherwise null, with its address in the startup log.
template <class Place>
[[nodiscard]] Place* Qualified(Place* place, bool qualifies) noexcept
{
    if (!qualifies) direct_call_patch::RecordSiteMismatch(reinterpret_cast<std::uintptr_t>(place), {});
    return qualifies ? place : nullptr;
}

[[nodiscard]] void* FindFunction(const REX::FModule& module, const VirtualFunction& expected)
{
    const auto base = module.GetBaseAddress();
    const auto rva = direct_call_patch::ResolveMapping(AddressLibrary::Entries(), base, expected.functionId);
    if (rva == 0) return nullptr;
    return Qualified(reinterpret_cast<void*>(base + rva), IsGameCode(module, base + rva) &&
        direct_call_patch::MatchesNativeCode(base + rva, expected.functionBytes, Read));
}

[[nodiscard]] void** FindPlace(const REX::FModule& module, std::uint64_t tableId, std::size_t index)
{
    const auto base = module.GetBaseAddress();
    const auto rva = direct_call_patch::ResolveMapping(AddressLibrary::Entries(), base, tableId);
    if (rva == 0) return nullptr;
    const auto slot = base + rva + index * sizeof(void*);
    return Qualified(reinterpret_cast<void**>(slot), InSection(module, ".rdata", slot, sizeof(void*)));
}

// The slot with its function, or nothing where another one is in it, which the startup log then gets.
template <class Expected>
[[nodiscard]] FoundSlot SlotWith(void** slot, Expected expected)
{
    if (!slot) return {};
    void* found{};
    if (ReadSlot(slot, found) && expected(found)) return {slot, found};
    RecordHeld(slot, found);
    return {};
}

}  // namespace

bool Read(const void* source, void* destination, std::size_t size) noexcept
{
    SIZE_T copied{};
    return source && ::ReadProcessMemory(::GetCurrentProcess(), source, destination,
        size, &copied) && copied == size;
}

bool InSection(const REX::FModule& module, const char* name, std::uintptr_t address, std::size_t size)
{
    const auto section = module.GetSection(name);
    if (!ContainsBytes(section.GetAddress(), section.GetSize(), address, size)) return false;
    MEMORY_BASIC_INFORMATION info{};
    return Region(reinterpret_cast<void*>(address), size, info) &&
        info.AllocationBase == reinterpret_cast<void*>(module.GetBaseAddress()) && info.Type == MEM_IMAGE;
}

bool IsGameCode(const REX::FModule& module, std::uintptr_t address)
{
    if (!address || !InSection(module, ".text", address, 1)) return false;
    MEMORY_BASIC_INFORMATION info{};
    if (!Region(reinterpret_cast<void*>(address), 1, info)) return false;
    return (info.Protect & 0xFF) == PAGE_EXECUTE_READ;
}

bool ReadSlot(void** slot, void*& original)
{
    MEMORY_BASIC_INFORMATION info{};
    if (!Region(slot, sizeof(void*), info)) return false;
    if (reinterpret_cast<std::uintptr_t>(slot) % alignof(void*) != 0) return false;
    return Read(slot, &original, sizeof(original));
}

void RecordHeld(void** slot, void* found) noexcept
{
    direct_call_patch::RecordForeignFunction(
        reinterpret_cast<std::uintptr_t>(slot), {}, reinterpret_cast<std::uintptr_t>(found));
}

void RestoreSlot(void** slot, void* original, void* hook)
{
    DWORD prior{};
    if (!::VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prior)) return;
    ::InterlockedCompareExchangePointer(slot, original, hook);
    DWORD ignored{};
    ::VirtualProtect(slot, sizeof(void*), prior, &ignored);
}

Swap SwapSlot(void** slot, void* original, void* hook)
{
    DWORD prior{};
    if (!::VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prior)) return Swap::failed;
    const auto replaced = ::InterlockedCompareExchangePointer(slot, hook, original) == original;
    DWORD ignored{};
    const auto restored = ::VirtualProtect(slot, sizeof(void*), prior, &ignored) != FALSE;
    if (replaced && restored) return Swap::installed;
    if (replaced) RestoreSlot(slot, original, hook);
    if (!restored) ::VirtualProtect(slot, sizeof(void*), prior, &ignored);
    return replaced ? Swap::failed : Swap::conflicting;
}

FoundSlot Find(const REX::FModule& module, const VirtualFunction& expected)
{
    auto* const function = FindFunction(module, expected);
    if (!function) return {};
    return SlotWith(FindPlace(module, expected.tableId, expected.index), [function](void* found) { return found == function; });
}

FoundSlot FindDeclared(const REX::FModule& module, std::uint64_t tableId, std::size_t index)
{
    return SlotWith(FindPlace(module, tableId, index),
        [&module](void* found) { return IsGameCode(module, reinterpret_cast<std::uintptr_t>(found)); });
}

FoundSlot FindShared(const REX::FModule& module, std::uint64_t tableId, std::size_t index)
{
    return SlotWith(FindPlace(module, tableId, index), IsCode);
}

bool Install(const FoundSlot& found, void* hook)
{
    return Qualified(found.slot, SwapSlot(found.slot, found.function, hook) == Swap::installed) != nullptr;
}

}  // namespace fo4hdr::game::vtable_slot
