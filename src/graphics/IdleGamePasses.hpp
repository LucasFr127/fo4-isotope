// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's full-screen effects that would not change the picture, as the game layer reads them.
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"
#include "FO4Isotope/output/RenderPipelineContract.hpp"

namespace fo4hdr {

// For each shader the game binds for a known pass, on the thread that draws. Foreign marks another mod's, whose
// effect keeps running.
void ObserveGamePass(RenoDxShaderPass pass, bool foreign) noexcept;
// At the end of Present, while the settings shape the picture. A loading screen has the shaders looked at again.
void PublishIdleGamePasses(const HdrSettings& active) noexcept;

}  // namespace fo4hdr
