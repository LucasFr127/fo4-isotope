// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets: how far the next frame's shadow
// exposure reaches is how far the darkest 2% of this frame's regions sit beyond half a stop
// under mid grey, and the highlight exposure's is how far the brightest region sits beyond
// half a stop over it. The settings cap both; a frame inside the band fuses three equal
// exposures and keeps its tone.
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
RWTexture2D<float2> Fo4HdrBrackets : register(u0);

[numthreads(1, 1, 1)]
void main()
{
    uint total = 0u;
    [loop]
    for (uint bin = 0u; bin < Fo4HdrLocalToneMappingBins; ++bin)
        total += Fo4HdrStatistics.Load(int3(bin, 0, 0));
    // The darkest share's upper edge, interpolated within its bin.
    const float target = Fo4HdrLocalToneMappingDarkShare * float(total);
    float dark = Fo4HdrLocalToneMappingBinLow + float(Fo4HdrLocalToneMappingBins) * Fo4HdrLocalToneMappingBinWidth;
    float below = 0.0f;
    [loop]
    for (uint index = 0u; index < Fo4HdrLocalToneMappingBins; ++index)
    {
        const float count = float(Fo4HdrStatistics.Load(int3(index, 0, 0)));
        if (count > 0.0f && below + count >= target)
        {
            dark = Fo4HdrLocalToneMappingBinLow +
                (float(index) + (target - below) / count) * Fo4HdrLocalToneMappingBinWidth;
            break;
        }
        below += count;
    }
    const float bright =
        Fo4HdrLocalToneMappingStops(asfloat(Fo4HdrStatistics.Load(int3(Fo4HdrLocalToneMappingBins, 0, 0))));
    Fo4HdrBrackets[uint2(0u, 0u)] = clamp(
        float2(-Fo4HdrLocalToneMappingBand - dark, bright - Fo4HdrLocalToneMappingBand), 0.0f,
        Fo4HdrLocalToneMappingMaxReach);
}
