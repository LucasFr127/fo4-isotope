// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"

namespace fo4hdr {

struct DrawInvocation
{
    void (*invoke)(void*);
    void* arguments;
    // DrawIndexed of three indices from the start, as the game draws its full-screen passes.
    bool indexedTriangle{};
    // DrawIndexed of six indices.
    bool sixIndices{};
    void operator()() const { invoke(arguments); }
};
void ExecuteObservedDraw(DrawObservation&, ID3D11DeviceContext*, const DrawInvocation&) noexcept;

} // namespace fo4hdr
