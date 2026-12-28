// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/HdrSettings.hpp"

namespace fo4hdr::tests {

// The game's own image in SDR: its tone map and auto exposure, without Local Tone Mapping. It needs no operator table.
[[nodiscard]] inline HdrSettings VanillaSdrSettings()
{
    auto settings = DefaultSdrSettings();
    settings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    settings.localToneMapping.enabled = false;
    settings.autoExposureDarkPlacesPercent = 100.0;
    settings.autoExposureBrightPlacesPercent = 100.0;
    settings.autoExposureSpeedPercent = 100.0;
    return settings;
}

}  // namespace fo4hdr::tests
