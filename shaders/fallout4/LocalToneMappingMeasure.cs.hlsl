// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets: how far the shadow exposure
// reaches is how far the darkest 2% of this frame's regions sit beyond half a stop under mid
// grey, and the highlight exposure's is how far the brightest region sits beyond half a stop
// over it, each capped by its setting. The reach the next frame uses follows those
// measurements with a quarter-second time constant, so a passing flash barely moves it; a
// frame inside the band fuses three equal exposures and keeps its tone.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
// The shadow reach at texel 0 and the highlight reach at texel 1, read and written here.
RWTexture2D<float> Fo4HdrBrackets : register(u0);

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
    const float2 measured = clamp(
        float2(-Fo4HdrLocalToneMappingBand - dark, bright - Fo4HdrLocalToneMappingBand), 0.0f,
        float2(Fo4HdrLocalToneMappingShadowExposureEv, Fo4HdrLocalToneMappingHighlightExposureEv));
    const float2 previous = float2(Fo4HdrBrackets[uint2(0u, 0u)], Fo4HdrBrackets[uint2(1u, 0u)]);
    // Weighted rather than interpolated, so a blend of 1 takes the measurement exactly.
    const float2 reach =
        previous * (1.0f - Fo4HdrLocalToneMappingReachBlend) + measured * Fo4HdrLocalToneMappingReachBlend;
    Fo4HdrBrackets[uint2(0u, 0u)] = reach.x;
    Fo4HdrBrackets[uint2(1u, 0u)] = reach.y;
}
