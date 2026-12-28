// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "FO4Isotope/config/PluginConfiguration.hpp"
#include "VanillaSettings.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace fo4hdr::tests {

// A file's bytes; empty when it cannot be read.
[[nodiscard]] inline std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

// Every key at its default, as config/FO4Isotope.ini lists them.
[[nodiscard]] inline std::string EveryDefaultKey()
{
    return RenderPluginConfiguration(ParsePluginConfiguration("").stored, true);
}

// One rendered section, from its header through the line before the next one.
[[nodiscard]] inline std::string IniSection(const std::string& text, std::string_view header)
{
    const auto begin = text.find("[" + std::string(header) + "]\r\n");
    if (begin == std::string::npos) return {};
    const auto end = text.find("\r\n[", begin);
    return text.substr(begin, end == std::string::npos ? end : end + 2 - begin);
}

// True when the rendered text holds exactly this line.
[[nodiscard]] inline bool HasIniLine(std::string_view text, std::string_view line)
{
    for (std::size_t start = 0; start < text.size();)
    {
        const auto end = text.find("\r\n", start);
        if (text.substr(start, end - start) == line) return true;
        if (end == std::string_view::npos) break;
        start = end + 2;
    }
    return false;
}

[[nodiscard]] inline std::uint32_t RepairCount(
    const PluginConfigurationResult& result, ConfigurationRepairKind kind)
{
    return result.repairs.counts[static_cast<std::size_t>(kind)];
}

[[nodiscard]] inline std::string MinimalProductionConfiguration()
{
    return R"ini([General]
HdrEnabled=1
DeveloperMode=0
[Output]
DisplayPeakNits=1000
UiPaperWhiteNits=203
[GlobalToneMapping]
Algorithm=ACES2
[Image]
ExposureEV=0
[Debug]
TraceRenderPipeline=0
DeveloperHdr10Reference=0
ForceHdrSwapChainFailure=0
)ini";
}

[[nodiscard]] inline PluginConfigurationResult ParseWith(std::string_view extra)
{
    return ParsePluginConfiguration(MinimalProductionConfiguration() + std::string(extra));
}

// The repairs extra text adds to those of the minimal configuration.
[[nodiscard]] inline std::int64_t ExtraRepairs(std::string_view extra, ConfigurationRepairKind kind)
{
    const auto baseline = RepairCount(ParsePluginConfiguration(MinimalProductionConfiguration()), kind);
    return static_cast<std::int64_t>(RepairCount(ParseWith(extra), kind)) - baseline;
}

[[nodiscard]] inline std::string ExtendedProductionConfiguration()
{
    return MinimalProductionConfiguration() + R"ini([Output]
VideoWhiteNits=250
[Image]
Contrast=-25
ShadowContrast=-20
HighlightContrast=35
ContrastMidpointEV=0.5
Blacks=-40
Highlights=50
Shadows=-75
Saturation=125
HighlightSaturation=40
Temperature=20
Tint=-30
SaturationMethod=Perceptual
ColorBoost=30
Density=40
DensityRange=-50
SplitToneShadowHue=200
SplitToneShadowStrength=25
SplitToneHighlightHue=45
SplitToneHighlightStrength=35
SplitToneBalance=10
SplitToneSmoothness=60
SplitTonePreserveLuminance=1
OffsetRed=0.01
PowerGreen=1.2
SlopeBlue=0.9
ColorGradingMethod=Affine
ColorGradingCurve=sRGB
GradeTransfer=PreserveHDRColor
[Effects]
VanillaColorGradingLuminance=60
VanillaColorGradingColor=45
FallbackGradeLuminance=75
FallbackGradeColor=40
BloomStrength=75
DistanceBlurStrength=50
HalationAmount=175
RemoveAntiHalationLayer=1
FilmGrain=1
FilmGrainAmount=150
FilmGrainSize=200
FilmGrainColor=40
[PerHue]
HueRange=30
SaturationMask=-40
ValueMask=60
[ACES2]
LookIntensity=0.25
ShadowLift=0.75
[AgX]
MiddleGrayOffsetEV=-0.25
Contrast=2.9
Purity=0.6
ShoulderPower=2.1
[GT7]
ToeStrength=1.4
ShoulderStart=0.55
ColorBlend=0.25
[OpenDRT]
MiddleGrayNits=18.5
Contrast=1.45
ShadowToe=0.02
Purity=0.75
)ini";
}

}  // namespace fo4hdr::tests
