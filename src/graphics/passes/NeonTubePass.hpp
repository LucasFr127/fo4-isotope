// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "ObservedDraw.hpp"

namespace fo4hdr {

// Forwards the game's draw, with a neon tube shaded round while Neon Roundness is on. A tube's
// shape first goes into FO4Isotope's mask, which takes the same draw once more.
void DrawNeonTube(ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw) noexcept;

} // namespace fo4hdr
