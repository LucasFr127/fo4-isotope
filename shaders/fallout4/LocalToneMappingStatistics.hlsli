// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The guide pass records the frame's
// regions, 2x2 base texels each, as a histogram of stops from mid grey and as the brightest
// region of each tile of base texels. LocalToneMappingMeasure.cs.hlsl turns the histogram
// into how far the shadow exposure reaches in the next frame, and the tiles into how far the
// highlight exposure reaches round each, so a frame whose range fits is left alone and a
// lamp opens the highlight exposure only near itself. Mid grey here and in the measure pass
// is the stage's, from Fo4HdrLocalToneMappingMidGrey.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI

#include "LocalToneMappingPass.hlsli"

// Eighth-stop bins from 16 stops under mid grey to 16 over. Mirrors
// LocalToneMappingResources.hpp.
static const uint Fo4HdrLocalToneMappingBins = 256u;
// The side of a tile in base texels, two of the guide pass's thread groups, and the tiles
// over which a tile's highlight reach falls to nothing.
static const uint Fo4HdrLocalToneMappingTileTexels = 16u;
static const int Fo4HdrLocalToneMappingReachTiles = 12;
static const float Fo4HdrLocalToneMappingBinLow = -16.0f;
static const float Fo4HdrLocalToneMappingBinWidth = 0.125f;
// Each tenth of the width's and sixth of the height's share at the 10x6 stage of Fallout 4's
// exposure meter, in whole numbers. A region weighs their product in a second histogram row,
// whose mean is the frame as the game's meter reads it.
static const uint Fo4HdrLocalToneMappingMeterColumns[10] = {4u, 3u, 3u, 4u, 2u, 2u, 4u, 3u, 3u, 4u};
static const uint Fo4HdrLocalToneMappingMeterRows[6] = {3u, 2u, 3u, 3u, 2u, 3u};
// The darkest share of the regions that sets the shadow reach.
static const float Fo4HdrLocalToneMappingDarkShare = 0.02f;

float Fo4HdrLocalToneMappingStops(float value, float midGrey)
{
    return log2(max(value, Fo4HdrLocalToneMappingLogFloor)) - log2(midGrey);
}

uint Fo4HdrLocalToneMappingBin(float region, float midGrey)
{
    const float position =
        (Fo4HdrLocalToneMappingStops(region, midGrey) - Fo4HdrLocalToneMappingBinLow) / Fo4HdrLocalToneMappingBinWidth;
    return uint(clamp(floor(position), 0.0f, float(Fo4HdrLocalToneMappingBins - 1u)));
}

// How far the shadow (x) and the highlight exposure (y) reach at a base texel: what the previous
// frames measured, the highlight's between the centres of its four nearest tiles, capped by the
// settings, so a lowered one applies at once. The guide and gain passes must agree on it.
float2 Fo4HdrLocalToneMappingReach(Texture2D<float> brackets, uint2 texel)
{
    uint width, height;
    brackets.GetDimensions(width, height);
    const float2 position = (float2(texel) + 0.5f) / float(Fo4HdrLocalToneMappingTileTexels) - 0.5f;
    const float2 origin = floor(position);
    const float2 t = position - origin;
    // The last row is the shadow reach's, in its first texel.
    const int2 maximum = int2(width, height) - int2(1, 2);
    const int2 p0 = clamp(int2(origin), 0, maximum);
    const int2 p1 = clamp(int2(origin) + 1, 0, maximum);
    const float top = lerp(brackets.Load(int3(p0.x, p0.y, 0)), brackets.Load(int3(p1.x, p0.y, 0)), t.x);
    const float bottom = lerp(brackets.Load(int3(p0.x, p1.y, 0)), brackets.Load(int3(p1.x, p1.y, 0)), t.x);
    return min(float2(brackets.Load(int3(0, height - 1u, 0)), lerp(top, bottom, t.y)),
        float2(Fo4HdrLocalToneMappingShadowExposureEv, Fo4HdrLocalToneMappingHighlightExposureEv));
}

// The meter weight of the region whose first base texel is `texel`, at the region's centre.
uint Fo4HdrLocalToneMappingMeterWeight(uint2 texel, uint2 size)
{
    const float2 centre = (float2(texel) + 1.0f) / float2(size);
    return Fo4HdrLocalToneMappingMeterColumns[min(uint(centre.x * 10.0f), 9u)] *
        Fo4HdrLocalToneMappingMeterRows[min(uint(centre.y * 6.0f), 5u)];
}

groupshared float gFo4HdrLocalToneMappingTexels[64];
groupshared uint gFo4HdrLocalToneMappingCounts[Fo4HdrLocalToneMappingBins];
groupshared uint gFo4HdrLocalToneMappingMeterCounts[Fo4HdrLocalToneMappingBins];
groupshared uint gFo4HdrLocalToneMappingBrightest;

// Before anything else in the guide pass's 8x8 group: each thread owns four bins.
void Fo4HdrLocalToneMappingClearRegions(uint index)
{
    [unroll]
    for (uint part = 0u; part < Fo4HdrLocalToneMappingBins / 64u; ++part)
    {
        gFo4HdrLocalToneMappingCounts[index + part * 64u] = 0u;
        gFo4HdrLocalToneMappingMeterCounts[index + part * 64u] = 0u;
    }
    if (index == 0u)
        gFo4HdrLocalToneMappingBrightest = 0u;
}

// Adds the group's 2x2 blocks of base texels to the frame's histogram and brightest region.
// Every thread of the group calls it, inside the base or not.
// A guide-pass thread: its index and place in its 8x8 group, its base texel, and the frame's
// mid grey, which its regions' stops count from.
struct Fo4HdrLocalToneMappingThread
{
    uint index;
    uint2 local;
    uint2 texel;
    float midGrey;
};

void Fo4HdrLocalToneMappingRecordRegions(RWTexture2D<uint> statistics, RWTexture2D<uint> tiles,
    Fo4HdrLocalToneMappingThread thread, uint2 size, float base)
{
    const uint index = thread.index;
    const uint2 local = thread.local;
    const uint2 texel = thread.texel;
    gFo4HdrLocalToneMappingTexels[index] = base;
    GroupMemoryBarrierWithGroupSync();
    if (all((local & 1u) == 0u) && all(texel < size))
    {
        float sum = 0.0f;
        float count = 0.0f;
        [unroll]
        for (uint dy = 0u; dy < 2u; ++dy)
        {
            [unroll]
            for (uint dx = 0u; dx < 2u; ++dx)
            {
                if (texel.x + dx < size.x && texel.y + dy < size.y)
                {
                    sum += gFo4HdrLocalToneMappingTexels[(local.y + dy) * 8u + local.x + dx];
                    count += 1.0f;
                }
            }
        }
        const float region = sum / count;
        const uint bin = Fo4HdrLocalToneMappingBin(region, thread.midGrey);
        InterlockedAdd(gFo4HdrLocalToneMappingCounts[bin], 1u);
        InterlockedAdd(gFo4HdrLocalToneMappingMeterCounts[bin], Fo4HdrLocalToneMappingMeterWeight(texel, size));
        InterlockedMax(gFo4HdrLocalToneMappingBrightest, asuint(region));
    }
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint part = 0u; part < Fo4HdrLocalToneMappingBins / 64u; ++part)
    {
        const uint bin = index + part * 64u;
        if (gFo4HdrLocalToneMappingCounts[bin] != 0u)
        {
            InterlockedAdd(statistics[uint2(bin, 0u)], gFo4HdrLocalToneMappingCounts[bin]);
            InterlockedAdd(statistics[uint2(bin, 1u)], gFo4HdrLocalToneMappingMeterCounts[bin]);
        }
    }
    // Non-negative floats order as their bits do.
    if (index == 0u)
        InterlockedMax(tiles[texel / Fo4HdrLocalToneMappingTileTexels], gFo4HdrLocalToneMappingBrightest);
}

#endif
