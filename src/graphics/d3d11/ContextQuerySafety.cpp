// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ContextQuerySafety.hpp"

namespace fo4hdr {

bool ContextQuerySafety::EnterCommandList() noexcept
{
    if (executionDepth == capacity) { unknown = true; return false; }
    ++executionDepth;
    return true;
}

void ContextQuerySafety::LeaveCommandList() noexcept
{
    if (executionDepth == 0) { unknown = true; return; }
    --executionDepth;
}

void ContextQuerySafety::Begin(const void* key) noexcept
{
    if (key == nullptr) { unknown = true; return; }
    // D3D11 restarts an active range on another Begin; one End still closes it.
    auto slot = std::find(active.begin(), active.end(), key);
    if (slot == active.end()) slot = std::find(active.begin(), active.end(), nullptr);
    if (slot == active.end()) { unknown = true; return; }
    *slot = key;
    openPresents[static_cast<std::size_t>(slot - active.begin())] = 0;
}

void ContextQuerySafety::End(const void* key) noexcept
{
    if (key == nullptr) return;
    for (auto& entry : active)
        if (entry == key) { entry = nullptr; return; }
    // End-only timestamp/event queries do not clear unrelated scopes.
}

bool ContextQuerySafety::CanDispatch() const noexcept
{
    if (unknown || executionDepth != 0) return false;
    for (const auto* entry : active)
        if (entry != nullptr) return false;
    return true;
}

void ContextQuerySafety::RetireFrame() noexcept
{
    // Command-list depth is balanced by its scope.
    for (std::size_t slot = 0; slot < capacity; ++slot)
        if (active[slot] != nullptr && ++openPresents[slot] > openPresentLimit) active[slot] = nullptr;
    unknown = false;
}

} // namespace fo4hdr
