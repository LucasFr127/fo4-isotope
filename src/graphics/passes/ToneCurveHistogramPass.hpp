// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "../DrawObservation.hpp"
#include "ObservedDraw.hpp"

#include <d3d11.h>

#include <cstdint>

namespace fo4hdr {

// The histogram behind the Tone Curve's graph: the levels of the picture that the curve gets. None of it
// exists while no page shows it.

// The menu asks for it in each frame that shows the graph, for the curve there: 0 for the main one, then red's, green's
// and blue's.
void RequestToneCurveHistogram(std::uint32_t curve) noexcept;
// White with the columns as its alpha; null until a picture has been measured.
[[nodiscard]] ID3D11ShaderResourceView* ToneCurveHistogram() noexcept;
// Whether pictures are measured. The draw with the curve must then be ours and read the game's own copy of the scene.
[[nodiscard]] bool MeasuresToneCurve() noexcept;
// Before a draw: if it is the frame's first that holds the curve, repeats it without the curve into an image of our own
// and counts that. replaced: our program and the settings are bound for it.
void MeasureToneCurveInput(
    ID3D11DeviceContext* context, const DrawObservation& record, const DrawInvocation& draw, bool replaced) noexcept;

void CommitToneCurveHistogramAtEndPresent(ID3D11Device* device) noexcept;
void ResetToneCurveHistogram() noexcept;

} // namespace fo4hdr
