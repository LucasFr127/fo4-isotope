// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "VtableSlot.hpp"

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

}  // namespace fo4hdr::game::vtable_slot
