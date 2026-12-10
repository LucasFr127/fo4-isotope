// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The shadow exposure reaches as far
// as the darkest 2% of this frame's regions sit beyond the band, three quarters of a stop,
// under mid grey. The highlight exposure has one reach per tile of base texels: how far the
// brightest region near the tile sits beyond the band over mid grey, where each tile takes the
// largest reach round it less the whole cap over twelve tiles of distance, so a lamp opens the
// highlight exposure near itself and not across the frame. The settings cap both. The reach
// the next frame uses follows these measurements with a quarter-second time constant, so a
// passing flash barely moves it; a frame inside the band fuses three equal exposures and keeps
// its tone.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
// Each tile's brightest region, as float bits.
Texture2D<uint> Fo4HdrTiles : register(t1);
// The highlight reach of each tile, then one more row whose first texel holds the shadow
// reach; read and written here.
RWTexture2D<float> Fo4HdrBrackets : register(u0);

// How far the darkest share of the regions sits beyond the band under mid grey.
float MeasureShadowReach()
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
    return clamp(-Fo4HdrLocalToneMappingBand - dark, 0.0f, Fo4HdrLocalToneMappingShadowExposureEv);
}

// The largest highlight reach round a tile, each less the cap over the cone's radius.
float MeasureHighlightReach(int2 tile, int2 size)
{
    const float cap = Fo4HdrLocalToneMappingHighlightExposureEv;
    float reach = 0.0f;
    [loop]
    for (int dy = -Fo4HdrLocalToneMappingReachTiles; dy <= Fo4HdrLocalToneMappingReachTiles; ++dy)
    {
        [loop]
        for (int dx = -Fo4HdrLocalToneMappingReachTiles; dx <= Fo4HdrLocalToneMappingReachTiles; ++dx)
        {
            const int2 other = tile + int2(dx, dy);
            if (any(other < 0) || any(other >= size))
                continue;
            const float own = clamp(Fo4HdrLocalToneMappingStops(asfloat(Fo4HdrTiles.Load(int3(other, 0)))) -
                Fo4HdrLocalToneMappingBand, 0.0f, cap);
            reach = max(reach, own - cap * length(float2(dx, dy)) / float(Fo4HdrLocalToneMappingReachTiles));
        }
    }
    return reach;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrBrackets.GetDimensions(width, height);
    const int2 tiles = int2(width, height - 1u);
    const bool shadow = id.x == 0u && id.y == height - 1u;
    if (!shadow && (id.x >= width || id.y >= height - 1u))
        return;
    float measured;
    [branch]
    if (shadow)
        measured = MeasureShadowReach();
    else
        measured = MeasureHighlightReach(int2(id.xy), tiles);
    // Weighted rather than interpolated, so a blend of 1 takes the measurement exactly.
    Fo4HdrBrackets[id.xy] = Fo4HdrBrackets[id.xy] * (1.0f - Fo4HdrLocalToneMappingReachBlend) +
        measured * Fo4HdrLocalToneMappingReachBlend;
}
